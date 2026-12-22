#include "uart7_gps.h"

#include <stdio.h>
#include <string.h>
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "at32f403a_407_usart.h"

static volatile gps_rx_stats_t s_rx_stats;
static const uint32_t s_bauds[] = {9600U, 38400U, 115200U, 4800U};
static uint32_t s_probe_index, s_probe_ms, s_probe_good_base;
static int s_probe_locked, s_probe_done;

static int nmea_checksum_valid(const unsigned char *frame, uint32_t length)
{
    uint8_t sum = 0;
    uint32_t i = 1;
    if (length < 10 || frame[0] != '$' || frame[6] != ',') return 0;
    for (uint32_t j = 1; j <= 5; j++) if (frame[j] < 'A' || frame[j] > 'Z') return 0;
    for (; i < length && frame[i] != '*'; i++) sum ^= frame[i];
    if (i + 5U != length || frame[i + 3] != '\r' || frame[i + 4] != '\n') return 0;
    const char hex[] = "0123456789ABCDEF";
    return frame[i + 1] == (unsigned char)hex[sum >> 4] &&
           frame[i + 2] == (unsigned char)hex[sum & 15U];
}

void uart7_init(uint32_t bound)
{
	gpio_init_type gpio_init_struct;
	/*Enable the UART7 Clock*/
	crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE); // 开启GPIOE的时钟
	crm_periph_clock_enable(CRM_UART7_PERIPH_CLOCK, TRUE); // 开启UART7的时钟
    uint32_t irq_state = __get_PRIMASK();
    __disable_irq();
    usart_interrupt_enable(UART7, USART_RDBF_INT, FALSE);
    usart_enable(UART7, FALSE);
    if (usart_flag_get(UART7, USART_RDBF_FLAG) != RESET ||
        usart_flag_get(UART7, USART_ROERR_FLAG) != RESET ||
        usart_flag_get(UART7, USART_FERR_FLAG) != RESET) {
        (void)usart_data_receive(UART7);
    }
    CLR_Buf();
    clrStruct();
    s_rx_stats = (gps_rx_stats_t){0};

	gpio_default_para_init(&gpio_init_struct);
	/* Configure the UART7 TX pin */
	gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER; // 较大电流推动/吸入能力
	gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;				 // 推挽输出
	gpio_init_struct.gpio_mode = GPIO_MODE_MUX;							 // 复用
	gpio_init_struct.gpio_pins = GPIO_PINS_8;							 // PE8
	gpio_init_struct.gpio_pull = GPIO_PULL_NONE;						 // 无上下拉
	gpio_init(GPIOE, &gpio_init_struct);

	/* Configure the UART7 RX pin */
	gpio_init_struct.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER; // 较大电流推动/吸入能力
	gpio_init_struct.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;				 // 推挽输出
	gpio_init_struct.gpio_mode = GPIO_MODE_INPUT;						 // 输入模式
	gpio_init_struct.gpio_pins = GPIO_PINS_7;							 // PE7
	gpio_init_struct.gpio_pull = GPIO_PULL_UP;							 // 上拉
	gpio_init(GPIOE, &gpio_init_struct);

	nvic_irq_enable(UART7_IRQn, 0, 6); // 使能串口7中断，优先级0，次优先级6

	/*Configure UART param*/
	usart_init(UART7, bound, USART_DATA_8BITS, USART_STOP_1_BIT);	  // 波特率，8数据位，1停止位
	usart_hardware_flow_control_set(UART7, USART_HARDWARE_FLOW_NONE); // 无硬件流操作
	usart_parity_selection_config(UART7, USART_PARITY_NONE);		  // 无校验
	usart_transmitter_enable(UART7, TRUE);							  // 使能发送
	usart_receiver_enable(UART7, TRUE);								  // 使能接收

	usart_interrupt_enable(UART7, USART_RDBF_INT, TRUE); // 使能串口接收中断
	/* Frames end at newline; keep the unhandled IDLE interrupt disabled. */
	usart_interrupt_enable(UART7, USART_IDLE_INT, FALSE);
	usart_enable(UART7, TRUE);							 // 使能串口
    __set_PRIMASK(irq_state);
}

void gps_probe_start(void)
{
    s_probe_index = s_probe_ms = 0;
    s_probe_locked = s_probe_done = 0;
    uart7_init(s_bauds[0]);
    s_probe_good_base = s_rx_stats.checksum_frames;
    printf("[GPS PROBE] baud=%lu 8N1 window=5000ms\n", (unsigned long)s_bauds[0]);
}

uint32_t gps_probe_baud(void) { return s_bauds[s_probe_index]; }
int gps_probe_locked(void) { return s_probe_locked; }

void gps_probe_step(uint32_t elapsed_ms)
{
    if (s_probe_done) return;
    if (s_rx_stats.checksum_frames - s_probe_good_base >= 2U) {
        s_probe_done = s_probe_locked = 1;
        printf("[GPS PROBE] locked baud=%lu checksum_frames>=2\n", (unsigned long)gps_probe_baud());
        return;
    }
    s_probe_ms += elapsed_ms;
    if (s_probe_ms < 5000U) return;
    s_probe_ms = 0;
    if (++s_probe_index == sizeof(s_bauds) / sizeof(s_bauds[0])) {
        s_probe_index--;
        s_probe_done = 1;
        printf("[GPS PROBE] finished without lock; staying at baud=%lu\n", (unsigned long)gps_probe_baud());
        return;
    }
    uart7_init(gps_probe_baud());
    s_probe_good_base = s_rx_stats.checksum_frames;
    printf("[GPS PROBE] baud=%lu 8N1 window=5000ms\n", (unsigned long)gps_probe_baud());
}

//串口7的中断函数
#define GPSRX_LEN_MAX 80
unsigned char GPSRX_BUFF[GPSRX_LEN_MAX];
unsigned char GPSRX_LEN = 0;
static unsigned char GPSRX_OVERFLOW = 0;

_SaveData Save_Data;

void UART7_IRQHandler(void)
{
	uint8_t Res;
	int rdbf;
	int ferr;
	int roerr;
	int perr;
	int nerr;
	int has_error;

	s_rx_stats.interrupts++;

	/* Read STS through the driver first; reading DT afterwards clears
	 * RDBF together with PERR/FERR/NERR/ROERR (AT32 USART sequence). */
	rdbf = (usart_flag_get(UART7, USART_RDBF_FLAG) != RESET);
	ferr = (usart_flag_get(UART7, USART_FERR_FLAG) != RESET);
	roerr = (usart_flag_get(UART7, USART_ROERR_FLAG) != RESET);
	perr = (usart_flag_get(UART7, USART_PERR_FLAG) != RESET);
	nerr = (usart_flag_get(UART7, USART_NERR_FLAG) != RESET);

	if (!rdbf && !ferr && !roerr && !perr && !nerr)
	{
		return;
	}

	Res = (uint8_t)usart_data_receive(UART7);

	if (ferr) s_rx_stats.framing_errors++;
	if (roerr) s_rx_stats.overrun_errors++;
	if (perr) s_rx_stats.parity_errors++;
	if (nerr) s_rx_stats.noise_errors++;
	has_error = (ferr || roerr || perr || nerr);

	if (!rdbf)
	{
		return;
	}

	s_rx_stats.bytes++;
	if (s_rx_stats.sample_length < sizeof(s_rx_stats.sample)) {
		s_rx_stats.sample[s_rx_stats.sample_length++] = Res;
	}

	if (has_error)
	{
		s_rx_stats.error_bytes++;
		/* Discard the corrupted byte and any partial sentence. */
		GPSRX_LEN = 0;
		GPSRX_OVERFLOW = 0;
		GPSRX_BUFF[0] = '\0';
		return;
	}

	s_rx_stats.valid_bytes++;

	if (Res == '$')
	{
		GPSRX_LEN = 0;
		GPSRX_OVERFLOW = 0;
	}
	if (GPSRX_LEN < (GPSRX_LEN_MAX - 1))
	{
		GPSRX_BUFF[GPSRX_LEN++] = Res;
		GPSRX_BUFF[GPSRX_LEN] = '\0';
	}
	else
	{
		if (!GPSRX_OVERFLOW) s_rx_stats.overflows++;
		GPSRX_OVERFLOW = 1;
	}

	if (Res == '\n')
	{
		s_rx_stats.lines++;
        if (!GPSRX_OVERFLOW && nmea_checksum_valid(GPSRX_BUFF, GPSRX_LEN)) {
            s_rx_stats.checksum_frames++;
        }
		if (!GPSRX_OVERFLOW && GPSRX_LEN > 5 &&
			GPSRX_BUFF[0] == '$' &&
			GPSRX_BUFF[4] == 'M' && GPSRX_BUFF[5] == 'C' &&
			GPSRX_LEN < GPS_Buffer_Length)
		{
			memset(Save_Data.GPS_Buffer, 0, GPS_Buffer_Length);
			memcpy(Save_Data.GPS_Buffer, GPSRX_BUFF, GPSRX_LEN);
			Save_Data.isGetData = 1;
			s_rx_stats.rmc_frames++;
		}
		GPSRX_LEN = 0;
		GPSRX_OVERFLOW = 0;
		memset(GPSRX_BUFF, 0, GPSRX_LEN_MAX);
	}
#if (recv_view == 1)
	usart_data_transmit(UART7, Res);
#endif
}

void gps_get_rx_stats(gps_rx_stats_t *stats)
{
    if (stats == NULL) return;
    uint32_t state = __get_PRIMASK();
    __disable_irq();
    *stats = s_rx_stats;
    __set_PRIMASK(state);
}

void gps_print_rx_status(void)
{
    gps_rx_stats_t stats;
    char sample[49];
    gps_get_rx_stats(&stats);
    sample[0] = '\0';
    for (uint32_t i = 0; i < stats.sample_length; i++) {
        snprintf(sample + i * 3U, sizeof(sample) - i * 3U, "%02X ", stats.sample[i]);
    }
    printf("[GPS RX] baud=%lu irq=%lu bytes=%lu valid=%lu err=%lu lines=%lu rmc=%lu overflow=%lu\n",
           (unsigned long)gps_probe_baud(),
           (unsigned long)stats.interrupts, (unsigned long)stats.bytes,
           (unsigned long)stats.valid_bytes, (unsigned long)stats.error_bytes,
           (unsigned long)stats.lines, (unsigned long)stats.rmc_frames,
           (unsigned long)stats.overflows);
    printf("[GPS RX] uart_err ferr=%lu roerr=%lu perr=%lu nerr=%lu\n",
           (unsigned long)stats.framing_errors, (unsigned long)stats.overrun_errors,
           (unsigned long)stats.parity_errors, (unsigned long)stats.noise_errors);
    printf("[GPS RX] first_bytes=%s\n", stats.sample_length ? sample : "none");
}

//在GPS数据中，识别是否有想要的串口命令
uint8_t Hand(char *a)                   
{ 
    if (a == NULL)
    {
        return 0;
    }
    if(strstr((const char*)GPSRX_BUFF,a)!=NULL)
            return 1;
        else
                return 0;
}
//清除串口接收的数据
void CLR_Buf(void)                           
{
    memset(GPSRX_BUFF, 0, GPSRX_LEN_MAX);      //清空
    GPSRX_LEN = 0;
    GPSRX_OVERFLOW = 0;
}
//清除GPS结构体数据
void clrStruct(void)
{
        Save_Data.isGetData = 0;
        Save_Data.isParseData = 0;
        Save_Data.isUsefull = 0;
        memset(Save_Data.GPS_Buffer, 0, GPS_Buffer_Length);      //清空
        memset(Save_Data.UTCTime,    0, UTCTime_Length);
        memset(Save_Data.latitude,   0, latitude_Length);
        memset(Save_Data.N_S,        0, N_S_Length);
        memset(Save_Data.longitude,  0, longitude_Length);
        memset(Save_Data.E_W,        0, E_W_Length);
        
}
//错误日志打印
void errorLog(int num)
{
	printf("GPS_ERROR:%d\r\n", num);
}

static int copyField(char *dst, size_t dstSize, const char *src, size_t len)
{
    if (dst == NULL || src == NULL || dstSize == 0 || len >= dstSize)
    {
        return -1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
    return 0;
}

//解析GPS发送过来的数据
void parseGpsBuffer(void)
{
    char frame[GPS_Buffer_Length];
    char utc[UTCTime_Length];
    char latitude[latitude_Length];
    char ns[N_S_Length];
    char longitude[longitude_Length];
    char ew[E_W_Length];
    char status = 0;
    char *p;
    char *end;
    uint32_t irq_state;
    int field;
    int have_data = 0;

    irq_state = __get_PRIMASK();
    __disable_irq();
    if (Save_Data.isGetData)
    {
        memcpy(frame, Save_Data.GPS_Buffer, sizeof(frame));
        Save_Data.isGetData = 0;
        have_data = 1;
    }
    __set_PRIMASK(irq_state);

    if (!have_data)
    {
        return;
    }

    frame[sizeof(frame) - 1] = '\0';
    printf("**************\r\n");
    printf("%s\r\n", frame);

    memset(utc, 0, sizeof(utc));
    memset(latitude, 0, sizeof(latitude));
    memset(ns, 0, sizeof(ns));
    memset(longitude, 0, sizeof(longitude));
    memset(ew, 0, sizeof(ew));

    if (frame[0] != '$')
    {
        errorLog(1);
        Save_Data.isParseData = 0;
        Save_Data.isUsefull = 0;
        return;
    }

    p = strchr(frame, ',');
    if (p == NULL)
    {
        errorLog(1);
        Save_Data.isParseData = 0;
        Save_Data.isUsefull = 0;
        return;
    }
    p++;

    for (field = 1; field <= 6; field++)
    {
        if (field < 6)
        {
            end = strchr(p, ',');
            if (end == NULL)
            {
                errorLog(2);
                Save_Data.isParseData = 0;
                Save_Data.isUsefull = 0;
                return;
            }
        }
        else
        {
            end = strchr(p, ',');
            if (end == NULL)
            {
                end = p + strcspn(p, "\r\n");
            }
        }

        {
            size_t len = (size_t)(end - p);
            int copy_ret = 0;

            switch (field)
            {
            case 1:
                copy_ret = copyField(utc, sizeof(utc), p, len);
                break;
            case 2:
                if (len != 1)
                {
                    copy_ret = -1;
                }
                else
                {
                    status = *p;
                }
                break;
            case 3:
                copy_ret = copyField(latitude, sizeof(latitude), p, len);
                break;
            case 4:
                copy_ret = copyField(ns, sizeof(ns), p, len);
                break;
            case 5:
                copy_ret = copyField(longitude, sizeof(longitude), p, len);
                break;
            case 6:
                copy_ret = copyField(ew, sizeof(ew), p, len);
                break;
            default:
                copy_ret = -1;
                break;
            }

            if (copy_ret != 0)
            {
                errorLog(3);
                Save_Data.isParseData = 0;
                Save_Data.isUsefull = 0;
                return;
            }
        }

        if (field < 6)
        {
            p = end + 1;
        }
    }

    memcpy(Save_Data.UTCTime, utc, sizeof(utc));
    memcpy(Save_Data.latitude, latitude, sizeof(latitude));
    memcpy(Save_Data.N_S, ns, sizeof(ns));
    memcpy(Save_Data.longitude, longitude, sizeof(longitude));
    memcpy(Save_Data.E_W, ew, sizeof(ew));
    Save_Data.isUsefull = (status == 'A') ? 1 : 0;
    Save_Data.isParseData = 1;
}
//输出解析后的数据
void printGpsBuffer(void)
{
	if (Save_Data.isParseData)
	{
		Save_Data.isParseData = 0;
		printf("[GPS] status=%c\n", Save_Data.isUsefull ? 'A' : 'V');

		printf("Save_Data.UTCTime = %s\r\n",
               Save_Data.UTCTime[0] ? Save_Data.UTCTime : "waiting");

		if (Save_Data.isUsefull)
		{
			Save_Data.isUsefull = 0;
			// 串口显示纬度
			printf("Save_Data.latitude = ");
			printf("%s", Save_Data.latitude);

			// 串口显示
			printf("Save_Data.N_S = ");
			printf("%s\r\n", Save_Data.N_S);

			// 串口显示经度
			printf("Save_Data.longitude = ");
			printf("%s", Save_Data.longitude);
			printf("\r\n");

			// 串口显示
			printf("Save_Data.E_W = ");
			printf("%s", Save_Data.E_W);
			printf("\r\n");
		}
		else
		{
			printf("GPS DATA is not usefull!\r\n");
		}
	}
}

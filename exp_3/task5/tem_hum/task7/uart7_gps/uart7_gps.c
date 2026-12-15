#include "uart7_gps.h"

#include <stdio.h>
#include <string.h>
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "at32f403a_407_usart.h"

void uart7_init(uint32_t bound)
{
	gpio_init_type gpio_init_struct;
	/*Enable the UART7 Clock*/
	crm_periph_clock_enable(CRM_GPIOE_PERIPH_CLOCK, TRUE); // 开启GPIOE的时钟
	crm_periph_clock_enable(CRM_UART7_PERIPH_CLOCK, TRUE); // 开启UART7的时钟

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
	usart_interrupt_enable(UART7, USART_IDLE_INT, TRUE); // 使能串口空闲中断
	usart_enable(UART7, TRUE);							 // 使能串口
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
	if (usart_flag_get(UART7, USART_RDBF_FLAG) != RESET)
	{
		usart_flag_clear(UART7, USART_RDBF_FLAG);
		// 获取寄存器里的数据
		Res = (uint8_t)usart_data_receive(UART7);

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
			GPSRX_OVERFLOW = 1;
		}

		if (Res == '\n')
		{
			if (!GPSRX_OVERFLOW && GPSRX_LEN > 5 &&
				GPSRX_BUFF[0] == '$' &&
				GPSRX_BUFF[4] == 'M' && GPSRX_BUFF[5] == 'C' &&
				GPSRX_LEN < GPS_Buffer_Length)
			{
				memset(Save_Data.GPS_Buffer, 0, GPS_Buffer_Length);
				memcpy(Save_Data.GPS_Buffer, GPSRX_BUFF, GPSRX_LEN);
				Save_Data.isGetData = 1;
			}
			GPSRX_LEN = 0;
			GPSRX_OVERFLOW = 0;
			memset(GPSRX_BUFF, 0, GPSRX_LEN_MAX);
		}
#if (recv_view == 1)
		usart_data_transmit(UART7, Res);
#endif
	}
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

		printf("Save_Data.UTCTime = ");
		printf("%s", Save_Data.UTCTime);
		printf("\r\n");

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

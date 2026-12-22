#include "tem_hum.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define AHT20_STARTUP_TIME (20 * 1000)     // 上电启动时间
#define AHT20_CALIBRATION_TIME (40 * 1000) // 初始化（校准）时间
#define AHT20_MEASURE_TIME (80 * 1000)     // 测量时间

#define AHT20_CMD_CALIBRATION 0xBE // 初始化（校准）命令
#define AHT20_CMD_CALIBRATION_ARG0 0x08
#define AHT20_CMD_CALIBRATION_ARG1 0x00

#define AHT20_ERR_INVALID_ARG (-1)
#define AHT20_ERR_BUSY (-2)
#define AHT20_ERR_CRC (-3)

/* Raw master transfers are implemented in support/i2c_application.c. */
i2c_status_type i2c_master_transmit(i2c_handle_type *hi2c,
                                    uint16_t address,
                                    uint8_t *buffer,
                                    uint16_t buffLen,
                                    uint32_t timeout);
i2c_status_type i2c_master_receive(i2c_handle_type *hi2c,
                                   uint16_t address,
                                   uint8_t *buffer,
                                   uint16_t buffLen,
                                   uint32_t timeout);

static int state = 0;
void i2c_lowlevel_init(i2c_handle_type *hi2c)
{
    gpio_init_type gpio_config;
    gpio_default_para_init(&gpio_config);
    switch (state)
    {
    case 0:
        printf("i2c_lowlevel_init: I2Cx_PORT[I2C-1]  \n");

        /* i2c periph clock enable */
        crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_I2C1_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);

        /* gpio configuration */
        gpio_config.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
        gpio_config.gpio_pull = GPIO_PULL_UP;
        gpio_config.gpio_mode = GPIO_MODE_MUX;
        gpio_config.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;

        gpio_config.gpio_pins = GPIO_PINS_6 | GPIO_PINS_7;
        gpio_init(GPIOB, &gpio_config);

        i2c_init(hi2c->i2cx, I2C_FSMODE_DUTY_2_1, 100000);
        i2c_own_address1_set(hi2c->i2cx, I2C_ADDRESS_MODE_7BIT, 0x00);
        // i2c_ack_enable(I2C1, TRUE);
        break;
    case 1:
        printf("i2c_lowlevel_init: I2Cx_PORT[I2C-3]  \n");
        /* i2c periph clock enable */
        crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_I2C3_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
        crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);

        /* gpio configuration */
        gpio_config.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
        gpio_config.gpio_pull = GPIO_PULL_UP;
        gpio_config.gpio_mode = GPIO_MODE_MUX;
        gpio_config.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;

        /* configure i2c pins: scl */
        gpio_config.gpio_pins = GPIO_PINS_8;
        gpio_init(GPIOA, &gpio_config);

        /* configure i2c pins: sda */
        gpio_config.gpio_pins = GPIO_PINS_9;
        gpio_init(GPIOC, &gpio_config);

        i2c_init(hi2c->i2cx, I2C_FSMODE_DUTY_2_1, 100000);
        i2c_own_address1_set(hi2c->i2cx, I2C_ADDRESS_MODE_7BIT, 0x10);
        // i2c_ack_enable(I2C3, TRUE);
        break;

    default:
        break;
    }
}

static int i2c1_wait_scl_high(void)
{
    for (uint32_t i = 0; i < 20U; i++) {
        if (gpio_input_data_bit_read(GPIOB, GPIO_PINS_6) != RESET) return 1;
        usleep(10);
    }
    return 0;
}

static void i2c1_clear_bus(void)
{
    gpio_init_type gpio;
    uint32_t pulses = 0;
    int clock_high;
    gpio_default_para_init(&gpio);
    gpio.gpio_pins = GPIO_PINS_6 | GPIO_PINS_7;
    gpio.gpio_pull = GPIO_PULL_UP;
    gpio.gpio_mode = GPIO_MODE_INPUT;
    gpio_init(GPIOB, &gpio);
    usleep(100000);
    printf("[I2C CLEAR] input SCL=%u SDA=%u\n",
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_6),
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_7));

    /* Release both open-drain outputs before giving the peripheral the pins. */
    gpio_bits_set(GPIOB, GPIO_PINS_6 | GPIO_PINS_7);
    gpio.gpio_mode = GPIO_MODE_OUTPUT;
    gpio.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;
    gpio_init(GPIOB, &gpio);
    clock_high = i2c1_wait_scl_high();
    while (clock_high && gpio_input_data_bit_read(GPIOB, GPIO_PINS_7) == RESET && pulses < 9U) {
        gpio_bits_reset(GPIOB, GPIO_PINS_6);
        usleep(10);
        gpio_bits_set(GPIOB, GPIO_PINS_6);
        clock_high = i2c1_wait_scl_high();
        usleep(10);
        pulses++;
    }
    if (clock_high && pulses) {
        /* Generate STOP: SDA rises while SCL is released high. */
        gpio_bits_reset(GPIOB, GPIO_PINS_6 | GPIO_PINS_7);
        usleep(10);
        gpio_bits_set(GPIOB, GPIO_PINS_6);
        clock_high = i2c1_wait_scl_high();
        usleep(10);
    }
    gpio_bits_set(GPIOB, GPIO_PINS_7);
    usleep(10);
    printf("[I2C CLEAR] pulses=%lu SCL=%u SDA=%u clock_ok=%d\n",
           (unsigned long)pulses,
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_6),
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_7), clock_high);
}

void tem_hum_init(void)
{
    state = 0;
    hi2cx.i2cx = I2C1;
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_I2C1_PERIPH_CLOCK, TRUE);
    i2c_enable(I2C1, FALSE);
    gpio_pin_remap_config(I2C1_MUX, FALSE);
    i2c1_clear_bus();
    i2c_config(&hi2cx);
}

/**
 * 主机发出测量指令（0xAC）后等待80毫秒，再检查测量状态与CRC。
 * 若状态比特位[Bit7]为0代表数据可正常读取，为1时传感器为忙状态，主机需要等待数据处理完成。
 **/
#define AHT20_CMD_TRIGGER 0xAC // 触发测量命令
#define AHT20_CMD_TRIGGER_ARG0 0x33
#define AHT20_CMD_TRIGGER_ARG1 0x00

// 用于在无需关闭和再次打开电源的情况下，重新启动传感器系统，软复位所需时间不超过20 毫秒
#define AHT20_CMD_RESET 0xBA  // 软复位命令

/**
 * 读取首字节获取状态；测量帧含状态、5字节测量数据和CRC，共7字节。
 *      RH = Srh / 2^20 * 100%
 *      T  = St  / 2^20 * 200 - 50
 **/
#define AHT20_STATUS_BUSY_SHIFT 7 // bit[7] Busy indication
#define AHT20_STATUS_BUSY_MASK (0x1 << AHT20_STATUS_BUSY_SHIFT)

i2c_handle_type hi2cx;
uint32_t AHT20_Read(uint8_t *buffer, uint32_t buffLen)
{
    i2c_status_type i2c_status = I2C_ERR_INTERRUPT;
    /* start the request reception process */
    if ((i2c_status = i2c_master_receive(&hi2cx, AHT20_READ_ADDR, buffer, (uint16_t)buffLen, 0xFFFF)) != I2C_OK)
    {
        printf("AHT20_Read: NG rc=%lu detail=%lu len=%lu\n",
               (unsigned long)i2c_status, (unsigned long)hi2cx.error_code,
               (unsigned long)buffLen);
    }
    return (uint32_t)i2c_status;
}

uint32_t AHT20_Write(uint8_t *buffer, uint32_t buffLen)
{
    i2c_status_type i2c_status = I2C_ERR_INTERRUPT;
    /* start the request reception process */
    if ((i2c_status = i2c_master_transmit(&hi2cx, AHT20_WRITE_ADDR, buffer, (uint16_t)buffLen, 0xFFFF)) != I2C_OK)
    {
        printf("AHT20_Write: NG rc=%lu detail=%lu cmd=0x%02X len=%lu\n",
               (unsigned long)i2c_status, (unsigned long)hi2cx.error_code,
               (unsigned int)(buffLen ? buffer[0] : 0U), (unsigned long)buffLen);
    }
    return (uint32_t)i2c_status;
}
//-----------------------------------------------------------
// #define AHT20_STATUS_BUSY(status) (((status) & AHT20_STATUS_BUSY_MASK) >> AHT20_STATUS_BUSY_SHIFT)
uint8_t aht20_status_busy(uint8_t status)
{
    return (((status)&AHT20_STATUS_BUSY_MASK) >> AHT20_STATUS_BUSY_SHIFT);
}

#define AHT20_STATUS_MODE_SHIFT 5 // bit[6:5] Mode Status
#define AHT20_STATUS_MODE_MASK (0x3 << AHT20_STATUS_MODE_SHIFT)
// #define AHT20_STATUS_MODE(status) (((status) & AHT20_STATUS_MODE_MASK) >> AHT20_STATUS_MODE_SHIFT)
uint8_t aht20_status_mode(uint8_t status)
{
    return (((status)&AHT20_STATUS_MODE_MASK) >> AHT20_STATUS_MODE_SHIFT);
}
// bit[4] Reserved
#define AHT20_STATUS_CALI_SHIFT 3 // bit[3] CAL Enable
#define AHT20_STATUS_CALI_MASK (0x1 << AHT20_STATUS_CALI_SHIFT)
// bit[2:0] Reserved
// #define AHT20_STATUS_CALI(status) (((status) & AHT20_STATUS_CALI_MASK) >> AHT20_STATUS_CALI_SHIFT)
uint8_t aht20_status_cali(uint8_t status)
{
    return (((status)&AHT20_STATUS_CALI_MASK) >> AHT20_STATUS_CALI_SHIFT);
}

#define AHT20_RESOLUTION (1 << 20) // 2^20
#define AHT20_MAX_RETRY (10)

// 发送软复位命令
static uint32_t AHT20_ResetCommand(void)
{
    uint8_t resetCmd[] = {AHT20_CMD_RESET};
    return AHT20_Write(resetCmd, sizeof(resetCmd));
}

// 发送初始化校准命令
static uint32_t AHT20_CalibrateCommand(void)
{
    uint8_t clibrateCmd[] = {AHT20_CMD_CALIBRATION, AHT20_CMD_CALIBRATION_ARG0, AHT20_CMD_CALIBRATION_ARG1};
    return AHT20_Write(clibrateCmd, sizeof(clibrateCmd));
}

// 读取温湿度值之前，先读取状态字，检查校准使能位Bit[3]。
// 如果不为1，要发送0xBE命令(初始化)，此命令参数有两个字节， 第一个字节为0x08，第二个字节为0x00。
uint32_t AHT20_Calibrate(void)
{
    uint32_t ret = 0;
    uint8_t buffer[1];
    memset(buffer, 0, sizeof(buffer));

    /* Status is returned by an address-0x38 read (wire address byte 0x71). */
    ret = AHT20_Read(buffer, sizeof(buffer));
    if (ret != 0)
    {
        return ret;
    }

    if (aht20_status_busy(buffer[0]) || !aht20_status_cali(buffer[0]))
    {
        ret = AHT20_ResetCommand();
        if (ret != 0)
        {
            return ret;
        }
        usleep(AHT20_STARTUP_TIME);
        ret = AHT20_CalibrateCommand();
        usleep(AHT20_CALIBRATION_TIME);
        return ret;
    }

    return 0;
}

// 发送 触发测量 命令，开始测量
uint32_t AHT20_StartMeasure(void)
{
    uint8_t triggerCmd[] = {AHT20_CMD_TRIGGER, AHT20_CMD_TRIGGER_ARG0, AHT20_CMD_TRIGGER_ARG1};
    return AHT20_Write(triggerCmd, sizeof(triggerCmd));
}

int32_t tem_hum_get_data(float *temp, float *humi)
{
    uint32_t ret = 0;
    uint32_t i = 0;
    uint32_t humiRaw = 0;
    uint32_t tempRaw = 0;
    uint8_t buffer[7]; /* status + 5 data bytes + CRC8 */

    if (temp == NULL || humi == NULL)
    {
        return AHT20_ERR_INVALID_ARG;
    }

    ret = AHT20_Calibrate();
    if (ret != 0)
    {
        return (int32_t)ret;
    }

    ret = AHT20_StartMeasure();
    if (ret != 0)
    {
        return (int32_t)ret;
    }

    usleep(AHT20_MEASURE_TIME);

    memset(buffer, 0, sizeof(buffer));
    ret = AHT20_Read(buffer, sizeof(buffer)); // recv status command result
    if (ret != 0)
    {
        return (int32_t)ret;
    }

    for (i = 0; aht20_status_busy(buffer[0]) && i < AHT20_MAX_RETRY; i++)
    {
        // printf("AHT20 device busy, retry %d/%d!\r\n", i, AHT20_MAX_RETRY);
        usleep(AHT20_MEASURE_TIME);
        ret = AHT20_Read(buffer, sizeof(buffer)); // recv status command result
        if (ret != 0)
        {
            return (int32_t)ret;
        }
    }
    if (aht20_status_busy(buffer[0]))
    {
        printf("AHT20 device always busy!\r\n");
        return AHT20_ERR_BUSY;
    }
    uint8_t crc = 0xFFU;
    for (uint32_t byte = 0; byte < 6U; byte++) {
        crc ^= buffer[byte];
        for (uint32_t bit = 0; bit < 8U; bit++) {
            crc = (uint8_t)((crc & 0x80U) ? ((uint32_t)crc << 1) ^ 0x31U : (uint32_t)crc << 1);
        }
    }
    if (crc != buffer[6]) {
        printf("[AHT20] CRC mismatch frame=%02X %02X %02X %02X %02X %02X %02X expected=%02X\n",
               buffer[0], buffer[1], buffer[2], buffer[3], buffer[4], buffer[5], buffer[6], crc);
        return AHT20_ERR_CRC;
    }
    // printf("AHT20_GetMeasureResult: AHT20_Read[0x%02X][0x%02X][0x%02X][0x%02X][0x%02X][0x%02X]\n",
    // buffer[0],buffer[1],buffer[2],buffer[3],buffer[4],buffer[5]);

    humiRaw = ((uint32_t)buffer[1] << 12) | ((uint32_t)buffer[2] << 4) | ((uint32_t)buffer[3] >> 4);
    tempRaw = (((uint32_t)buffer[3] & 0x0F) << 16) | ((uint32_t)buffer[4] << 8) | (uint32_t)buffer[5];

    *humi = humiRaw / (float)AHT20_RESOLUTION * 100;
    *temp = tempRaw / (float)AHT20_RESOLUTION * 200 - 50;

    // printf("AHT20_GetMeasureResult: humi[0x%05X][%d]->[%f], temp[0x%05X][%d]->[%f]\n",
    //         humiRaw, humiRaw, *humi, tempRaw, tempRaw, *temp);
    return 0;
}

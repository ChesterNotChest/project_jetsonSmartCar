#include "bme280.h"

#include <stdio.h>

#include "i2c_application.h"

#include "at32f403a_407_board.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_i2c.h"

/* BME280 register map (Bosch datasheet). */
#define BME280_REG_CALIB00 0x88
#define BME280_REG_ID 0xD0
#define BME280_REG_RESET 0xE0
#define BME280_REG_CTRL_HUM 0xF2
#define BME280_REG_STATUS 0xF3
#define BME280_REG_CTRL_MEAS 0xF4
#define BME280_REG_CONFIG 0xF5
#define BME280_REG_PRESS_MSB 0xF7

#define BME280_RESET_COMMAND 0xB6
#define BME280_CALIB_TP_LEN 24

/*
 * The AT32 i2c_7bit_address_send() helper expects the address byte already
 * shifted left (the write address), as in the official i2c_application API.
 * BME280_I2C_ADDRESS is the 7-bit value from the schematic (0x76).
 */
#define BME280_I2C_ADDRESS_8BIT (BME280_I2C_ADDRESS << 1)

typedef struct
{
    uint16_t dig_T1;
    int16_t dig_T2;
    int16_t dig_T3;
    uint16_t dig_P1;
    int16_t dig_P2;
    int16_t dig_P3;
    int16_t dig_P4;
    int16_t dig_P5;
    int16_t dig_P6;
    int16_t dig_P7;
    int16_t dig_P8;
    int16_t dig_P9;
} bme280_calib_t;

static i2c_handle_type hi2c3;
static bme280_calib_t bme280_calib;
static int32_t bme280_t_fine;
static int bme280_calib_valid;
static int bme280_id_valid;

/*
 * I2C3 low-level pin setup: PA8 = SCL, PC9 = SDA (course task 11 schematic).
 * Both pins are open-drain alternate function with pull-ups, as in the
 * course document.
 */
void i2c_lowlevel_init(i2c_handle_type *hi2c)
{
    gpio_init_type gpio_config;

    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_I2C3_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);

    gpio_default_para_init(&gpio_config);
    gpio_config.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
    gpio_config.gpio_pull = GPIO_PULL_UP;
    gpio_config.gpio_mode = GPIO_MODE_MUX;
    gpio_config.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;

    gpio_config.gpio_pins = GPIO_PINS_8;
    gpio_init(GPIOA, &gpio_config);

    gpio_config.gpio_pins = GPIO_PINS_9;
    gpio_init(GPIOC, &gpio_config);

    i2c_init(hi2c->i2cx, I2C_FSMODE_DUTY_2_1, 100000);
    i2c_own_address1_set(hi2c->i2cx, I2C_ADDRESS_MODE_7BIT, 0x10);
    i2c_ack_enable(hi2c->i2cx, TRUE);
}

static void bme280_bus_recover(void)
{
    gpio_init_type gpio_config;
    unsigned int pulses;

    i2c_enable(hi2c3.i2cx, FALSE);
    gpio_bits_set(GPIOA, GPIO_PINS_8);
    gpio_bits_set(GPIOC, GPIO_PINS_9);
    gpio_default_para_init(&gpio_config);
    gpio_config.gpio_mode = GPIO_MODE_OUTPUT;
    gpio_config.gpio_out_type = GPIO_OUTPUT_OPEN_DRAIN;
    gpio_config.gpio_pull = GPIO_PULL_UP;
    gpio_config.gpio_drive_strength = GPIO_DRIVE_STRENGTH_MODERATE;
    gpio_config.gpio_pins = GPIO_PINS_8;
    gpio_init(GPIOA, &gpio_config);
    gpio_config.gpio_pins = GPIO_PINS_9;
    gpio_init(GPIOC, &gpio_config);

    for (pulses = 0; pulses < 9 &&
         gpio_input_data_bit_read(GPIOC, GPIO_PINS_9) == RESET; pulses++)
    {
        gpio_bits_reset(GPIOA, GPIO_PINS_8);
        dwt_delay_us(10);
        gpio_bits_set(GPIOA, GPIO_PINS_8);
        dwt_delay_us(10);
    }
    gpio_bits_reset(GPIOA, GPIO_PINS_8);
    gpio_bits_reset(GPIOC, GPIO_PINS_9);
    dwt_delay_us(10);
    gpio_bits_set(GPIOA, GPIO_PINS_8);
    dwt_delay_us(10);
    gpio_bits_set(GPIOC, GPIO_PINS_9);
    dwt_delay_us(10);
    printf("bme280: bus recovery SCL=%u SDA=%u pulses=%u\r\n",
           (unsigned int)gpio_input_data_bit_read(GPIOA, GPIO_PINS_8),
           (unsigned int)gpio_input_data_bit_read(GPIOC, GPIO_PINS_9), pulses);
    i2c_config(&hi2c3);
}

static int bme280_write_reg(uint8_t reg, uint8_t value)
{
    i2c_status_type status;

    status = i2c_memory_write(&hi2c3, I2C_MEM_ADDR_WIDIH_8, BME280_I2C_ADDRESS_8BIT,
                              reg, &value, 1, I2C_APPLICATION_TIMEOUT);
    if (status != I2C_OK)
    {
        printf("bme280: write reg 0x%02X failed (%d), cause=%d\r\n",
               reg, (int)status, (int)hi2c3.error_code);
        bme280_bus_recover();
        return -1;
    }

    return 0;
}

static int bme280_read_regs(uint8_t reg, uint8_t *data, uint16_t length)
{
    i2c_status_type status;

    status = i2c_memory_read(&hi2c3, I2C_MEM_ADDR_WIDIH_8, BME280_I2C_ADDRESS_8BIT,
                             reg, data, length, I2C_APPLICATION_TIMEOUT);
    if (status != I2C_OK)
    {
        printf("bme280: read reg 0x%02X failed (%d), cause=%d\r\n",
               reg, (int)status, (int)hi2c3.error_code);
        bme280_bus_recover();
        return -1;
    }

    return 0;
}

static int bme280_read_calibration(void)
{
    uint8_t data[BME280_CALIB_TP_LEN];

    if (bme280_read_regs(BME280_REG_CALIB00, data, sizeof(data)) != 0)
    {
        return -1;
    }

    bme280_calib.dig_T1 = (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
    bme280_calib.dig_T2 = (int16_t)(data[2] | ((uint16_t)data[3] << 8));
    bme280_calib.dig_T3 = (int16_t)(data[4] | ((uint16_t)data[5] << 8));
    bme280_calib.dig_P1 = (uint16_t)(data[6] | ((uint16_t)data[7] << 8));
    bme280_calib.dig_P2 = (int16_t)(data[8] | ((uint16_t)data[9] << 8));
    bme280_calib.dig_P3 = (int16_t)(data[10] | ((uint16_t)data[11] << 8));
    bme280_calib.dig_P4 = (int16_t)(data[12] | ((uint16_t)data[13] << 8));
    bme280_calib.dig_P5 = (int16_t)(data[14] | ((uint16_t)data[15] << 8));
    bme280_calib.dig_P6 = (int16_t)(data[16] | ((uint16_t)data[17] << 8));
    bme280_calib.dig_P7 = (int16_t)(data[18] | ((uint16_t)data[19] << 8));
    bme280_calib.dig_P8 = (int16_t)(data[20] | ((uint16_t)data[21] << 8));
    bme280_calib.dig_P9 = (int16_t)(data[22] | ((uint16_t)data[23] << 8));

    /* A completely erased/unconnected bus usually reads all 0x00 or 0xFF.
     * Refuse to use such calibration values instead of printing fake data. */
    if (bme280_calib.dig_T1 == 0x0000 || bme280_calib.dig_T1 == 0xFFFF ||
        bme280_calib.dig_P1 == 0x0000 || bme280_calib.dig_P1 == 0xFFFF)
    {
        printf("bme280: invalid calibration (T1=0x%04X P1=0x%04X)\r\n",
               bme280_calib.dig_T1, bme280_calib.dig_P1);
        return -1;
    }

    return 0;
}

void bme280_init(void)
{
    uint8_t id = 0;

    hi2c3.i2cx = I2C3;
    i2c_config(&hi2c3);

    bme280_calib_valid = 0;
    bme280_id_valid = 0;

    if (bme280_write_reg(BME280_REG_RESET, BME280_RESET_COMMAND) != 0)
    {
        printf("bme280: reset failed\r\n");
        return;
    }
    /* bme280_init() runs from APP_FEATURE_INIT before LOS_Start(); osDelay()
     * is a no-op there because the weak HalDelay() is empty.  Use the DWT
     * delay that at32_board_init() calibrates instead. */
    dwt_delay_ms(10);

    if (bme280_read_regs(BME280_REG_ID, &id, 1) != 0)
    {
        printf("bme280: chip id read failed\r\n");
        return;
    }
    bme280_id_valid = 1;
    printf("bme280: chip id 0x%02X\r\n", id);
    if (id != BME280_CHIP_ID)
    {
        /* BMP280 (0x58) shares the pressure/temperature register map; keep
         * going but make the mismatch visible instead of pretending. */
        printf("bme280: warning expected id 0x%02X\r\n", BME280_CHIP_ID);
    }

    if (bme280_read_calibration() != 0)
    {
        printf("bme280: calibration read failed\r\n");
        return;
    }
    bme280_calib_valid = 1;

    /* 16x oversampling for humidity, pressure and temperature, IIR filter 16,
     * 0.5 ms standby, normal mode (values used by the course document). */
    if (bme280_write_reg(BME280_REG_CTRL_HUM, 0x05) != 0 ||
        bme280_write_reg(BME280_REG_CONFIG, 0x10) != 0 ||
        bme280_write_reg(BME280_REG_CTRL_MEAS, 0xB7) != 0)
    {
        printf("bme280: configuration failed\r\n");
        bme280_calib_valid = 0;
        return;
    }

    dwt_delay_ms(100);
    printf("bme280: init done\r\n");
}

int bme280_read(float *temperature_c, float *pressure_hpa)
{
    uint8_t data[6];
    uint32_t adc_P;
    uint32_t adc_T;
    double var1;
    double var2;
    double temperature;
    double pressure;

    if (temperature_c == NULL || pressure_hpa == NULL)
    {
        return -1;
    }
    if (!bme280_calib_valid || !bme280_id_valid)
    {
        return -1;
    }

    if (bme280_read_regs(BME280_REG_PRESS_MSB, data, sizeof(data)) != 0)
    {
        return -1;
    }

    adc_P = ((uint32_t)data[0] << 12) | ((uint32_t)data[1] << 4) | ((uint32_t)data[2] >> 4);
    adc_T = ((uint32_t)data[3] << 12) | ((uint32_t)data[4] << 4) | ((uint32_t)data[5] >> 4);

    /* Bosch BME280 datasheet compensation, pressure in hPa. */
    var1 = ((double)adc_T / 16384.0 - (double)bme280_calib.dig_T1 / 1024.0) *
           (double)bme280_calib.dig_T2;
    var2 = ((double)adc_T / 131072.0 - (double)bme280_calib.dig_T1 / 8192.0);
    var2 = var2 * var2 * (double)bme280_calib.dig_T3;
    bme280_t_fine = (int32_t)(var1 + var2);
    temperature = (var1 + var2) / 5120.0;

    var1 = ((double)bme280_t_fine / 2.0) - 64000.0;
    var2 = var1 * var1 * (double)bme280_calib.dig_P6 / 32768.0;
    var2 = var2 + var1 * (double)bme280_calib.dig_P5 * 2.0;
    var2 = (var2 / 4.0) + ((double)bme280_calib.dig_P4 * 65536.0);
    var1 = ((double)bme280_calib.dig_P3 * var1 * var1 / 524288.0 +
            (double)bme280_calib.dig_P2 * var1) /
           524288.0;
    var1 = (1.0 + var1 / 32768.0) * (double)bme280_calib.dig_P1;

    if (var1 == 0.0)
    {
        return -1;
    }

    pressure = 1048576.0 - (double)adc_P;
    pressure = (pressure - (var2 / 4096.0)) * 6250.0 / var1;
    var1 = (double)bme280_calib.dig_P9 * pressure * pressure / 2147483648.0;
    var2 = pressure * (double)bme280_calib.dig_P8 / 32768.0;
    pressure = (pressure + (var1 + var2 + (double)bme280_calib.dig_P7) / 16.0) / 100.0;

    if (!(temperature >= -40.0 && temperature <= 85.0 &&
          pressure >= 300.0 && pressure <= 1100.0))
    {
        printf("bme280: rejected sample raw=%02X%02X%02X/%02X%02X%02X T=%.2f P=%.2f\r\n",
               data[0], data[1], data[2], data[3], data[4], data[5],
               temperature, pressure);
        bme280_bus_recover();
        return -1;
    }

    *temperature_c = (float)temperature;
    *pressure_hpa = (float)pressure;

    return 0;
}

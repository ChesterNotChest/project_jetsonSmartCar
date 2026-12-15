#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "i2c_application.h"
#include "tem_hum.h"

/* Minimal AT32 stubs needed by tem_hum.c. */
gpio_type *GPIOA = NULL;
gpio_type *GPIOB = NULL;
gpio_type *GPIOC = NULL;
gpio_type *GPIOE = NULL;
i2c_type *I2C1 = NULL;
i2c_type *I2C3 = NULL;

static int i2c_config_calls = 0;

void gpio_default_para_init(gpio_init_type *gpio_init_struct)
{
    memset(gpio_init_struct, 0, sizeof(*gpio_init_struct));
}

void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct)
{
    (void)gpio_x;
    (void)gpio_init_struct;
}

void crm_periph_clock_enable(crm_periph_clock_type crm_periph_clock, confirm_state new_state)
{
    (void)crm_periph_clock;
    (void)new_state;
}

void i2c_init(i2c_type *i2c_x, uint32_t duty, uint32_t speed)
{
    (void)i2c_x;
    (void)duty;
    (void)speed;
}

void i2c_own_address1_set(i2c_type *i2c_x, uint32_t mode, uint16_t address)
{
    (void)i2c_x;
    (void)mode;
    (void)address;
}

void i2c_reset(i2c_type *i2c_x)
{
    (void)i2c_x;
}

void i2c_enable(i2c_type *i2c_x, confirm_state new_state)
{
    (void)i2c_x;
    (void)new_state;
}

void i2c_config(i2c_handle_type *hi2c)
{
    (void)hi2c;
    i2c_config_calls++;
}

/* Simulated AHT20 device behind the I2C helper. */
typedef enum
{
    PH_IDLE = 0,
    PH_STATUS,
    PH_RESET,
    PH_CALIBRATE,
    PH_MEASURE
} bus_phase_t;

static bus_phase_t bus_phase = PH_IDLE;
static uint8_t status_byte = 0x08;
static int status_tx_fail = 0;
static int status_rx_fail = 0;
static int reset_tx_fail = 0;
static int calibrate_tx_fail = 0;
static int trigger_tx_fail = 0;
static int measure_rx_fail = 0;
static int busy_reads_left = 0;

static int tx_calls = 0;
static int rx_calls = 0;
static int status_rx_calls = 0;
static int reset_tx_calls = 0;
static int calibrate_tx_calls = 0;
static int trigger_tx_calls = 0;
static int measure_rx_calls = 0;
static uint32_t total_sleep_us = 0;
static uint32_t measure_wait_us = 0;
static int protocol_violations = 0;

static void reset_sim(void)
{
    bus_phase = PH_IDLE;
    status_byte = 0x08;
    status_tx_fail = 0;
    status_rx_fail = 0;
    reset_tx_fail = 0;
    calibrate_tx_fail = 0;
    trigger_tx_fail = 0;
    measure_rx_fail = 0;
    busy_reads_left = 0;
    tx_calls = 0;
    rx_calls = 0;
    status_rx_calls = 0;
    reset_tx_calls = 0;
    calibrate_tx_calls = 0;
    trigger_tx_calls = 0;
    measure_rx_calls = 0;
    total_sleep_us = 0;
    measure_wait_us = 0;
    protocol_violations = 0;
}

int usleep(unsigned int usec)
{
    total_sleep_us += usec;
    if (bus_phase == PH_MEASURE)
    {
        measure_wait_us += usec;
    }
    return 0;
}

i2c_status_type i2c_master_transmit(i2c_handle_type *hi2c,
                                    uint16_t address,
                                    uint8_t *buffer,
                                    uint16_t buffLen,
                                    uint32_t timeout)
{
    assert(hi2c == &hi2cx);
    assert(address == AHT20_WRITE_ADDR);
    assert(buffer != NULL);
    assert(timeout == 0xFFFFU);

    tx_calls++;
    if (buffLen == 1 && buffer[0] == 0x71)
    {
        bus_phase = PH_STATUS;
        return status_tx_fail ? I2C_ERR_ACKFAIL : I2C_OK;
    }
    if (buffLen == 3 && buffer[0] == 0xAC && buffer[1] == 0x33 && buffer[2] == 0x00)
    {
        trigger_tx_calls++;
        if (trigger_tx_fail)
        {
            return I2C_ERR_ACKFAIL;
        }
        bus_phase = PH_MEASURE;
        measure_wait_us = 0;
        return I2C_OK;
    }
    if (buffLen == 1 && buffer[0] == 0xBA)
    {
        reset_tx_calls++;
        if (reset_tx_fail)
        {
            return I2C_ERR_ACKFAIL;
        }
        bus_phase = PH_RESET;
        return I2C_OK;
    }
    if (buffLen == 3 && buffer[0] == 0xBE && buffer[1] == 0x08 && buffer[2] == 0x00)
    {
        calibrate_tx_calls++;
        if (calibrate_tx_fail)
        {
            return I2C_ERR_ACKFAIL;
        }
        bus_phase = PH_CALIBRATE;
        return I2C_OK;
    }

    return I2C_ERR_ACKFAIL;
}

i2c_status_type i2c_master_receive(i2c_handle_type *hi2c,
                                   uint16_t address,
                                   uint8_t *buffer,
                                   uint16_t buffLen,
                                   uint32_t timeout)
{
    assert(hi2c == &hi2cx);
    assert(address == AHT20_WRITE_ADDR);
    assert(buffer != NULL);
    assert(timeout == 0xFFFFU);

    rx_calls++;
    if (bus_phase == PH_STATUS)
    {
        status_rx_calls++;
        if (status_rx_fail)
        {
            return I2C_ERR_INTERRUPT;
        }
        assert(buffLen == 1);
        memset(buffer, 0, buffLen);
        buffer[0] = status_byte;
        return I2C_OK;
    }
    if (bus_phase == PH_CALIBRATE)
    {
        assert(buffLen == 6);
        memset(buffer, 0, buffLen);
        buffer[0] = 0x08;
        return I2C_OK;
    }
    if (bus_phase == PH_MEASURE)
    {
        measure_rx_calls++;
        if (measure_wait_us < 75000U)
        {
            protocol_violations++;
            return I2C_ERR_INTERRUPT;
        }
        measure_wait_us = 0;

        if (measure_rx_fail)
        {
            return I2C_ERR_INTERRUPT;
        }
        assert(buffLen == 6);
        if (busy_reads_left > 0)
        {
            busy_reads_left--;
            memset(buffer, 0, buffLen);
            buffer[0] = 0x88;
            return I2C_OK;
        }
        buffer[0] = 0x08;
        buffer[1] = 0x80;
        buffer[2] = 0x00;
        buffer[3] = 0x08;
        buffer[4] = 0x00;
        buffer[5] = 0x00;
        return I2C_OK;
    }

    return I2C_ERR_INTERRUPT;
}

static void assert_failure_keeps_outputs(int32_t rc, float temp, float humi)
{
    assert(rc != 0);
    assert(temp == 123.0f);
    assert(humi == 456.0f);
}

static void test_success_and_measure_delay(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    tem_hum_init();
    assert(i2c_config_calls > 0);

    assert(tem_hum_get_data(&temp, &humi) == 0);
    assert(temp > 49.99f && temp < 50.01f);
    assert(humi > 49.99f && humi < 50.01f);
    assert(trigger_tx_calls == 1);
    assert(measure_rx_calls == 1);
    assert(protocol_violations == 0);
    assert(total_sleep_us == 75000U);
    printf("[PASS] tem_hum success conversion and 75 ms wait\n");
}

static void test_null_arguments(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    assert_failure_keeps_outputs(tem_hum_get_data(NULL, &humi), temp, humi);
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, NULL), temp, humi);
    assert(tx_calls == 0 && rx_calls == 0);
    printf("[PASS] tem_hum null argument handling\n");
}

static void test_calibration_errors(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    status_tx_fail = 1;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(trigger_tx_calls == 0);

    reset_sim();
    status_rx_fail = 1;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(trigger_tx_calls == 0);

    reset_sim();
    status_byte = 0x00;
    calibrate_tx_fail = 1;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(reset_tx_calls == 1);
    assert(trigger_tx_calls == 0);
    printf("[PASS] tem_hum calibration error propagation\n");
}

static void test_trigger_error(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    trigger_tx_fail = 1;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(trigger_tx_calls == 1);
    assert(measure_rx_calls == 0);
    assert(total_sleep_us == 0);
    printf("[PASS] tem_hum trigger error propagation\n");
}

static void test_busy_retry_exhausted(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    busy_reads_left = 100;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(trigger_tx_calls == 1);
    assert(measure_rx_calls == 11);
    assert(protocol_violations == 0);
    assert(total_sleep_us == 11U * 75000U);
    printf("[PASS] tem_hum busy retry exhausted returns error\n");
}

static void test_busy_retry_recovers(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    busy_reads_left = 1;
    assert(tem_hum_get_data(&temp, &humi) == 0);
    assert(measure_rx_calls == 2);
    assert(protocol_violations == 0);
    assert(total_sleep_us == 2U * 75000U);
    assert(temp > 49.99f && temp < 50.01f);
    assert(humi > 49.99f && humi < 50.01f);
    printf("[PASS] tem_hum busy retry recovery\n");
}

static void test_measure_read_error(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    measure_rx_fail = 1;
    assert_failure_keeps_outputs(tem_hum_get_data(&temp, &humi), temp, humi);
    assert(measure_rx_calls == 1);
    printf("[PASS] tem_hum measurement read error propagation\n");
}

static void test_auto_calibration_path(void)
{
    float temp = 123.0f;
    float humi = 456.0f;

    reset_sim();
    status_byte = 0x00;
    assert(tem_hum_get_data(&temp, &humi) == 0);
    assert(reset_tx_calls == 1);
    assert(calibrate_tx_calls == 1);
    assert(total_sleep_us == 20000U + 40000U + 75000U);
    assert(protocol_violations == 0);
    assert(temp > 49.99f && temp < 50.01f);
    assert(humi > 49.99f && humi < 50.01f);
    printf("[PASS] tem_hum auto calibration path\n");
}

int main(void)
{
    test_success_and_measure_delay();
    test_null_arguments();
    test_calibration_errors();
    test_trigger_error();
    test_busy_retry_exhausted();
    test_busy_retry_recovers();
    test_measure_read_error();
    test_auto_calibration_path();
    printf("ALL TEM_HUM TESTS PASSED\n");
    return 0;
}

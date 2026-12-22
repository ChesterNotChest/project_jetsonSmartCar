#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "stubs/at32f403a_407_i2c.h"
#define __IO volatile

static char diagnostic[512];
static int capture_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = vsnprintf(diagnostic, sizeof(diagnostic), format, args);
    va_end(args);
    return result;
}

#define printf capture_printf
#include "../support/i2c_application.c"
#undef printf

static i2c_type bus;
static gpio_type gpio;
i2c_type *I2C1 = &bus;
i2c_type *I2C3 = &bus;
gpio_type *GPIOB = &gpio;
static int scenario, stops, sent, received, ack_enabled, ack_mode;

uint32_t __get_PRIMASK(void) { return 0; }
void __disable_irq(void) {}
void __set_PRIMASK(uint32_t state) { (void)state; }
void i2c_reset(i2c_type *p) { (void)p; }
void i2c_enable(i2c_type *p, confirm_state v) { (void)p; (void)v; }
void i2c_lowlevel_init(i2c_handle_type *p) { (void)p; }
void i2c_start_generate(i2c_type *p) { (void)p; }
void i2c_stop_generate(i2c_type *p) { (void)p; stops++; }
void i2c_ack_enable(i2c_type *p, confirm_state v) { (void)p; ack_enabled = v; }
void i2c_master_receive_ack_set(i2c_type *p, uint32_t v) { (void)p; ack_mode = v; }
void i2c_7bit_address_send(i2c_type *p, uint8_t a, uint32_t d)
{ (void)p; assert((a & 0xFE) == 0x70); assert(d == I2C_DIRECTION_TRANSMIT || d == I2C_DIRECTION_RECEIVE); }
void i2c_data_send(i2c_type *p, uint8_t v) { (void)p; assert(v == 0x71); sent++; }
uint8_t i2c_data_receive(i2c_type *p)
{
    received++;
    if (scenario == 4 && received == 4) p->sts1 = I2C_ARLOST_FLAG | I2C_RDBF_FLAG;
    return (uint8_t)received;
}
void i2c_flag_clear(i2c_type *p, uint32_t f) { (void)f; p->sts1 = 0; }
flag_status gpio_input_data_bit_read(gpio_type *p, uint16_t pin)
{ (void)p; return pin == GPIO_PINS_6 ? SET : RESET; }
flag_status i2c_flag_get(i2c_type *p, uint32_t flag)
{
    (void)p;
    if (flag == I2C_BUSYF_FLAG) return scenario == 1 ? SET : RESET;
    if (flag == I2C_STARTF_FLAG) return scenario == 2 ? RESET : SET;
    if (flag == I2C_ADDR7F_FLAG) return scenario == 3 ? RESET : SET;
    if (flag == I2C_ACKFAIL_FLAG) return scenario == 3 ? SET : RESET;
    return SET;
}

int main(void)
{
    i2c_handle_type handle = {.i2cx = &bus};
    uint8_t command = 0x71;
    const char *stages[] = {"bus-idle", "start", "address-ack"};
    for (scenario = 1; scenario <= 3; scenario++) {
        bus.sts1 = 0x4000;
        bus.sts2 = 0xBEEF;
        stops = sent = 0;
        diagnostic[0] = 0;
        int result = i2c_master_transmit(&handle, 0x70, &command, 1, 3);
        assert(result == (scenario == 1 ? I2C_ERR_STEP_1 : I2C_ERR_STEP_2));
        assert(strstr(diagnostic, stages[scenario - 1]));
        assert(strstr(diagnostic, scenario == 3 ? "cause=nack" : "cause=timeout"));
        assert(strstr(diagnostic, "sts1=0x4000 sts2=0xBEEF SCL=1 SDA=0"));
        assert(sent == 0);
        assert(stops == (scenario == 1 ? 0 : scenario == 2 ? 1 : 2));
    }
    scenario = 0;
    bus.sts1 = 0;
    diagnostic[0] = 0;
    sent = 0;
    assert(i2c_master_transmit(&handle, 0x70, &command, 1, 3) == I2C_OK);
    assert(sent == 1 && diagnostic[0] == 0);
    const unsigned int sizes[] = {1, 2, 3, 6, 7};
    for (unsigned int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        uint8_t bytes[7] = {0};
        received = stops = 0;
        assert(i2c_master_receive(&handle, 0x71, bytes, sizes[i], 3) == I2C_OK);
        assert(received == (int)sizes[i] && stops == 1);
        assert(ack_enabled == TRUE && ack_mode == I2C_MASTER_ACK_CURRENT);
        for (unsigned int j = 0; j < sizes[i]; j++) assert(bytes[j] == j + 1);
    }
    bus.sts1 = I2C_ARLOST_FLAG | I2C_RDBF_FLAG;
    diagnostic[0] = 0;
    assert(i2c_wait_flag(&handle, I2C_TDC_FLAG, 0, 3) == I2C_ERR_INTERRUPT);
    assert(strstr(diagnostic, "arbitration-or-bus-error"));
    assert(handle.error_code == I2C_ERR_INTERRUPT && bus.sts1 == 0);
    bus.sts1 = I2C_BUSERR_FLAG;
    assert(i2c_wait_flag(&handle, I2C_BUSYF_FLAG, 0, 3) == I2C_ERR_INTERRUPT);
    scenario = 4;
    received = 0;
    bus.sts1 = 0;
    uint8_t bytes[6];
    assert(i2c_master_receive(&handle, 0x71, bytes, 6, 3) == I2C_ERR_STEP_10);
    assert(handle.error_code == I2C_ERR_INTERRUPT && received == 4);
    scenario = 0;
    received = 0;
    assert(i2c_master_receive(&handle, 0x71, bytes, 6, 3) == I2C_OK);
    puts("PASS I2C polling: busy/start/nack diagnostics and normal write");
    return 0;
}

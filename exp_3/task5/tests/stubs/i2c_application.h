#ifndef TEST_I2C_APPLICATION_H
#define TEST_I2C_APPLICATION_H

#include <stdint.h>
#include "at32f403a_407_i2c.h"

#define I2C_EVENT_CHECK_NONE ((uint32_t)0x00000000)
#define I2C_EVENT_CHECK_ACKFAIL ((uint32_t)0x00000001)
#define I2C_EVENT_CHECK_STOP ((uint32_t)0x00000002)

typedef enum
{
    I2C_OK = 0,
    I2C_ERR_STEP_1,
    I2C_ERR_STEP_2,
    I2C_ERR_STEP_3,
    I2C_ERR_STEP_4,
    I2C_ERR_STEP_5,
    I2C_ERR_STEP_6,
    I2C_ERR_STEP_7,
    I2C_ERR_STEP_8,
    I2C_ERR_STEP_9,
    I2C_ERR_STEP_10,
    I2C_ERR_STEP_11,
    I2C_ERR_START,
    I2C_ERR_ADDR10,
    I2C_ERR_ADDR,
    I2C_ERR_STOP,
    I2C_ERR_ACKFAIL,
    I2C_ERR_TIMEOUT,
    I2C_ERR_INTERRUPT
} i2c_status_type;

typedef struct
{
    i2c_type *i2cx;
    uint8_t *pbuff;
    uint16_t pcount;
    i2c_status_type error_code;
} i2c_handle_type;

void i2c_config(i2c_handle_type *hi2c);
void i2c_lowlevel_init(i2c_handle_type *hi2c);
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

#endif

#ifndef TEST_AT32F403A_407_I2C_H
#define TEST_AT32F403A_407_I2C_H

#include <stdint.h>
#include "at32f403a_407.h"

#define I2C_FSMODE_DUTY_2_1 0U
#define I2C_ADDRESS_MODE_7BIT 0U

#define I2C_DIRECTION_TRANSMIT 0U
#define I2C_DIRECTION_RECEIVE 1U
#define I2C_MASTER_ACK_CURRENT 0U
#define I2C_MASTER_ACK_NEXT 1U

#define I2C_BUSYF_FLAG 0x01U
#define I2C_ACKFAIL_FLAG 0x02U
#define I2C_STOPF_FLAG 0x04U
#define I2C_STARTF_FLAG 0x08U
#define I2C_ADDR7F_FLAG 0x10U
#define I2C_TDBE_FLAG 0x20U
#define I2C_TDC_FLAG 0x40U
#define I2C_RDBF_FLAG 0x80U
#define I2C_BUSERR_FLAG 0x100U
#define I2C_ARLOST_FLAG 0x200U
#define I2C_OUF_FLAG 0x800U

typedef struct
{
    uint32_t id;
    uint32_t sts1;
    uint32_t sts2;
} i2c_type;

extern i2c_type *I2C1;
extern i2c_type *I2C3;

void i2c_init(i2c_type *i2c_x, uint32_t duty, uint32_t speed);
void i2c_own_address1_set(i2c_type *i2c_x, uint32_t mode, uint16_t address);
void i2c_reset(i2c_type *i2c_x);
void i2c_enable(i2c_type *i2c_x, confirm_state new_state);
void i2c_start_generate(i2c_type *i2c_x);
void i2c_stop_generate(i2c_type *i2c_x);
void i2c_ack_enable(i2c_type *i2c_x, confirm_state new_state);
void i2c_master_receive_ack_set(i2c_type *i2c_x, uint32_t ack);
void i2c_7bit_address_send(i2c_type *i2c_x, uint8_t address, uint32_t direction);
void i2c_data_send(i2c_type *i2c_x, uint8_t data);
uint8_t i2c_data_receive(i2c_type *i2c_x);
flag_status i2c_flag_get(i2c_type *i2c_x, uint32_t flag);
void i2c_flag_clear(i2c_type *i2c_x, uint32_t flag);

#endif

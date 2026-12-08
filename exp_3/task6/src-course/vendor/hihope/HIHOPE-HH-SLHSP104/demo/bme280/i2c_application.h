#ifndef __I2C_APPLICATION_H__
#define __I2C_APPLICATION_H__

#include "at32f403a_407.h"

/*
 * Minimal polling-mode 7-bit I2C master for the task-6 BME280 demo.
 *
 * This is a reduced copy of the AT32F403A/407 firmware library
 * middlewares/i2c_application polling path (i2c_memory_read/write and their
 * helpers).  Only the 7-bit addressing and polling functions needed by the
 * BME280 are kept; DMA, interrupt, slave and 10-bit paths are omitted.
 */

#define I2C_EVENT_CHECK_NONE ((uint32_t)0x00000000)
#define I2C_EVENT_CHECK_ACKFAIL ((uint32_t)0x00000001)
#define I2C_EVENT_CHECK_STOP ((uint32_t)0x00000002)

/* Bounded wait for the official polling loops. */
#define I2C_APPLICATION_TIMEOUT 0x000FFFFFU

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

typedef enum
{
    I2C_MEM_ADDR_WIDIH_8 = 0x01,
    I2C_MEM_ADDR_WIDIH_16 = 0x02
} i2c_mem_address_width_type;

typedef struct
{
    i2c_type *i2cx;
    uint8_t *pbuff;
    __IO uint16_t pcount;
    __IO i2c_status_type error_code;
} i2c_handle_type;

void i2c_config(i2c_handle_type *hi2c);
void i2c_lowlevel_init(i2c_handle_type *hi2c);

/*
 * address is the 8-bit I2C address byte, i.e. (7-bit address << 1), matching
 * the official AT32 i2c_application API and i2c_7bit_address_send().
 */
i2c_status_type i2c_memory_write(i2c_handle_type *hi2c,
                                 i2c_mem_address_width_type mem_address_width,
                                 uint16_t address,
                                 uint16_t mem_address,
                                 uint8_t *pdata,
                                 uint16_t size,
                                 uint32_t timeout);

i2c_status_type i2c_memory_read(i2c_handle_type *hi2c,
                                i2c_mem_address_width_type mem_address_width,
                                uint16_t address,
                                uint16_t mem_address,
                                uint8_t *pdata,
                                uint16_t size,
                                uint32_t timeout);

#endif /* __I2C_APPLICATION_H__ */

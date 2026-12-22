#include "i2c_application.h"
#include <stdio.h>
#include "at32f403a_407_i2c.h"
#include "at32f403a_407_gpio.h"

/*
 * Reduced polling implementation of the AT32F403A/407 i2c_application
 * middlewares.  The sequence and flag handling follow the official library;
 * only 7-bit master polling is retained.
 */

static void i2c_address_flag_clear(i2c_handle_type *hi2c)
{
    (void)hi2c->i2cx->sts1;
    (void)hi2c->i2cx->sts2;
}

static i2c_status_type i2c_wait_failed(i2c_handle_type *hi2c, uint32_t flag,
                                    i2c_status_type error)
{
    /* Capture status before STOP/flag clearing changes the failure evidence. */
    uint32_t sts1 = hi2c->i2cx->sts1;
    uint32_t sts2 = hi2c->i2cx->sts2;
    const char *stage = flag == I2C_BUSYF_FLAG ? "bus-idle" :
                        flag == I2C_STARTF_FLAG ? "start" :
                        flag == I2C_ADDR7F_FLAG ? "address-ack" :
                        flag == I2C_TDBE_FLAG ? "tx-empty" :
                        flag == I2C_TDC_FLAG ? "transfer-done" : "rx-data";
    hi2c->error_code = error;
    printf("[I2C1] stage=%s cause=%s sts1=0x%04lX sts2=0x%04lX SCL=%u SDA=%u\n",
           stage, error == I2C_ERR_INTERRUPT ? "arbitration-or-bus-error" :
           error == I2C_ERR_ACKFAIL ? "nack" :
           error == I2C_ERR_TIMEOUT ? "timeout" : "stop",
           (unsigned long)sts1, (unsigned long)sts2,
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_6),
           (unsigned int)gpio_input_data_bit_read(GPIOB, GPIO_PINS_7));
    return error;
}

static i2c_status_type i2c_check_bus_error(i2c_handle_type *hi2c, uint32_t flag)
{
    uint32_t errors = hi2c->i2cx->sts1 & (I2C_ARLOST_FLAG | I2C_BUSERR_FLAG | I2C_OUF_FLAG);
    if (!errors) return I2C_OK;
    i2c_wait_failed(hi2c, flag, I2C_ERR_INTERRUPT);
    i2c_flag_clear(hi2c->i2cx, errors);
    return I2C_ERR_INTERRUPT;
}

static i2c_status_type i2c_wait_flag(i2c_handle_type *hi2c,
                                     uint32_t flag,
                                     uint32_t event_check,
                                     uint32_t timeout)
{
    if (i2c_check_bus_error(hi2c, flag) != I2C_OK) return I2C_ERR_INTERRUPT;
    if (flag == I2C_BUSYF_FLAG)
    {
        while (i2c_flag_get(hi2c->i2cx, flag) != RESET)
        {
            if (i2c_check_bus_error(hi2c, flag) != I2C_OK) return I2C_ERR_INTERRUPT;
            if ((timeout--) == 0)
            {
                return i2c_wait_failed(hi2c, flag, I2C_ERR_TIMEOUT);
            }
        }
    }
    else
    {
        while (i2c_flag_get(hi2c->i2cx, flag) == RESET)
        {
            if (i2c_check_bus_error(hi2c, flag) != I2C_OK) return I2C_ERR_INTERRUPT;
            if (event_check & I2C_EVENT_CHECK_ACKFAIL)
            {
                if (i2c_flag_get(hi2c->i2cx, I2C_ACKFAIL_FLAG) != RESET)
                {
                    i2c_wait_failed(hi2c, flag, I2C_ERR_ACKFAIL);
                    i2c_stop_generate(hi2c->i2cx);
                    i2c_flag_clear(hi2c->i2cx, I2C_ACKFAIL_FLAG);
                    hi2c->error_code = I2C_ERR_ACKFAIL;
                    return I2C_ERR_ACKFAIL;
                }
            }

            if (event_check & I2C_EVENT_CHECK_STOP)
            {
                if (i2c_flag_get(hi2c->i2cx, I2C_STOPF_FLAG) != RESET)
                {
                    i2c_wait_failed(hi2c, flag, I2C_ERR_STOP);
                    i2c_flag_clear(hi2c->i2cx, I2C_STOPF_FLAG);
                    hi2c->error_code = I2C_ERR_STOP;
                    return I2C_ERR_STOP;
                }
            }

            if ((timeout--) == 0)
            {
                return i2c_wait_failed(hi2c, flag, I2C_ERR_TIMEOUT);
            }
        }
    }

    return I2C_OK;
}

static i2c_status_type i2c_master_write_addr(i2c_handle_type *hi2c,
                                             uint16_t address,
                                             uint32_t timeout)
{
    i2c_start_generate(hi2c->i2cx);

    if (i2c_wait_flag(hi2c, I2C_STARTF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        hi2c->error_code = I2C_ERR_START;
        return I2C_ERR_START;
    }

    i2c_7bit_address_send(hi2c->i2cx, (uint8_t)address, I2C_DIRECTION_TRANSMIT);

    if (i2c_wait_flag(hi2c, I2C_ADDR7F_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
    {
        hi2c->error_code = I2C_ERR_ADDR;
        return I2C_ERR_ADDR;
    }

    return I2C_OK;
}

static i2c_status_type i2c_master_read_addr(i2c_handle_type *hi2c,
                                            uint16_t address,
                                            uint32_t timeout)
{
    i2c_ack_enable(hi2c->i2cx, TRUE);
    i2c_start_generate(hi2c->i2cx);

    if (i2c_wait_flag(hi2c, I2C_STARTF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        hi2c->error_code = I2C_ERR_START;
        return I2C_ERR_START;
    }

    i2c_7bit_address_send(hi2c->i2cx, (uint8_t)address, I2C_DIRECTION_RECEIVE);

    if (i2c_wait_flag(hi2c, I2C_ADDR7F_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
    {
        hi2c->error_code = I2C_ERR_ADDR;
        return I2C_ERR_ADDR;
    }

    return I2C_OK;
}

void i2c_config(i2c_handle_type *hi2c)
{
    i2c_reset(hi2c->i2cx);
    i2c_lowlevel_init(hi2c);
    i2c_enable(hi2c->i2cx, TRUE);
}

i2c_status_type i2c_master_transmit(i2c_handle_type *hi2c,
                                 uint16_t address,
                                 uint8_t *pdata,
                                 uint16_t size,
                                 uint32_t timeout)
{
    hi2c->pbuff = pdata;
    hi2c->pcount = size;
    hi2c->error_code = I2C_OK;

    if (i2c_wait_flag(hi2c, I2C_BUSYF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        return I2C_ERR_STEP_1;
    }

    i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_CURRENT);

    if (i2c_master_write_addr(hi2c, address, timeout) != I2C_OK)
    {
        i2c_stop_generate(hi2c->i2cx);
        return I2C_ERR_STEP_2;
    }

    i2c_address_flag_clear(hi2c);

    if (i2c_wait_flag(hi2c, I2C_TDBE_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
    {
        i2c_stop_generate(hi2c->i2cx);
        return I2C_ERR_STEP_3;
    }


    while (size > 0)
    {
        if (i2c_wait_flag(hi2c, I2C_TDBE_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
        {
            i2c_stop_generate(hi2c->i2cx);
            return I2C_ERR_STEP_5;
        }

        i2c_data_send(hi2c->i2cx, (*pdata++));
        size--;
    }

    if (i2c_wait_flag(hi2c, I2C_TDC_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
    {
        i2c_stop_generate(hi2c->i2cx);
        return I2C_ERR_STEP_6;
    }

    i2c_stop_generate(hi2c->i2cx);

    return I2C_OK;
}

i2c_status_type i2c_master_receive(i2c_handle_type *hi2c,
                                uint16_t address,
                                uint8_t *pdata,
                                uint16_t size,
                                uint32_t timeout)
{
    uint32_t irq_state;

    hi2c->pbuff = pdata;
    hi2c->pcount = size;
    hi2c->error_code = I2C_OK;

    if (size == 0)
    {
        return I2C_OK;
    }

    if (i2c_wait_flag(hi2c, I2C_BUSYF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        return I2C_ERR_STEP_1;
    }

    i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_CURRENT);
    i2c_ack_enable(hi2c->i2cx, TRUE);

    if (i2c_master_read_addr(hi2c, address, timeout) != I2C_OK)
    {
        i2c_stop_generate(hi2c->i2cx);
        return I2C_ERR_STEP_6;
    }

    if (size == 1)
    {
        irq_state = __get_PRIMASK();
        __disable_irq();
        i2c_ack_enable(hi2c->i2cx, FALSE);
        i2c_address_flag_clear(hi2c);
        i2c_stop_generate(hi2c->i2cx);
        __set_PRIMASK(irq_state);
    }
    else if (size == 2)
    {
        i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_NEXT);
        irq_state = __get_PRIMASK();
        __disable_irq();
        i2c_address_flag_clear(hi2c);
        i2c_ack_enable(hi2c->i2cx, FALSE);
        __set_PRIMASK(irq_state);
    }
    else
    {
        i2c_ack_enable(hi2c->i2cx, TRUE);
        i2c_address_flag_clear(hi2c);
    }

    while (size > 0)
    {
        if (size <= 3)
        {
            if (size == 1)
            {
                if (i2c_wait_flag(hi2c, I2C_RDBF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
                {
                    i2c_stop_generate(hi2c->i2cx);
                    return I2C_ERR_STEP_7;
                }

                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
            }
            else if (size == 2)
            {
                if (i2c_wait_flag(hi2c, I2C_TDC_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
                {
                    i2c_stop_generate(hi2c->i2cx);
                    return I2C_ERR_STEP_8;
                }

                irq_state = __get_PRIMASK();
                __disable_irq();
                i2c_stop_generate(hi2c->i2cx);
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                __set_PRIMASK(irq_state);
            }
            else
            {
                if (i2c_wait_flag(hi2c, I2C_TDC_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
                {
                    i2c_stop_generate(hi2c->i2cx);
                    return I2C_ERR_STEP_9;
                }

                irq_state = __get_PRIMASK();
                __disable_irq();
                i2c_ack_enable(hi2c->i2cx, FALSE);
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                __set_PRIMASK(irq_state);

                if (i2c_wait_flag(hi2c, I2C_TDC_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
                {
                    i2c_stop_generate(hi2c->i2cx);
                    return I2C_ERR_STEP_10;
                }

                irq_state = __get_PRIMASK();
                __disable_irq();
                i2c_stop_generate(hi2c->i2cx);
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                __set_PRIMASK(irq_state);
            }
        }
        else
        {
            if (i2c_wait_flag(hi2c, I2C_RDBF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
            {
                i2c_stop_generate(hi2c->i2cx);
                return I2C_ERR_STEP_11;
            }

            (*pdata++) = i2c_data_receive(hi2c->i2cx);
            size--;
        }
    }

    if (i2c_wait_flag(hi2c, I2C_BUSYF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        return I2C_ERR_STOP;
    }
    i2c_ack_enable(hi2c->i2cx, TRUE);
    i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_CURRENT);
    return I2C_OK;
}

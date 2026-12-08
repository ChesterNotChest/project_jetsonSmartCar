#include "i2c_application.h"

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

static i2c_status_type i2c_wait_flag(i2c_handle_type *hi2c,
                                     uint32_t flag,
                                     uint32_t event_check,
                                     uint32_t timeout)
{
    if (flag == I2C_BUSYF_FLAG)
    {
        while (i2c_flag_get(hi2c->i2cx, flag) != RESET)
        {
            if ((timeout--) == 0)
            {
                hi2c->error_code = I2C_ERR_TIMEOUT;
                return I2C_ERR_TIMEOUT;
            }
        }
    }
    else
    {
        while (i2c_flag_get(hi2c->i2cx, flag) == RESET)
        {
            if (event_check & I2C_EVENT_CHECK_ACKFAIL)
            {
                if (i2c_flag_get(hi2c->i2cx, I2C_ACKFAIL_FLAG) != RESET)
                {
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
                    i2c_flag_clear(hi2c->i2cx, I2C_STOPF_FLAG);
                    hi2c->error_code = I2C_ERR_STOP;
                    return I2C_ERR_STOP;
                }
            }

            if ((timeout--) == 0)
            {
                hi2c->error_code = I2C_ERR_TIMEOUT;
                return I2C_ERR_TIMEOUT;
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

static i2c_status_type i2c_memory_address_send(i2c_handle_type *hi2c,
                                               i2c_mem_address_width_type mem_address_width,
                                               uint16_t mem_address,
                                               uint32_t timeout)
{
    if (mem_address_width == I2C_MEM_ADDR_WIDIH_8)
    {
        i2c_data_send(hi2c->i2cx, (uint8_t)(mem_address & 0xFF));
    }
    else
    {
        i2c_data_send(hi2c->i2cx, (uint8_t)((mem_address >> 8) & 0xFF));

        if (i2c_wait_flag(hi2c, I2C_TDBE_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
        {
            i2c_stop_generate(hi2c->i2cx);
            return I2C_ERR_STEP_4;
        }

        i2c_data_send(hi2c->i2cx, (uint8_t)(mem_address & 0xFF));
    }

    return I2C_OK;
}

void i2c_config(i2c_handle_type *hi2c)
{
    i2c_reset(hi2c->i2cx);
    i2c_lowlevel_init(hi2c);
    i2c_enable(hi2c->i2cx, TRUE);
}

i2c_status_type i2c_memory_write(i2c_handle_type *hi2c,
                                 i2c_mem_address_width_type mem_address_width,
                                 uint16_t address,
                                 uint16_t mem_address,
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

    if (i2c_memory_address_send(hi2c, mem_address_width, mem_address, timeout) != I2C_OK)
    {
        return I2C_ERR_STEP_4;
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

i2c_status_type i2c_memory_read(i2c_handle_type *hi2c,
                                i2c_mem_address_width_type mem_address_width,
                                uint16_t address,
                                uint16_t mem_address,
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

    if (i2c_memory_address_send(hi2c, mem_address_width, mem_address, timeout) != I2C_OK)
    {
        return I2C_ERR_STEP_4;
    }

    if (i2c_wait_flag(hi2c, I2C_TDC_FLAG, I2C_EVENT_CHECK_ACKFAIL, timeout) != I2C_OK)
    {
        i2c_stop_generate(hi2c->i2cx);
        return I2C_ERR_STEP_5;
    }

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

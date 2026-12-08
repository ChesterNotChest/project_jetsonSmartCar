from pathlib import Path
import difflib
import hashlib

delivery = Path('/mnt/e/project_jetsonSmartCar/exp_3/task6')
root = Path('/home/chest/ohos-task6-course')
relative = Path('vendor/hihope/HIHOPE-HH-SLHSP104/demo/bme280')
evidence = delivery / 'i2creadfix'
previous = delivery / 'i2cfix'
original = (previous / 'i2c_application.c').read_text()
assert (root / relative / 'i2c_application.c').read_text() == original
head, separator, read = original.partition('i2c_status_type i2c_memory_read(')
assert separator
read = read.replace('    hi2c->pbuff = pdata;', '    uint32_t irq_state;\n\n    hi2c->pbuff = pdata;', 1)
marker = '    if (i2c_memory_address_send(hi2c, mem_address_width, mem_address, timeout) != I2C_OK)'
prefix, found, suffix = read.partition(marker)
assert found
suffix = suffix.replace('I2C_TDBE_FLAG', 'I2C_TDC_FLAG', 1)
read = prefix + found + suffix
read = read.replace('''    if (size == 1)
    {
        i2c_ack_enable(hi2c->i2cx, FALSE);
        i2c_address_flag_clear(hi2c);
        i2c_stop_generate(hi2c->i2cx);
    }''', '''    if (size == 1)
    {
        irq_state = __get_PRIMASK();
        __disable_irq();
        i2c_ack_enable(hi2c->i2cx, FALSE);
        i2c_address_flag_clear(hi2c);
        i2c_stop_generate(hi2c->i2cx);
        __set_PRIMASK(irq_state);
    }''', 1)
read = read.replace('''        i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_NEXT);
        i2c_address_flag_clear(hi2c);
        i2c_ack_enable(hi2c->i2cx, FALSE);''', '''        i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_NEXT);
        irq_state = __get_PRIMASK();
        __disable_irq();
        i2c_address_flag_clear(hi2c);
        i2c_ack_enable(hi2c->i2cx, FALSE);
        __set_PRIMASK(irq_state);''', 1)
stop_and_two = '''                i2c_stop_generate(hi2c->i2cx);

                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;'''
assert read.count(stop_and_two) == 2
read = read.replace(stop_and_two, '''                irq_state = __get_PRIMASK();
                __disable_irq();
                i2c_stop_generate(hi2c->i2cx);
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                __set_PRIMASK(irq_state);''')
three_tail = '''                i2c_ack_enable(hi2c->i2cx, FALSE);

                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;'''
assert read.count(three_tail) == 1
read = read.replace(three_tail, '''                irq_state = __get_PRIMASK();
                __disable_irq();
                i2c_ack_enable(hi2c->i2cx, FALSE);
                (*pdata++) = i2c_data_receive(hi2c->i2cx);
                size--;
                __set_PRIMASK(irq_state);''', 1)
read = read.rsplit('    return I2C_OK;', 1)[0] + '''    if (i2c_wait_flag(hi2c, I2C_BUSYF_FLAG, I2C_EVENT_CHECK_NONE, timeout) != I2C_OK)
    {
        return I2C_ERR_STOP;
    }
    i2c_ack_enable(hi2c->i2cx, TRUE);
    i2c_master_receive_ack_set(hi2c->i2cx, I2C_MASTER_ACK_CURRENT);
    return I2C_OK;
}
'''
fixed = head + separator + read
assert fixed.count('__disable_irq();') == fixed.count('__set_PRIMASK(irq_state);') == 5
assert fixed.count('i2c_address_flag_clear(hi2c);') == 5

bme_original = (delivery / 'src-course' / relative / 'bme280.c').read_text()
assert (root / relative / 'bme280.c').read_text() == bme_original
recovery = '''static void bme280_bus_recover(void)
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
    printf("bme280: bus recovery SCL=%u SDA=%u pulses=%u\\r\\n",
           (unsigned int)gpio_input_data_bit_read(GPIOA, GPIO_PINS_8),
           (unsigned int)gpio_input_data_bit_read(GPIOC, GPIO_PINS_9), pulses);
    i2c_config(&hi2c3);
}

'''
bme_fixed = bme_original.replace('static int bme280_write_reg(', recovery + 'static int bme280_write_reg(', 1)
for action in ['write', 'read']:
    old = '        printf("bme280: ' + action + ' reg 0x%02X failed (%d)\\r\\n", reg, (int)status);'
    assert old in bme_fixed
    new = '        printf("bme280: ' + action + ' reg 0x%02X failed (%d), cause=%d\\r\\n",\n' + \
          '               reg, (int)status, (int)hi2c3.error_code);\n' + \
          '        bme280_bus_recover();'
    bme_fixed = bme_fixed.replace(old, new, 1)
assign = '    *temperature_c = (float)temperature;'
validation = '''    if (!(temperature >= -40.0 && temperature <= 85.0 &&
          pressure >= 300.0 && pressure <= 1100.0))
    {
        printf("bme280: rejected sample raw=%02X%02X%02X/%02X%02X%02X T=%.2f P=%.2f\\r\\n",
               data[0], data[1], data[2], data[3], data[4], data[5],
               temperature, pressure);
        bme280_bus_recover();
        return -1;
    }

'''
assert bme_fixed.count(assign) == 1
bme_fixed = bme_fixed.replace(assign, validation + assign, 1)
main_original = (previous / 'main.c').read_text()
assert (root / relative / 'main.c').read_text() == main_original
main_fixed = main_original.replace('course_bme280 boot; i2c ADDR7F fix',
                                   'course_bme280 boot; i2c receive timing v2')
for name, before, after in [('i2c_application.c', original, fixed),
                             ('bme280.c', bme_original, bme_fixed),
                             ('main.c', main_original, main_fixed)]:
    assert before != after
    (evidence / name).write_text(after)
    (root / relative / name).write_text(after)
    (evidence / (name + '.patch')).write_text(''.join(difflib.unified_diff(
        before.splitlines(True), after.splitlines(True),
        fromfile='a/' + str(relative / name), tofile='b/' + str(relative / name))))
    print(name, hashlib.sha256(after.encode()).hexdigest())

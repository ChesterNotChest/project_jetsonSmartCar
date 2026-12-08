from pathlib import Path
import difflib
import hashlib

delivery = Path('/mnt/e/project_jetsonSmartCar/exp_3/task6')
root = Path('/home/chest/ohos-task6-course')
relative = Path('vendor/hihope/HIHOPE-HH-SLHSP104/demo/bme280')
evidence = delivery / 'i2cfix'
source = delivery / 'src-course' / relative
original = (source / 'i2c_application.c').read_text()
target = root / relative / 'i2c_application.c'
if target.read_text() != original:
    raise SystemExit('WSL I2C source differs from the preserved course build; inspect before applying')
needle = 'static i2c_status_type i2c_wait_flag('
helper = ('static void i2c_address_flag_clear(i2c_handle_type *hi2c)\n'
          '{\n'
          '    (void)hi2c->i2cx->sts1;\n'
          '    (void)hi2c->i2cx->sts2;\n'
          '}\n\n')
assert original.count(needle) == 1
old_clear = 'i2c_flag_clear(hi2c->i2cx, I2C_ADDR7F_FLAG);'
assert original.count(old_clear) == 5
fixed = original.replace(needle, helper + needle, 1)
fixed = fixed.replace(old_clear, 'i2c_address_flag_clear(hi2c);')
tail = '    i2c_flag_clear(hi2c->i2cx, I2C_STOPF_FLAG);\n\n    return I2C_OK;\n}'
assert fixed.count(tail) == 1
fixed = fixed.replace(tail, '    return I2C_OK;\n}', 1)
main_original = (source / 'main.c').read_text()
main_target = root / relative / 'main.c'
assert main_target.read_text() == main_original
main_fixed = main_original.replace('course_bme280 boot', 'course_bme280 boot; i2c ADDR7F fix', 1)
assert main_fixed != main_original
for name, before, after in [('i2c_application.c', original, fixed), ('main.c', main_original, main_fixed)]:
    (evidence / name).write_text(after)
    (root / relative / name).write_text(after)
    patch = ''.join(difflib.unified_diff(before.splitlines(True), after.splitlines(True),
                                       fromfile='a/' + str(relative / name),
                                       tofile='b/' + str(relative / name)))
    (evidence / (name + '.patch')).write_text(patch)
    print(name, 'before=', hashlib.sha256(before.encode()).hexdigest(),
          'after=', hashlib.sha256(after.encode()).hexdigest())
print('Corrected five ADDR7F clear sites; removed unnecessary master STOPF clear; boot tag added')

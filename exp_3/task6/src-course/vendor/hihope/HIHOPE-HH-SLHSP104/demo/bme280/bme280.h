#ifndef __BME280_H__
#define __BME280_H__

#include <stdint.h>

#define BME280_I2C_ADDRESS 0x76
#define BME280_CHIP_ID 0x60

void bme280_init(void);

/*
 * Read temperature (degrees C) and pressure (hPa).
 * Returns 0 on success, -1 if the I2C transfer or compensation failed.
 */
int bme280_read(float *temperature_c, float *pressure_hpa);

#endif /* __BME280_H__ */

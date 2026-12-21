#ifndef ROUTE_CAR_CALIBRATION_PERSIST_H
#define ROUTE_CAR_CALIBRATION_PERSIST_H
#include <stdint.h>
#include "motion/calibration.h"

/* Called once after motion initialization, before opening the startup gate. */
int route_car_calibration_restore(void);
/* Dispatch on the motion thread, parked and outside a mission. Returns the
 * same calibration_result_t representation as calibration_command(). */
int calibration_persist_command(const char *action, calibration_result_t *result);
uint32_t calibration_persist_generation(void);
#endif

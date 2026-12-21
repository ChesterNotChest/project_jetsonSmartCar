/*
 * Startup module init hooks and thread body hooks.
 * Defaults in route_car_hooks.c are weak so changes 02/03/05 can provide
 * strong implementations without modifying the platform skeleton.
 */
#ifndef ROUTE_CAR_HOOKS_H
#define ROUTE_CAR_HOOKS_H

#ifdef __cplusplus
extern "C" {
#endif

int route_car_modules_init(void);

int route_car_motion_init(void);
int route_car_calibration_restore(void);
int route_car_serial_init(void);
int route_car_sampling_init(void);

/* Called by the platform motion thread each 10 ms cycle. */
void route_car_motion_step(void);

/* Thread bodies called after the startup gate opens. */
void route_car_serial_rx_thread_body(void);
void route_car_serial_tx_thread_body(void);
void route_car_sampling_thread_body(void);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_HOOKS_H */

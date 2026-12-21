/*
 * Local diagnostic entry for change 02 CALIBRATE actions.
 *
 * calibration_diag_execute() formats "OK|CALIBRATE|<action>|<payload>" or
 * "ERR|CALIBRATE|<error>".  Standard actions and DIAG use the existing
 * serial protocol-port dispatch (and its calibration mutex) when linked into
 * the production image; SAVE/LOAD/DEFAULTS/DIAG use the platform persistence
 * entry (parking checks, Flash store and error codes) when linked.  In a
 * motion-only host build those weak symbols are absent, so standard actions
 * fall back to calibration_command() and persistence actions report
 * BAD_ACTION unless a dispatcher is registered.
 */
#ifndef ROUTE_CAR_MOTION_CALIBRATION_DIAG_H
#define ROUTE_CAR_MOTION_CALIBRATION_DIAG_H

#include <stddef.h>
#include <stdint.h>

#include "calibration.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*calibration_diag_dispatcher_t)(const char *action_name,
                                             const char *const *args,
                                             uint32_t arg_count,
                                             calibration_result_t *result);

/* Optional host/embedding override for all actions.  The dispatcher receives
 * the original action/args; the caller owns any mutex protection.  Passing
 * NULL restores weak production/host resolution. */
void calibration_diag_set_dispatcher(calibration_diag_dispatcher_t dispatcher);
calibration_diag_dispatcher_t calibration_diag_get_dispatcher(void);

/* Format "OK|CALIBRATE|<action>|<payload>" or "ERR|CALIBRATE|<error>".
 * Embedded callers execute mutating actions on the motion thread while the
 * mission is idle and motors are parked, matching the persistence contract.
 * SAVE/LOAD/DEFAULTS/DIAG require zero arguments.  Returns 0 on success, -1
 * on action error; response is always NUL-terminated when response != NULL
 * and response_size > 0. */
int calibration_diag_execute(const char *action_name,
                             const char *const *args, uint32_t arg_count,
                             char *response, size_t response_size);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_MOTION_CALIBRATION_DIAG_H */

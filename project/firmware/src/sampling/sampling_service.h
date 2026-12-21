/*
 * route_car sampling service internal driver interface.
 *
 * The public job/result/diagnostics API is published in sampling.h.  This
 * header adds the deterministic single-step entry used by host tests and by
 * route_car_sampling_thread_body(); it is not part of the 04/05 message
 * contract.
 */
#ifndef ROUTE_CAR_SAMPLING_SERVICE_H
#define ROUTE_CAR_SAMPLING_SERVICE_H

#include "sampling.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Dequeue at most one job (waiting up to timeout_ms for it), execute the
 * bounded MQ-2/PM2.5 sample sequence, and publish at most one result.
 * Returns 0 when idle/timeout, 1 when a job was processed (including a
 * cancelled job that produced no result), or a negative SAMPLING_ERR_* code.
 */
int sampling_service_step(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_SAMPLING_SERVICE_H */

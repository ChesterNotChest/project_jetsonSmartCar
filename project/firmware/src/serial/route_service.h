/*
 * route_car serial route service (change 03/04 protocol integration).
 *
 * Strong hooks route_car_serial_init(), route_car_serial_rx_thread_body() and
 * route_car_serial_tx_thread_body() are provided by route_service.c. RX byte
 * parsing/formatting runs outside critical sections; full lines are sent by
 * the TX thread through route_car_tx_control_queue (bounded 8 x 256 B) and the
 * single-slot telemetry queue. STOP responses use a dedicated single-slot
 * priority frame path selected before tx_control_q/deferred lines so TX
 * saturation cannot drop or reorder them; cached STOP retries reuse it. ACK
 * final-byte completion is derived from the UART byte completion counter.
 */
#ifndef ROUTE_CAR_ROUTE_SERVICE_H
#define ROUTE_CAR_ROUTE_SERVICE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ROUTE_SERVICE_RX_PARTIAL_TIMEOUT_MS 500U
#define ROUTE_SERVICE_ACK_TIMEOUT_MS 500U
#define ROUTE_SERVICE_TELEMETRY_PERIOD_MS 200U

typedef struct {
    uint32_t rx_bytes;
    uint32_t rx_frames_ok;
    uint32_t rx_bad_frame;
    uint32_t rx_bad_crc;
    uint32_t rx_bad_version;
    uint32_t rx_overflow_frames;
    uint32_t rx_partial_timeouts;
    uint32_t request_conflicts;
    uint32_t stale_requests;
    uint32_t tx_control_dropped;
    uint32_t tx_ack_timeouts;
    uint32_t telemetry_sent;
    uint32_t telemetry_dropped;
} route_service_stats_t;

void route_service_init(void);

/* RX-thread poll: drain UART bytes, enforce partial-frame timeout, complete
 * deferred STOP responses and flush deferred control frames. */
void route_service_poll(uint32_t now_ms);

/* TX-thread poll: advance the current frame using UART completion/timeout,
 * otherwise dequeue the next control or telemetry line. */
void route_service_tx_poll(uint32_t now_ms);

/* Host test / direct byte ingestion; timestamps are virtual monotonic ms. */
void route_service_feed_byte(uint8_t byte, uint32_t now_ms);
void route_service_feed_bytes(const uint8_t *data, uint32_t len,
                              uint32_t now_ms);

void route_service_get_stats(route_service_stats_t *out);
void route_service_set_telemetry_enabled(bool enabled);
bool route_service_telemetry_enabled(void);

#ifdef ROUTE_CAR_HOST_TEST
/* Host-test-only deterministic counter injection for frame length/CRC and
 * health-field assertions. Not compiled into firmware images. */
void route_service_test_set_debug_stats(const route_service_stats_t *stats,
                                        uint32_t rx_loops, uint32_t tx_loops,
                                        uint32_t tx_frames, uint32_t tx_done,
                                        uint32_t tx_timeouts);
#endif

/* Strong platform hooks. Thread bodies never return. */
int route_car_serial_init(void);
void route_car_serial_rx_thread_body(void);
void route_car_serial_tx_thread_body(void);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_ROUTE_SERVICE_H */

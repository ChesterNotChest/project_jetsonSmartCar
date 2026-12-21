/*
 * route_car v1 ASCII line frame codec and CRC helpers.
 *
 * Frame: @1|<session16hex>|<request>|<verb>[|<field>...|<crc16_hex>\n
 * CRC-16/CCITT-FALSE over "1|...last field" (everything after '@' and before
 * the CRC delimiter '|'). Maximum complete frame length is 256 bytes.
 */
#ifndef ROUTE_CAR_PROTOCOL_CODEC_H
#define ROUTE_CAR_PROTOCOL_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PROTOCOL_FRAME_MAX_BYTES 256U
#define PROTOCOL_SESSION_HEX_LEN 16U
#define PROTOCOL_CRC_INIT 0xFFFFU
#define PROTOCOL_CRC_POLY 0x1021U

typedef enum {
    PROTO_OK = 0,
    PROTO_ERR_BAD_FRAME,
    PROTO_ERR_BAD_CRC,
    PROTO_ERR_OVERFLOW,
    PROTO_ERR_RANGE,
    PROTO_ERR_BAD_VERSION,
    PROTO_ERR_SESSION_BUSY,
    PROTO_ERR_BAD_SESSION,
    PROTO_ERR_REQUEST_CONFLICT,
    PROTO_ERR_STALE_REQUEST,
    PROTO_ERR_STALE_ROUTE,
    PROTO_ERR_STALE_RUN,
    PROTO_ERR_BUSY,
    PROTO_ERR_NO_ROUTE,
    PROTO_ERR_INCOMPLETE,
    PROTO_ERR_ROUTE_CRC,
    PROTO_ERR_NOT_CALIBRATED,
    PROTO_ERR_NO_RESULT,
    PROTO_ERR_BAD_RUN,
    PROTO_ERR_RESULT_CHANGED,
    PROTO_ERR_INVALID_HEADING,
    PROTO_ERR_BAD_ACTION,
    PROTO_ERR_FAULT,
    PROTO_ERR_NO_SAVED,
    PROTO_ERR_FLASH_IO,
} protocol_error_t;

uint16_t protocol_crc16(const uint8_t *data, size_t len);
uint16_t protocol_crc16_update(uint16_t crc, uint8_t byte);
const char *protocol_error_name(protocol_error_t error);

/* Strict decimal parsers: optional leading '-' for signed, overflow checked. */
bool protocol_parse_u32(const char *text, uint32_t *out);
bool protocol_parse_i32(const char *text, int32_t *out);
bool protocol_parse_u16(const char *text, uint16_t *out);
bool protocol_parse_i16(const char *text, int16_t *out);
bool protocol_parse_hex_session(const char *text, uint64_t *out);

/* Format one frame. payload is "VERB" or "VERB|field|...". Returns the total
 * frame length including '\n', or 0 when the result would exceed cap or 256. */
size_t protocol_encode_frame(char *out, size_t cap, uint64_t session,
                             uint32_t request, const char *payload);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_PROTOCOL_CODEC_H */

#include "serial/protocol_codec.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

uint16_t protocol_crc16_update(uint16_t crc, uint8_t byte)
{
    uint32_t value = (uint32_t)crc ^ ((uint32_t)byte << 8);
    int bit;

    for (bit = 0; bit < 8; ++bit) {
        if ((value & 0x8000U) != 0U) {
            value = ((value << 1) ^ PROTOCOL_CRC_POLY) & 0xFFFFU;
        } else {
            value = (value << 1) & 0xFFFFU;
        }
    }
    return (uint16_t)value;
}

uint16_t protocol_crc16(const uint8_t *data, size_t len)
{
    uint16_t crc = PROTOCOL_CRC_INIT;
    size_t i;

    for (i = 0U; i < len; ++i) {
        crc = protocol_crc16_update(crc, data[i]);
    }
    return crc;
}

static void format_session_hex(char out[17], uint64_t session)
{
    static const char digits[] = "0123456789ABCDEF";
    int i;

    for (i = 15; i >= 0; --i) {
        out[i] = digits[(uint32_t)(session & 0x0FULL)];
        session >>= 4;
    }
    out[16] = '\0';
}

const char *protocol_error_name(protocol_error_t error)
{
    switch (error) {
    case PROTO_OK:
        return "OK";
    case PROTO_ERR_BAD_FRAME:
        return "BAD_FRAME";
    case PROTO_ERR_BAD_CRC:
        return "BAD_CRC";
    case PROTO_ERR_OVERFLOW:
        return "OVERFLOW";
    case PROTO_ERR_RANGE:
        return "RANGE";
    case PROTO_ERR_BAD_VERSION:
        return "BAD_VERSION";
    case PROTO_ERR_SESSION_BUSY:
        return "SESSION_BUSY";
    case PROTO_ERR_BAD_SESSION:
        return "BAD_SESSION";
    case PROTO_ERR_REQUEST_CONFLICT:
        return "REQUEST_CONFLICT";
    case PROTO_ERR_STALE_REQUEST:
        return "STALE_REQUEST";
    case PROTO_ERR_STALE_ROUTE:
        return "STALE_ROUTE";
    case PROTO_ERR_STALE_RUN:
        return "STALE_RUN";
    case PROTO_ERR_BUSY:
        return "BUSY";
    case PROTO_ERR_NO_ROUTE:
        return "NO_ROUTE";
    case PROTO_ERR_INCOMPLETE:
        return "INCOMPLETE";
    case PROTO_ERR_ROUTE_CRC:
        return "ROUTE_CRC";
    case PROTO_ERR_NOT_CALIBRATED:
        return "NOT_CALIBRATED";
    case PROTO_ERR_NO_RESULT:
        return "NO_RESULT";
    case PROTO_ERR_BAD_RUN:
        return "BAD_RUN";
    case PROTO_ERR_RESULT_CHANGED:
        return "RESULT_CHANGED";
    case PROTO_ERR_INVALID_HEADING:
        return "INVALID_HEADING";
    case PROTO_ERR_BAD_ACTION:
        return "BAD_ACTION";
    case PROTO_ERR_FAULT:
        return "FAULT";
    case PROTO_ERR_NO_SAVED:
        return "NO_SAVED";
    case PROTO_ERR_FLASH_IO:
        return "FLASH_IO";
    default:
        return "BAD_FRAME";
    }
}

bool protocol_parse_u32(const char *text, uint32_t *out)
{
    uint64_t value = 0U;
    const char *p = text;
    uint32_t digits = 0U;

    if (text == NULL || out == NULL || *p == '\0') {
        return false;
    }
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10U + (uint64_t)(*p - '0');
        if (value > UINT32_MAX) {
            return false;
        }
        ++digits;
        ++p;
    }
    if (digits == 0U) {
        return false;
    }
    *out = (uint32_t)value;
    return true;
}

bool protocol_parse_i32(const char *text, int32_t *out)
{
    bool negative = false;
    uint64_t value = 0U;
    const char *p = text;
    uint64_t limit;
    uint32_t digits = 0U;

    if (text == NULL || out == NULL || *p == '\0') {
        return false;
    }
    if (*p == '-') {
        negative = true;
        ++p;
    } else if (*p == '+') {
        return false;
    }
    if (*p == '\0') {
        return false;
    }
    limit = negative ? ((uint64_t)INT32_MAX + 1U) : (uint64_t)INT32_MAX;
    while (*p != '\0') {
        if (*p < '0' || *p > '9') {
            return false;
        }
        value = value * 10U + (uint64_t)(*p - '0');
        if (value > limit) {
            return false;
        }
        ++digits;
        ++p;
    }
    if (digits == 0U) {
        return false;
    }
    if (negative) {
        if (value == (uint64_t)INT32_MAX + 1U) {
            *out = INT32_MIN;
        } else {
            *out = -(int32_t)value;
        }
    } else {
        *out = (int32_t)value;
    }
    return true;
}

bool protocol_parse_u16(const char *text, uint16_t *out)
{
    uint32_t value;
    if (out == NULL || !protocol_parse_u32(text, &value) || value > UINT16_MAX) {
        return false;
    }
    *out = (uint16_t)value;
    return true;
}

bool protocol_parse_i16(const char *text, int16_t *out)
{
    int32_t value;
    if (out == NULL || !protocol_parse_i32(text, &value) ||
        value < INT16_MIN || value > INT16_MAX) {
        return false;
    }
    *out = (int16_t)value;
    return true;
}

bool protocol_parse_hex_session(const char *text, uint64_t *out)
{
    uint64_t value = 0U;
    size_t i;

    if (text == NULL || out == NULL) {
        return false;
    }
    if (strlen(text) != PROTOCOL_SESSION_HEX_LEN) {
        return false;
    }
    for (i = 0U; i < PROTOCOL_SESSION_HEX_LEN; ++i) {
        char c = text[i];
        uint32_t digit;

        if (c >= '0' && c <= '9') {
            digit = (uint32_t)(c - '0');
        } else if (c >= 'A' && c <= 'F') {
            digit = (uint32_t)(c - 'A') + 10U;
        } else if (c >= 'a' && c <= 'f') {
            digit = (uint32_t)(c - 'a') + 10U;
        } else {
            return false;
        }
        value = (value << 4) | (uint64_t)digit;
    }
    *out = value;
    return true;
}

size_t protocol_encode_frame(char *out, size_t cap, uint64_t session,
                             uint32_t request, const char *payload)
{
    char body[250];
    char session_hex[17];
    int prefix_len;
    size_t payload_len;
    size_t body_len;
    uint16_t crc;
    size_t total;

    if (out == NULL || payload == NULL || payload[0] == '\0') {
        return 0U;
    }
    payload_len = strlen(payload);
    format_session_hex(session_hex, session);
    prefix_len = snprintf(body, sizeof(body), "1|%s|%lu|", session_hex,
                          (unsigned long)request);
    if (prefix_len <= 0 || (size_t)prefix_len >= sizeof(body)) {
        return 0U;
    }
    body_len = (size_t)prefix_len;
    if (payload_len >= sizeof(body) - body_len) {
        return 0U;
    }
    memcpy(body + body_len, payload, payload_len);
    body_len += payload_len;
    /* '@' + body + '|' + 4 crc + '\n' */
    total = 1U + body_len + 1U + 4U + 1U;
    if (total > PROTOCOL_FRAME_MAX_BYTES || total + 1U > cap) {
        return 0U;
    }
    crc = protocol_crc16((const uint8_t *)body, body_len);
    out[0] = '@';
    memcpy(out + 1U, body, body_len);
    out[1U + body_len] = '|';
    snprintf(out + 2U + body_len, 5U, "%04X", (unsigned int)crc);
    out[total - 1U] = '\n';
    if (out[total] != '\0') {
        out[total] = '\0';
    }
    return total;
}

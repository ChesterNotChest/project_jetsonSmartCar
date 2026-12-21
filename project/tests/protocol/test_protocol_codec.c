#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "serial/protocol_codec.h"

static void test_crc_vector(void)
{
    const char *v = "123456789";
    assert(protocol_crc16((const uint8_t *)v, strlen(v)) == 0x29B1U);
}

static void test_status_frame_vector(void)
{
    char frame[300];
    size_t len = protocol_encode_frame(frame, sizeof(frame), 0x1234567890ABCDEFULL,
                                       1U, "STATUS");
    assert(len == strlen("@1|1234567890ABCDEF|1|STATUS|2E43\n"));
    assert(strcmp(frame, "@1|1234567890ABCDEF|1|STATUS|2E43\n") == 0);
    assert(protocol_encode_frame(frame, len, 0x1234567890ABCDEFULL, 1U,
                                 "STATUS") == 0U);
}

static void test_parse_numbers(void)
{
    uint32_t u = 0U;
    int32_t i = 0;
    uint16_t u16 = 0U;
    int16_t i16 = 0;

    assert(protocol_parse_u32("0", &u) && u == 0U);
    assert(protocol_parse_u32("4294967295", &u) && u == 0xFFFFFFFFU);
    assert(!protocol_parse_u32("4294967296", &u));
    assert(!protocol_parse_u32("-1", &u));
    assert(!protocol_parse_u32("", &u));
    assert(!protocol_parse_u32("12a", &u));
    assert(protocol_parse_i32("-2147483648", &i) && i == (-2147483647 - 1));
    assert(protocol_parse_i32("2147483647", &i) && i == 2147483647);
    assert(!protocol_parse_i32("2147483648", &i));
    assert(!protocol_parse_i32("-2147483649", &i));
    assert(!protocol_parse_i32("+1", &i));
    assert(protocol_parse_u16("65535", &u16) && u16 == 65535U);
    assert(!protocol_parse_u16("65536", &u16));
    assert(protocol_parse_i16("-32768", &i16) && i16 == -32768);
    assert(!protocol_parse_i16("32768", &i16));
}

static void test_session_and_length(void)
{
    uint64_t s = 0U;
    char frame[300];
    char payload[260];

    assert(protocol_parse_hex_session("1234567890ABCDEF", &s) &&
           s == 0x1234567890ABCDEFULL);
    assert(protocol_parse_hex_session("00000000000000ab", &s) && s == 0xABULL);
    assert(!protocol_parse_hex_session("123", &s));
    assert(!protocol_parse_hex_session("1234567890ABCDEG", &s));
    memset(payload, 'A', sizeof(payload));
    memcpy(payload, "BEGIN|", 6U);
    payload[250] = '\0';
    assert(protocol_encode_frame(frame, sizeof(frame), 1U, 1U, payload) == 0U);
    memcpy(payload, "X", 1U);
    memset(payload + 1U, 'A', 227U);
    payload[228] = '\0';
    assert(protocol_encode_frame(frame, sizeof(frame), 1U, 1U, payload) == 256U);
    memset(payload + 1U, 'A', 228U);
    payload[229] = '\0';
    assert(protocol_encode_frame(frame, sizeof(frame), 1U, 1U, payload) == 0U);
}

int main(void)
{
    test_crc_vector();
    test_status_frame_vector();
    test_parse_numbers();
    test_session_and_length();
    puts("test_protocol_codec PASS");
    return 0;
}

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "at32f403a_407_crm.h"
#include "uart7_gps.h"

void UART7_IRQHandler(void);

/* Minimal AT32/RTOS stubs needed by uart7_gps.c. */
gpio_type *GPIOA = NULL;
gpio_type *GPIOB = NULL;
gpio_type *GPIOC = NULL;
gpio_type *GPIOE = NULL;
usart_type *UART7 = NULL;

static int irq_disable_count = 0;
static int irq_restore_count = 0;
static uint32_t saved_primask = 0;

uint32_t __get_PRIMASK(void)
{
    return saved_primask;
}

void __disable_irq(void)
{
    irq_disable_count++;
}

void __set_PRIMASK(uint32_t state)
{
    saved_primask = state;
    irq_restore_count++;
}

void nvic_irq_enable(int irqn, uint32_t preempt_priority, uint32_t sub_priority)
{
    (void)irqn;
    (void)preempt_priority;
    (void)sub_priority;
}

void crm_periph_clock_enable(crm_periph_clock_type crm_periph_clock, confirm_state new_state)
{
    (void)crm_periph_clock;
    (void)new_state;
}

void gpio_default_para_init(gpio_init_type *gpio_init_struct)
{
    memset(gpio_init_struct, 0, sizeof(*gpio_init_struct));
}

void gpio_init(gpio_type *gpio_x, gpio_init_type *gpio_init_struct)
{
    (void)gpio_x;
    (void)gpio_init_struct;
}

static uint8_t rx_queue_data[512];
static uint32_t rx_queue_flags[512];
static int rx_head = 0;
static int rx_tail = 0;
static uint8_t active_data = 0;
static uint32_t active_sts = 0;
static int active_pending = 0;
static int sts_read_since_dt = 0;
static int dt_read_calls = 0;
static int flag_clear_calls = 0;
static uint16_t last_tx_data = 0;
static int idle_enabled = -1;
static int rx_enabled = 0;

static void load_next_rx_item(void)
{
    if (!active_pending && rx_head != rx_tail)
    {
        active_data = rx_queue_data[rx_head];
        active_sts = USART_RDBF_FLAG | rx_queue_flags[rx_head];
        rx_head = (rx_head + 1) % (int)sizeof(rx_queue_data);
        active_pending = 1;
    }
}

void usart_init(usart_type *usart_x, uint32_t bound, uint32_t data_bits, uint32_t stop_bits)
{
    (void)usart_x;
    (void)bound;
    (void)data_bits;
    (void)stop_bits;
}

void usart_hardware_flow_control_set(usart_type *usart_x, uint32_t flow_state)
{
    (void)usart_x;
    (void)flow_state;
}

void usart_parity_selection_config(usart_type *usart_x, uint32_t parity)
{
    (void)usart_x;
    (void)parity;
}

void usart_transmitter_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    (void)new_state;
}

void usart_receiver_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    (void)new_state;
}

void usart_interrupt_enable(usart_type *usart_x, uint32_t usart_int, confirm_state new_state)
{
    (void)usart_x;
    if (usart_int == USART_IDLE_INT) idle_enabled = new_state;
    if (usart_int == USART_RDBF_INT) rx_enabled = new_state;
}

void usart_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    (void)new_state;
}

flag_status usart_flag_get(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    sts_read_since_dt = 1;
    if ((active_sts & flag) != 0U)
    {
        return SET;
    }
    return RESET;
}

void usart_flag_clear(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    (void)flag;
    flag_clear_calls++;
}

uint16_t usart_data_receive(usart_type *usart_x)
{
    uint8_t data;
    (void)usart_x;
    assert(active_pending);
    assert(sts_read_since_dt == 1);
    dt_read_calls++;
    data = active_data;
    active_pending = 0;
    active_sts = 0;
    sts_read_since_dt = 0;
    load_next_rx_item();
    return (uint16_t)data;
}

void usart_data_transmit(usart_type *usart_x, uint16_t data)
{
    (void)usart_x;
    last_tx_data = data;
}

extern unsigned char GPSRX_BUFF[GPS_Buffer_Length];
extern unsigned char GPSRX_LEN;

static void feed_item(uint8_t byte, uint32_t flags)
{
    int next = (rx_tail + 1) % (int)sizeof(rx_queue_data);
    assert(next != rx_head);
    rx_queue_data[rx_tail] = byte;
    rx_queue_flags[rx_tail] = flags;
    rx_tail = next;
    load_next_rx_item();
    UART7_IRQHandler();
    assert(active_pending == 0);
    assert(active_sts == 0);
}

static void feed_byte(uint8_t byte)
{
    feed_item(byte, 0U);
}

static void feed_error_byte(uint8_t byte, uint32_t flags)
{
    feed_item(byte, flags);
}

static void feed_string(const char *s)
{
    while (*s != '\0')
    {
        feed_byte((uint8_t)*s++);
    }
}

static const char valid_frame[] =
    "$GNRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*74\r\n";

static void fill_prefixed_fields(void)
{
    strcpy(Save_Data.UTCTime, "KEEPUTC");
    strcpy(Save_Data.latitude, "KEEPLAT");
    strcpy(Save_Data.N_S, "N");
    strcpy(Save_Data.longitude, "KEEPLON");
    strcpy(Save_Data.E_W, "E");
    Save_Data.isParseData = 0;
    Save_Data.isUsefull = 0;
}

static void assert_sentinels_unchanged(void)
{
    assert(strcmp(Save_Data.UTCTime, "KEEPUTC") == 0);
    assert(strcmp(Save_Data.latitude, "KEEPLAT") == 0);
    assert(strcmp(Save_Data.N_S, "N") == 0);
    assert(strcmp(Save_Data.longitude, "KEEPLON") == 0);
    assert(strcmp(Save_Data.E_W, "E") == 0);
    assert(Save_Data.isParseData == 0);
}

static void test_valid_frame(void)
{
    int disable_before;
    int restore_before;

    assert(strlen(valid_frame) < GPS_Buffer_Length);
    clrStruct();
    CLR_Buf();

    feed_string(valid_frame);
    assert(Save_Data.isGetData == 1);
    assert(GPSRX_LEN == 0);

    disable_before = irq_disable_count;
    restore_before = irq_restore_count;
    parseGpsBuffer();
    assert(irq_disable_count == disable_before + 1);
    assert(irq_restore_count == restore_before + 1);
    assert(Save_Data.isGetData == 0);
    assert(Save_Data.isParseData == 1);
    assert(Save_Data.isUsefull == 1);
    assert(strcmp(Save_Data.UTCTime, "123519") == 0);
    assert(strcmp(Save_Data.latitude, "4807.038") == 0);
    assert(strcmp(Save_Data.N_S, "N") == 0);
    assert(strcmp(Save_Data.longitude, "01131.000") == 0);
    assert(strcmp(Save_Data.E_W, "E") == 0);

    printGpsBuffer();
    assert(Save_Data.isParseData == 0);
    printf("[PASS] GPS valid frame parse/print\n");
}

static void test_invalid_status_frame(void)
{
    static const char invalid_status[] =
        "$GNRMC,123520,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*69\r\n";

    clrStruct();
    CLR_Buf();
    feed_string(invalid_status);
    assert(Save_Data.isGetData == 1);
    parseGpsBuffer();
    assert(Save_Data.isParseData == 1);
    assert(Save_Data.isUsefull == 0);
    assert(strcmp(Save_Data.UTCTime, "123520") == 0);
    printGpsBuffer();
    assert(Save_Data.isParseData == 0);
    printf("[PASS] GPS invalid status frame\n");
}

static void test_empty_fix_fields(void)
{
    clrStruct();
    CLR_Buf();
    feed_string("$GNRMC,,V,,,,,,,,,,N*4D\r\n");
    parseGpsBuffer();
    assert(Save_Data.isParseData && !Save_Data.isUsefull);
    assert(Save_Data.UTCTime[0] == '\0' && Save_Data.latitude[0] == '\0');
    printGpsBuffer();
    assert(!Save_Data.isParseData);
    printf("[PASS] GPS empty UTC and coordinates while waiting for fix\n");
}

static void test_short_frames(void)
{
    static const char short_missing_fields[] = "$GNRMC,123*49\r\n";
    static const char short_no_comma[] = "$GNRMC\r\n";
    static const char short_empty_status[] =
        "$GNRMC,123519,,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*35\r\n";

    clrStruct();
    CLR_Buf();
    fill_prefixed_fields();

    feed_string(short_missing_fields);
    parseGpsBuffer();
    assert_sentinels_unchanged();

    feed_string(short_no_comma);
    parseGpsBuffer();
    assert_sentinels_unchanged();

    feed_string(short_empty_status);
    parseGpsBuffer();
    assert_sentinels_unchanged();

    /* Parser remains usable after failures. */
    feed_string(valid_frame);
    parseGpsBuffer();
    assert(Save_Data.isParseData == 1);
    assert(Save_Data.isUsefull == 1);
    assert(strcmp(Save_Data.UTCTime, "123519") == 0);
    printf("[PASS] GPS short/malformed frames do not crash or loop\n");
}

static void test_long_frames(void)
{
    char long_frame[200];
    int i;

    clrStruct();
    CLR_Buf();

    /* Overlong sentence starting with a valid RMC prefix. */
    memcpy(long_frame, "$GNRMC,", 7);
    for (i = 7; i < 180; i++)
    {
        long_frame[i] = 'A';
    }
    long_frame[180] = '\r';
    long_frame[181] = '\n';
    long_frame[182] = '\0';
    feed_string(long_frame);
    assert(GPSRX_LEN < GPS_Buffer_Length);
    assert(GPSRX_LEN == 0);
    assert(Save_Data.isGetData == 0);
    assert(Save_Data.isParseData == 0);

    /* Long bytes without a frame terminator must not overflow the RX buffer. */
    for (i = 0; i < 200; i++)
    {
        feed_byte((uint8_t)('A' + (i % 20)));
    }
    assert(GPSRX_LEN < GPS_Buffer_Length);
    CLR_Buf();
    assert(GPSRX_LEN == 0);

    /* Reception recovers for a subsequent valid frame. */
    feed_string(valid_frame);
    parseGpsBuffer();
    assert(Save_Data.isParseData == 1);
    assert(Save_Data.isUsefull == 1);
    assert(strcmp(Save_Data.latitude, "4807.038") == 0);
    printf("[PASS] GPS overlong frame bounds and recovery\n");
}

static void test_long_field_bounds(void)
{
    static const char long_utc_frame[] =
        "$GNRMC,12345678901234567890,A,4807.038,N,01131.000,E*2D\r\n";

    assert(strlen(long_utc_frame) < GPS_Buffer_Length);
    clrStruct();
    CLR_Buf();
    fill_prefixed_fields();

    feed_string(long_utc_frame);
    parseGpsBuffer();
    assert_sentinels_unchanged();
    assert(Save_Data.isGetData == 0);

    feed_string(valid_frame);
    parseGpsBuffer();
    assert(Save_Data.isParseData == 1);
    assert(strcmp(Save_Data.UTCTime, "123519") == 0);
    printf("[PASS] GPS long field bounded copy\n");
}

static void test_hand_and_buffer_clear(void)
{
    clrStruct();
    CLR_Buf();
    feed_string("$GNRMC,");
    assert(Hand("GNRMC") == 1);
    assert(Hand("NO_SUCH_TOKEN") == 0);
    assert(Hand(NULL) == 0);
    CLR_Buf();
    assert(Hand("GNRMC") == 0);
    printf("[PASS] GPS Hand/CLR_Buf helpers\n");
}

static void test_uart_error_handling(void)
{
    gps_rx_stats_t before;
    gps_rx_stats_t after;
    int dt_before;
    int i;

    clrStruct();
    CLR_Buf();

    /* A framing-error byte in the middle of a sentence must be discarded,
     * counted separately, and must not leave partial parser state. */
    feed_string("$GNRMC,123");
    assert(GPSRX_LEN > 0);
    gps_get_rx_stats(&before);
    dt_before = dt_read_calls;
    feed_error_byte(0x00, USART_FERR_FLAG);
    gps_get_rx_stats(&after);
    assert(dt_read_calls == dt_before + 1);
    assert(after.bytes == before.bytes + 1);
    assert(after.valid_bytes == before.valid_bytes);
    assert(after.error_bytes == before.error_bytes + 1);
    assert(after.framing_errors == before.framing_errors + 1);
    assert(GPSRX_LEN == 0);
    assert(Save_Data.isGetData == 0);

    /* Re-entering the handler with no pending flags must not read DT or
     * keep counting the same error (no interrupt storm). */
    gps_get_rx_stats(&before);
    dt_before = dt_read_calls;
    UART7_IRQHandler();
    gps_get_rx_stats(&after);
    assert(dt_read_calls == dt_before);
    assert(after.bytes == before.bytes);
    assert(after.error_bytes == before.error_bytes);
    assert(after.framing_errors == before.framing_errors);

    /* Overrun and parity/noise flags are counted independently. */
    gps_get_rx_stats(&before);
    feed_error_byte(0x00, USART_ROERR_FLAG);
    gps_get_rx_stats(&after);
    assert(after.overrun_errors == before.overrun_errors + 1);
    assert(after.error_bytes == before.error_bytes + 1);
    assert(after.bytes == before.bytes + 1);

    gps_get_rx_stats(&before);
    feed_error_byte(0x00, USART_PERR_FLAG | USART_NERR_FLAG);
    gps_get_rx_stats(&after);
    assert(after.parity_errors == before.parity_errors + 1);
    assert(after.noise_errors == before.noise_errors + 1);
    assert(after.error_bytes == before.error_bytes + 1);

    /* A zero-byte error flood (as in rx-diag-1) stays out of the frame
     * builder and does not raise / overflow the valid-byte buffer. */
    gps_get_rx_stats(&before);
    for (i = 0; i < 100; i++)
    {
        feed_error_byte(0x00, USART_FERR_FLAG);
    }
    gps_get_rx_stats(&after);
    assert(after.bytes == before.bytes + 100);
    assert(after.error_bytes == before.error_bytes + 100);
    assert(after.framing_errors == before.framing_errors + 100);
    assert(after.valid_bytes == before.valid_bytes);
    assert(after.overflows == before.overflows);
    assert(GPSRX_LEN == 0);
    assert(Save_Data.isGetData == 0);

    /* Valid frames still parse after the error flood. */
    feed_string(valid_frame);
    assert(Save_Data.isGetData == 1);
    parseGpsBuffer();
    assert(Save_Data.isParseData == 1);
    assert(strcmp(Save_Data.UTCTime, "123519") == 0);
    gps_get_rx_stats(&after);
    assert(after.valid_bytes > before.valid_bytes);
    assert(flag_clear_calls == 0);
    printf("[PASS] GPS UART error flags use STS->DT and do not storm\n");
}

static void test_baud_probe(void)
{
    gps_probe_start();
    assert(gps_probe_baud() == 9600 && !gps_probe_locked());
    for (int i = 0; i < 100; i++) feed_error_byte(0, USART_FERR_FLAG);
    feed_string("$GNRMC,partial");
    gps_probe_step(5000);
    assert(gps_probe_baud() == 38400 && GPSRX_LEN == 0 && !Save_Data.isGetData);
    const char *body = "GNRMC,123519,V,4807.038,N,01131.000,E,0,0,230394,,,A";
    unsigned int sum = 0;
    for (const char *p = body; *p; p++) sum ^= (unsigned char)*p;
    char frame[80];
    snprintf(frame, sizeof(frame), "$%s*%02X\r\n", body, sum);
    feed_string(frame);
    gps_probe_step(100);
    assert(!gps_probe_locked());
    feed_string(frame);
    gps_probe_step(100);
    assert(gps_probe_locked() && gps_probe_baud() == 38400);
    gps_probe_step(6000);
    assert(gps_probe_baud() == 38400);
    gps_probe_start();
    feed_string("$GNRMC,bad*00\r\n");
    for (int i = 0; i < 4; i++) gps_probe_step(5000);
    assert(!gps_probe_locked() && gps_probe_baud() == 4800);
    gps_probe_step(5000);
    assert(gps_probe_baud() == 4800);
    printf("[PASS] GPS baud probe: error stream, partial reset, V lock, bounded no-lock\n");
}

static void test_report_stream(void)
{
    const char *gga = "$GNGGA,,,,,,0,00,99.99,,,,,,*56\r\n";
    const char *gsv = "$GPGSV,1,1,00*79\r\n";
    const char *waiting = "$GNRMC,,V,,,,,,,,,,N*4D\r\n";
    gps_probe_start();
    feed_string("$GNRMC,,V,,,,,,,,,,N*00\r\n");
    assert(!Save_Data.isGetData);
    feed_string(gga);
    feed_string("$GNGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99*2E\r\n");
    feed_string(gsv);
    feed_string(waiting);
    feed_string(valid_frame);
    for (int i = 0; i < 5; ++i) {
        assert(Save_Data.isGetData);
        parseGpsBuffer();
        assert(Save_Data.isParseData == (i >= 3));
        if (i >= 3) assert(Save_Data.isUsefull == (i == 4));
        printGpsBuffer();
    }
    assert(!Save_Data.isGetData);
    gps_probe_step(100);
    assert(gps_probe_locked() && gps_probe_baud() == 9600U);

    for (unsigned int i = 0; i < GPS_QUEUE_DEPTH; ++i) feed_string(gsv);
    gps_rx_stats_t stats;
    gps_get_rx_stats(&stats);
    assert(stats.overflows == 1);
    for (unsigned int i = 0; i < GPS_QUEUE_DEPTH - 1; ++i) parseGpsBuffer();
    assert(!Save_Data.isGetData);
    feed_string(waiting);
    parseGpsBuffer();
    assert(Save_Data.isParseData && !Save_Data.isUsefull && !Save_Data.UTCTime[0]);
    assert(!Save_Data.latitude[0] && !Save_Data.longitude[0]);
    printGpsBuffer();
    feed_string("$GNRMC,,X,,,,,,,,,,N*43\r\n");
    parseGpsBuffer();
    assert(!Save_Data.isParseData);
    printf("[PASS] GPS mixed NMEA order, checksum, A/V and queue recovery\n");
}

int main(void)
{
    gps_rx_stats_t before, after;
    uart7_init(115200);
    assert(idle_enabled == FALSE && rx_enabled == TRUE);
    gps_get_rx_stats(&before);
    test_valid_frame();
    test_invalid_status_frame();
    test_empty_fix_fields();
    test_short_frames();
    test_long_frames();
    test_long_field_bounds();
    test_hand_and_buffer_clear();
    test_uart_error_handling();
    gps_get_rx_stats(&after);
    assert(after.bytes > before.bytes && after.lines > before.lines);
    assert(after.rmc_frames > before.rmc_frames && after.overflows > before.overflows);
    assert(after.sample_length == sizeof(after.sample));
    assert(after.sample[0] == '$');
    assert(after.valid_bytes > 0);
    assert(after.error_bytes >= 103);
    assert(after.framing_errors >= 101);
    assert(after.overrun_errors >= 1);
    assert(after.parity_errors >= 1);
    assert(after.noise_errors >= 1);
    assert(flag_clear_calls == 0);
#if GPS_DEBUG
    gps_print_rx_status();
#endif
    printf("[PASS] GPS RX diagnostics and IDLE interrupt configuration\n");
    test_baud_probe();
    test_report_stream();
    printf("ALL GPS TESTS PASSED\n");
    return 0;
}

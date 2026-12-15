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

static uint8_t rx_queue[512];
static int rx_head = 0;
static int rx_tail = 0;
static uint16_t last_tx_data = 0;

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
    (void)usart_int;
    (void)new_state;
}

void usart_enable(usart_type *usart_x, confirm_state new_state)
{
    (void)usart_x;
    (void)new_state;
}

flag_status usart_flag_get(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    if (flag == USART_RDBF_FLAG && rx_head != rx_tail)
    {
        return SET;
    }
    return RESET;
}

void usart_flag_clear(usart_type *usart_x, uint32_t flag)
{
    (void)usart_x;
    (void)flag;
}

uint16_t usart_data_receive(usart_type *usart_x)
{
    uint8_t data;
    (void)usart_x;
    assert(rx_head != rx_tail);
    data = rx_queue[rx_head];
    rx_head = (rx_head + 1) % (int)sizeof(rx_queue);
    return (uint16_t)data;
}

void usart_data_transmit(usart_type *usart_x, uint16_t data)
{
    (void)usart_x;
    last_tx_data = data;
}

extern unsigned char GPSRX_BUFF[80];
extern unsigned char GPSRX_LEN;

static void feed_byte(uint8_t byte)
{
    int next = (rx_tail + 1) % (int)sizeof(rx_queue);
    assert(next != rx_head);
    rx_queue[rx_tail] = byte;
    rx_tail = next;
    UART7_IRQHandler();
}

static void feed_string(const char *s)
{
    while (*s != '\0')
    {
        feed_byte((uint8_t)*s++);
    }
}

static const char valid_frame[] =
    "$GNRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n";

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
        "$GNRMC,123520,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6B\r\n";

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

static void test_short_frames(void)
{
    static const char short_missing_fields[] = "$GNRMC,123\r\n";
    static const char short_no_comma[] = "$GNRMC\r\n";
    static const char short_empty_status[] =
        "$GNRMC,123519,,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n";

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
    assert(GPSRX_LEN < 80);
    assert(GPSRX_LEN == 0);
    assert(Save_Data.isGetData == 0);
    assert(Save_Data.isParseData == 0);

    /* Long bytes without a frame terminator must not overflow the RX buffer. */
    for (i = 0; i < 200; i++)
    {
        feed_byte((uint8_t)('A' + (i % 20)));
    }
    assert(GPSRX_LEN < 80);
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
        "$GNRMC,12345678901234567890,A,4807.038,N,01131.000,E\r\n";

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

int main(void)
{
    test_valid_frame();
    test_invalid_status_frame();
    test_short_frames();
    test_long_frames();
    test_long_field_bounds();
    test_hand_and_buffer_clear();
    printf("ALL GPS TESTS PASSED\n");
    return 0;
}

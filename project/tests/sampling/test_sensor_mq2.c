#include <stdio.h>
#include <stdlib.h>

#include "sampling.h"
#include "sampling_stubs.h"
#include "sensor_adc.h"
#include "sensor_mq2.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            exit(1);                                                          \
        }                                                                     \
    } while (0)

int main(void)
{
    static const struct {
        uint16_t raw;
        int16_t permille;
    } vectors[] = {
        {0U, 0},
        {1U, 0},
        {100U, 24},
        {1000U, 244},
        {2047U, 500},
        {2048U, 500},
        {3000U, 733},
        {4094U, 1000},
        {4095U, 1000},
    };
    size_t i;
    sensor_mq2_sample_t sample;

    stub_reset();
    sensor_adc_init();
    CHECK(sensor_adc_ready());

    for (i = 0U; i < sizeof(vectors) / sizeof(vectors[0]); i++) {
        stub_adc_set_raw(4U, vectors[i].raw);
        sensor_mq2_read(&sample, SAMPLING_BUDGET_MS);
        CHECK(sample.adc == (int16_t)vectors[i].raw);
        CHECK(sample.permille == vectors[i].permille);
        CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);
        CHECK(!stub_adc_mutex_is_locked());
    }

    /* ADC conversion timeout -> internal 0xFFFF -> -1/TIMEOUT quality. */
    stub_adc_set_never_complete(4U, true);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == -1);
    CHECK(sample.permille == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(!stub_adc_mutex_is_locked());
    stub_adc_set_never_complete(4U, false);

    /* Stalled TMR3 conversion is bounded and reports TIMEOUT with lock free. */
    stub_adc_set_never_complete(4U, true);
    stub_tmr3_set_stalled(true);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == -1);
    CHECK(sample.permille == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);
    CHECK(!stub_adc_mutex_is_locked());
    stub_tmr3_set_stalled(false);
    stub_adc_set_never_complete(4U, false);

    /* Complete conversion that yields the internal sentinel is TIMEOUT. */
    stub_adc_set_raw(4U, SENSOR_ADC_INVALID);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == -1);
    CHECK(sample.permille == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_TIMEOUT);

    /* Raw value beyond 12-bit range is INVALID, not TIMEOUT. */
    stub_adc_set_raw(4U, 4096U);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == -1);
    CHECK(sample.permille == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_INVALID);

    stub_adc_set_raw(4U, 0x1234U);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == -1);
    CHECK(sample.permille == -1);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_INVALID);

    /* Valid sample after failures recovers. */
    stub_adc_set_raw(4U, 2048U);
    sensor_mq2_read(&sample, 500U);
    CHECK(sample.adc == 2048);
    CHECK(sample.permille == 500);
    CHECK(sample.quality == (uint8_t)SAMPLING_QUALITY_OK);
    CHECK(stub_adc_mutex_violations() == 0U);
    CHECK(stub_mutex_acquires() == stub_mutex_releases());

    printf("test_sensor_mq2: PASS\n");
    return 0;
}

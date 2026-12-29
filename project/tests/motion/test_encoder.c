#include <stdio.h>

#include "encoder.h"
#include "motion_stubs.h"
#include "test_common.h"

static int test_init_config(void)
{
    uint32_t lines = EXINT_LINE_0 | EXINT_LINE_2 | EXINT_LINE_8 |
                     EXINT_LINE_14;
    stub_motion_reset_all();
    CHECK(encoder_init() == 0);
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_2));
    CHECK(stub_gpio_configured(GPIOA, GPIO_PINS_3));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_0));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_1));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_8));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_9));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_14));
    CHECK(stub_gpio_configured(GPIOB, GPIO_PINS_15));
    CHECK(!stub_gpio_configured(GPIOB, GPIO_PINS_13));
    CHECK(!stub_gpio_configured(GPIOB, GPIO_PINS_12));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_2) == GPIO_MODE_INPUT);
    CHECK(stub_gpio_mode(GPIOB, GPIO_PINS_14) == GPIO_MODE_INPUT);
    CHECK(stub_gpio_mode(GPIOB, GPIO_PINS_8) == GPIO_MODE_INPUT);
    CHECK(stub_gpio_mode(GPIOB, GPIO_PINS_0) == GPIO_MODE_INPUT);
    CHECK((EXINT->inten & lines) == lines);
    CHECK((EXINT->polcfg1 & lines) == lines);
    CHECK((EXINT->polcfg2 & lines) == lines);
    CHECK(stub_nvic_enabled(EXINT0_IRQn));
    CHECK(stub_nvic_enabled(EXINT2_IRQn));
    CHECK(stub_nvic_enabled(EXINT9_5_IRQn));
    CHECK(stub_nvic_enabled(EXINT15_10_IRQn));
    CHECK(stub_nvic_priority(EXINT0_IRQn) == 1U);
    CHECK(stub_nvic_priority(EXINT2_IRQn) == 1U);
    CHECK(stub_nvic_priority(EXINT9_5_IRQn) == 1U);
    CHECK(stub_nvic_priority(EXINT15_10_IRQn) == 1U);
    return 0;
}

static int test_count_read_clear_and_critical_section(void)
{
    int32_t counts[4];
    uint32_t sections_before;

    stub_motion_reset_all();
    CHECK(encoder_init() == 0);
    encoder_clear_counts();
    test_inject_physical(0U, 5);
    test_inject_physical(1U, -3);
    test_inject_physical(2U, 2);
    test_inject_physical(3U, -4);
    stub_lock_reset_counters();
    encoder_read_and_clear(counts);
    CHECK(stub_lock_sections() == 1U);
    CHECK(stub_lock_max_depth() == 1U);
    CHECK(counts[0] == 5);
    CHECK(counts[1] == -3);
    CHECK(counts[2] == 2);
    CHECK(counts[3] == -4);
    encoder_read_and_clear(counts);
    CHECK(counts[0] == 0 && counts[1] == 0);
    CHECK(counts[2] == 0 && counts[3] == 0);

    test_inject_physical(3U, 40);
    sections_before = stub_lock_sections();
    encoder_clear_counts();
    CHECK(stub_lock_sections() == sections_before + 1U);
    encoder_read_and_clear(counts);
    CHECK(counts[3] == 0);
    return 0;
}

static int test_flag_isolation(void)
{
    int32_t counts[4];

    stub_motion_reset_all();
    CHECK(encoder_init() == 0);
    encoder_clear_counts();

    /* Pending EXINT0 line must not be consumed by the EXINT2 handler. */
    stub_gpio_set_input(GPIOB, GPIO_PINS_0, false);
    stub_gpio_set_input(GPIOB, GPIO_PINS_1, false);
    stub_exint_set_flag(EXINT_LINE_0);
    EXINT2_IRQHandler();
    CHECK(stub_exint_pending_flags() == EXINT_LINE_0);
    encoder_read_and_clear(counts);
    CHECK(counts[0] == 0 && counts[1] == 0 && counts[2] == 0 && counts[3] == 0);

    stub_exint_set_flag(EXINT_LINE_0);
    EXINT0_IRQHandler();
    CHECK(stub_exint_pending_flags() == 0U);
    encoder_read_and_clear(counts);
    CHECK(counts[3] == 1);
    CHECK(counts[0] == 0 && counts[1] == 0 && counts[2] == 0);

    /* Shared EXINT15_10 handler only handles line 14, not line 15. */
    stub_gpio_set_input(GPIOB, GPIO_PINS_14, false);
    stub_gpio_set_input(GPIOB, GPIO_PINS_15, false);
    stub_exint_set_flag(EXINT_LINE_15);
    EXINT15_10_IRQHandler();
    CHECK(stub_exint_pending_flags() == EXINT_LINE_15);
    encoder_read_and_clear(counts);
    CHECK(counts[0] == 0);

    stub_exint_clear_flag(EXINT_LINE_15);
    stub_exint_set_flag(EXINT_LINE_14);
    EXINT15_10_IRQHandler();
    CHECK(stub_exint_pending_flags() == 0U);
    encoder_read_and_clear(counts);
    CHECK(counts[0] == 1);

    /* Shared EXINT9_5 handler only handles line 8, not line 9. */
    stub_gpio_set_input(GPIOB, GPIO_PINS_8, false);
    stub_gpio_set_input(GPIOB, GPIO_PINS_9, false);
    stub_exint_set_flag(EXINT_LINE_9);
    EXINT9_5_IRQHandler();
    CHECK(stub_exint_pending_flags() == EXINT_LINE_9);
    encoder_read_and_clear(counts);
    CHECK(counts[1] == 0);

    stub_exint_clear_flag(EXINT_LINE_9);
    stub_exint_set_flag(EXINT_LINE_8);
    EXINT9_5_IRQHandler();
    CHECK(stub_exint_pending_flags() == 0U);
    encoder_read_and_clear(counts);
    CHECK(counts[1] == 1);

    stub_gpio_set_input(GPIOA, GPIO_PINS_2, false);
    stub_gpio_set_input(GPIOA, GPIO_PINS_3, false);
    stub_exint_set_flag(EXINT_LINE_2);
    EXINT2_IRQHandler();
    encoder_read_and_clear(counts);
    CHECK(counts[2] == 1);
    return 0;
}

static int test_logical_mapping_and_sign(void)
{
    const uint8_t map[4] = {2U, 1U, 4U, 3U};
    const int8_t signs[4] = {1, -1, -1, 1};
    int32_t logical[4];
    int32_t physical[4] = {5, -3, 2, -4};

    wheel_map_encoder_to_logical(map, signs, physical, logical);
    CHECK(logical[0] == -3); /* FL -> M2 raw -3 * +1 */
    CHECK(logical[1] == -5); /* FR -> M1 raw  5 * -1 */
    CHECK(logical[2] == 4);  /* RL -> M4 raw -4 * -1 */
    CHECK(logical[3] == 2);  /* RR -> M3 raw  2 * +1 */

    stub_motion_reset_all();
    CHECK(encoder_init() == 0);
    encoder_clear_counts();
    test_inject_physical(0U, 5);
    test_inject_physical(1U, -3);
    test_inject_physical(2U, 2);
    test_inject_physical(3U, -4);
    encoder_read_logical(map, signs, logical);
    CHECK(logical[0] == -3);
    CHECK(logical[1] == -5);
    CHECK(logical[2] == 4);
    CHECK(logical[3] == 2);

    test_inject_physical(0U, 1200);
    encoder_read_logical(map, signs, logical);
    CHECK(logical[1] == -1200);
    return 0;
}

int main(void)
{
    if (test_init_config() != 0 ||
        test_count_read_clear_and_critical_section() != 0 ||
        test_flag_isolation() != 0 ||
        test_logical_mapping_and_sign() != 0) {
        return 1;
    }
    printf("test_encoder PASS\n");
    return 0;
}

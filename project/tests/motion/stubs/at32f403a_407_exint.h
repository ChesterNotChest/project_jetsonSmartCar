#ifndef AT32F403A_407_EXINT_MOTION_STUB_H
#define AT32F403A_407_EXINT_MOTION_STUB_H

#include "at32f403a_407.h"

#define EXINT_LINE_0  (1UL << 0)
#define EXINT_LINE_1  (1UL << 1)
#define EXINT_LINE_2  (1UL << 2)
#define EXINT_LINE_8  (1UL << 8)
#define EXINT_LINE_9  (1UL << 9)
#define EXINT_LINE_13 (1UL << 13)
#define EXINT_LINE_14 (1UL << 14)
#define EXINT_LINE_15 (1UL << 15)

typedef enum {
    EXINT_LINE_INTERRUPUT = 0x00,
    EXINT_LINE_EVENT = 0x01,
} exint_line_mode_type;

typedef enum {
    EXINT_TRIGGER_RISING_EDGE = 0x01,
    EXINT_TRIGGER_BOTH_EDGE = 0x02,
    EXINT_TRIGGER_FALLING_EDGE = 0x03,
} exint_polarity_type;

typedef struct {
    confirm_state line_enable;
    exint_line_mode_type line_mode;
    uint32_t line_select;
    exint_polarity_type line_polarity;
} exint_init_type;

typedef struct {
    uint32_t inten;
    uint32_t polcfg1;
    uint32_t polcfg2;
} exint_type;

extern exint_type g_stub_exint;
#define EXINT (&g_stub_exint)

void exint_default_para_init(exint_init_type *exint_struct);
void exint_init(exint_init_type *exint_struct);
void exint_flag_clear(uint32_t exint_line);
flag_status exint_flag_get(uint32_t exint_line);

#endif

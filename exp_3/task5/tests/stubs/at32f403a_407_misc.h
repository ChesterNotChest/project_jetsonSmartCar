#ifndef TEST_AT32F403A_407_MISC_H
#define TEST_AT32F403A_407_MISC_H

#include <stdint.h>

void nvic_irq_enable(int irqn, uint32_t preempt_priority, uint32_t sub_priority);

#endif

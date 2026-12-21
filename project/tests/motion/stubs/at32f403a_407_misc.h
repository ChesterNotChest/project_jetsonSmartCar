#ifndef AT32F403A_407_MISC_MOTION_STUB_H
#define AT32F403A_407_MISC_MOTION_STUB_H

#include "at32f403a_407.h"

#define NVIC_PRIORITY_GROUP_2 ((uint32_t)0x5)

void nvic_irq_enable(IRQn_Type irqn, uint32_t preempt_priority,
                     uint32_t sub_priority);

#endif

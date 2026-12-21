#ifndef LOS_INTERRUPT_MOTION_STUB_H
#define LOS_INTERRUPT_MOTION_STUB_H

#include <stdint.h>

uint32_t LOS_IntLock(void);
void LOS_IntRestore(uint32_t state);

#endif

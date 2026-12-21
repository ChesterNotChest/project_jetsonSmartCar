#ifndef SAMPLING_STUB_LOS_INTERRUPT_H
#define SAMPLING_STUB_LOS_INTERRUPT_H

#include <stdint.h>

uint32_t LOS_IntLock(void);
void LOS_IntRestore(uint32_t state);

#endif

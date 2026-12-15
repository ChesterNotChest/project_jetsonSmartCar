#ifndef LOS_MEMORY_STUB_H
#define LOS_MEMORY_STUB_H

#include <stdint.h>

typedef struct {
    uint32_t totalUsedSize;
    uint32_t totalFreeSize;
    uint32_t maxFreeNodeSize;
    uint32_t usedNodeNum;
    uint32_t freeNodeNum;
} LOS_MEM_POOL_STATUS;

uint32_t LOS_MemInfoGet(void *pool, LOS_MEM_POOL_STATUS *poolStatus);
uint32_t LOS_MemPoolSizeGet(const void *pool);

#endif

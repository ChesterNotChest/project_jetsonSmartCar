#ifndef ROUTE_CAR_FLASH_STORE_H
#define ROUTE_CAR_FLASH_STORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLASH_STORE_PAGE_BYTES 2048U
#define FLASH_STORE_MAX_PAYLOAD 512U
#define FLASH_STORE_BASE 0x0803F000UL
#define FLASH_STORE_END 0x08040000UL

/* Backend addresses are offsets within the two reserved pages. Zero succeeds. */
typedef struct {
    int (*read)(uint32_t offset, void *data, size_t size);
    int (*erase)(uint32_t page);
    int (*program)(uint32_t offset, uint32_t word);
} flash_store_backend_t;

enum { FLASH_STORE_OK = 0, FLASH_STORE_EMPTY = -1,
       FLASH_STORE_INVALID = -2, FLASH_STORE_IO = -3, FLASH_STORE_BUSY = -4 };

void flash_store_init(const flash_store_backend_t *backend);
typedef struct {
    uint32_t schema, length, generation, crc;
    int slot;
    bool valid[2];
} flash_store_info_t;
void flash_store_info(flash_store_info_t *info);
int flash_store_load(void *data, size_t capacity, size_t *length, uint32_t *generation);
/* Caller holds the calibration mutex and keeps motors parked through SAVE. */
int flash_store_save(const void *data, size_t length, bool parked);
/* Target backend; initialized by board startup before loading calibration. */
void flash_store_at32_init(void);
#endif

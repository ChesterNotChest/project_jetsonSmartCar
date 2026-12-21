#include "flash_store.h"
#include "at32f403a_407_flash.h"
#include <string.h>

extern const uint8_t __calibration_start, __calibration_end;

static bool reserved_layout(void)
{
    return (uintptr_t)&__calibration_start == FLASH_STORE_BASE &&
           (uintptr_t)&__calibration_end == FLASH_STORE_END;
}

static int read_reserved(uint32_t offset, void *data, size_t size)
{
    if (!reserved_layout() || offset > FLASH_STORE_PAGE_BYTES * 2U ||
        size > FLASH_STORE_PAGE_BYTES * 2U - offset) return -1;
    memcpy(data, (const void *)(uintptr_t)(FLASH_STORE_BASE + offset), size);
    return 0;
}

static int erase_reserved(uint32_t page)
{
    flash_status_type status;
    if (!reserved_layout() || page > 1U) return -1;
    flash_unlock();
    flash_flag_clear(FLASH_BANK1_PRGMERR_FLAG | FLASH_BANK1_EPPERR_FLAG | FLASH_BANK1_ODF_FLAG);
    status = flash_sector_erase(FLASH_STORE_BASE + page * FLASH_STORE_PAGE_BYTES);
    flash_lock();
    return status == FLASH_OPERATE_DONE ? 0 : -1;
}

static int program_reserved(uint32_t offset, uint32_t word)
{
    flash_status_type status;
    if (!reserved_layout() || (offset & 3U) || offset >= FLASH_STORE_PAGE_BYTES * 2U)
        return -1;
    flash_unlock();
    flash_flag_clear(FLASH_BANK1_PRGMERR_FLAG | FLASH_BANK1_EPPERR_FLAG | FLASH_BANK1_ODF_FLAG);
    status = flash_word_program(FLASH_STORE_BASE + offset, word);
    flash_lock();
    return status == FLASH_OPERATE_DONE ? 0 : -1;
}

void flash_store_at32_init(void)
{
    const flash_store_backend_t io = {read_reserved, erase_reserved, program_reserved};
    flash_store_init(&io);
}

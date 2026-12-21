#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include "platform/flash_store.h"
#include "at32f403a_407_flash.h"

static flash_store_backend_t io;
static int unlocked, calls, fail;
static uint32_t last_address, last_word;
void flash_store_init(const flash_store_backend_t *backend) { io = *backend; }
void flash_unlock(void) { assert(!unlocked); unlocked = 1; }
void flash_lock(void) { assert(unlocked); unlocked = 0; }
void flash_flag_clear(uint32_t flags) { assert(unlocked && flags == 7U); }
flash_status_type flash_sector_erase(uint32_t address)
{
    assert(unlocked); calls++; last_address = address;
    return fail ? FLASH_PROGRAM_ERROR : FLASH_OPERATE_DONE;
}
flash_status_type flash_word_program(uint32_t address, uint32_t word)
{
    assert(unlocked); calls++; last_address = address; last_word = word;
    return fail ? FLASH_PROGRAM_ERROR : FLASH_OPERATE_DONE;
}

int main(void)
{
    uint8_t out[4];
    flash_store_at32_init();
#ifdef BAD_LAYOUT
    assert(io.read(0, out, sizeof(out)) != 0);
    assert(io.erase(0) != 0);
    assert(io.program(0, 0) != 0);
    assert(calls == 0 && !unlocked);
    puts("PASS AT32 backend rejects incorrect linker reservation");
#else
    void *mapped = mmap((void *)FLASH_STORE_BASE, 4096, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(mapped == (void *)FLASH_STORE_BASE);
    memset(mapped, 0xA5, 4096);
    assert(io.read(4092, out, sizeof(out)) == 0 && out[0] == 0xA5);
    assert(io.read(4093, out, sizeof(out)) != 0);
    assert(io.read(UINT32_MAX, out, 1) != 0);
    assert(io.erase(2) != 0 && io.program(4096, 0) != 0);
    assert(io.program(1, 0) != 0 && calls == 0);
    assert(io.erase(0) == 0 && last_address == FLASH_STORE_BASE && !unlocked);
    assert(io.erase(1) == 0 && last_address == FLASH_STORE_BASE + 2048 && !unlocked);
    assert(io.program(4092, 0x12345678) == 0 && !unlocked);
    assert(last_address == FLASH_STORE_END - 4 && last_word == 0x12345678);
    fail = 1;
    assert(io.erase(0) != 0 && !unlocked);
    assert(io.program(0, 0) != 0 && !unlocked);
    assert(munmap(mapped, 4096) == 0);
    puts("PASS AT32 backend bounds, page addresses, alignment and failure relock");
#endif
    return 0;
}

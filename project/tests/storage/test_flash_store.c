#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "platform/flash_store.h"

static unsigned char memory[2 * FLASH_STORE_PAGE_BYTES];
static int writes, erases, fail_at = -1;
static int read_memory(uint32_t offset, void *dest, size_t size)
{
    assert(offset + size <= sizeof(memory));
    memcpy(dest, memory + offset, size);
    return 0;
}
static int erase_memory(uint32_t page)
{
    assert(page < 2);
    if (fail_at == writes++) return -1;
    ++erases;
    memset(memory + page * FLASH_STORE_PAGE_BYTES, 255, FLASH_STORE_PAGE_BYTES);
    return 0;
}
static int program_memory(uint32_t offset, uint32_t word)
{
    uint32_t old;
    assert(offset % 4 == 0 && offset + 4 <= sizeof(memory));
    if (fail_at == writes++) return -1;
    memcpy(&old, memory + offset, 4);
    assert((old & word) == word);
    memcpy(memory + offset, &word, 4);
    return 0;
}
static void install(void)
{
    const flash_store_backend_t backend = {read_memory, erase_memory, program_memory};
    flash_store_init(&backend);
}

int main(void)
{
    const unsigned char a[] = {1,2,3,4,5}, b[] = {9,8,7,6,5,4,3};
    unsigned char loaded[512], backup[sizeof(memory)];
    size_t length = 123;
    uint32_t generation = 0;
    memset(memory, 255, sizeof(memory));
    install();
    assert(flash_store_load(loaded, sizeof(loaded), &length, &generation) == FLASH_STORE_EMPTY);
    assert(length == 123);
    assert(flash_store_save(a, sizeof(a), false) == FLASH_STORE_BUSY);
    assert(writes == 0);
    assert(flash_store_save(a, sizeof(a), true) == 0);
    install(); /* Simulated reset: persistence is in Flash, not process state. */
    assert(flash_store_load(loaded, sizeof(loaded), &length, &generation) == 0);
    assert(length == sizeof(a) && generation == 1 && memcmp(a,loaded,length) == 0);
    int before = writes;
    assert(flash_store_save(a, sizeof(a), true) == 0 && writes == before);
    assert(flash_store_save(NULL,1,true) == FLASH_STORE_INVALID);
    assert(flash_store_save(loaded,513,true) == FLASH_STORE_INVALID);
    assert(flash_store_load(loaded,2,&length,NULL) == FLASH_STORE_INVALID);
    memcpy(backup,memory,sizeof(memory));
    /* Cut power before every erase, header word, data word and commit write. */
    for (int failure = 0; failure < 9; ++failure) {
        memcpy(memory,backup,sizeof(memory));
        writes = 0; fail_at = failure;
        assert(flash_store_save(b,sizeof(b),true) == FLASH_STORE_IO);
        fail_at = -1; install();
        assert(flash_store_load(loaded,sizeof(loaded),&length,&generation) == 0);
        assert(generation == 1 && length == sizeof(a) && memcmp(a,loaded,length) == 0);
    }
    memcpy(memory,backup,sizeof(memory)); writes = 0;
    assert(flash_store_save(b,sizeof(b),true) == 0);
    assert(flash_store_load(loaded,sizeof(loaded),&length,&generation) == 0);
    assert(generation == 2 && length == sizeof(b) && memcmp(b,loaded,length) == 0);
    memory[FLASH_STORE_PAGE_BYTES+24] ^= 1; /* Corrupt newest payload. */
    assert(flash_store_load(loaded,sizeof(loaded),&length,&generation) == 0 && generation == 1);
    memory[24] ^= 1; /* Both slots corrupt: fail closed, retain caller output. */
    assert(flash_store_load(loaded,sizeof(loaded),&length,&generation) == FLASH_STORE_IO);
    printf("PASS storage: two slots, reboot, CRC corruption, idempotent save, bounds, motor guard, 9 interrupted writes\n");
    return 0;
}

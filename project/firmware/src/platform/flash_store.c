#include "flash_store.h"
#include <string.h>

#define STORE_MAGIC 0x52434346UL
#define STORE_COMMIT 0xC011CA1BUL
typedef struct {
    uint32_t magic, schema, length, generation, crc, commit;
} store_header_t;
_Static_assert(sizeof(store_header_t) == 24, "Flash header layout");
static flash_store_backend_t s_io;

static uint32_t crc_byte(uint32_t crc, uint8_t value)
{
    crc ^= value;
    for (unsigned bit = 0; bit < 8; ++bit)
        crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320UL : 0U);
    return crc;
}

static uint32_t header_crc(const store_header_t *header)
{
    uint32_t crc = UINT32_MAX;
    const uint8_t *bytes = (const uint8_t *)header;
    for (size_t i = 0; i < offsetof(store_header_t, crc); ++i)
        crc = crc_byte(crc, bytes[i]);
    return crc;
}

static bool valid_slot(unsigned slot, store_header_t *header)
{
    uint32_t base = slot * FLASH_STORE_PAGE_BYTES;
    uint32_t crc;
    uint8_t block[32];
    if (!s_io.read || s_io.read(base, header, sizeof(*header)) != 0)
        return false;
    if (header->magic != STORE_MAGIC || header->schema != 1 ||
        header->commit != STORE_COMMIT || header->length == 0 ||
        header->length > FLASH_STORE_MAX_PAYLOAD)
        return false;
    crc = header_crc(header);
    for (uint32_t i = 0; i < header->length;) {
        size_t n = header->length - i;
        if (n > sizeof(block)) n = sizeof(block);
        if (s_io.read(base + sizeof(*header) + i, block, n) != 0) return false;
        for (size_t j = 0; j < n; ++j) crc = crc_byte(crc, block[j]);
        i += (uint32_t)n;
    }
    return (crc ^ UINT32_MAX) == header->crc;
}

static int newest(store_header_t *header)
{
    store_header_t a, b;
    bool good_a = valid_slot(0, &a), good_b = valid_slot(1, &b);
    if (!good_a && !good_b) return -1;
    if (good_b && (!good_a || (int32_t)(b.generation - a.generation) > 0)) {
        *header = b;
        return 1;
    }
    *header = a;
    return 0;
}

static int empty_or_corrupt(void)
{
    uint8_t bytes[32];
    for (uint32_t offset = 0; offset < 2U * FLASH_STORE_PAGE_BYTES; offset += sizeof(bytes)) {
        if (!s_io.read || s_io.read(offset, bytes, sizeof(bytes)) != 0)
            return FLASH_STORE_IO;
        for (size_t i = 0; i < sizeof(bytes); ++i)
            if (bytes[i] != 0xFFU) return FLASH_STORE_IO;
    }
    return FLASH_STORE_EMPTY;
}

void flash_store_init(const flash_store_backend_t *backend)
{
    memset(&s_io, 0, sizeof(s_io));
    if (backend) s_io = *backend;
}

int flash_store_load(void *data, size_t capacity, size_t *length, uint32_t *generation)
{
    store_header_t header;
    int slot;
    if (!data || !length) return FLASH_STORE_INVALID;
    slot = newest(&header);
    if (slot < 0) return empty_or_corrupt();
    if (header.length > capacity) return FLASH_STORE_INVALID;
    if (s_io.read((uint32_t)slot * FLASH_STORE_PAGE_BYTES + sizeof(header),
                  data, header.length) != 0) return FLASH_STORE_IO;
    *length = header.length;
    if (generation) *generation = header.generation;
    return FLASH_STORE_OK;
}

void flash_store_info(flash_store_info_t *info)
{
    store_header_t header, checked;
    if (!info) return;
    memset(info, 0, sizeof(*info));
    info->schema = 1;
    info->slot = newest(&header);
    info->valid[0] = valid_slot(0, &checked);
    info->valid[1] = valid_slot(1, &checked);
    if (info->slot >= 0) {
        info->length = header.length;
        info->generation = header.generation;
        info->crc = header.crc;
    }
}

int flash_store_save(const void *data, size_t length, bool parked)
{
    store_header_t old, header = {STORE_MAGIC, 1, 0, 0, 0, UINT32_MAX};
    const uint8_t *bytes = data;
    uint8_t block[32];
    uint32_t base, crc;
    int current;
    unsigned target;
    if (!parked) return FLASH_STORE_BUSY;
    if (!data || length == 0 || length > FLASH_STORE_MAX_PAYLOAD ||
        !s_io.read || !s_io.erase || !s_io.program) return FLASH_STORE_INVALID;
    current = newest(&old);
    if (current >= 0 && old.length == length) {
        bool identical = true;
        for (size_t offset = 0; offset < length && identical;) {
            size_t n = length - offset;
            if (n > sizeof(block)) n = sizeof(block);
            if (s_io.read((uint32_t)current * FLASH_STORE_PAGE_BYTES + sizeof(old) +
                          (uint32_t)offset, block, n) != 0) return FLASH_STORE_IO;
            identical = memcmp(block, bytes + offset, n) == 0;
            offset += n;
        }
        if (identical) return FLASH_STORE_OK;
    }
    target = current == 0 ? 1U : 0U;
    base = target * FLASH_STORE_PAGE_BYTES;
    header.length = (uint32_t)length;
    header.generation = current < 0 ? 1U : old.generation + 1U;
    crc = header_crc(&header);
    for (size_t i = 0; i < length; ++i) crc = crc_byte(crc, bytes[i]);
    header.crc = crc ^ UINT32_MAX;
    if (s_io.erase(target) != 0) return FLASH_STORE_IO;
    for (uint32_t offset = 0; offset < offsetof(store_header_t, commit); offset += 4) {
        uint32_t word;
        memcpy(&word, (const uint8_t *)&header + offset, 4);
        if (s_io.program(base + offset, word) != 0) return FLASH_STORE_IO;
    }
    for (size_t offset = 0; offset < length; offset += 4) {
        uint32_t word = UINT32_MAX;
        size_t n = length - offset;
        if (n > 4) n = 4;
        memcpy(&word, bytes + offset, n);
        if (s_io.program(base + sizeof(header) + (uint32_t)offset, word) != 0)
            return FLASH_STORE_IO;
    }
    /* Verify header and payload before committing the replacement page. */
    store_header_t verified;
    if (s_io.read(base, &verified, sizeof(verified)) != 0 ||
        memcmp(&verified, &header, sizeof(header)) != 0) return FLASH_STORE_IO;
    for (size_t offset = 0; offset < length;) {
        size_t n = length - offset;
        if (n > sizeof(block)) n = sizeof(block);
        if (s_io.read(base + sizeof(header) + (uint32_t)offset, block, n) != 0 ||
            memcmp(block, bytes + offset, n) != 0) return FLASH_STORE_IO;
        offset += n;
    }
    /* The old slot stays committed until the replacement is complete. */
    if (s_io.program(base + offsetof(store_header_t, commit), STORE_COMMIT) != 0)
        return FLASH_STORE_IO;
    return valid_slot(target, &header) ? FLASH_STORE_OK : FLASH_STORE_IO;
}

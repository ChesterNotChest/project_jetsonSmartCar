#ifndef HOST_AT32_FLASH_H
#define HOST_AT32_FLASH_H
#include <stdint.h>
typedef enum { FLASH_OPERATE_DONE = 0, FLASH_PROGRAM_ERROR = 1 } flash_status_type;
#define FLASH_BANK1_PRGMERR_FLAG 1U
#define FLASH_BANK1_EPPERR_FLAG 2U
#define FLASH_BANK1_ODF_FLAG 4U
void flash_unlock(void);
void flash_lock(void);
void flash_flag_clear(uint32_t flags);
flash_status_type flash_sector_erase(uint32_t address);
flash_status_type flash_word_program(uint32_t address, uint32_t word);
#endif

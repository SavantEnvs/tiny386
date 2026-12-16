#ifndef TINY386_FUZZ_HAL_H
#define TINY386_FUZZ_HAL_H
#include <stddef.h>
#include <stdint.h>
#include "pc.h"
void fuzz_reset(void);
const char *fuzz_tmpdir(void);
extern uint32_t fuzz_ticks;
extern int fuzz_persistent;
extern const uint8_t *fuzz_rom;
extern size_t fuzz_rom_len;
#endif

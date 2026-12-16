/* Platform HAL for the fuzz harnesses (what main.c provides for the headless build),
 * plus the per-input allocation arena declared in fuzz_alloc.h. Not force-included. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fuzz_hal.h"

struct hdr { struct hdr *prev, *next; size_t n; size_t pad; };
static struct hdr arena = { &arena, &arena, 0, 0 };
#define MAX_FILES 16
static FILE *files[MAX_FILES];

void *fuzz_malloc(size_t n)
{
	struct hdr *h = malloc(sizeof(*h) + n);
	if (!h)
		return NULL;
	h->n = n;
	h->next = arena.next; h->prev = &arena;
	arena.next->prev = h; arena.next = h;
	return h + 1;
}

void fuzz_free(void *p)
{
	if (!p)
		return;
	struct hdr *h = (struct hdr *) p - 1;
	h->prev->next = h->next; h->next->prev = h->prev;
	free(h);
}

FILE *fuzz_fopen(const char *path, const char *mode)
{
	FILE *f = fopen(path, mode);
	if (f) {
		for (int i = 0; i < MAX_FILES; i++)
			if (!files[i]) { files[i] = f; break; }
	}
	return f;
}

int fuzz_fclose(FILE *f)
{
	for (int i = 0; i < MAX_FILES; i++)
		if (files[i] == f) files[i] = NULL;
	return fclose(f);
}

void fuzz_reset(void)
{
	while (arena.next != &arena)
		fuzz_free(arena.next + 1);
	for (int i = 0; i < MAX_FILES; i++)
		if (files[i]) { fclose(files[i]); files[i] = NULL; }
	fuzz_ticks = 0;
}

/* Deterministic clock: advances a fixed step per call so the PIT, CMOS and VGA
 * retrace see time move, independent of host speed. */
uint32_t fuzz_ticks;
uint32_t get_uticks()
{
	fuzz_ticks += 997;
	return fuzz_ticks;
}

/* While the CPU runs (fuzz_persistent=1), bigmalloc() hands out process-lifetime
 * memory: fast/fast_pd.h allocates its pre-decode tables on first use and keeps them
 * for every later CPU (it empties them when the CPU or RAM changes), as upstream does. */
int fuzz_persistent;
void *bigmalloc(size_t size)
{
	return fuzz_persistent ? malloc(size) : fuzz_malloc(size);
}

/* ROM images come from the fuzz input instead of files (see fuzz_pc.c). */
const uint8_t *fuzz_rom;
size_t fuzz_rom_len;

int load_rom(void *phys_mem, const char *file, uword addr, int backward)
{
	(void) file;
	size_t len = fuzz_rom_len;
	if (backward)
		memcpy((char *) phys_mem + addr - len, fuzz_rom, len);
	else
		memcpy((char *) phys_mem + addr, fuzz_rom, len);
	return (int) len;
}

const char *fuzz_tmpdir(void)
{
	const char *t = getenv("TMPDIR");
	return (t && *t) ? t : "/tmp";
}

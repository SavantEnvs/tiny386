/* Force-included (-include) into every emulator object of the fuzz build.
 * tiny386 has no teardown (no pc_free): the device models malloc their state and
 * block_device_init() fopen()s the disk image, and nothing is ever released.  Routing
 * those calls through a tracked arena lets each harness release everything an input
 * created (fuzz_reset), so every input starts from a freshly built machine and memory
 * does not grow across iterations.  ASan still sees every allocation (the arena sits
 * on top of the real malloc). */
#ifndef TINY386_FUZZ_ALLOC_H
#define TINY386_FUZZ_ALLOC_H
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
void *fuzz_malloc(size_t n);
void fuzz_free(void *p);
FILE *fuzz_fopen(const char *path, const char *mode);
int fuzz_fclose(FILE *f);
#define malloc(n) fuzz_malloc(n)
#define free(p) fuzz_free(p)
#define fopen(a, b) fuzz_fopen(a, b)
#define fclose(f) fuzz_fclose(f)
#endif

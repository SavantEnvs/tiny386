/* Whole-machine harness: the fuzz input becomes guest code, run on the emulated PC.
 *
 * Default build: the input IS the BIOS ROM image. load_bios_and_reset() places it
 * top-down below 1 MiB exactly as the headless front end loads bios.bin, and the CPU
 * starts at the reset vector f000:fff0. Built three times, once per compile-time CPU
 * core (i386.c, amd64.c with COMP32, fast/fast.c with pre-decoding).
 *
 * -DFUZZ_PORTS: the input is a list of 4-byte port-I/O operations, assembled into a
 * real-mode program (in/out of 8/16/32 bits, rep insw/outsw) that becomes the ROM, with
 * a hard disk, a CD and a floppy image attached so IDE/ATAPI/emulink are live. This
 * drives the device models through the same pc.c port dispatch a guest uses.
 *
 * Every input builds a fresh machine (pc_new) and runs a bounded number of
 * pc_step() slices; fuzz_reset() frees all of it afterwards. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "fuzz_hal.h"

#define ROM_SIZE 0x10000      /* ROM window f000:0000-f000:ffff */
#define MAX_ROM  0x100000     /* load_rom() writes below 1 MiB: larger cannot fit */
#ifndef FUZZ_STEPS
#define FUZZ_STEPS 4
#endif

static void redraw(void *o, int x, int y, int w, int h)
{
	(void) o; (void) x; (void) y; (void) w; (void) h;
}

#ifdef FUZZ_PORTS
static uint8_t rom[ROM_SIZE];
static char hd_path[512], cd_path[512], fd_path[512];

static void write_image(const char *path, size_t len, uint8_t seed)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		abort();
	for (size_t i = 0; i < len; i++)
		fputc((uint8_t)(i * 31 + seed + (i >> 9)), f);
	fclose(f);
}

static size_t assemble(const uint8_t *data, size_t size)
{
	size_t p = 0;
	const size_t lim = ROM_SIZE - 0x40;
	rom[p++] = 0xfa;                                  /* cli */
	rom[p++] = 0x31; rom[p++] = 0xc0;                 /* xor ax,ax */
	rom[p++] = 0x8e; rom[p++] = 0xc0;                 /* mov es,ax */
	rom[p++] = 0x8e; rom[p++] = 0xd8;                 /* mov ds,ax */
	rom[p++] = 0x8e; rom[p++] = 0xd0;                 /* mov ss,ax */
	rom[p++] = 0xbc; rom[p++] = 0x00; rom[p++] = 0x7c; /* mov sp,7c00 */
	for (size_t i = 0; i + 4 <= size && p < lim - 24; i += 4) {
		uint8_t k = data[i], lo = data[i + 1], hi = data[i + 2], v = data[i + 3];
		rom[p++] = 0xba; rom[p++] = lo; rom[p++] = hi; /* mov dx,port */
		switch (k & 7) {
		case 0: rom[p++] = 0xb0; rom[p++] = v; rom[p++] = 0xee; break;       /* out dx,al */
		case 1: rom[p++] = 0xec; break;                                     /* in al,dx */
		case 2: rom[p++] = 0xb8; rom[p++] = v; rom[p++] = k; rom[p++] = 0xef; break; /* out dx,ax */
		case 3: rom[p++] = 0xed; break;                                     /* in ax,dx */
		case 4: rom[p++] = 0x66; rom[p++] = 0xb8; rom[p++] = v; rom[p++] = k;
			rom[p++] = lo; rom[p++] = hi; rom[p++] = 0x66; rom[p++] = 0xef; break; /* out dx,eax */
		case 5: rom[p++] = 0x66; rom[p++] = 0xed; break;                     /* in eax,dx */
		case 6: rom[p++] = 0xb9; rom[p++] = v; rom[p++] = 0;                 /* mov cx,v */
			rom[p++] = 0xbf; rom[p++] = 0x00; rom[p++] = 0x10;           /* mov di,1000 */
			rom[p++] = 0xf3; rom[p++] = 0x6d; break;                     /* rep insw */
		case 7: rom[p++] = 0xb9; rom[p++] = v; rom[p++] = 0;                 /* mov cx,v */
			rom[p++] = 0xbe; rom[p++] = 0x00; rom[p++] = 0x10;           /* mov si,1000 */
			rom[p++] = 0xf3; rom[p++] = 0x6f; break;                     /* rep outsw */
		}
	}
	rom[p++] = 0xf4;                                  /* hlt */
	rom[p++] = 0xeb; rom[p++] = 0xfd;                 /* jmp $-1 */
	/* reset vector: jmp far f000:0000 */
	rom[0xfff0] = 0xea; rom[0xfff1] = 0; rom[0xfff2] = 0; rom[0xfff3] = 0; rom[0xfff4] = 0xf0;
	return p;
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void) argc; (void) argv;
	pid_t pid = getpid();
	snprintf(hd_path, sizeof(hd_path), "%s/tiny386-fuzz-%d-hd.img", fuzz_tmpdir(), (int) pid);
	snprintf(cd_path, sizeof(cd_path), "%s/tiny386-fuzz-%d-cd.iso", fuzz_tmpdir(), (int) pid);
	snprintf(fd_path, sizeof(fd_path), "%s/tiny386-fuzz-%d-fd.img", fuzz_tmpdir(), (int) pid);
	return 0;
}
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
#ifdef FUZZ_PORTS
	if (size > 4 * 4096)
		return -1;
	memset(rom, 0, sizeof(rom));
	assemble(data, size);
	fuzz_rom = rom;
	fuzz_rom_len = ROM_SIZE;
	/* rewritten every input: the guest can write to the hard disk image */
	write_image(hd_path, 64 * 1024, 1);
	write_image(cd_path, 64 * 2048, 2);
	write_image(fd_path, 1474560 / 8, 3);
#else
	if (size == 0 || size > MAX_ROM)
		return -1;
	fuzz_rom = data;
	fuzz_rom_len = size;
#endif

	PCConfig conf;
	memset(&conf, 0, sizeof(conf));
	conf.mem_size = 8 * 1024 * 1024;
	conf.vga_mem_size = 256 * 1024;
	conf.width = 720;
	conf.height = 480;
	conf.cpu_gen = 6;
	conf.fpu = 1;
	conf.fill_cmos = 1;
	conf.bios = "bios.bin";      /* routed to load_rom(): the fuzz input */
	conf.vga_bios = "";          /* empty: not loaded */
#ifdef FUZZ_PORTS
	conf.disks[0] = hd_path;
	conf.disks[1] = cd_path; conf.iscd[1] = 1;
	conf.fdd[0] = fd_path;
#endif

	uint8_t *fb = bigmalloc(conf.width * conf.height * 4);
	PC *pc = pc_new(redraw, NULL, fb, &conf);
	load_bios_and_reset(pc);
	pc->boot_start_time = get_uticks();
	static uint8_t audio[2048 * 2];
	fuzz_persistent = 1;
	for (int i = 0; i < FUZZ_STEPS && pc->shutdown_state != 8; i++) {
		pc_step(pc);
		mixer_callback(pc, audio, 1024);
	}
	fuzz_persistent = 0;
	vga_refresh(pc->vga, redraw, NULL, 1);
	/* fmopl.c keeps process-wide statics (TL/SIN/AMS/VIB tables allocated on the first
	 * OPLCreate, guarded by num_lock; cur_chip and the per-chip S_CH/SLOT* caches).
	 * Upstream's own teardown releases them (OPLDestroy -> OPL_UnLockTable: num_lock=0,
	 * cur_chip=NULL, tables freed), so the next input's OPLCreate builds them afresh
	 * instead of pointing into memory fuzz_reset() is about to free. */
	adlib_free(pc->adlib);
	pc->adlib = NULL;
	fuzz_reset();
	return 0;
}

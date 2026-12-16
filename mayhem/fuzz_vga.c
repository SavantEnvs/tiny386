/* VGA/VBE device harness, through vga.h's public interface (the calls pc.c makes
 * for guest port and memory accesses). Input: a list of 7-byte operations
 *   [kind][addr lo][addr hi][val b0..b3]
 * kind selects a VGA register port write/read (0x3b0-0x3df), a VBE index/data
 * write/read (ports 0x1ce/0x1cf), a write/read in the legacy 0xa0000 window, a
 * string write, or a refresh. A full refresh always runs at the end, which is where
 * the scanout code (vga_graphic_refresh and the text renderer) reads VGA memory. */
#include <stdint.h>
#include <string.h>
#include "fuzz_hal.h"

#define VGA_RAM (256 * 1024)
#define FB_W 720
#define FB_H 480

static void redraw(void *o, int x, int y, int w, int h)
{
	(void) o; (void) x; (void) y; (void) w; (void) h;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (size > 7 * 8192)
		return -1;
	char *vram = bigmalloc(VGA_RAM);
	memset(vram, 0, VGA_RAM);
	uint8_t *fb = bigmalloc(FB_W * FB_H * 4);
	VGAState *s = vga_init(vram, VGA_RAM, fb, FB_W, FB_H);
	vga_set_force_8dm(s, size & 1);
	for (size_t i = 0; i + 7 <= size; i += 7) {
		uint8_t k = data[i];
		uint32_t a = data[i + 1] | (data[i + 2] << 8);
		uint32_t v = data[i + 3] | (data[i + 4] << 8) |
			((uint32_t) data[i + 5] << 16) | ((uint32_t) data[i + 6] << 24);
		switch (k % 11) {
		case 0: vga_ioport_write(s, 0x3b0 + a % 0x30, v & 0xff); break;
		case 1: vga_ioport_read(s, 0x3b0 + a % 0x30); break;
		case 2: vbe_write(s, 0, a & 0xffff); vbe_write(s, 1, v & 0xffff); break;
		case 3: vbe_write(s, 0, a & 0xffff); vbe_read(s, 1); break;
		case 4: vga_mem_write(s, a % 0x20000, v & 0xff); break;
		case 5: vga_mem_read(s, a % 0x20000); break;
		case 6: vga_mem_write16(s, a % 0x20000, v & 0xffff); break;
		case 7: vga_mem_write32(s, a % 0x20000, v); break;
		case 8: {
			uint8_t buf[256];
			int len = (v & 0xff) + 1;
			memset(buf, (v >> 8) & 0xff, sizeof(buf));
			vga_mem_write_string(s, a % 0x20000, buf, len);
			break;
		}
		case 9: vga_refresh(s, redraw, NULL, v & 1); break;
		case 10: vga_step(s); break;
		}
	}
	vga_refresh(s, redraw, NULL, 1);
	fuzz_reset();
	return 0;
}

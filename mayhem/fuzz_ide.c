/* Disk/CD image harness (ide.h public interface). The input is
 *   [nops][nops x 4-byte command ops][disk image bytes...]
 * The image is written to a scratch file and attached twice, as an ATA hard disk
 * (drive 0, ide_attach: plain image or the ide_magic header with CHS geometry) and
 * as an ATAPI CD (drive 1, ide_attach_cd: plain or CISO compressed, this build has
 * IDE_ENABLE_CISO). The ops then drive the controller the way a guest does through
 * ports 0x1f0-0x1f7/0x3f6: register writes/reads, commands (IDENTIFY, READ/WRITE
 * SECTORS, PACKET with ATAPI READ/TOC...) and data-port transfers that pull sectors
 * out of the image. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "fuzz_hal.h"

static char img_path[512];

static void set_irq(void *pic, int irq, int level)
{
	(void) pic; (void) irq; (void) level;
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
	(void) argc; (void) argv;
	snprintf(img_path, sizeof(img_path), "%s/tiny386-fuzz-%d-ide.img", fuzz_tmpdir(), (int) getpid());
	return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (size < 1 || size > 4 * 1024 * 1024)
		return -1;
	size_t nops = data[0];
	if (1 + nops * 4 > size)
		return -1;
	const uint8_t *ops = data + 1;
	const uint8_t *img = ops + nops * 4;
	size_t img_len = size - 1 - nops * 4;

	FILE *f = fopen(img_path, "wb");
	if (!f)
		abort();
	if (img_len)
		fwrite(img, 1, img_len, f);
	fclose(f);

	IDEIFState *s = ide_allocate(14, NULL, set_irq);
	ide_attach(s, 0, img_path);
	ide_attach_cd(s, 1, img_path);
	uint8_t buf[4096];
	for (size_t i = 0; i < nops; i++) {
		uint8_t k = ops[i * 4], reg = ops[i * 4 + 1], lo = ops[i * 4 + 2], hi = ops[i * 4 + 3];
		switch (k % 8) {
		case 0: ide_ioport_write(s, reg % 8, lo); break;
		case 1: ide_ioport_read(s, reg % 8); break;
		case 2: ide_cmd_write(s, lo); break;
		case 3: for (int j = 0; j <= reg % 16; j++) ide_data_writew(s, lo | (hi << 8)); break;
		case 4: for (int j = 0; j < 1 + lo + (hi & 1) * 256; j++) ide_data_readw(s); break;
		case 5: ide_status_read(s); break;
		case 6: ide_data_read_string(s, buf, 2, 1 + lo % 2048 / 1); break;
		case 7: memset(buf, hi, sizeof(buf)); ide_data_write_string(s, buf, 2, 1 + lo); break;
		}
	}
	fuzz_reset();
	return 0;
}

/* Config-file harness: the .ini the CLI front end reads first (main.c calls
 * ini_parse(argv1, parse_conf_ini, &conf)). Exercises inih (ini.c) and pc.c's
 * parse_conf_ini/parse_mem_size through ini_parse_string, the in-memory form of the
 * same parser. The resulting PCConfig is not handed to pc_new(): that would open the
 * host paths the config names. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "fuzz_hal.h"

static void drop(const char *p) { free((void *) p); }

/* parse_conf_ini strdup()s every string value; a key given twice overwrites the
 * earlier copy. Free the overwritten one so memory stays flat across iterations. */
#define NSTR 13
static const char **fields(PCConfig *c, const char **out[NSTR])
{
	const char **f[NSTR] = { &c->linuxstart, &c->kernel, &c->initrd, &c->cmdline,
		&c->bios, &c->vga_bios, &c->cpuid_vendor, &c->disks[0], &c->disks[1],
		&c->disks[2], &c->disks[3], &c->fdd[0], &c->fdd[1] };
	memcpy(out, f, sizeof(f));
	return NULL;
}

static int handler(void *user, const char *section, const char *name, const char *value)
{
	const char **f[NSTR], *before[NSTR];
	fields(user, f);
	for (int i = 0; i < NSTR; i++) before[i] = *f[i];
	int r = parse_conf_ini(user, section, name, value);
	for (int i = 0; i < NSTR; i++)
		if (*f[i] != before[i]) drop(before[i]);
	return r;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char *buf = malloc(size + 1);
	memcpy(buf, data, size);
	buf[size] = 0;
	PCConfig conf;
	memset(&conf, 0, sizeof(conf));
	ini_parse_string(buf, handler, &conf);
	drop(conf.linuxstart); drop(conf.kernel); drop(conf.initrd); drop(conf.cmdline);
	drop(conf.bios); drop(conf.vga_bios); drop(conf.cpuid_vendor);
	for (int i = 0; i < 4; i++) drop(conf.disks[i]);
	for (int i = 0; i < 2; i++) drop(conf.fdd[i]);
	free(buf);
	fuzz_reset();
	return 0;
}

#ifdef NRIO_AUTOBOOT
#include "autoboot.h"

#include <nds.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "nds_loader_arm9.h"

static uint32_t word(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
	       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool section_present(const uint8_t *p, uint32_t size)
{
	uint32_t offset = word(p), length = word(p + 12);
	return offset >= 0x200 && offset <= size && length && length <= size - offset;
}

static bool is_candidate(const char *path)
{
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0x200 ||
	    (uintmax_t)st.st_size > UINT32_MAX)
		return false;

	uint8_t header[0x40];
	FILE *rom = fopen(path, "rb");
	if (!rom) return false;
	bool read = fread(header, 1, sizeof(header), rom) == sizeof(header);
	fclose(rom);

	// A renamed forwarder must not chainload itself.
	return read && memcmp(header + 0x0c, "NRAB", 4) &&
	       section_present(header + 0x20, st.st_size) &&
	       section_present(header + 0x30, st.st_size);
}

static void try_boot(const char *path)
{
	if (is_candidate(path)) {
		const char *args[] = {path};
		runNdsFile(path, 1, args);
	}
}

void nrio_autoboot_launch(bool skip_boot)
{
	if (!skip_boot)
		try_boot("fat:/boot.nds");
	try_boot("fat:/xmenu.dat");
}
#endif

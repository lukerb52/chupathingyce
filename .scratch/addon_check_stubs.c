/*
MAP_VALIDATE.C

The tag validator (port/common/content/game/tag_validate.c) run alone on map files,
as the game runs it when a map loads: each map's tag data is read (and
inflated) to where the game reads it, its tags checked, then each of its
structure bsps where it loads. Prints every correction and refusal, then a
line for each map:
	<map>: <corrections> corrections
	<map>: refused
and exits 1 if any map was refused (or, with --strict, corrected: the retail
maps need no correction, which tools/test_linux_port.py checks).

Built by ninja linux as build/linux/map_validate, with the platform layer's
POSIX flags (it calls the validator's few functions, whose arguments are
pointers and longs alike in both ABIs).

With --fuzz, each map is instead checked iterations times with a few of its
words changed at random (from --seed on): the validator must never crash or
hang, and a map it lets through must be clean when checked again.

With --log, each run that was corrected is written to a file as the map's
name, the seed and the changed words (offset:value in the inflated file).

usage: map_validate [--strict] [--quiet] [--fuzz iterations [--seed n] [--log file]] map.map...
*/

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>

#include "zlib_prefixed.h"

/* ---------- constants */

enum
{
	/* where the game reads a map's tags, and how many bytes there are room
	for (physical_memory_map.c, physical_memory_map.h): the Xbox's 22 MB, or
	the most a released build's maps use, the Japanese release's
	(map_tag_cache_size) */
	TAG_CACHE_BASE_ADDRESS = 0x803A6000,
	TAG_CACHE_SIZE = 0x1600000,
	TAG_CACHE_MAXIMUM_SIZE = 0x1648000,
	/* (and the Asia release's, 01.12.09.0135: the most this tool maps) */
	TAG_CACHE_ASIA_SIZE = 0x167D000,

	CACHE_FILE_HEADER_SIZE = 0x800,
	CACHE_FILE_HEADER_SIGNATURE = 'head',
	CACHE_FILE_FOOTER_SIGNATURE = 'foot',
	SCENARIO_GROUP_TAG = 'scnr',
	/* what the game rounds a read up to (cache_files.c) */
	CACHE_FILE_SECTOR_SIZE = 512,
	/* the scenario's structure bsps block (scenario_definitions.h) */
	SCENARIO_STRUCTURE_BSPS_OFFSET = 0x5A4,
	MAXIMUM_STRUCTURE_BSPS_PER_SCENARIO = 32,
};

/* ---------- structures */

struct cache_file_header
{
	unsigned long header_signature;
	long version;
	long file_length;
	unsigned long reserved0C;
	long tag_data_offset;
	long tag_data_size;
	unsigned char reserved18[8];
	char name[0x20];
	char build[0x20];
	unsigned char reserved60[0x79C];
	unsigned long footer_signature;
};

struct tag_instance
{
	unsigned long group_tag;
	unsigned long parent_group_tags[2];
	long tag_index;
	char *name;
	void *base_address;
	unsigned long unused[2];
};

struct tag_header
{
	struct tag_instance *instances;
	long scenario_tag_index;
	unsigned long checksum;
	long tag_count;
};

struct tag_block
{
	long count;
	void *address;
	void *definition;
};

struct scenario_structure_bsp_reference
{
	long file_offset;
	long file_size;
	void *base_address;
	unsigned char unused[4];
	unsigned long group_tag;
	char *name;
	long name_length;
	long tag_index;
};

typedef char verify_cache_file_header_size[sizeof(struct cache_file_header) == CACHE_FILE_HEADER_SIZE ? 1 : -1];
typedef char verify_scenario_structure_bsp_reference_size[
	sizeof(struct scenario_structure_bsp_reference) == 0x20 ? 1 : -1];

/* ---------- the validator's (port/common/content/game/tag_validate.c) */

unsigned char tag_validate_tags_in(void *tag_header, long tag_data_size, unsigned long tag_cache_size,
	long file_length, char const *map_name);
unsigned char tag_validate_structure_bsp(long tag_index, void *base, long size);
long tag_validate_corrections(void);
unsigned char tag_validate_claimed(void const *address);

/* the tag cache a map's build is linked for, as the game has it
(cache_files.c, cache_files_build_tag_cache_size): the Japanese release's
01.03.14.0009 is 288 KB larger, the Asia release's 01.12.09.0135 500 KB
larger, every other build the Xbox's */
static unsigned long map_tag_cache_size(struct cache_file_header const *header)
{
	static char const japanese[] = "01.03.14.0009";
	static char const asia[] = "01.12.09.0135";

	/* (the build field need not end: compared to the name's end) */
	if (!memcmp(header->build, japanese, sizeof(japanese)))
		return TAG_CACHE_MAXIMUM_SIZE;
	if (!memcmp(header->build, asia, sizeof(asia)))
		return TAG_CACHE_ASIA_SIZE;
	return TAG_CACHE_SIZE;
}

static int quiet;
/* (fuzzing: each bsp is checked twice, and whether a second check of one
found more to correct) */
static int recheck;
static int recheck_failed;
static unsigned long fuzz_seed;

void tag_validate_report(char const *message)
{
	if (!quiet)
		printf("%s\n", message);
}

/* (the game's printf family, which the validator calls by these names:
port/linux/include/stdio.h) */
int halo_linux_vsnprintf(char *buffer, size_t count, char const *format, va_list arguments)
{
	return vsnprintf(buffer, count, format, arguments);
}

int halo_linux_snprintf(char *buffer, size_t count, char const *format, ...)
{
	va_list arguments;
	int result;

	va_start(arguments, format);
	result = vsnprintf(buffer, count, format, arguments);
	va_end(arguments);
	return result;
}

#ifdef HALO_WINDOW_REBASE
/* (the window's base, which the game's address inlines read under
configure.py --window-rebase: source/cseries/xbox_address.h. The validator
maps no window, so the data is where it is linked) */
unsigned long platform_contiguous_base = 0x80000000UL;
#endif

/* (the game's string functions, which its units call by these names:
cseries.h) */
void *csmemset(void *buffer, long c, unsigned long size)
{
	return memset(buffer, (int)c, size);
}

void *csmemcpy(void *destination, void const *source, unsigned long size)
{
	return memcpy(destination, source, size);
}

unsigned long csstrlen(char const *s)
{
	return strlen(s);
}

char *csstrcat(char *s1, char const *s2)
{
	return strcat(s1, s2);
}

long csstrcmp(char const *s1, char const *s2)
{
	return strcmp(s1, s2);
}

/* (the game's allocator, which malloc and free become in its units:
cseries.h. tag_validate.c's room for Forge's check of another map's tags
takes it: an optimized build drops that code here, a debug build links it) */
void *debug_malloc(unsigned int size, unsigned char clear, char const *file, long line)
{
	(void)file;
	(void)line;
	return clear ? calloc(1, size) : malloc(size);
}

void debug_free(void *pointer, char const *file, long line)
{
	(void)file;
	(void)line;
	free(pointer);
}

#ifdef HALO_HALO2
/* (Halo 2 mode's tag cache size, physical_memory_map.h: the validator checks
maps as the game does with no mode on) */
unsigned long halo2_mode_tag_cache_size(unsigned long halo_size)
{
	return halo_size;
}

/* (nor any of Halo 2 mode's pixels above the file's length,
port/linux/game/halo2_mode.c: none with no mode on) */
unsigned char halo2_mode_pixels_range_contains(long offset, long size)
{
	(void)offset;
	(void)size;
	return 0;
}
#endif

/* (the modes' hooks, port/common/content/game/map_kind.c: the validator alone never
runs a mode, Stubbs mode with its animation data block among them, so none
is on and none owns data) */
unsigned char map_kind_owns_data(void const *address, long size)
{
	(void)address;
	(void)size;
	return 0;
}
unsigned char map_kind_mode_on(unsigned long kinds)
{
	(void)kinds;
	return 0;
}


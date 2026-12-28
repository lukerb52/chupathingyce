/* scratch harness: port/common/content/game/addons.c run on real add-on files
(../clmb-mutator-repo), against a stand-in map table holding each file's
imports, linked with a build's validator and ce_models.c (the 32-bit build's
or linux64's: there every allocation is in the Xbox address space, as the
game's heap is, and a host pointer written into a tag aborts) */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>

typedef unsigned char boolean;
#define NONE (-1)

#ifdef __x86_64__
typedef int32_t glong;
typedef uint32_t gulong;
typedef uint32_t xptr;
#define BASE 0x10000000000ULL
#define PTR(a) ((a) ? (void *)(BASE + (uint64_t)(uint32_t)(a)) : (void *)0)
#define ADDR(p) ((p) ? (uint32_t)((uint64_t)(uintptr_t)(p) - BASE) : 0u)
#define STDCALL
#else
typedef long glong;
typedef unsigned long gulong;
typedef void *xptr;
#define PTR(a) ((void *)(a))
#define ADDR(p) ((void *)(p))
#define STDCALL __attribute__((stdcall))
#endif

/* ---------- memory in the Xbox address space (the game's heap's) */

static unsigned char *heap;
static size_t heap_used;
enum { HEAP_SIZE = 512 << 20 };

static void *heap_alloc(size_t size)
{
	size_t *block;

	if (!heap)
	{
#ifdef __x86_64__
		heap = mmap((void *)(BASE + 0x42000000ULL), HEAP_SIZE, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#else
		heap = mmap(NULL, HEAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
#endif
		if (heap == MAP_FAILED)
			abort();
	}
	size = (size + 31) & ~(size_t)15;
	if (heap_used + size + 16 > HEAP_SIZE)
		return NULL;
	block = (size_t *)(heap + heap_used);
	*block = size;
	heap_used += size + 16;
	return (unsigned char *)block + 16;
}

static void *heap_realloc(void *p, size_t size)
{
	void *q = heap_alloc(size);

	if (p && q)
	{
		size_t old = *(size_t *)((unsigned char *)p - 16);

		memcpy(q, p, old < size ? old : size);
	}
	return q;
}

void *debug_malloc(unsigned int size, boolean clear, char const *file, glong line)
{
	void *p = heap_alloc(size ? size : 1);

	if (p && clear)
		memset(p, 0, size);
	return p;
}
void debug_free(void *pointer, char const *file, glong line) { (void)pointer; }
void *debug_realloc(void *pointer, unsigned int size, char const *file, glong line) { return heap_realloc(pointer, size); }
void *system_malloc(glong size) { return heap_alloc(size); }
void system_free(void *p) { (void)p; }
void xbox_address_out_of_range(void const *pointer)
{
	printf("A HOST POINTER INTO A TAG: %p\n", pointer);
	abort();
}

/* ---------- the stand-in map */

struct instance
{
	uint32_t group_tag, parents[2], tag_index;
	xptr name;
	xptr base;
	uint32_t unused[2];
};

static struct instance *table;
static glong table_count;
static struct instance *original_table;
static glong original_count;

void *cache_files_tag_instances(glong *count)
{
	*count = table_count;
	return table;
}

void cache_files_set_tag_instances(void *instances, glong count)
{
	table = instances;
	table_count = count;
}

unsigned char cache_file_tags_are_ce(void) { return 0; }

/* ---------- the mutators */

struct port_mutator_place
{
	char map[64];
	char tag[256];
	int weapon;
	float position[3];
	float facing;
};

static char const *files[8];
static int file_kinds[8];
static int file_count;

glong port_mutators_addon_count(void) { return file_count; }
int port_mutators_addon_kind(glong index) { return file_kinds[index]; }
int port_mutators_addon_menu_kind(glong index) { return file_kinds[index]; }
char const *port_mutators_addon_name(glong index) { return files[index]; }

gulong port_mutators_addon_size(glong index, char *name, gulong size)
{
	FILE *f = fopen(files[index], "rb");
	long length;

	snprintf(name, size, "%s", strrchr(files[index], '/') + 1);
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	length = ftell(f);
	fclose(f);
	return (gulong)length;
}

int port_mutators_addon_read(glong index, void *buffer, gulong size)
{
	FILE *f = fopen(files[index], "rb");
	int read;

	if (!f)
		return 0;
	read = fread(buffer, 1, size, f) == size;
	fclose(f);
	return read;
}

glong port_mutators_places(struct port_mutator_place *places, glong maximum)
{
	memset(places, 0, 2 * sizeof(*places));
	strcpy(places[0].map, "bloodgulch");
	strcpy(places[0].tag, "vehicles\\falcon\\falcon");
	places[0].position[0] = 35.75f;
	places[0].position[1] = -98.335f;
	places[0].position[2] = 1.0f;
	places[0].facing = -48.6f;
	strcpy(places[1].map, "bloodgulch");
	strcpy(places[1].tag, "bourrin\\weapons\\dmr\\dmr");
	places[1].weapon = 1;
	places[1].position[2] = 2.0f;
	return maximum >= 2 ? 2 : 0;
}

/* ---------- the game's, stood in for */

void error(int priority, char const *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vprintf(format, arguments);
	va_end(arguments);
	putchar('\n');
}

void display_assert(char const *a, char const *b, glong c, boolean d) { printf("assert %s %s:%ld\n", a, b, (long)c); abort(); }
gulong ce_resources_allocate(gulong size) { (void)size; return 0; }
gulong ce_resources_free_mark(void) { return 0; }
void *STDCALL XPhysicalAlloc(gulong size, gulong address, gulong alignment, gulong protect)
{
	void *p = heap_alloc(size);

	if (p)
		memset(p, 0, size);
	return p;
}
void STDCALL XPhysicalFree(void *p) { (void)p; }
static long registered;
void STDCALL D3DResource_Register(void *buffer, void *data) { registered++; }
void IDirect3DVertexBuffer8_Register(void *buffer, void *data) { registered++; }
int _stricmp(char const *a, char const *b) { return strcasecmp(a, b); }
int _strnicmp(char const *a, char const *b, unsigned n) { return strncasecmp(a, b, n); }
short compress_real_to_int16_clamp(float z) { return (short)(z * 32767.f); }
gulong compress_real_vector3d_to_int32_clamp(void const *v) { return 0; }
int csmemcmp(void const *a, void const *b, unsigned n) { return memcmp(a, b, n); }
void *csmemcpy(void *a, void const *b, unsigned n) { return memmove(a, b, n); }
void *csmemset(void *a, int c, unsigned n) { return memset(a, c, n); }
char *csstrcat(char *a, char const *b) { return strcat(a, b); }
int csstrcmp(char const *a, char const *b) { return strcmp(a, b); }
unsigned csstrlen(char const *a) { return strlen(a); }
int csstrncmp(char const *a, char const *b, unsigned n) { return strncmp(a, b, n); }
int halo_linux_snprintf(char *s, unsigned n, char const *f, ...)
{
	va_list a;
	int r;

	va_start(a, f);
	r = vsnprintf(s, n, f, a);
	va_end(a);
	return r;
}
int halo_linux_vsnprintf(char *s, unsigned n, char const *f, va_list a) { return vsnprintf(s, n, f, a); }
unsigned char map_kind_mode_on(gulong kinds) { return 0; }
unsigned char map_kind_owns_data(void const *a, gulong s) { return 0; }
void tag_validate_report(char const *message) { if (!strstr(message, "is corrected")) printf("validator: %s\n", message); }
gulong map_kind_tag_cache_size(void) { return 0; }
gulong platform_ce_conversion_room(void) { return 0; }

/* ---------- the network */

static int connection;
static unsigned char host_set[32768];
static int host_set_size;
short game_connection(void) { return (short)connection; }
int delta_peer_game_host_mutators(unsigned char const **bytes, int *size, int *format)
{
	*bytes = host_set;
	*size = host_set_size;
	*format = 7;
	return 1;
}
void content_sha256(void const *data, size_t size, unsigned char digest[32]);
int port_mutators_addon_digest(glong index, unsigned char digest[32])
{
	static unsigned char buffer[16 << 20];
	gulong size = port_mutators_addon_size(index, (char[64]){0}, 64);

	if (!port_mutators_addon_read(index, buffer, size))
		return 0;
	content_sha256(buffer, size, digest);
	return 1;
}
static int client_has_files = 1;
int port_mutators_addon_find_read(char const *file_name, gulong size, unsigned char const digest[32], void *buffer)
{
	int index;

	for (index = 0; client_has_files && index < file_count; index++)
	{
		unsigned char check[32];

		if (strcmp(strrchr(files[index], '/') + 1, file_name) || !port_mutators_addon_read(index, buffer, size))
			continue;
		content_sha256(buffer, size, check);
		if (!memcmp(check, digest, 32))
			return 1;
	}
	return 0;
}

/* ---------- the test */

void addons_tags_loaded(char const *map_name, glong scenario_index);
void addons_tags_unloaded(void);
unsigned char addons_read(glong tag_index, glong offset, glong size, void *buffer);
unsigned char addons_bitmap_contains(void const *bitmap);
glong addons_weapon_definition(short slot);

static char *heap_strdup(char const *text)
{
	char *copy = heap_alloc(strlen(text) + 1);

	strcpy(copy, text);
	return copy;
}

/* the stand-in map's tags: a scenario, then every import the files name;
or (MAP=the map, inflated) a real Xbox map's, checked as the game checks
them (32-bit builds only) */
unsigned char tag_validate_tags_in(void *tag_header, glong tag_data_size, gulong tag_cache_size,
	glong file_length, char const *map_name);
static glong real_scenario = (glong)0xE7410000;
static void map_make(void)
{
	unsigned char *scenario;
	int index;

#ifndef __x86_64__
	if (getenv("MAP"))
	{
		FILE *f = fopen(getenv("MAP"), "rb");
		unsigned char header[0x800];
		unsigned char *cache = mmap((void *)0x803A6000, 0x1600000, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
		uint32_t offset, size, length;

		fread(header, 1, sizeof(header), f);
		length = *(uint32_t *)(header + 8);
		offset = *(uint32_t *)(header + 16);
		size = *(uint32_t *)(header + 20);
		fseek(f, offset, SEEK_SET);
		fread(cache, 1, size, f);
		fclose(f);
		if (!tag_validate_tags_in(cache, size, 0x1600000, length, "bloodgulch"))
		{
			printf("the map is refused\n");
			exit(1);
		}
		table = *(struct instance **)cache;
		real_scenario = *(glong *)(cache + 4);
		table_count = *(glong *)(cache + 12);
		original_table = table;
		original_count = table_count;
		return;
	}
#endif
	scenario = heap_alloc(0x800);
	table = heap_alloc(4096 * sizeof(*table));
	memset(table, 0, 4096 * sizeof(*table));
	memset(scenario, 0, 0x800);
	*(short *)(scenario + 0x3c) = 1; /* (scenario.type: multiplayer) */
	table[0].group_tag = 'scnr';
	table[0].tag_index = 0xE7410000;
	table[0].name = ADDR(heap_strdup("levels\\test\\bloodgulch\\bloodgulch"));
	table[0].base = ADDR(scenario);
	table_count = 1;
	for (index = 0; index < file_count; index++)
	{
		FILE *f = fopen(files[index], "rb");
		uint32_t header[32];
		unsigned char *file;
		long size;
		uint32_t import;

		fseek(f, 0, SEEK_END);
		size = ftell(f);
		fseek(f, 0, SEEK_SET);
		file = malloc(size);
		fread(file, 1, size, f);
		fclose(f);
		memcpy(header, file, sizeof(header));
		for (import = 0; import < header[8]; import++)
		{
			uint32_t group = *(uint32_t *)(file + header[7] + import * 8);
			uint32_t name = *(uint32_t *)(file + header[7] + import * 8 + 4);
			char const *text = (char const *)file + header[9] + name;
			glong known;

			group = group == 'mod2' ? 'mode' : group;
			for (known = 0; known < table_count; known++)
			{
				if (table[known].group_tag == group && !strcmp(PTR(table[known].name), text))
					break;
			}
			if (known < table_count)
				continue;
			table[table_count].group_tag = group;
			table[table_count].tag_index = ((0xE741 + table_count) << 16) | table_count;
			table[table_count].name = ADDR(heap_strdup(text));
			table[table_count].base = ADDR(memset(heap_alloc(0x1000), 0, 0x1000));
			table_count++;
		}
		free(file);
	}
	original_table = table;
	original_count = table_count;
}

int main(int argc, char **argv)
{
	int index;
	static unsigned char buffer[16 << 20];

	for (index = 1; index < argc && file_count < 8; index++)
	{
		files[file_count] = argv[index];
		file_kinds[file_count++] = strstr(argv[index], ".cevehicle") ? 1 : 2;
	}
	map_make();
	printf("map: %ld tags\n", (long)table_count);
	addons_tags_loaded("bloodgulch", real_scenario);
	printf("after: %ld tags (%ld vertex buffers registered)\n", (long)table_count, registered);
	{
		glong tag;
		long models = 0, bitmaps = 0, read_ok = 0, sounds = 0, sounds_ok = 0;

		for (tag = original_count; tag < table_count; tag++)
		{
			unsigned char *root = PTR(table[tag].base);

			if (!(table[tag].tag_index >> 16))
				continue;
			if (table[tag].group_tag == 'mode')
				models++;
			if (table[tag].group_tag == 'bitm')
			{
				glong count = *(glong *)(root + 0x60);
				unsigned char *bitmap = PTR(*(uint32_t *)(root + 0x64));

				bitmaps++;
				if (count > 0 && addons_bitmap_contains(bitmap) && *(uint32_t *)(bitmap + 0x20) == table[tag].tag_index &&
					addons_read(*(glong *)(bitmap + 0x20), *(glong *)(bitmap + 0x18), *(glong *)(bitmap + 0x1c), buffer))
				{
					read_ok++;
				}
				else
					printf("bitmap %s not read: count %ld, contains %d, tag %08x handle %08x\n", (char *)PTR(table[tag].name),
						(long)count, count > 0 ? addons_bitmap_contains(bitmap) : -1, count > 0 ? *(uint32_t *)(bitmap + 0x20) : 0,
						table[tag].tag_index);
			}
			if (table[tag].group_tag == 'snd!')
			{
				unsigned char *ranges = PTR(*(uint32_t *)(root + 0x9c));
				unsigned char *permutations = ranges ? PTR(*(uint32_t *)(ranges + 0x40)) : NULL;

				sounds++;
				if (permutations && *(uint32_t *)(permutations + 0x34) == table[tag].tag_index &&
					addons_read(*(glong *)(permutations + 0x34), *(glong *)(permutations + 0x48),
						*(glong *)(permutations + 0x40), buffer))
				{
					sounds_ok++;
				}
			}
			if (table[tag].group_tag == 'vehi' || table[tag].group_tag == 'weap')
			{
				uint32_t model = *(uint32_t *)(root + 0x34);

				printf("%s: its model %08x is %s, %s\n", (char *)PTR(table[tag].name), model,
					model != 0xFFFFFFFF ? (char *)PTR(table[model & 0xffff].name) : "none",
					model == 0xFFFFFFFF ? "none" : table[model & 0xffff].tag_index == model &&
						table[model & 0xffff].group_tag == 'mode' ? "right" : "WRONG");
			}
		}
		printf("models %ld, bitmaps %ld (%ld read), sounds %ld (%ld read)\n", models, bitmaps, read_ok, sounds,
			sounds_ok);
	}
	{
		unsigned char *scenario = PTR(original_table[real_scenario & 0xffff].base);

		printf("scenario: %ld vehicles, %ld in the palette, %ld netgame equipment\n",
			(long)*(glong *)(scenario + 0x240), (long)*(glong *)(scenario + 0x24c), (long)*(glong *)(scenario + 0x384));
	}
	printf("loadout weapon 0: %08lx\n", (unsigned long)(gulong)addons_weapon_definition(0));
	{
		glong addons_network_set(unsigned char *out, glong maximum, unsigned char const *edits, glong edits_size,
			boolean playing);
		glong addons_network_edits(unsigned char const *set, glong size, unsigned char const **edits);
		char const *addons_network_missing(void);
		static unsigned char const edits[5] = { 1, 2, 3, 4, 5 };
		unsigned char const *got = NULL;
		glong got_size;
		char const *missing;

		host_set_size = addons_network_set(host_set, sizeof(host_set), edits, 5, 1);
		printf("host's set: %d bytes\n", host_set_size);
		addons_tags_unloaded();
		connection = 1;
		addons_tags_loaded("bloodgulch", real_scenario);
		printf("client: %ld tags\n", (long)table_count);
		got_size = addons_network_edits(host_set, host_set_size, &got);
		missing = addons_network_missing();
		printf("client: edits %ld bytes (%s), missing: %s\n", (long)got_size,
			got_size == 5 && !memcmp(got, edits, 5) ? "the host's" : "WRONG", missing ? missing : "none");
		printf("client loadout weapon 0: %08lx\n", (unsigned long)(gulong)addons_weapon_definition(0));
		addons_tags_unloaded();
		client_has_files = 0;
		addons_tags_loaded("bloodgulch", real_scenario);
		got_size = addons_network_edits(host_set, host_set_size, &got);
		missing = addons_network_missing();
		printf("client without the files: %ld tags, missing: %s\n", (long)table_count, missing ? missing : "none");
		connection = 0;
	}
	addons_tags_unloaded();
	{
		unsigned char *scenario = PTR(original_table[real_scenario & 0xffff].base);

		printf("unloaded: %ld tags, %ld vehicles, %ld netgame equipment\n", (long)table_count,
			(long)*(glong *)(scenario + 0x240), (long)*(glong *)(scenario + 0x384));
	}
	return 0;
}

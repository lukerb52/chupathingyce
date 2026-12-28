/* prototype: an add-on's tags laid out as a Custom Edition map's tags and
checked by Chupathingy's validator, in Halo PC's layout and the Xbox's */
#include "addon_check_stubs.c"
#include <stdint.h>

struct tag_schema_layout;
extern struct tag_schema_layout const tag_schema_pc_layout;
extern struct tag_schema_layout const tag_schema_xbox_layout;
unsigned char tag_validate_tags_layout(struct tag_schema_layout const *layout, void *tag_header, long tag_data_size,
	long file_length, char const *map_name);

#define BASE 0x52340000UL
#define SIZE 0x01700000UL

struct section { uint32_t offset, count; };
struct header
{
	uint32_t signature, version, kind, file_size, root_tag;
	struct section tags, imports, tag_data, relocations, import_fields, resources, model_data;
	uint32_t model_index_data_offset;
	struct section seats, seat_animations, icon_texts, texts;
	uint32_t messaging_icons, behaviours, reserved[2];
};
struct file_tag { uint32_t group_tag, parents[2], name_offset, root_offset; };

static unsigned char *file;
static long file_size;

static int check(unsigned char *cache, struct tag_schema_layout const *layout, char const *name, int pc_header)
{
	struct header h;
	struct file_tag const *tags;
	uint32_t const *relocations;
	unsigned long header_size = pc_header ? 0x28 : 0x24;
	unsigned long table;
	unsigned char *data;
	uint32_t i;

	memcpy(&h, file, sizeof(h));
	tags = (struct file_tag const *)(file + h.tags.offset);
	relocations = (uint32_t const *)(file + h.relocations.offset);
	memset(cache, 0, SIZE);
	table = header_size + h.tags.count * 0x20;
	table = (table + 31) & ~31UL;
	data = cache + table;
	memcpy(data, file + h.tag_data.offset, h.tag_data.count);
	for (i = 0; i < h.relocations.count; i++)
	{
		uint32_t value;

		memcpy(&value, data + relocations[i], 4);
		value += (uint32_t)(uintptr_t)data;
		memcpy(data + relocations[i], &value, 4);
	}
	{
		uint32_t *words = (uint32_t *)cache;
		struct tag_instance *instances = (struct tag_instance *)(cache + header_size);

		words[0] = (uint32_t)(uintptr_t)instances;
		words[1] = 0xFFFFFFFF;
		words[3] = h.tags.count;
		if (pc_header)
			words[9] = 'tags';
		else
			words[8] = 'tags';
		for (i = 0; i < h.tags.count; i++)
		{
			instances[i].group_tag = tags[i].group_tag;
			instances[i].parent_group_tags[0] = tags[i].parents[0];
			instances[i].parent_group_tags[1] = tags[i].parents[1];
			instances[i].tag_index = (long)i;
			instances[i].name = (char *)(data + tags[i].name_offset);
			instances[i].base_address = data + tags[i].root_offset;
		}
	}
	/* (the add-on's own tags are named by absolute index: given the salt) */
	printf("== %s (%s layout)\n", name, pc_header ? "Halo PC" : "Xbox");
	return tag_validate_tags_layout(layout, cache, (long)(table + h.tag_data.count), (long)h.resources.count, name);
}

int main(int argc, char **argv)
{
	unsigned char *cache = mmap((void *)BASE, SIZE, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	int argument;

	if (cache != (unsigned char *)BASE)
		return 2;
	for (argument = 1; argument < argc; argument++)
	{
		FILE *f = fopen(argv[argument], "rb");

		fseek(f, 0, SEEK_END);
		file_size = ftell(f);
		fseek(f, 0, SEEK_SET);
		file = malloc(file_size);
		fread(file, 1, file_size, f);
		fclose(f);
		printf("%s: Halo PC %s, %ld corrections\n", argv[argument],
			check(cache, &tag_schema_pc_layout, argv[argument], 1) ? "ok" : "REFUSED", tag_validate_corrections());
		printf("%s: Xbox %s, %ld corrections\n", argv[argument],
			check(cache, &tag_schema_xbox_layout, argv[argument], 0) ? "ok" : "REFUSED", tag_validate_corrections());
		{
			struct { char const *name; void const *lists, *aliases; unsigned long size, flags; void *maximum; } addon;

			memcpy(&addon, &tag_schema_pc_layout, sizeof(addon));
			addon.flags &= ~(1UL << 5);
			addon.name = "add-on";
			printf("%s: add-on %s, %ld corrections\n", argv[argument],
				check(cache, (void *)&addon, argv[argument], 1) ? "ok" : "REFUSED", tag_validate_corrections());
		}
		free(file);
	}
	return 0;
}

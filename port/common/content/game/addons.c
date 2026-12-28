/*
ADDONS.C

Add-ons (addons.h; GulchCE's docs/addons.md): the tags of a .cevehicle or
.ceweapon file (addon_file.h), made by GulchCE's tools/addon_build.c from a
Custom Edition map, added to the multiplayer map a game plays when a
mutator that is on names it (port_mutators.c's addon key). The design and
the file are GulchCE's (clmb's add-ons there); this is that loader written
again against this build's validator, Custom Edition conversions and 64-bit
tags.

A file is untrusted, as a map is: every section is checked to lie in it,
every pointer its relocations name to lie in its tag data, and then its
tags are laid out as a Custom Edition map's (a header, a tag table, the tag
data, in memory the Xbox addresses name) and checked by the validator apart
from the map's (tag_validate_other_tags_layout, tag_schema_addon_layout).
Only then are they made the map's:
1. each tag the map has of the same group and name is the map's, not
   brought in; each import (a tag the add-on names but leaves out) must be
   the map's, else the add-on is not added;
2. its bitmaps and sounds name their own tags, which the texture and sound
   caches read their pixels and samples by (addons_read);
3. its gbxmodels are made models, and its model shaders' multipurpose maps
   listed, as a Custom Edition map's are (ce_models.c);
4. each reference and tag index (by the schemas) is given the index in the
   game's table of the tag it names, the add-ons' tags joining after the
   map's own and before the menus' (menu_tags.c), so that every machine
   numbers them alike;
5. the seats its riders sit in are added to the animation graphs of the
   map's bipeds that lack them, and its icon texts to the map's;
6. its vehicles and weapons are placed in the scenario where the mutators
   say ([[place]]), a weapon as netgame equipment, by its item collection.
addons_tags_unloaded takes all of it back, after the menus' tags go.

Only the Xbox's multiplayer maps are played with add-ons for now: Custom
Edition maps (which lack some of the stock tags an add-on imports),
campaign maps and MCC's come later (MUTATORS_PLAN.md, phase 5).
*/

#include "cseries.h"
#include "cseries/cseries_windows.h"
#include "cseries/errors.h"
#include "halo_port_features.h"

#include "../../../linux/game/addons.h"

#ifdef HALO_PORT_MUTATORS
#include "../../../linux/src/port_mutators.h"
#include "game/game.h"

#include <string.h>

/* ---------- the add-ons a game plays (every mutators build's) */

enum
{
	MAXIMUM_SET_ADDONS = 8,
	MAXIMUM_SET_PLACES = 64,
	SET_FILE_NAME_BYTES = 64,
	SET_NAME_BYTES = 64,
	SET_DIGEST_BYTES = 32,

	/* (docs/delta/peer.md, Mutators: a set's add-ons, before its edits) */
	SET_HEADER_BYTES = 12,
	SET_ADDONS_REFUSED = 0xFF,
};

/* an add-on: the file its mutator names, by its name, size and SHA-256;
its mutator's name; its kind and its kind in the custom loadout's choices;
its index among port_mutators.c's (this machine's own: else NONE) */
struct addon_source
{
	char file_name[SET_FILE_NAME_BYTES];
	char name[SET_NAME_BYTES];
	unsigned long size;
	unsigned char digest[SET_DIGEST_BYTES];
	int kind;
	int menu_kind;
	/* its place among the weapons the custom loadout offers (the mutators'
	order, as GAME SETUP lists them: addons_loadout_weapon_name), else NONE */
	short slot;
	long port_index;
	/* (the map's) whether its tags were added to the map's */
	boolean loaded;
};

/* the add-ons the map loaded plays and where it places them: this
machine's mutators', or a network client's host's (addons_set); and (a
host's, between games) the next game's (addons_next) */
struct addons_play_set
{
	struct addon_source sources[MAXIMUM_SET_ADDONS];
	short count;
	struct port_mutator_place places[MAXIMUM_SET_PLACES];
	short place_count;
	/* (a client's) the host's set named add-ons this build cannot play */
	boolean refused;
	/* (a client's) the first of them this machine has not, else empty */
	char missing[SET_NAME_BYTES];
	/* (a client's) how many of them its map loaded */
	short loaded;
};

static struct addons_play_set addons_set;
static struct addons_play_set addons_next;
/* (a client's) the set its map loaded, kept to check the host's against as
the game begins */
static struct addons_play_set addons_map_set;

/* (the start of a set's add-ons: an edit of no kind, so that a build before
them refuses the set, as one whose edits it cannot play) */
static unsigned char const set_signature[8] = { 0xFF, 0, 0, 0, 'A', 'D', 'D', 'N' };

static void text_copy_bounded(
	char *to,
	unsigned long size,
	char const *from)
{
	unsigned long length = 0;

	for (; from && from[length] && length < size - 1; length++)
		to[length] = from[length];
	to[length] = 0;
}

/* a set: the add-ons and places of this machine's mutators on (their files'
SHA-256s, with digests) */
static void addons_set_local(
	struct addons_play_set *set,
	boolean digests)
{
	long count = port_mutators_addon_count();
	short slot = 0;
	long index;

	csmemset(set, 0, sizeof(*set));
	for (index = 0; index < count && set->count < MAXIMUM_SET_ADDONS; index++)
	{
		struct addon_source *source = &set->sources[set->count];

		source->size = port_mutators_addon_size(index, source->file_name, sizeof(source->file_name));
		text_copy_bounded(source->name, sizeof(source->name), port_mutators_addon_name(index));
		source->kind = port_mutators_addon_kind(index);
		source->menu_kind = port_mutators_addon_menu_kind(index);
		source->slot = source->menu_kind == 2 ? slot++ : NONE;
		source->port_index = index;
		if (!source->size || (digests && !port_mutators_addon_digest(index, source->digest)))
			continue;
		set->count++;
	}
	set->place_count = (short)port_mutators_places(set->places, MAXIMUM_SET_PLACES);
}

/* a set's bytes (its add-ons, then edits): how many, at most maximum; 0 if
they do not fit */
static long addons_set_write(
	struct addons_play_set const *set,
	unsigned char *out,
	long maximum,
	unsigned char const *edits,
	long edits_size)
{
	long at = SET_HEADER_BYTES;
	short index;

#define SET_PUT(bytes, count) do { if (at + (long)(count) > maximum) return 0; \
	csmemcpy(out + at, (bytes), (count)); at += (long)(count); } while (0)
#define SET_PUT_BYTE(value) do { unsigned char put_byte = (unsigned char)(value); SET_PUT(&put_byte, 1); } while (0)
#define SET_PUT_TEXT(text) do { unsigned char put_length = (unsigned char)strlen(text); SET_PUT_BYTE(put_length); \
	SET_PUT((text), put_length); } while (0)

	if (maximum < SET_HEADER_BYTES || edits_size < 0 || edits_size > 0xFFFF)
		return 0;
	csmemcpy(out, set_signature, sizeof(set_signature));
	out[8] = (unsigned char)edits_size;
	out[9] = (unsigned char)(edits_size >> 8);
	out[10] = (unsigned char)set->count;
	out[11] = (unsigned char)set->place_count;
	for (index = 0; index < set->count; index++)
	{
		struct addon_source const *source = &set->sources[index];
		unsigned char size[4];

		size[0] = (unsigned char)source->size;
		size[1] = (unsigned char)(source->size >> 8);
		size[2] = (unsigned char)(source->size >> 16);
		size[3] = (unsigned char)(source->size >> 24);
		SET_PUT_BYTE(source->kind);
		SET_PUT_BYTE(source->menu_kind);
		SET_PUT_BYTE(source->slot);
		SET_PUT_TEXT(source->file_name);
		SET_PUT_TEXT(source->name);
		SET_PUT(size, 4);
		SET_PUT(source->digest, SET_DIGEST_BYTES);
	}
	for (index = 0; index < set->place_count; index++)
	{
		struct port_mutator_place const *place = &set->places[index];

		SET_PUT_BYTE(place->weapon != 0);
		SET_PUT_TEXT(place->map);
		SET_PUT_TEXT(place->tag);
		SET_PUT(place->position, 3 * sizeof(float));
		SET_PUT(&place->facing, sizeof(float));
	}
	if (edits_size)
		SET_PUT(edits, edits_size);
#undef SET_PUT_TEXT
#undef SET_PUT_BYTE
#undef SET_PUT
	return at;
}

/* a host's set read: its add-ons and places kept (addons_set), its edits
into *edits: their size, or NONE if it cannot be played. A set with no
add-ons is its edits alone */
static long addons_set_read(
	unsigned char const *set,
	long size,
	unsigned char const **edits)
{
	long at = SET_HEADER_BYTES;
	long edits_size;
	short count, place_count, index;

	csmemset(&addons_set, 0, sizeof(addons_set));
	*edits = set;
	if (size < SET_HEADER_BYTES || memcmp(set, set_signature, sizeof(set_signature)))
		return size;
	edits_size = (long)set[8] | (long)set[9] << 8;
	count = set[10];
	place_count = set[11];
	if (count == SET_ADDONS_REFUSED || count > MAXIMUM_SET_ADDONS || place_count > MAXIMUM_SET_PLACES)
	{
		addons_set.refused = TRUE;
		return NONE;
	}

#define SET_GET(bytes, length) do { if (at + (long)(length) > size) { addons_set.refused = TRUE; return NONE; } \
	csmemcpy((bytes), set + at, (length)); at += (long)(length); } while (0)
#define SET_GET_TEXT(text, room) do { unsigned char get_length; SET_GET(&get_length, 1); \
	if (get_length >= (room)) { addons_set.refused = TRUE; return NONE; } SET_GET((text), get_length); \
	(text)[get_length] = 0; } while (0)

	for (index = 0; index < count; index++)
	{
		struct addon_source *source = &addons_set.sources[index];
		unsigned char kind, menu_kind, slot, bytes[4];

		SET_GET(&kind, 1);
		SET_GET(&menu_kind, 1);
		SET_GET(&slot, 1);
		SET_GET_TEXT(source->file_name, sizeof(source->file_name));
		SET_GET_TEXT(source->name, sizeof(source->name));
		SET_GET(bytes, 4);
		SET_GET(source->digest, SET_DIGEST_BYTES);
		source->kind = kind;
		source->menu_kind = (signed char)menu_kind;
		source->slot = (signed char)slot;
		source->size = (unsigned long)bytes[0] | (unsigned long)bytes[1] << 8 | (unsigned long)bytes[2] << 16 |
			(unsigned long)bytes[3] << 24;
		source->port_index = NONE;
		if ((kind != 1 && kind != 2) || (source->menu_kind != kind && source->menu_kind != -1) ||
			source->slot >= 8 || (source->slot != NONE && source->menu_kind != 2))
		{
			addons_set.refused = TRUE;
			return NONE;
		}
	}
	addons_set.count = count;
	for (index = 0; index < place_count; index++)
	{
		struct port_mutator_place *place = &addons_set.places[index];
		unsigned char weapon;

		SET_GET(&weapon, 1);
		SET_GET_TEXT(place->map, sizeof(place->map));
		SET_GET_TEXT(place->tag, sizeof(place->tag));
		SET_GET(place->position, 3 * sizeof(float));
		SET_GET(&place->facing, sizeof(float));
		place->weapon = weapon != 0;
		/* (checked as a mutator.toml's are: port_mutators.c) */
		if (!(place->facing >= -360.f && place->facing <= 360.f) ||
			!(place->position[0] >= -100000.f && place->position[0] <= 100000.f) ||
			!(place->position[1] >= -100000.f && place->position[1] <= 100000.f) ||
			!(place->position[2] >= -100000.f && place->position[2] <= 100000.f))
		{
			addons_set.refused = TRUE;
			return NONE;
		}
	}
	addons_set.place_count = place_count;
#undef SET_GET_TEXT
#undef SET_GET
	if (size - at != edits_size)
	{
		addons_set.refused = TRUE;
		return NONE;
	}
	*edits = set + at;
	return edits_size;
}

#ifdef HALO_GAME_BROWSER
int delta_peer_game_host_mutators(unsigned char const **bytes, int *size, int *format);
#endif

/* the set the map loading plays: a network client's host's, else this
machine's */
static void addons_set_for_map(
	void)
{
	if (game_connection() == _game_connection_network_client)
	{
#ifdef HALO_GAME_BROWSER
		unsigned char const *bytes = NULL;
		unsigned char const *edits;
		int size = 0, format = 0;

		csmemset(&addons_set, 0, sizeof(addons_set));
		if (delta_peer_game_host_mutators(&bytes, &size, &format) > 0 && size > 0)
			addons_set_read(bytes, size, &edits);
#else
		csmemset(&addons_set, 0, sizeof(addons_set));
#endif
		return;
	}
	addons_set_local(&addons_set, FALSE);
}

long addons_network_set(
	unsigned char *out,
	long maximum,
	unsigned char const *edits,
	long edits_size,
	boolean playing)
{
	/* (while a game plays, the add-ons its map loaded, their digests made of
	the files read; between games, those the next will play) */
	struct addons_play_set const *set = &addons_set;

	if (!playing)
	{
		addons_set_local(&addons_next, TRUE);
		set = &addons_next;
	}
	if (!set->count)
	{
		if (edits_size > maximum)
			return 0;
		if (edits_size)
			csmemcpy(out, edits, edits_size);
		return edits_size;
	}
	{
		long size = addons_set_write(set, out, maximum, edits, edits_size);

		/* (too many to say: a set no client plays) */
		if (!size && maximum >= SET_HEADER_BYTES)
		{
			csmemcpy(out, set_signature, sizeof(set_signature));
			out[8] = out[9] = out[11] = 0;
			out[10] = SET_ADDONS_REFUSED;
			size = SET_HEADER_BYTES;
		}
		return size;
	}
}

long addons_network_edits(
	unsigned char const *set,
	long size,
	unsigned char const **edits)
{
	/* (the set may have come again since the map loaded: addons_map_set is
	what it loaded with) */
	return addons_set_read(set, size, edits);
}

char const *addons_network_missing(
	void)
{
	short index;

	if (addons_set.refused)
		return "";
	/* (each of the host's, the same file, given to the map as it loaded) */
	for (index = 0; index < addons_set.count; index++)
	{
		struct addon_source const *source = &addons_set.sources[index];
		struct addon_source const *loaded = index < addons_map_set.count ? &addons_map_set.sources[index] : NULL;

		if (!loaded || !loaded->loaded || loaded->size != source->size ||
			memcmp(loaded->digest, source->digest, sizeof(source->digest)) ||
			strcmp(loaded->file_name, source->file_name))
		{
			return addons_map_set.missing[0] ? addons_map_set.missing : source->name;
		}
	}
	/* (and none more) */
	if (addons_map_set.count > addons_set.count)
		return "";
	return NULL;
}

#endif

#ifdef ADDONS_PLAYED

#include "tag_files/tag_groups.h"
#include "cache/cache_files.h"
#include "bitmaps/bitmap_group.h"
#include "sound/sound_definitions.h"
#include "scenario/scenario_definitions.h"
#include "interface/hud_definitions.h"
#include "text/text_group.h"
#include "objects/object_definitions.h"
#include "../../../linux/game/tag_schema.h"
#include "../../../linux/game/addon_file.h"
#include "../../../linux/game/content_sha256.h"

#include <stdlib.h>
#include <string.h>

/* ---------- prototypes/CACHE_FILES.C */

void *cache_files_tag_instances(long *count);
void cache_files_set_tag_instances(void *instances, long count);
boolean cache_file_tags_are_ce(void);

/* ---------- prototypes/CE_MODELS.C */

boolean ce_models_addon_tags_loaded(void *tag_instances, long tag_count, unsigned long tags, unsigned long tags_size,
	byte const *model_data, unsigned long vertex_data_size, unsigned long model_data_size,
	unsigned long (*allocate)(unsigned long size), unsigned long made_low, unsigned long made_high);
void ce_models_tags_unloaded(void);

/* ---------- constants */

enum
{
	MAXIMUM_ADDONS = 8,
	MAXIMUM_ADDON_PLACES = 64,
	/* an add-on file's most bytes (port_mutators.c's) */
	MAXIMUM_ADDON_FILE_BYTES = 64 * 1024 * 1024,
	/* the most riders' animation graphs given seats, and icon text lists
	given texts */
	MAXIMUM_SEAT_CHANGES = 32,
	MAXIMUM_SEAT_COPIES = 64,
	MAXIMUM_ICON_TEXT_LISTS = 4,
	MAXIMUM_ICON_TEXTS_ADDED = 64,
	/* an icon text's most bytes (the builder's), UTF-16's */
	MAXIMUM_ICON_TEXT_BYTES = 512,
	UTF16_UNIT_BYTES = 2,
	/* how deep the schemas' blocks go, and how many fields an add-on may
	name tags by */
	MAXIMUM_WALK_DEPTH = 32,
	MAXIMUM_ADDON_FIELDS = 0x100000,

	/* the Custom Edition tag header the tags are laid out with (cache_files.c's
	cache_file_ce_tag_header) */
	ADDON_TAG_HEADER_BYTES = 0x28,
	ADDON_TAG_HEADER_SIGNATURE_OFFSET = 0x24,
	ADDON_TAG_INSTANCE_BYTES = 0x20,

	HUD_GLOBALS_GROUP_TAG = 'hudg',
	UNICODE_STRING_LIST_GROUP_TAG = 'ustr',
	BIPED_GROUP_TAG = 'bipd',
	VEHICLE_GROUP_TAG = 'vehi',
	WEAPON_GROUP_TAG = 'weap',
	ITEM_COLLECTION_GROUP_TAG = 'itmc',
	ANIMATION_GRAPH_GROUP_TAG = 'antr',
	SOUND_GROUP_TAG = 'snd!',
	SCENARIO_GROUP_TAG = 'scnr',
	/* a Custom Edition map's models, and this build's (ce_models.c makes
	them so) */
	GBXMODEL_GROUP_TAG = 'mod2',
	MODEL_GROUP_TAG = 'mode',
	TAG_HEADER_SIGNATURE = 'tags',

	/* an animation graph's (model_animation_definitions.h): its unit seats
	and animations, a seat's, a weapon class's and a weapon type's blocks */
	ANIMATION_GRAPH_UNIT_SEATS_OFFSET = 0xC,
	ANIMATION_GRAPH_ANIMATIONS_OFFSET = 0x74,
	ANIMATION_BYTES = 0xB4,
	UNIT_SEAT_BYTES = 0x64,
	UNIT_SEAT_ANIMATIONS_OFFSET = 0x40,
	UNIT_SEAT_WEAPON_CLASSES_OFFSET = 0x58,
	WEAPON_CLASS_BYTES = 0xBC,
	WEAPON_CLASS_ANIMATIONS_OFFSET = 0x98,
	WEAPON_CLASS_WEAPON_TYPES_OFFSET = 0xB0,
	WEAPON_TYPE_BYTES = 0x3C,
	WEAPON_TYPE_ANIMATIONS_OFFSET = 0x30,
	/* a weapon type's label's bytes, and a weapon's label
	(weapon_definitions.h): its holders' graphs name its type by it */
	WEAPON_TYPE_LABEL_BYTES = 0x20,
	WEAPON_LABEL_OFFSET = 0x30C,

	/* a sound's pitch ranges and their permutations, and where a permutation
	names its own tag (xbox_sound_cache.c's cache_tag_index, and the one
	after it) */
	SOUND_PITCH_RANGES_OFFSET = 0x98,
	SOUND_PITCH_RANGE_BYTES = 0x48,
	SOUND_PITCH_RANGE_PERMUTATIONS_OFFSET = 0x3C,
	SOUND_PERMUTATION_BYTES = 0x7C,
	SOUND_PERMUTATION_CACHE_TAG_INDEX_OFFSET = 0x34,
	SOUND_PERMUTATION_RUNTIME_TAG_INDEX_OFFSET = 0x3C,

	/* a bitmap's bitmaps, and a bitmap the texture cache has its pixels'
	offset in its file for (xbox_texture_cache.c's _bitmap_cached_bit) */
	BITMAP_GROUP_BITMAPS_OFFSET = 0x60,
	BITMAP_CACHED_FLAG = 0x80,

	/* a scenario's vehicles and vehicle palette (scenario_definitions.h) */
	VEHICLE_PLACEMENT_BYTES = 0x78,
	VEHICLE_PALETTE_ENTRY_BYTES = 0x30,
	MAXIMUM_VEHICLE_PLACEMENTS = 0x50,
	MAXIMUM_VEHICLE_PALETTE_ENTRIES = 0x50,
	/* a scenario's netgame equipment (scenario.h's most), and the game type
	that is every one (game_engine.c's _game_engine_all) */
	MAXIMUM_NETGAME_EQUIPMENT = 0xC8,
	NETGAME_EQUIPMENT_ALL_GAMES = 12,
};

/* ---------- structures */

struct addon
{
	/* its file's name, and its index among port_mutators.c's add-ons */
	char name[256];
	long port_index;
	long kind;
	byte *file;
	unsigned long file_size;
	struct addon_file_header header;
	/* its tags laid out as a Custom Edition map's: the header, the table,
	then the tag data (in memory Xbox addresses name) */
	byte *image;
	unsigned long image_size;
	struct cache_file_tag_instance *instances;
	byte *tag_data;
	long tag_count;
	/* its tags' places in the game's table, and the handle each is named by
	(the map's, for one the map has); the map's tags its imports name */
	long first_index;
	long *handles;
	long *imports;
	/* where its models' parts, strips and buffers are made */
	byte *room;
	unsigned long room_size;
	unsigned long room_used;
};

/* a field that names a tag: where, and whether a reference's or a tag
index's */
struct addon_field
{
	byte *address;
	short type;
};

struct addon_walk
{
	struct addon *addon;
	struct addon_field *fields;
	long field_count;
	long field_capacity;
	boolean failed;
};

/* an animation graph's unit seats, given an add-on's seat: its block's
copies, put back as they were */
struct addon_seat_change
{
	struct tag_block *seats;
	struct tag_block original;
	byte *elements;
	byte *copies[MAXIMUM_SEAT_COPIES];
	byte const *originals[MAXIMUM_SEAT_COPIES];
	unsigned long sizes[MAXIMUM_SEAT_COPIES];
	short copy_count;
};

/* the HUD globals' alternate icon texts, given an add-on's */
struct addon_icon_text_list
{
	struct tag_block *strings;
	struct tag_block original;
	byte *elements;
	byte *texts[MAXIMUM_ICON_TEXTS_ADDED];
	short text_count;
};

/* a block of the scenario's grown: its elements, kept, and the block as it
was */
struct addon_grown_block
{
	struct tag_block *block;
	struct tag_block original;
	byte *elements;
};

/* ---------- globals */

static struct
{
	struct addon addons[MAXIMUM_ADDONS];
	short count;
	/* the map's own table, and the one with the add-ons' tags after it */
	struct cache_file_tag_instance *original_instances;
	long original_count;
	struct cache_file_tag_instance *instances;
	long count_with_addons;
	struct addon_seat_change seat_changes[MAXIMUM_SEAT_CHANGES];
	short seat_change_count;
	struct addon_icon_text_list icon_text_lists[MAXIMUM_ICON_TEXT_LISTS];
	short icon_text_list_count;
	struct addon_grown_block netgame_equipment;
	struct addon_grown_block vehicles;
	struct addon_grown_block vehicle_palette;
	/* whether gbxmodels were made models (ce_models.c, which lets them go) */
	boolean models_made;
} addons_globals;

/* (the add-on whose models are being made: addon_allocate) */
static struct addon *addon_making;

/* ---------- private code */

static uint32_t read_u32(
	byte const *bytes)
{
	uint32_t value;

	csmemcpy(&value, bytes, sizeof(value));
	return value;
}

static void write_u32(
	byte *bytes,
	uint32_t value)
{
	csmemcpy(bytes, &value, sizeof(value));
}

/* the Xbox address of a pointer, as a number */
static uint32_t address_of(
	void const *pointer)
{
	return (uint32_t)POINTER_BITS(XBOX_ADDRESS(pointer));
}

/* whether count elements of element_size bytes at offset lie in size bytes */
static boolean within(
	uint32_t offset,
	uint32_t count,
	uint32_t element_size,
	unsigned long size)
{
	return offset <= size && (!element_size || count <= (size - offset) / element_size);
}

/* whether size bytes at address lie in the add-on's tag data, or in the
room its models were made in (their parts) */
static boolean in_tag_data(
	struct addon const *addon,
	void const *address,
	unsigned long size)
{
	byte const *at = address;

	if (at >= addon->tag_data && (unsigned long)(at - addon->tag_data) <= addon->header.tag_data.count &&
		size <= addon->header.tag_data.count - (unsigned long)(at - addon->tag_data))
	{
		return TRUE;
	}
	return addon->room && at >= addon->room && (unsigned long)(at - addon->room) <= addon->room_used &&
		size <= addon->room_used - (unsigned long)(at - addon->room);
}

/* the elements of a block in the add-on's tag data, count of element_size
bytes, or NULL */
static byte *addon_block_elements(
	struct addon const *addon,
	struct tag_block const *block,
	unsigned long element_size)
{
	byte *elements;

	if (block->count <= 0 || !block->address)
		return NULL;
	elements = xbox_pointer(block->address);
	if ((unsigned long)block->count > (addon->header.tag_data.count + addon->room_used) /
		(element_size ? element_size : 1) ||
		!in_tag_data(addon, elements, (unsigned long)block->count * element_size))
	{
		return NULL;
	}
	return elements;
}

/* a string at offset in the add-on's file's tag data, ended within it, or
NULL */
static char const *tag_data_string(
	struct addon const *addon,
	uint32_t offset)
{
	unsigned long size = addon->header.tag_data.count;
	byte const *data = addon->file + addon->header.tag_data.offset;

	if (offset >= size || !memchr(data + offset, 0, size - offset))
		return NULL;
	return (char const *)data + offset;
}

/* the group a tag of group_tag is in this build's table (a gbxmodel is a
model) */
static long table_group(
	long group_tag)
{
	return group_tag == GBXMODEL_GROUP_TAG ? MODEL_GROUP_TAG : group_tag;
}

static char const *instance_name(
	struct cache_file_tag_instance const *instance)
{
	char const *name = xbox_pointer(instance->name);

	return name ? name : "";
}

static void *instance_root(
	struct cache_file_tag_instance const *instance)
{
	return xbox_pointer(instance->base_address);
}

/* the map's tag of a group and name, or NONE (as tag_loaded finds it) */
static long map_tag_find(
	long group_tag,
	char const *name)
{
	long index;

	for (index = 0; index < addons_globals.original_count; index++)
	{
		struct cache_file_tag_instance const *instance = &addons_globals.original_instances[index];

		if (instance->group_tag == table_group(group_tag) && !_stricmp(instance_name(instance), name))
			return instance->tag_index;
	}
	return NONE;
}

/* an earlier add-on's own tag of the group and name (not one it took from
the map or another), else NONE */
static long addon_earlier_tag_find(
	struct addon const *before,
	long group_tag,
	char const *name)
{
	struct addon const *addon;

	for (addon = addons_globals.addons; addon < before; addon++)
	{
		long index;

		for (index = 0; index < addon->tag_count; index++)
		{
			struct cache_file_tag_instance const *instance = &addon->instances[index];

			if (table_group(instance->group_tag) == table_group(group_tag) && !_stricmp(instance_name(instance), name) &&
				DATUM_INDEX_TO_ABSOLUTE_INDEX(addon->handles[index]) == addon->first_index + index)
			{
				return addon->handles[index];
			}
		}
	}
	return NONE;
}

/* the add-on's file read and its sections checked: FALSE (said) if it
cannot be played */
static boolean addon_file_read(
	struct addon *addon,
	long index)
{
	struct addon_file_header const *header = &addon->header;
	struct addon_source const *source = &addons_set.sources[index];
	unsigned long size = source->port_index != NONE ?
		port_mutators_addon_size(source->port_index, addon->name, sizeof(addon->name)) : source->size;

	if (source->port_index == NONE)
		text_copy_bounded(addon->name, sizeof(addon->name), source->file_name);
	addon->name[sizeof(addon->name) - 1] = 0;
	if (size < sizeof(addon->header) || size > MAXIMUM_ADDON_FILE_BYTES)
	{
		error(_error_silent, "add-ons: %s's file cannot be read", addon->name);
		return FALSE;
	}
	addon->file = malloc(size);
	if (!addon->file)
	{
		error(_error_silent, "add-ons: out of memory for %s's file (%lu bytes)", addon->name, size);
		return FALSE;
	}
	addon->file_size = size;
	if (source->port_index != NONE ? !port_mutators_addon_read(source->port_index, addon->file, size) :
		!port_mutators_addon_find_read(source->file_name, size, source->digest, addon->file))
	{
		error(_error_silent, source->port_index != NONE ? "add-ons: %s's file cannot be read" :
			"add-ons: the host's %s is not among this machine's mutators' add-ons (the same file)", addon->name);
		if (source->port_index == NONE && !addons_set.missing[0])
			text_copy_bounded(addons_set.missing, sizeof(addons_set.missing), source->name);
		return FALSE;
	}
	csmemcpy(&addon->header, addon->file, sizeof(addon->header));
	/* (this machine's own: its SHA-256, which its clients are told) */
	if (source->port_index != NONE)
		content_sha256(addon->file, size, addons_set.sources[index].digest);
	/* (its kind its name's: port_mutators.h's kinds are the file's) */
	if (header->signature != ADDON_FILE_SIGNATURE || header->file_size != size ||
		(header->kind != _addon_file_kind_vehicle && header->kind != _addon_file_kind_weapon) ||
		(long)header->kind != (long)source->kind)
	{
		error(_error_silent, "add-ons: %s's file is not the .cevehicle or .ceweapon its name says", addon->name);
		return FALSE;
	}
	addon->port_index = index;
	addon->kind = (long)header->kind;
	if (header->version != ADDON_FILE_VERSION)
	{
		error(_error_silent, "add-ons: %s's file is of version %lu, this build plays %d", addon->name,
			(unsigned long)header->version, ADDON_FILE_VERSION);
		return FALSE;
	}
	if (!within(header->tags.offset, header->tags.count, sizeof(struct addon_file_tag), size) ||
		!within(header->imports.offset, header->imports.count, sizeof(struct addon_file_import), size) ||
		!within(header->tag_data.offset, header->tag_data.count, 1, size) ||
		!within(header->relocations.offset, header->relocations.count, sizeof(uint32_t), size) ||
		!within(header->import_fields.offset, header->import_fields.count, sizeof(struct addon_file_import_field),
			size) ||
		!within(header->resources.offset, header->resources.count, 1, size) ||
		!within(header->model_data.offset, header->model_data.count, 1, size) ||
		!within(header->seats.offset, header->seats.count, sizeof(struct addon_file_seat), size) ||
		!within(header->seat_animations.offset, header->seat_animations.count,
			sizeof(struct addon_file_seat_animation), size) ||
		!within(header->icon_texts.offset, header->icon_texts.count, sizeof(struct addon_file_icon_text), size) ||
		!within(header->texts.offset, header->texts.count, 1, size) ||
		header->tags.count == 0 || header->tags.count > UNSIGNED_SHORT_MAX / 2 ||
		header->root_tag >= header->tags.count || header->messaging_icons > header->tags.count ||
		header->tag_data.count > 0x01000000UL || header->resources.count > 0x7FFFFFFFUL ||
		header->model_index_data_offset > header->model_data.count)
	{
		error(_error_silent, "add-ons: %s's file is damaged (its sections are outside it)", addon->name);
		return FALSE;
	}
	addon->tag_count = (long)header->tags.count;
	return TRUE;
}

/* the add-on's tags laid out as a Custom Edition map's, their pointers made
the Xbox addresses of where they are, and checked: FALSE (said) if they
cannot be played */
static boolean addon_tags_check(
	struct addon *addon)
{
	struct addon_file_header const *header = &addon->header;
	byte const *tags = addon->file + header->tags.offset;
	byte const *relocations = addon->file + header->relocations.offset;
	unsigned long table_size = (ADDON_TAG_HEADER_BYTES + addon->tag_count * ADDON_TAG_INSTANCE_BYTES + 31) & ~31UL;
	unsigned long data_size = header->tag_data.count;
	uint32_t data_address;
	long index;

	addon->image_size = table_size + data_size;
	addon->image = malloc(addon->image_size + 1);
	if (!addon->image)
	{
		error(_error_silent, "add-ons: out of memory for %s's tags", addon->name);
		return FALSE;
	}
	csmemset(addon->image, 0, table_size);
	addon->instances = (struct cache_file_tag_instance *)(addon->image + ADDON_TAG_HEADER_BYTES);
	addon->tag_data = addon->image + table_size;
	csmemcpy(addon->tag_data, addon->file + header->tag_data.offset, data_size);
	data_address = address_of(addon->tag_data);

	/* every pointer: an offset in the tag data, made its address */
	for (index = 0; index < (long)header->relocations.count; index++)
	{
		uint32_t offset = read_u32(relocations + index * sizeof(uint32_t));
		uint32_t value;

		if (offset > data_size || data_size - offset < sizeof(uint32_t) ||
			(value = read_u32(addon->tag_data + offset)) >= data_size)
		{
			error(_error_silent, "add-ons: %s's file is damaged (a pointer outside its tags)", addon->name);
			return FALSE;
		}
		write_u32(addon->tag_data + offset, data_address + value);
	}

	/* the header and the table: each tag's index (its own, by which its
	references name it), groups, name and root */
	write_u32(addon->image, address_of(addon->instances));
	write_u32(addon->image + 4, (uint32_t)NONE);
	write_u32(addon->image + 12, (uint32_t)addon->tag_count);
	write_u32(addon->image + ADDON_TAG_HEADER_SIGNATURE_OFFSET, TAG_HEADER_SIGNATURE);
	for (index = 0; index < addon->tag_count; index++)
	{
		struct cache_file_tag_instance *instance = &addon->instances[index];
		byte const *tag = tags + index * sizeof(struct addon_file_tag);
		char const *name = tag_data_string(addon, read_u32(tag + 12));
		uint32_t root = read_u32(tag + 16);

		if (!name || root >= data_size)
		{
			error(_error_silent, "add-ons: %s's file is damaged (a tag outside its tags)", addon->name);
			return FALSE;
		}
		instance->group_tag = (long)read_u32(tag);
		instance->parent_group_tags[0] = (long)read_u32(tag + 4);
		instance->parent_group_tags[1] = (long)read_u32(tag + 8);
		instance->tag_index = index;
		instance->name = XBOX_ADDRESS(addon->tag_data + (name - (char const *)(addon->file + header->tag_data.offset)));
		instance->base_address = XBOX_ADDRESS(addon->tag_data + root);
	}
	if (header->messaging_icons && addon->instances[header->messaging_icons - 1].group_tag != BITMAP_GROUP_TAG)
	{
		error(_error_silent, "add-ons: %s's file is damaged (its messaging icons are not a bitmap)", addon->name);
		return FALSE;
	}
	if (addon->instances[header->root_tag].group_tag !=
		(addon->kind == _addon_file_kind_vehicle ? VEHICLE_GROUP_TAG : WEAPON_GROUP_TAG))
	{
		error(_error_silent, "add-ons: %s's file is damaged (its first tag is not its %s)", addon->name,
			addon->kind == _addon_file_kind_vehicle ? "vehicle" : "weapon");
		return FALSE;
	}

	/* (its pixels and samples are at offsets in its resources) */
	if (!tag_validate_other_tags_layout(&tag_schema_addon_layout, addon->image, (long)addon->image_size,
		(long)header->resources.count, addon->name))
	{
		error(_error_silent, "add-ons: %s's tags are refused by the validator (above)", addon->name);
		return FALSE;
	}
	if (tag_validate_corrections())
		error(_error_silent, "add-ons: %s's tags needed %ld corrections (above)", addon->name, tag_validate_corrections());
	return TRUE;
}

/* the map's tags the add-on's imports name: FALSE (said) if the map lacks one */
static boolean addon_imports_find(
	struct addon *addon)
{
	byte const *imports = addon->file + addon->header.imports.offset;
	long index;

	addon->imports = malloc((addon->header.imports.count + 1) * sizeof(*addon->imports));
	if (!addon->imports)
		return FALSE;
	for (index = 0; index < (long)addon->header.imports.count; index++)
	{
		long group_tag = (long)read_u32(imports + index * sizeof(struct addon_file_import));
		char const *name = tag_data_string(addon, read_u32(imports + index * sizeof(struct addon_file_import) + 4));
		long tag_index = name ? map_tag_find(group_tag, name) : NONE;

		if (tag_index == NONE)
		{
			error(_error_silent, "add-ons: %s needs the map's %c%c%c%c '%s', which this map has not", addon->name,
				(char)(group_tag >> 24), (char)(group_tag >> 16), (char)(group_tag >> 8), (char)group_tag,
				name ? name : "");
			return FALSE;
		}
		addon->imports[index] = tag_index;
	}
	return TRUE;
}

/* the add-on's tags' places in the game's table (from first_index, their
salts from first_salt), and the handle a reference to each is given */
static boolean addon_handles_make(
	struct addon *addon,
	long first_index,
	long first_salt)
{
	long index;

	addon->first_index = first_index;
	addon->handles = malloc(addon->tag_count * sizeof(*addon->handles));
	if (!addon->handles)
		return FALSE;
	for (index = 0; index < addon->tag_count; index++)
	{
		struct cache_file_tag_instance const *instance = &addon->instances[index];
		long existing = map_tag_find(instance->group_tag, instance_name(instance));

		/* (or an earlier add-on's: two add-ons from Custom Edition maps can
		carry the same tag, a HUD's bitmap, which a reference by its name
		must find once) */
		if (existing == NONE)
			existing = addon_earlier_tag_find(addon, instance->group_tag, instance_name(instance));
		addon->handles[index] = existing != NONE ? existing :
			DATUM_INDEX_NEW(first_index + index, (first_salt + index) & UNSIGNED_SHORT_MAX);
	}
	return TRUE;
}

/* whether the add-on's tag (by its index among them) is its own, not the
map's or an earlier add-on's */
static boolean addon_tag_own(
	struct addon const *addon,
	long index)
{
	return DATUM_INDEX_TO_ABSOLUTE_INDEX(addon->handles[index]) == addon->first_index + index;
}

/* the add-on's bitmaps and sounds naming their own tags, as the texture and
sound caches read them (cache_file_read, addons_read), and its bitmaps made
the texture cache's, as a Custom Edition map's are (ce_resources.c) */
static void addon_resources_name(
	struct addon *addon)
{
	long index;

	for (index = 0; index < addon->tag_count; index++)
	{
		struct cache_file_tag_instance const *instance = &addon->instances[index];
		long handle = addon->handles[index];
		byte *root = instance_root(instance);
		long element;

		if (!addon_tag_own(addon, index))
			continue;
		if (instance->group_tag == BITMAP_GROUP_TAG)
		{
			struct tag_block const *bitmaps = (struct tag_block const *)(root + BITMAP_GROUP_BITMAPS_OFFSET);
			struct bitmap_data *elements = (struct bitmap_data *)addon_block_elements(addon, bitmaps,
				sizeof(struct bitmap_data));

			for (element = 0; elements && element < bitmaps->count; element++)
			{
				struct bitmap_data *bitmap = &elements[element];

				bitmap->flags |= BITMAP_CACHED_FLAG;
				bitmap->tag_index = handle;
				bitmap->cache_block_index = NONE;
				bitmap->base_address = XBOX_NULL;
				bitmap->hardware_format = XBOX_NULL;
			}
		}
		if (instance->group_tag == SOUND_GROUP_TAG)
		{
			struct tag_block const *pitch_ranges = (struct tag_block const *)(root + SOUND_PITCH_RANGES_OFFSET);
			byte *ranges = addon_block_elements(addon, pitch_ranges, SOUND_PITCH_RANGE_BYTES);

			for (element = 0; ranges && element < pitch_ranges->count; element++)
			{
				struct tag_block const *permutations = (struct tag_block const *)(ranges +
					element * SOUND_PITCH_RANGE_BYTES + SOUND_PITCH_RANGE_PERMUTATIONS_OFFSET);
				byte *entries = addon_block_elements(addon, permutations, SOUND_PERMUTATION_BYTES);
				long permutation;

				for (permutation = 0; entries && permutation < permutations->count; permutation++)
				{
					byte *bytes = entries + permutation * SOUND_PERMUTATION_BYTES;

					write_u32(bytes + SOUND_PERMUTATION_CACHE_TAG_INDEX_OFFSET, (uint32_t)handle);
					write_u32(bytes + SOUND_PERMUTATION_RUNTIME_TAG_INDEX_OFFSET, (uint32_t)handle);
				}
			}
		}
	}
}

/* (ce_models.c, while the add-on's models are made) room from the add-on's,
16-byte aligned: its Xbox address, or 0 if there is none */
static unsigned long addon_allocate(
	unsigned long size)
{
	struct addon *addon = addon_making;
	unsigned long aligned = (size + 15) & ~15UL;
	byte *at;

	if (!addon || !size || aligned < size || aligned > addon->room_size - addon->room_used)
		return 0;
	at = addon->room + addon->room_used;
	addon->room_used += aligned;
	csmemset(at, 0, aligned);
	return address_of(at);
}

/* the add-on's gbxmodels made this build's models, and its model shaders'
multipurpose maps listed (ce_models.c): FALSE (said) if they cannot be */
static boolean addon_models_make(
	struct addon *addon)
{
	long index;
	boolean any = FALSE;
	boolean made;

	for (index = 0; index < addon->tag_count && !any; index++)
		any = addon->instances[index].group_tag == GBXMODEL_GROUP_TAG;
	if (!any)
		return TRUE;
	/* (the parts are smaller than the gbxmodels', in the tag data; the
	strips no more than the model data; each part's two buffers) */
	addon->room_size = addon->header.model_data.count + addon->header.tag_data.count + 0x10000;
	addon->room = malloc(addon->room_size);
	if (!addon->room)
	{
		error(_error_silent, "add-ons: out of memory for %s's models", addon->name);
		return FALSE;
	}
	addon->room_used = 0;
	addon_making = addon;
	made = ce_models_addon_tags_loaded(addon->instances, addon->tag_count, address_of(addon->image),
		addon->image_size, addon->file + addon->header.model_data.offset, addon->header.model_index_data_offset,
		addon->header.model_data.count, addon_allocate, address_of(addon->room),
		address_of(addon->room) + addon->room_size);
	addon_making = NULL;
	addons_globals.models_made = TRUE;
	if (!made)
		error(_error_silent, "add-ons: %s's models cannot be made", addon->name);
	return made;
}

/* the schema of a group, as the add-ons' layout has it */
static struct tag_schema_definition const *addon_schema(
	unsigned long group_tag)
{
	struct tag_schema_group const *const *list;

	for (list = tag_schema_addon_layout.group_lists; *list; list++)
	{
		struct tag_schema_group const *group;

		for (group = *list; group->group_tag; group++)
		{
			if (group->group_tag == group_tag)
				return group->definition;
		}
	}
	return NULL;
}

/* the groups a model's tag is the child of in the Xbox's layout */
static void model_parents(
	long parents[2])
{
	struct tag_schema_group const *const *list;

	parents[0] = parents[1] = NONE;
	for (list = tag_schema_xbox_layout.group_lists; *list; list++)
	{
		struct tag_schema_group const *group;

		for (group = *list; group->group_tag; group++)
		{
			if (group->group_tag == MODEL_GROUP_TAG)
			{
				parents[0] = (long)group->parent_group_tags[0];
				parents[1] = (long)group->parent_group_tags[1];
				return;
			}
		}
	}
}

static void field_add(
	struct addon_walk *walk,
	byte *address,
	short type)
{
	if (walk->failed)
		return;
	if (walk->field_count == walk->field_capacity)
	{
		long capacity = walk->field_capacity ? walk->field_capacity * 2 : 1024;
		struct addon_field *fields;

		if (capacity > MAXIMUM_ADDON_FIELDS || !(fields = malloc(capacity * sizeof(*fields))))
		{
			walk->failed = TRUE;
			return;
		}
		if (walk->field_count)
		{
			csmemcpy(fields, walk->fields, walk->field_count * sizeof(*fields));
			free(walk->fields);
		}
		walk->fields = fields;
		walk->field_capacity = capacity;
	}
	walk->fields[walk->field_count].address = address;
	walk->fields[walk->field_count++].type = type;
}

/* an element's fields that name tags, and its blocks' elements', listed */
static void walk_element(
	struct addon_walk *walk,
	byte *element,
	struct tag_schema_definition const *definition,
	short depth)
{
	struct tag_schema_field const *field;

	if (depth > MAXIMUM_WALK_DEPTH || !in_tag_data(walk->addon, element, (unsigned long)definition->size))
	{
		walk->failed = TRUE;
		return;
	}
	for (field = definition->fields; !walk->failed && field->type != _tag_schema_terminator; field++)
	{
		short item;

		for (item = 0; item < field->count && !walk->failed; item++)
		{
			byte *at = element + field->offset + (long)item * field->size;

			switch (field->type)
			{
			case _tag_schema_block:
			{
				struct tag_block const *block = (struct tag_block const *)at;
				struct tag_schema_definition const *child = field->definition;
				byte *elements;
				long index;

				if (block->count <= 0)
					break;
				elements = addon_block_elements(walk->addon, block, (unsigned long)child->size);
				if (!elements)
				{
					walk->failed = TRUE;
					break;
				}
				for (index = 0; index < block->count && !walk->failed; index++)
					walk_element(walk, elements + index * child->size, child, (short)(depth + 1));
				break;
			}
			case _tag_schema_struct:
				walk_element(walk, at, field->definition, (short)(depth + 1));
				break;
			case _tag_schema_reference:
			case _tag_schema_tag_index:
				field_add(walk, at, field->type);
				break;
			}
		}
	}
}

static int field_compare(
	void const *a,
	void const *b)
{
	byte const *first = ((struct addon_field const *)a)->address;
	byte const *second = ((struct addon_field const *)b)->address;

	return first < second ? -1 : first > second;
}

/* the add-on's tags' references and tag indices made the game's (each one
once, though blocks the tags share are walked as each's), and its import
fields given the map's tags they name: FALSE (said) if one cannot be */
static boolean addon_fields_name(
	struct addon *addon)
{
	byte const *imports = addon->file + addon->header.import_fields.offset;
	struct addon_walk walk;
	long index, kept;
	boolean named = TRUE;

	csmemset(&walk, 0, sizeof(walk));
	walk.addon = addon;
	for (index = 0; index < addon->tag_count && !walk.failed; index++)
	{
		struct tag_schema_definition const *definition = addon_schema((unsigned long)addon->instances[index].group_tag);

		if (definition)
			walk_element(&walk, instance_root(&addon->instances[index]), definition, 0);
	}
	if (walk.failed)
	{
		error(_error_silent, "add-ons: %s's tags cannot be walked", addon->name);
		named = FALSE;
	}
	if (named && walk.field_count)
	{
		qsort(walk.fields, walk.field_count, sizeof(*walk.fields), field_compare);
		for (index = 0, kept = 0; index < walk.field_count; index++)
		{
			if (!kept || walk.fields[kept - 1].address != walk.fields[index].address)
				walk.fields[kept++] = walk.fields[index];
		}
		walk.field_count = kept;
	}
	/* each one naming one of the add-on's tags given that tag's handle (the
	validator made each one none or one of them) */
	for (index = 0; named && index < walk.field_count; index++)
	{
		long *index_field;

		if (walk.fields[index].type == _tag_schema_reference)
		{
			struct tag_reference *reference = (struct tag_reference *)walk.fields[index].address;

			reference->group_tag = (unsigned long)table_group((long)reference->group_tag);
			index_field = &reference->index;
		}
		else
			index_field = (long *)walk.fields[index].address;
		if (*index_field == NONE)
			continue;
		if (DATUM_INDEX_TO_ABSOLUTE_INDEX(*index_field) >= addon->tag_count)
			*index_field = NONE;
		else
			*index_field = addon->handles[DATUM_INDEX_TO_ABSOLUTE_INDEX(*index_field)];
	}
	/* the imports: none in the file, named by an import field */
	for (index = 0; named && index < (long)addon->header.import_fields.count; index++)
	{
		uint32_t offset = read_u32(imports + index * sizeof(struct addon_file_import_field));
		uint32_t import = read_u32(imports + index * sizeof(struct addon_file_import_field) + 4);
		boolean reference = (import & ADDON_FILE_IMPORT_REFERENCE_BIT) != 0;
		uint32_t import_index = import & ~(uint32_t)ADDON_FILE_IMPORT_REFERENCE_BIT;
		struct addon_field key;
		struct addon_field const *found;
		long *index_field;

		key.address = addon->tag_data + offset;
		key.type = 0;
		found = offset < addon->header.tag_data.count && import_index < addon->header.imports.count &&
			walk.field_count ? bsearch(&key, walk.fields, walk.field_count, sizeof(*walk.fields), field_compare) : NULL;
		/* (a reference's field named as a reference, a tag index's as one) */
		if (found && found->type != (reference ? _tag_schema_reference : _tag_schema_tag_index))
			found = NULL;
		if (!found)
		{
			error(_error_silent, "add-ons: %s's file is damaged (an import field that names no field)", addon->name);
			named = FALSE;
			break;
		}
		index_field = reference ? &((struct tag_reference *)key.address)->index : (long *)key.address;
		if (*index_field != NONE)
		{
			error(_error_silent, "add-ons: %s's file is damaged (an import field that names a tag of its own)",
				addon->name);
			named = FALSE;
			break;
		}
		*index_field = addon->imports[import_index];
	}
	if (walk.fields)
		free(walk.fields);
	return named;
}

/* a block of elements of element_size grown by one into memory of the
add-ons' (kept in grown, with the block as it was): the new element, or
NULL */
static byte *block_grow(
	struct addon_grown_block *grown,
	struct tag_block *block,
	long element_size,
	long maximum)
{
	byte *elements;

	if (block->count < 0 || block->count >= maximum)
		return NULL;
	elements = malloc((block->count + 1) * element_size);
	if (!elements)
		return NULL;
	if (!grown->elements)
	{
		grown->block = block;
		grown->original = *block;
	}
	if (block->count)
		csmemcpy(elements, xbox_pointer(block->address), block->count * element_size);
	csmemset(elements + block->count * element_size, 0, element_size);
	if (grown->elements)
		free(grown->elements);
	grown->elements = elements;
	block->address = XBOX_ADDRESS(elements);
	block->count++;
	return elements + (block->count - 1) * element_size;
}

static void block_put_back(
	struct addon_grown_block *grown)
{
	if (!grown->elements)
		return;
	*grown->block = grown->original;
	free(grown->elements);
	csmemset(grown, 0, sizeof(*grown));
}

static byte *seat_block_copy(
	struct addon const *addon,
	struct addon_seat_change *change,
	struct tag_block *block,
	long element_size)
{
	byte *copy;

	if (block->count <= 0 || change->copy_count == MAXIMUM_SEAT_COPIES ||
		!addon_block_elements(addon, block, (unsigned long)element_size))
	{
		block->count = 0;
		block->address = XBOX_NULL;
		return NULL;
	}
	copy = malloc(block->count * element_size);
	if (!copy)
		return NULL;
	csmemcpy(copy, xbox_pointer(block->address), block->count * element_size);
	change->copies[change->copy_count] = copy;
	change->originals[change->copy_count] = xbox_pointer(block->address);
	change->sizes[change->copy_count++] = (unsigned long)(block->count * element_size);
	block->address = XBOX_ADDRESS(copy);
	return copy;
}

/* the index in the graph of the animation named, or NONE */
static short graph_animation_find(
	byte const *graph,
	char const *name)
{
	struct tag_block const *animations = (struct tag_block const *)(graph + ANIMATION_GRAPH_ANIMATIONS_OFFSET);
	byte const *elements = xbox_pointer(animations->address);
	long index;

	for (index = 0; elements && index < animations->count && index < SHORT_MAX; index++)
	{
		if (!strncmp((char const *)elements + index * ANIMATION_BYTES, name, ADDON_FILE_STRING_BYTES))
			return (short)index;
	}
	return NONE;
}

static void seat_change_free(
	struct addon_seat_change *change)
{
	short copy;

	for (copy = 0; copy < change->copy_count; copy++)
		free(change->copies[copy]);
	if (change->elements)
		free(change->elements);
	csmemset(change, 0, sizeof(*change));
}

/* the add-on's seat added to the graph that lacks it, its animations the
graph's of their names: FALSE (said) if the graph lacks one */
static boolean addon_seat_add(
	struct addon *addon,
	struct addon_file_seat const *seat,
	byte *graph,
	char const *graph_name)
{
	struct tag_block *seats = (struct tag_block *)(graph + ANIMATION_GRAPH_UNIT_SEATS_OFFSET);
	byte const *animations = addon->file + addon->header.seat_animations.offset;
	struct addon_seat_change *change;
	byte *element;
	long index;

	if (addons_globals.seat_change_count == MAXIMUM_SEAT_CHANGES || seats->count < 0 || seats->count >= SHORT_MAX - 1)
		return FALSE;
	change = &addons_globals.seat_changes[addons_globals.seat_change_count];
	csmemset(change, 0, sizeof(*change));
	change->elements = malloc((seats->count + 1) * UNIT_SEAT_BYTES);
	if (!change->elements)
		return FALSE;
	if (seats->count)
		csmemcpy(change->elements, xbox_pointer(seats->address), seats->count * UNIT_SEAT_BYTES);
	element = change->elements + seats->count * UNIT_SEAT_BYTES;
	csmemcpy(element, addon->tag_data + seat->element_offset, UNIT_SEAT_BYTES);

	/* (its blocks of animation indices are the graph's own: copied, with
	its weapon classes and types, which point at them) */
	{
		struct tag_block *classes = (struct tag_block *)(element + UNIT_SEAT_WEAPON_CLASSES_OFFSET);
		byte *class_elements;

		seat_block_copy(addon, change, (struct tag_block *)(element + UNIT_SEAT_ANIMATIONS_OFFSET), sizeof(short));
		class_elements = seat_block_copy(addon, change, classes, WEAPON_CLASS_BYTES);
		for (index = 0; class_elements && index < classes->count; index++)
		{
			byte *class_element = class_elements + index * WEAPON_CLASS_BYTES;
			struct tag_block *types = (struct tag_block *)(class_element + WEAPON_CLASS_WEAPON_TYPES_OFFSET);
			byte *type_elements;
			long type_index;

			seat_block_copy(addon, change, (struct tag_block *)(class_element + WEAPON_CLASS_ANIMATIONS_OFFSET),
				sizeof(short));
			type_elements = seat_block_copy(addon, change, types, WEAPON_TYPE_BYTES);
			for (type_index = 0; type_elements && type_index < types->count; type_index++)
			{
				seat_block_copy(addon, change, (struct tag_block *)(type_elements + type_index * WEAPON_TYPE_BYTES +
					WEAPON_TYPE_ANIMATIONS_OFFSET), sizeof(short));
			}
		}
	}

	/* each animation the seat names, by its name in this graph, written in
	the copy of the block its index is in */
	for (index = 0; index < (long)seat->animation_count; index++)
	{
		struct addon_file_seat_animation animation;
		byte const *source;
		byte *field = NULL;
		short graph_index;
		short copy;

		csmemcpy(&animation, animations + (seat->first_animation + index) * sizeof(animation), sizeof(animation));
		animation.name[ADDON_FILE_STRING_BYTES - 1] = 0;
		source = addon->tag_data + animation.offset;
		for (copy = 0; copy < change->copy_count && !field; copy++)
		{
			if (animation.offset < addon->header.tag_data.count && source >= change->originals[copy] &&
				source + sizeof(short) <= change->originals[copy] + change->sizes[copy])
			{
				field = change->copies[copy] + (source - change->originals[copy]);
			}
		}
		graph_index = graph_animation_find(graph, animation.name);
		if (!field || graph_index == NONE)
		{
			error(_error_silent, "add-ons: %s's seat '%s' needs the animation '%s', which '%s' has not", addon->name,
				seat->label, animation.name, graph_name);
			seat_change_free(change);
			return FALSE;
		}
		csmemcpy(field, &graph_index, sizeof(graph_index));
	}

	change->seats = seats;
	change->original = *seats;
	seats->address = XBOX_ADDRESS(change->elements);
	seats->count++;
	addons_globals.seat_change_count++;
	error(_error_silent, "add-ons: %s's seat '%s' added to '%s' (%lu animations)", addon->name, seat->label, graph_name,
		(unsigned long)seat->animation_count);
	return TRUE;
}

/* whether the graph has a seat of the label */
static boolean graph_has_seat(
	byte const *graph,
	char const *label)
{
	struct tag_block const *seats = (struct tag_block const *)(graph + ANIMATION_GRAPH_UNIT_SEATS_OFFSET);
	byte const *elements = xbox_pointer(seats->address);
	long index;

	for (index = 0; elements && index < seats->count; index++)
	{
		if (!strncmp((char const *)elements + index * UNIT_SEAT_BYTES, label, ADDON_FILE_STRING_BYTES))
			return TRUE;
	}
	return FALSE;
}

/* the map's animation graph a biped of its table is animated by, or NULL */
static struct cache_file_tag_instance const *biped_graph(
	struct cache_file_tag_instance const *biped)
{
	struct _object_definition const *definition = instance_root(biped);
	long graph_index;

	if (biped->group_tag != BIPED_GROUP_TAG || !definition || definition->animation_graph.index == NONE)
		return NULL;
	graph_index = DATUM_INDEX_TO_ABSOLUTE_INDEX(definition->animation_graph.index);
	if (graph_index >= addons_globals.original_count ||
		addons_globals.original_instances[graph_index].group_tag != ANIMATION_GRAPH_GROUP_TAG ||
		!addons_globals.original_instances[graph_index].base_address)
	{
		return NULL;
	}
	return &addons_globals.original_instances[graph_index];
}

/* the add-on's seats added to the animation graphs of the map's bipeds that
lack them: FALSE (said) if one cannot be */
static boolean addon_seats_add(
	struct addon *addon)
{
	byte const *seats = addon->file + addon->header.seats.offset;
	long seat_index;

	for (seat_index = 0; seat_index < (long)addon->header.seats.count; seat_index++)
	{
		struct addon_file_seat seat;
		long index;

		csmemcpy(&seat, seats + seat_index * sizeof(seat), sizeof(seat));
		seat.label[ADDON_FILE_STRING_BYTES - 1] = 0;
		if (seat.element_offset > addon->header.tag_data.count ||
			addon->header.tag_data.count - seat.element_offset < UNIT_SEAT_BYTES ||
			seat.first_animation > addon->header.seat_animations.count ||
			seat.animation_count > addon->header.seat_animations.count - seat.first_animation)
		{
			error(_error_silent, "add-ons: %s's file is damaged (a seat outside it)", addon->name);
			return FALSE;
		}
		for (index = 0; index < addons_globals.original_count; index++)
		{
			struct cache_file_tag_instance const *graph = biped_graph(&addons_globals.original_instances[index]);

			/* (once for each graph, which bipeds share: one given the seat
			has it) */
			if (!graph || graph_has_seat(instance_root(graph), seat.label))
				continue;
			if (!addon_seat_add(addon, &seat, instance_root(graph), instance_name(graph)))
				return FALSE;
		}
	}
	return TRUE;
}

/* whether the graph has a weapon type of the label (as a unit's graph names
the weapons it holds) */
static boolean graph_has_weapon_type(
	byte const *graph,
	char const *label)
{
	struct tag_block const *seats = (struct tag_block const *)(graph + ANIMATION_GRAPH_UNIT_SEATS_OFFSET);
	byte const *seat_elements = xbox_pointer(seats->address);
	long seat_index;

	for (seat_index = 0; seat_elements && seat_index < seats->count; seat_index++)
	{
		struct tag_block const *classes = (struct tag_block const *)(seat_elements + seat_index * UNIT_SEAT_BYTES +
			UNIT_SEAT_WEAPON_CLASSES_OFFSET);
		byte const *class_elements = xbox_pointer(classes->address);
		long class_index;

		for (class_index = 0; class_elements && class_index < classes->count; class_index++)
		{
			struct tag_block const *types = (struct tag_block const *)(class_elements + class_index * WEAPON_CLASS_BYTES +
				WEAPON_CLASS_WEAPON_TYPES_OFFSET);
			byte const *type_elements = xbox_pointer(types->address);
			long type_index;

			for (type_index = 0; type_elements && type_index < types->count; type_index++)
			{
				if (!_strnicmp((char const *)type_elements + type_index * WEAPON_TYPE_BYTES, label,
					WEAPON_TYPE_LABEL_BYTES))
				{
					return TRUE;
				}
			}
		}
	}
	return FALSE;
}

/* a weapon add-on's weapon held by the players: said if a graph of the
map's bipeds has no weapon type of its label (a unit picks up only a weapon
its graph has animations for) */
static void addon_holders_check(
	struct addon const *addon)
{
	char label[WEAPON_TYPE_LABEL_BYTES + 1];
	long index;

	if (addon->kind != _addon_file_kind_weapon)
		return;
	csmemcpy(label, (byte const *)instance_root(&addon->instances[addon->header.root_tag]) + WEAPON_LABEL_OFFSET,
		WEAPON_TYPE_LABEL_BYTES);
	label[WEAPON_TYPE_LABEL_BYTES] = 0;
	for (index = 0; index < addons_globals.original_count; index++)
	{
		struct cache_file_tag_instance const *biped = &addons_globals.original_instances[index];
		struct cache_file_tag_instance const *graph = biped_graph(biped);

		if (graph && !graph_has_weapon_type(instance_root(graph), label))
		{
			error(_error_silent, "add-ons: %s's weapon is of the type '%s', which '%s' has no animations for: '%s' "
				"cannot hold it", addon->name, label, instance_name(graph), instance_name(biped));
		}
	}
}

/* the map's HUD globals' alternate icon text lists, once each */
static void icon_text_lists_find(
	void)
{
	long index;

	for (index = 0; index < addons_globals.original_count; index++)
	{
		struct cache_file_tag_instance const *instance = &addons_globals.original_instances[index];
		struct hud_globals_definition const *hud_globals = instance_root(instance);
		struct cache_file_tag_instance const *list;
		long list_index;
		short known;

		if (instance->group_tag != HUD_GLOBALS_GROUP_TAG || !hud_globals ||
			hud_globals->messaging.alternate_icon_text.index == NONE)
		{
			continue;
		}
		list_index = DATUM_INDEX_TO_ABSOLUTE_INDEX(hud_globals->messaging.alternate_icon_text.index);
		if (list_index >= addons_globals.original_count)
			continue;
		list = &addons_globals.original_instances[list_index];
		if (list->group_tag != UNICODE_STRING_LIST_GROUP_TAG || !list->base_address)
			continue;
		for (known = 0; known < addons_globals.icon_text_list_count; known++)
		{
			if (addons_globals.icon_text_lists[known].strings == &((struct string_list *)instance_root(list))->strings)
				break;
		}
		if (known == addons_globals.icon_text_list_count && known < MAXIMUM_ICON_TEXT_LISTS)
		{
			addons_globals.icon_text_lists[known].strings = &((struct string_list *)instance_root(list))->strings;
			addons_globals.icon_text_list_count++;
		}
	}
}

/* the index of the text (bytes, with its terminator) in the list, which is
given it if it lacks it: NONE if it cannot be */
static long icon_text_index(
	struct addon_icon_text_list *list,
	byte const *text,
	unsigned long bytes)
{
	struct addon_grown_block grown;
	struct string_list_entry *entry;
	struct string_list_entry const *entries = xbox_pointer(list->strings->address);
	byte *copy;
	long index;

	for (index = 0; entries && index < list->strings->count; index++)
	{
		byte const *existing = xbox_pointer(entries[index].string.address);

		if ((unsigned long)entries[index].string.size == bytes && existing && !memcmp(existing, text, bytes))
			return index;
	}
	if (list->text_count == MAXIMUM_ICON_TEXTS_ADDED || list->strings->count >= SHORT_MAX)
		return NONE;
	copy = malloc(bytes);
	if (!copy)
		return NONE;
	csmemcpy(copy, text, bytes);
	grown.block = list->strings;
	grown.original = list->original;
	grown.elements = list->elements;
	entry = (struct string_list_entry *)block_grow(&grown, list->strings, sizeof(struct string_list_entry), SHORT_MAX);
	if (!entry)
	{
		free(copy);
		return NONE;
	}
	list->original = grown.original;
	list->elements = grown.elements;
	list->texts[list->text_count++] = copy;
	entry->string.size = (long)bytes;
	entry->string.address = XBOX_ADDRESS(copy);
	return list->strings->count - 1;
}

/* each icon text index of the add-on's objects and seats made the index of
its text in the map's alternate icon texts, which are given those they
lack (a vehicle a map has not is named by none of its texts) */
static void addon_icon_texts_name(
	struct addon *addon)
{
	byte const *icon_texts = addon->file + addon->header.icon_texts.offset;
	byte const *texts = addon->file + addon->header.texts.offset;
	long added = 0;
	long index;

	if (!addons_globals.icon_text_list_count)
		return;
	for (index = 0; index < (long)addon->header.icon_texts.count; index++)
	{
		struct addon_file_icon_text icon_text;
		long text_index = NONE;
		long before;
		short list;
		short value;

		csmemcpy(&icon_text, icon_texts + index * sizeof(icon_text), sizeof(icon_text));
		if (icon_text.offset > addon->header.tag_data.count ||
			addon->header.tag_data.count - icon_text.offset < sizeof(short) ||
			icon_text.text_bytes < UTF16_UNIT_BYTES || icon_text.text_bytes > MAXIMUM_ICON_TEXT_BYTES ||
			icon_text.text_bytes % UTF16_UNIT_BYTES ||
			!within(icon_text.text_offset, icon_text.text_bytes, 1, addon->header.texts.count) ||
			texts[icon_text.text_offset + icon_text.text_bytes - 1] ||
			texts[icon_text.text_offset + icon_text.text_bytes - 2])
		{
			error(_error_silent, "add-ons: %s's file is damaged (an icon text outside it)", addon->name);
			return;
		}
		before = addons_globals.icon_text_lists[0].strings->count;
		for (list = 0; list < addons_globals.icon_text_list_count; list++)
		{
			long list_index = icon_text_index(&addons_globals.icon_text_lists[list], texts + icon_text.text_offset,
				icon_text.text_bytes);

			if (!list)
				text_index = list_index;
		}
		added += addons_globals.icon_text_lists[0].strings->count - before;
		value = (short)text_index;
		csmemcpy(addon->tag_data + icon_text.offset, &value, sizeof(value));
	}
	if (added)
		error(_error_silent, "add-ons: %s's %ld icon texts the map has not added to its own", addon->name, added);
}

/* the add-ons' tag of a group and name (the first add-on's that has it), and
the add-on that has it into *found, or NONE */
static long addon_tag_find(
	long group_tag,
	char const *name,
	struct addon const **found)
{
	short addon_index;

	for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
	{
		struct addon const *addon = &addons_globals.addons[addon_index];
		long tag;

		for (tag = 0; tag < addon->tag_count; tag++)
		{
			if (addon->instances[tag].group_tag == group_tag && !_stricmp(instance_name(&addon->instances[tag]), name))
			{
				if (found)
					*found = addon;
				return addon->handles[tag];
			}
		}
	}
	return NONE;
}

/* the name of the tag a handle names, in the table with the add-ons */
static XPTR(char) tag_name_address(
	long handle)
{
	long absolute_index = DATUM_INDEX_TO_ABSOLUTE_INDEX(handle);

	return absolute_index < addons_globals.count_with_addons ? addons_globals.instances[absolute_index].name : XBOX_NULL;
}

static long tag_name_length(
	long handle)
{
	char const *name = xbox_pointer(tag_name_address(handle));

	return name ? (long)strlen(name) : 0;
}

/* a vehicle the mutators place, added to the scenario's vehicles as its
first vehicle is placed (its bsps, its permutation) */
static void addon_vehicle_place(
	char const *map_name,
	struct scenario *scenario,
	struct port_mutator_place const *place)
{
	long vehicle = addon_tag_find(VEHICLE_GROUP_TAG, place->tag, NULL);
	struct tag_reference *reference = NULL;
	short palette_index;
	byte *placement;

	if (vehicle == NONE)
		vehicle = map_tag_find(VEHICLE_GROUP_TAG, place->tag);
	if (vehicle == NONE)
	{
		error(_error_silent, "add-ons: no vehicle '%s' to place on %s", place->tag, map_name);
		return;
	}
	/* its palette entry, the scenario's or a new one */
	for (palette_index = 0; palette_index < scenario->vehicle_palette.count; palette_index++)
	{
		reference = (struct tag_reference *)((byte *)xbox_pointer(scenario->vehicle_palette.address) +
			palette_index * VEHICLE_PALETTE_ENTRY_BYTES);
		if (reference->index == vehicle)
			break;
	}
	if (palette_index == scenario->vehicle_palette.count)
	{
		reference = (struct tag_reference *)block_grow(&addons_globals.vehicle_palette, &scenario->vehicle_palette,
			VEHICLE_PALETTE_ENTRY_BYTES, MAXIMUM_VEHICLE_PALETTE_ENTRIES);
		if (!reference)
		{
			error(_error_silent, "add-ons: %s's vehicle palette is full", map_name);
			return;
		}
		reference->group_tag = VEHICLE_GROUP_TAG;
		reference->name = tag_name_address(vehicle);
		reference->name_length = tag_name_length(vehicle);
		reference->index = vehicle;
	}
	/* the placement: as the scenario's first vehicle is placed (its bsps,
	its permutation), at the place's position and facing */
	placement = block_grow(&addons_globals.vehicles, &scenario->vehicles, VEHICLE_PLACEMENT_BYTES,
		MAXIMUM_VEHICLE_PLACEMENTS);
	if (!placement)
	{
		error(_error_silent, "add-ons: %s has as many vehicles placed as it can have", map_name);
		return;
	}
	if (scenario->vehicles.count > 1)
		csmemcpy(placement, xbox_pointer(scenario->vehicles.address), VEHICLE_PLACEMENT_BYTES);
	else
		((struct scenario_object_datum *)placement)->on_bsp_flags = 0xFFFF;
	{
		struct scenario_object_datum *object = (struct scenario_object_datum *)placement;

		object->palette_entry_index = palette_index;
		object->name_index = NONE;
		object->position.x = place->position[0];
		object->position.y = place->position[1];
		object->position.z = place->position[2];
		object->rotation.yaw = place->facing * (real)(3.14159265358979323846 / 180.0);
		object->rotation.pitch = 0.f;
		object->rotation.roll = 0.f;
	}
	error(_error_silent, "add-ons: '%s' placed on %s at (%.3f, %.3f, %.3f), facing %.1f degrees", place->tag,
		map_name, place->position[0], place->position[1], place->position[2], place->facing);
}

/* the item collection of a weapon add-on's that spawns its weapon (the
builder takes only those that spawn it alone), or NONE */
static long addon_item_collection(
	struct addon const *addon)
{
	long tag;

	for (tag = 0; tag < addon->tag_count; tag++)
	{
		if (addon->instances[tag].group_tag == ITEM_COLLECTION_GROUP_TAG)
			return addon->handles[tag];
	}
	return NONE;
}

/* a weapon the mutators place, added to the scenario's netgame equipment by
its item collection: spawned and respawned in every game type, as the map's
items are (game_engine.c's game_engine_update_item_spawn) */
static void addon_weapon_place(
	char const *map_name,
	struct scenario *scenario,
	struct port_mutator_place const *place)
{
	struct addon const *addon = NULL;
	long collection = NONE;
	struct scenario_netgame_equipment *equipment;

	if (addon_tag_find(WEAPON_GROUP_TAG, place->tag, &addon) != NONE)
		collection = addon_item_collection(addon);
	if (collection == NONE)
	{
		error(_error_silent, "add-ons: no weapon '%s' of an add-on's, with an item collection, to place on %s",
			place->tag, map_name);
		return;
	}
	equipment = (struct scenario_netgame_equipment *)block_grow(&addons_globals.netgame_equipment,
		&scenario->netgame_equipment, sizeof(struct scenario_netgame_equipment), MAXIMUM_NETGAME_EQUIPMENT);
	if (!equipment)
	{
		error(_error_silent, "add-ons: %s has as many items placed as it can have", map_name);
		return;
	}
	equipment->game_type[0] = NETGAME_EQUIPMENT_ALL_GAMES;
	equipment->run_time_spawned_item_index = NONE;
	equipment->position.x = place->position[0];
	equipment->position.y = place->position[1];
	equipment->position.z = place->position[2];
	equipment->facing = place->facing * (real)(3.14159265358979323846 / 180.0);
	equipment->item_collection.group_tag = ITEM_COLLECTION_GROUP_TAG;
	equipment->item_collection.name = tag_name_address(collection);
	equipment->item_collection.name_length = tag_name_length(collection);
	equipment->item_collection.index = collection;
	error(_error_silent, "add-ons: '%s' spawned on %s at (%.3f, %.3f, %.3f), facing %.1f degrees", place->tag,
		map_name, place->position[0], place->position[1], place->position[2], place->facing);
}

/* the vehicles and weapons the mutators on place on this map, added to its
scenario */
static void addons_place(
	char const *map_name,
	struct scenario *scenario)
{
	struct port_mutator_place *places = addons_set.places;
	long place_count = addons_set.place_count;
	long index;

	for (index = 0; index < place_count; index++)
	{
		places[index].map[sizeof(places[index].map) - 1] = 0;
		places[index].tag[sizeof(places[index].tag) - 1] = 0;
		if (_stricmp(places[index].map, map_name))
			continue;
		if (places[index].weapon)
			addon_weapon_place(map_name, scenario, &places[index]);
		else
			addon_vehicle_place(map_name, scenario, &places[index]);
	}
}

/* an add-on's slot among the weapons the custom loadout offers, or NONE */
static long addon_slot(
	struct addon const *addon)
{
	return addon->kind == _addon_file_kind_weapon ? addons_set.sources[addon->port_index].slot : NONE;
}

static void addon_dispose(
	struct addon *addon)
{
	if (addon->handles)
		free(addon->handles);
	if (addon->imports)
		free(addon->imports);
	if (addon->room)
		free(addon->room);
	if (addon->image)
		free(addon->image);
	if (addon->file)
		free(addon->file);
	csmemset(addon, 0, sizeof(*addon));
}

/* the add-on of a tag (by its handle), or NULL */
static struct addon const *addon_of(
	long tag_index)
{
	long absolute_index = DATUM_INDEX_TO_ABSOLUTE_INDEX(tag_index);
	short index;

	if (tag_index == NONE)
		return NULL;
	for (index = 0; index < addons_globals.count; index++)
	{
		struct addon const *addon = &addons_globals.addons[index];

		if (absolute_index >= addon->first_index && absolute_index < addon->first_index + addon->tag_count &&
			addon->handles[absolute_index - addon->first_index] == tag_index)
		{
			return addon;
		}
	}
	return NULL;
}

/* whether the map loaded is one add-ons are played on: the Xbox's
multiplayer maps */
static boolean addons_map_plays(
	long scenario_index)
{
	struct cache_file_tag_instance const *instance;
	struct scenario const *scenario;

	if (cache_file_tags_are_ce() || scenario_index == NONE ||
		DATUM_INDEX_TO_ABSOLUTE_INDEX(scenario_index) >= addons_globals.original_count)
	{
		return FALSE;
	}
	instance = &addons_globals.original_instances[DATUM_INDEX_TO_ABSOLUTE_INDEX(scenario_index)];
	scenario = instance_root(instance);
	return instance->group_tag == SCENARIO_GROUP_TAG && scenario && scenario->type == _scenario_type_multiplayer;
}

/* the add-ons' tags of the mutators on, after the map's */
static void addons_tags_load(
	char const *map_name,
	long scenario_index)
{
	long addon_count;
	long first_index;
	long first_salt = 0;
	long index;
	short addon_index;

	csmemset(&addons_globals, 0, sizeof(addons_globals));
	addons_set_for_map();
	addon_count = addons_set.count;
	if (!addon_count)
		return;
	addons_globals.original_instances = cache_files_tag_instances(&addons_globals.original_count);
	if (!addons_globals.original_instances || !addons_map_plays(scenario_index))
	{
		addons_globals.original_instances = NULL;
		addons_globals.original_count = 0;
		/* (a host's game plays none of them here, and says so) */
		if (game_connection() != _game_connection_network_client)
			addons_set.count = 0;
		return;
	}
	for (index = 0; index < addons_globals.original_count; index++)
	{
		long salt = (long)((unsigned long)addons_globals.original_instances[index].tag_index >> 16);

		if (salt > first_salt)
			first_salt = salt;
	}
	first_salt++;
	first_index = addons_globals.original_count;

	for (index = 0; index < addon_count && addons_globals.count < MAXIMUM_ADDONS; index++)
	{
		struct addon *addon = &addons_globals.addons[addons_globals.count];

		if (addon_file_read(addon, index) &&
			first_index + addon->tag_count <= UNSIGNED_SHORT_MAX / 2 &&
			addon_tags_check(addon) &&
			addon_imports_find(addon) &&
			addon_handles_make(addon, first_index, first_salt))
		{
			addon_resources_name(addon);
			if (addon_models_make(addon) && addon_fields_name(addon))
			{
				/* (again: a bitmap's tag index is a field of its schema, which
				the names took for one of the add-on's own; named before the
				models, for the copies of their multipurpose maps) */
				addon_resources_name(addon);
				error(_error_silent, "add-ons: %s: %ld tags added after the map's (from %ld), %lu of the map's named",
					addon->name, addon->tag_count, first_index, (unsigned long)addon->header.imports.count);
				first_index += addon->tag_count;
				first_salt += addon->tag_count;
				addons_set.sources[index].loaded = TRUE;
				addons_globals.count++;
				continue;
			}
		}
		error(_error_silent, "add-ons: %s is not added to %s", addon->name, map_name);
		addon_dispose(addon);
	}
	/* what the map plays: a client's, all its host's or it leaves
	(addons_network_missing); a host's, those it loaded, which its set then
	names (addons_network_set) */
	if (game_connection() == _game_connection_network_client)
	{
		addons_set.loaded = addons_globals.count;
	}
	else
	{
		short kept = 0;
		short source;

		for (source = 0; source < addons_set.count; source++)
		{
			if (!addons_set.sources[source].loaded)
				continue;
			for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
			{
				if (addons_globals.addons[addon_index].port_index == source)
					addons_globals.addons[addon_index].port_index = kept;
			}
			addons_set.sources[kept++] = addons_set.sources[source];
		}
		addons_set.count = kept;
	}
	if (!addons_globals.count)
		return;

	/* the table with the add-ons' tags after the map's */
	addons_globals.count_with_addons = first_index;
	addons_globals.instances = malloc(first_index * sizeof(*addons_globals.instances));
	if (!addons_globals.instances)
	{
		error(_error_silent, "add-ons: out of memory for the tag table");
		for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
			addon_dispose(&addons_globals.addons[addon_index]);
		addons_globals.count = 0;
		return;
	}
	csmemcpy(addons_globals.instances, addons_globals.original_instances,
		addons_globals.original_count * sizeof(*addons_globals.instances));
	for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
	{
		struct addon const *addon = &addons_globals.addons[addon_index];

		for (index = 0; index < addon->tag_count; index++)
		{
			struct cache_file_tag_instance *instance = &addons_globals.instances[addon->first_index + index];

			*instance = addon->instances[index];
			instance->group_tag = table_group(instance->group_tag);
			if (instance->group_tag == MODEL_GROUP_TAG)
				model_parents(instance->parent_group_tags);
			csmemset(instance->unused, 0, sizeof(instance->unused));
			/* (a tag the map has is the map's: this one is named by none) */
			instance->tag_index = addon_tag_own(addon, index) ? addon->handles[index] :
				DATUM_INDEX_NEW(addon->first_index + index, 0);
		}
	}
	cache_files_set_tag_instances(addons_globals.instances, addons_globals.count_with_addons);

	icon_text_lists_find();
	for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
		addon_icon_texts_name(&addons_globals.addons[addon_index]);
	for (addon_index = 0; addon_index < addons_globals.count; addon_index++)
	{
		if (!addon_seats_add(&addons_globals.addons[addon_index]))
			error(_error_silent, "add-ons: %s's riders sit without their seats' animations",
				addons_globals.addons[addon_index].name);
		addon_holders_check(&addons_globals.addons[addon_index]);
	}
	addons_place(map_name, instance_root(&addons_globals.original_instances[DATUM_INDEX_TO_ABSOLUTE_INDEX(
		scenario_index)]));
}

/* ---------- public code */

void addons_tags_loaded(
	char const *map_name,
	long scenario_index)
{
	addons_tags_load(map_name, scenario_index);
	addons_map_set = addons_set;
}

void addons_tags_unloaded(
	void)
{
	short index;

	for (index = addons_globals.seat_change_count - 1; index >= 0; index--)
	{
		struct addon_seat_change *change = &addons_globals.seat_changes[index];

		*change->seats = change->original;
		seat_change_free(change);
	}
	for (index = addons_globals.icon_text_list_count - 1; index >= 0; index--)
	{
		struct addon_icon_text_list *list = &addons_globals.icon_text_lists[index];
		short text;

		if (!list->elements)
			continue;
		*list->strings = list->original;
		free(list->elements);
		for (text = 0; text < list->text_count; text++)
			free(list->texts[text]);
	}
	block_put_back(&addons_globals.netgame_equipment);
	block_put_back(&addons_globals.vehicles);
	block_put_back(&addons_globals.vehicle_palette);
	if (addons_globals.instances)
	{
		cache_files_set_tag_instances(addons_globals.original_instances, addons_globals.original_count);
		free(addons_globals.instances);
	}
	/* (an Xbox map's: a Custom Edition map's are let go with its own) */
	if (addons_globals.models_made && !cache_file_tags_are_ce())
		ce_models_tags_unloaded();
	for (index = 0; index < addons_globals.count; index++)
		addon_dispose(&addons_globals.addons[index]);
	csmemset(&addons_globals, 0, sizeof(addons_globals));
}

boolean addons_read(
	long tag_index,
	long offset,
	long size,
	void *buffer)
{
	struct addon const *addon;

	if (!addons_globals.count)
		return FALSE;
	addon = addon_of(tag_index);
	if (!addon)
		return FALSE;
	/* (the validator checked every offset the tags hold: these are checked
	again, the game reading what it is given) */
	if (offset < 0 || size < 0 || (unsigned long)offset > addon->header.resources.count ||
		(unsigned long)size > addon->header.resources.count - (unsigned long)offset)
	{
		error(_error_silent, "add-ons: a read of %ld bytes at %ld outside %s's resources", size, offset, addon->name);
		csmemset(buffer, 0, size > 0 ? size : 0);
		return TRUE;
	}
	csmemcpy(buffer, addon->file + addon->header.resources.offset + offset, size);
	return TRUE;
}

boolean addons_bitmap_contains(
	void const *bitmap)
{
	return bitmap && addons_globals.count && addon_of(((struct bitmap_data const *)bitmap)->tag_index) != NULL;
}

boolean addons_vehicle(
	long definition_index)
{
	struct addon const *addon = addons_globals.count ? addon_of(definition_index) : NULL;

	return addon && addon->kind == _addon_file_kind_vehicle &&
		addon->handles[addon->header.root_tag] == definition_index;
}

long addons_weapon_definition(
	short slot)
{
	short index;

	if (slot < 0)
		return NONE;
	for (index = 0; index < addons_globals.count; index++)
	{
		struct addon const *addon = &addons_globals.addons[index];

		if (addon->kind == _addon_file_kind_weapon && addon_slot(addon) == slot)
			return addon->handles[addon->header.root_tag];
	}
	return NONE;
}

#else

void addons_tags_loaded(char const *map_name, long scenario_index)
{
	(void)map_name;
	(void)scenario_index;
#ifdef HALO_PORT_MUTATORS
	/* (a network client's host's add-ons, none of which this build plays:
	addons_network_missing) */
	addons_set_for_map();
	if (game_connection() != _game_connection_network_client)
		addons_set.count = 0;
	addons_map_set = addons_set;
#endif
}

void addons_tags_unloaded(void)
{
}

boolean addons_read(long tag_index, long offset, long size, void *buffer)
{
	(void)tag_index;
	(void)offset;
	(void)size;
	(void)buffer;
	return FALSE;
}

boolean addons_bitmap_contains(void const *bitmap)
{
	(void)bitmap;
	return FALSE;
}

boolean addons_vehicle(long definition_index)
{
	(void)definition_index;
	return FALSE;
}

long addons_weapon_definition(short slot)
{
	(void)slot;
	return NONE;
}

#endif

/* ---------- the custom loadout's menus */

short addons_loadout_weapon_count(
	void)
{
#ifdef HALO_PORT_MUTATORS
	long count = port_mutators_addon_count();
	short weapons = 0;
	long index;

	for (index = 0; index < count; index++)
	{
		if (port_mutators_addon_menu_kind(index) == 2)
			weapons++;
	}
	return weapons;
#else
	return 0;
#endif
}

char const *addons_loadout_weapon_name(
	short slot)
{
#ifdef HALO_PORT_MUTATORS
	long count = port_mutators_addon_count();
	short weapons = 0;
	long index;

	for (index = 0; index < count; index++)
	{
		if (port_mutators_addon_menu_kind(index) != 2)
			continue;
		if (weapons++ == slot)
			return port_mutators_addon_name(index);
	}
#endif
	return "";
}

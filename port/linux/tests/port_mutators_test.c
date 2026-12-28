/*
PORT_MUTATORS_TEST.C

The mutators' files (port/common/content/host/port_mutators.c), read from a
data root of folders made here: an add-on (addon) and its places ([[place]])
are read and checked, and a mutator whose add-on or places are not what the
game plays is refused with a line saying why. The add-on's file is only
looked for and its size taken, so a few bytes stand in for one.

The game's own (the log, the settings, the tag edits' check and the network
connection) are stood in for below. Run by tools/test_mutators.py, with the
data root's folder as its argument.
*/

#include "port_mutators.h"
#include "mutator_files.h"

#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
static char data_root[1024];
static const char *mutators_setting = "";
static short connection;

static void check(int condition, const char *what)
{
	if (!condition)
	{
		printf("not ok: %s\n", what);
		failures++;
	}
}

/* ---------- the game's, stood in for */

void platform_log(const char *format, ...)
{
	va_list arguments;

	va_start(arguments, format);
	vfprintf(stderr, format, arguments);
	va_end(arguments);
	fputc('\n', stderr);
}

const char *platform_data_root(void)
{
	return data_root;
}

const char *config_string(const char *name)
{
	return !strcmp(name, "game.mutators") ? mutators_setting : "";
}

int config_write(const char *name, const char *value)
{
	(void)name;
	(void)value;
	return 1;
}

int config_set(const char *name, const char *value)
{
	(void)name;
	(void)value;
	return 1;
}

char *config_file_read(const char *path, size_t *size)
{
	FILE *stream = fopen(path, "rb");
	long length;
	char *text;

	if (!stream)
		return NULL;
	fseek(stream, 0, SEEK_END);
	length = ftell(stream);
	fseek(stream, 0, SEEK_SET);
	text = (char *)malloc((size_t)length + 1);
	if (text && fread(text, 1, (size_t)length, stream) != (size_t)length)
	{
		free(text);
		text = NULL;
	}
	fclose(stream);
	if (!text)
		return NULL;
	text[length] = 0;
	*size = (size_t)length;
	return text;
}

/* (mutator_tags.c's, which needs the map's tags) */
int mutators_tag_edit_check(const unsigned char *edit, long size, char *reason, unsigned long reason_size)
{
	(void)edit;
	(void)size;
	(void)reason;
	(void)reason_size;
	return 1;
}

short game_connection(void)
{
	return connection;
}

/* (SDL's, which the stock mutators' copies are written with) */
bool SDL_SaveFile(const char *path, const void *bytes, size_t size)
{
	FILE *stream = fopen(path, "wb");
	int written;

	if (!stream)
		return 0;
	written = fwrite(bytes, 1, size, stream) == size;
	return fclose(stream) == 0 && written;
}

bool SDL_RenamePath(const char *from, const char *to)
{
	return rename(from, to) == 0;
}

bool SDL_RemovePath(const char *path)
{
	return remove(path) == 0;
}

/* one stock mutator, embedded, that names an add-on: the stock mutators are
their mutator.toml alone */
#define STOCK_TEXT "name = \"stocky\"\nformat = 3\naddon = \"stocky.cevehicle\"\n"
static unsigned int stock_words[(sizeof(STOCK_TEXT) + 3) / 4];
const struct mutator_file_embedded mutator_files_embedded[] =
{
	{ "stocky/mutator.toml", stock_words, sizeof(STOCK_TEXT) - 1 },
};
const unsigned int mutator_files_embedded_count = 1;

/* ---------- the folders */

static void file_write(const char *path, const char *bytes, size_t size)
{
	FILE *stream = fopen(path, "wb");

	check(stream != NULL, "a file of the test is written");
	if (!stream)
		return;
	fwrite(bytes, 1, size, stream);
	fclose(stream);
}

/* a mutator's folder: its mutator.toml, and an add-on's file of `size`
bytes where `addon` names one */
static void mutator_make(const char *folder, const char *toml, const char *addon, long size)
{
	char path[2048];

	snprintf(path, sizeof(path), "%s/mutators/%s", data_root, folder);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/mutators/%s/mutator.toml", data_root, folder);
	file_write(path, toml, strlen(toml));
	if (addon)
	{
		char bytes[64];
		long index;

		for (index = 0; index < (long)sizeof(bytes); index++)
			bytes[index] = (char)('a' + index % 26);
		snprintf(path, sizeof(path), "%s/mutators/%s/%s", data_root, folder, addon);
		if (size <= (long)sizeof(bytes))
			file_write(path, bytes, (size_t)size);
		else
		{
			/* (a large one sparse: only its size is looked at) */
			file_write(path, "", 0);
			check(truncate(path, size) == 0, "a large add-on's file is made");
		}
	}
}

/* the line a mutator, by its name, is refused with (else empty) */
static const char *refusal(const char *name)
{
	static char text[256];
	long index;

	for (index = 0; index < port_mutators_count(); index++)
		if (!strcmp(port_mutators_name(index), name))
		{
			port_mutators_status(index, text, sizeof(text));
			return text;
		}
	return "(not found)";
}

static void check_refusal(const char *name, const char *expected)
{
	char what[512];
	const char *got = refusal(name);

	snprintf(what, sizeof(what), "%s is refused with \"%s\" (it says \"%s\")", name, expected, got);
	check(!strcmp(got, expected), what);
}

#define PLACE_TEXT "[[place]]\nmap = \"bloodgulch\"\nvehicle = 'vehicles\\falcon\\falcon'\nposition = [1, 2, 3]\n"

static void mutators_make(void)
{
	char text[8192];
	int index;

	mutator_make("falcon",
		"name = \"Falcon\"\nformat = 3\naddon = \"falcon.cevehicle\"\n"
		"[[place]]\nmap = \"bloodgulch\"\nvehicle = 'vehicles\\falcon\\falcon'\n"
		"position = [35.75, -98.335, 1.0]\nfacing = -48.6\n"
		"[[place]]\nmap = \"bloodgulch\"\nvehicle = 'vehicles\\falcon\\falcon'\nposition = [99, -135, 2]\n",
		"falcon.cevehicle", 40);
	/* (its name in any case) */
	mutator_make("hook",
		"name = \"Hook\"\nformat = 4\naddon = \"Hook.CEWeapon\"\naddon_weapon_menu = false\n"
		"[[place]]\nmap = \"bloodgulch\"\nweapon = 'weapons\\hook\\hook'\nposition = [31.0, -88.0, 0.5]\n"
		"facing = 360\n",
		"Hook.CEWeapon", 12);
	mutator_make("dmr", "name = \"dmr\"\nformat = 4\naddon = \"dmr.ceweapon\"\naddon_weapon_menu = true\n",
		"dmr.ceweapon", 7);
	/* off: neither its add-on nor its places are the game's */
	mutator_make("off", "name = \"off\"\nformat = 3\naddon = \"off.cevehicle\"\n" PLACE_TEXT, "off.cevehicle", 5);

	mutator_make("hidden", "name = \"hidden\"\naddon = \".falcon.cevehicle\"\n", ".falcon.cevehicle", 5);
	mutator_make("folder", "name = \"folder\"\naddon = \"sub/falcon.cevehicle\"\n", NULL, 0);
	mutator_make("backslash", "name = \"backslash\"\naddon = 'sub\\falcon.cevehicle'\n", NULL, 0);
	mutator_make("number", "name = \"number\"\naddon = 3\n", NULL, 0);
	mutator_make("extension", "name = \"extension\"\naddon = \"falcon.map\"\n", "falcon.map", 5);
	mutator_make("bare", "name = \"bare\"\naddon = \".cevehicle\"\n", NULL, 0);
	mutator_make("missing", "name = \"missing\"\naddon = \"gone.cevehicle\"\n", NULL, 0);
	mutator_make("large", "name = \"large\"\naddon = \"large.cevehicle\"\n", "large.cevehicle",
		64L * 1024 * 1024 + 1);
	mutator_make("unplaced", "name = \"unplaced\"\n" PLACE_TEXT, NULL, 0);
	mutator_make("unknown",
		"name = \"unknown\"\naddon = \"a.cevehicle\"\n" PLACE_TEXT "rotation = 4\n", "a.cevehicle", 5);
	mutator_make("both",
		"name = \"both\"\naddon = \"a.cevehicle\"\n" PLACE_TEXT "weapon = 'weapons\\pistol\\pistol'\n",
		"a.cevehicle", 5);
	mutator_make("untagged",
		"name = \"untagged\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"bloodgulch\"\nposition = [1, 2, 3]\n",
		"a.cevehicle", 5);
	mutator_make("mapless",
		"name = \"mapless\"\naddon = \"a.cevehicle\"\n[[place]]\nvehicle = 'v'\nposition = [1, 2, 3]\n",
		"a.cevehicle", 5);
	mutator_make("unpositioned",
		"name = \"unpositioned\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"bloodgulch\"\nvehicle = 'v'\n",
		"a.cevehicle", 5);
	mutator_make("two",
		"name = \"two\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"b\"\nvehicle = 'v'\nposition = [1, 2]\n",
		"a.cevehicle", 5);
	mutator_make("far",
		"name = \"far\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"b\"\nvehicle = 'v'\n"
		"position = [1, 100001, 3]\n", "a.cevehicle", 5);
	mutator_make("nan",
		"name = \"nan\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"b\"\nvehicle = 'v'\nposition = [1, nan, 3]\n",
		"a.cevehicle", 5);
	mutator_make("infinite",
		"name = \"infinite\"\naddon = \"a.cevehicle\"\n[[place]]\nmap = \"b\"\nvehicle = 'v'\n"
		"position = [1, 2, -inf]\n", "a.cevehicle", 5);
	mutator_make("turned", "name = \"turned\"\naddon = \"a.cevehicle\"\n" PLACE_TEXT "facing = 361\n",
		"a.cevehicle", 5);
	mutator_make("facing_text", "name = \"facing_text\"\naddon = \"a.cevehicle\"\n" PLACE_TEXT "facing = \"north\"\n",
		"a.cevehicle", 5);
	mutator_make("long_map",
		"name = \"long_map\"\naddon = \"a.cevehicle\"\n[[place]]\n"
		"map = \"a_map_named_by_more_than_sixty_four_letters_which_no_map_file_is_called\"\nvehicle = 'v'\n"
		"position = [1, 2, 3]\n", "a.cevehicle", 5);
	snprintf(text, sizeof(text), "name = \"seventeen\"\naddon = \"a.cevehicle\"\n");
	for (index = 0; index < 17; index++)
		strncat(text, PLACE_TEXT, sizeof(text) - strlen(text) - 1);
	mutator_make("seventeen", text, "a.cevehicle", 5);
	snprintf(text, sizeof(text), "name = \"sixteen\"\naddon = \"a.cevehicle\"\n");
	for (index = 0; index < 16; index++)
		strncat(text, PLACE_TEXT, sizeof(text) - strlen(text) - 1);
	mutator_make("sixteen", text, "a.cevehicle", 5);
	mutator_make("place_text", "name = \"place_text\"\naddon = \"a.cevehicle\"\nplace = \"here\"\n",
		"a.cevehicle", 5);
	mutator_make("menu_vehicle", "name = \"menu_vehicle\"\naddon = \"a.cevehicle\"\naddon_weapon_menu = false\n",
		"a.cevehicle", 5);
	mutator_make("menu_alone", "name = \"menu_alone\"\naddon_weapon_menu = false\n", NULL, 0);
	mutator_make("menu_text", "name = \"menu_text\"\naddon = \"a.ceweapon\"\naddon_weapon_menu = \"no\"\n",
		"a.ceweapon", 5);
	mutator_make("scripted",
		"name = \"scripted\"\naddon = \"a.ceweapon\"\n[script]\nfile = \"main.hsc\"\n", "a.ceweapon", 5);
	mutator_make("empty", "name = \"empty\"\nformat = 3\n", NULL, 0);
}

static void test_refusals(void)
{
	check_refusal("Falcon", "");
	check_refusal("Hook", "");
	check_refusal("dmr", "");
	check_refusal("off", "");
	check_refusal("sixteen", "");
	check_refusal("hidden", "its addon is not a file's name beside its mutator.toml");
	check_refusal("folder", "its addon is not a file's name beside its mutator.toml");
	check_refusal("backslash", "its addon is not a file's name beside its mutator.toml");
	check_refusal("number", "its addon is not a file's name beside its mutator.toml");
	check_refusal("extension", "its addon is not a .cevehicle or a .ceweapon");
	check_refusal("bare", "its addon is not a file's name beside its mutator.toml");
	check_refusal("missing", "its addon's file is not there");
	check_refusal("large", "its addon's file is larger than 64 MB");
	check_refusal("unplaced", "it places vehicles or weapons but has no add-on");
	check_refusal("unknown", "a place of its has a key this build does not know");
	check_refusal("both", "a place of its names both a vehicle and a weapon");
	check_refusal("untagged", "a place of its does not name its map and a vehicle or a weapon");
	check_refusal("mapless", "a place of its does not name its map and a vehicle or a weapon");
	check_refusal("unpositioned", "a place of its has a position that is not three numbers");
	check_refusal("two", "a place of its has a position that is not three numbers");
	check_refusal("far", "a place of its has a position that is not three numbers a map may hold");
	check_refusal("nan", "a place of its has a position that is not three numbers a map may hold");
	check_refusal("infinite", "a place of its has a position that is not three numbers a map may hold");
	check_refusal("turned", "a place of its has a facing that is not -360 to 360 degrees");
	check_refusal("facing_text", "a place of its has a facing that is not -360 to 360 degrees");
	check_refusal("long_map", "a place of its is named by more than a place may hold");
	check_refusal("seventeen", "it places more vehicles and weapons than a mutator may");
	check_refusal("place_text", "its places are not a list of tables ([[place]])");
	check_refusal("menu_vehicle", "its addon_weapon_menu is only for a .ceweapon add-on");
	check_refusal("menu_alone", "its addon_weapon_menu is only for a .ceweapon add-on");
	check_refusal("menu_text", "its addon_weapon_menu is not true or false");
	check_refusal("scripted", "it runs a script, which this build does not play yet");
	check_refusal("empty", "it changes nothing this build plays");
	check_refusal("stocky", "a stock mutator has no add-on");
}

/* the add-ons and places of those on: falcon, Hook and dmr, in their
folders' order (dmr, falcon, hook) */
static void test_addons_on(void)
{
	struct port_mutator_place places[64];
	char name[64];
	char bytes[64];
	long count;

	check(port_mutators_addon_count() == 3, "the three add-ons on are the game's");
	check(port_mutators_addon_kind(0) == 2 && port_mutators_addon_menu_kind(0) == 2,
		"a weapon's kind is a weapon's, and it is a custom loadout's choice");
	check(port_mutators_addon_kind(1) == 1 && port_mutators_addon_menu_kind(1) == 1,
		"a vehicle's kind is a vehicle's");
	check(port_mutators_addon_kind(2) == 2 && port_mutators_addon_menu_kind(2) == -1,
		"addon_weapon_menu = false keeps a weapon out of the custom loadout's choices");
	check(port_mutators_addon_kind(3) == 0 && port_mutators_addon_menu_kind(3) == 0 &&
		port_mutators_addon_kind(-1) == 0, "there is no add-on past the last");
	check(port_mutators_addon_name(1) && !strcmp(port_mutators_addon_name(1), "Falcon"),
		"an add-on is called by its mutator's name");
	check(port_mutators_addon_name(3) == NULL, "there is no name past the last");
	check(port_mutators_addon_size(1, name, sizeof(name)) == 40 && !strcmp(name, "falcon.cevehicle"),
		"an add-on's size and file name are its file's");
	check(port_mutators_addon_size(2, name, sizeof(name)) == 12 && !strcmp(name, "Hook.CEWeapon"),
		"an add-on's file name is as its folder has it");
	check(port_mutators_addon_size(3, name, sizeof(name)) == 0 && !name[0], "there is no size past the last");
	memset(bytes, 0, sizeof(bytes));
	check(port_mutators_addon_read(1, bytes, 40) && bytes[0] == 'a' && bytes[39] == 'n',
		"an add-on's file is read whole");
	check(!port_mutators_addon_read(1, bytes, 39), "an add-on's file read at another size fails");
	check(!port_mutators_addon_read(3, bytes, 40), "there is no file past the last");

	count = port_mutators_places(places, 64);
	check(count == 3, "the places of the mutators on are the game's");
	if (count == 3)
	{
		check(!strcmp(places[0].map, "bloodgulch") && !strcmp(places[0].tag, "vehicles\\falcon\\falcon") &&
			!places[0].weapon, "a vehicle's place is read");
		check(fabsf(places[0].position[0] - 35.75f) < 0.001f && fabsf(places[0].position[1] + 98.335f) < 0.001f &&
			fabsf(places[0].position[2] - 1.f) < 0.001f && fabsf(places[0].facing + 48.6f) < 0.001f,
			"its position and facing are read");
		check(places[1].position[0] == 99.f && places[1].facing == 0.f, "a whole number is a position, facing 0");
		check(places[2].weapon && !strcmp(places[2].tag, "weapons\\hook\\hook") && places[2].facing == 360.f,
			"a weapon's place is read");
	}
	check(port_mutators_places(places, 2) == 2, "no more places are given than asked for");

	/* a network client plays its host's: none of its own, and none of the
	host's come yet */
	connection = 1;
	check(port_mutators_addon_count() == 0 && port_mutators_addon_kind(0) == 0, "a client has no add-ons");
	check(port_mutators_places(places, 64) == 0, "a client has no places");
	connection = 0;
}

int main(int argc, char **argv)
{
	char path[2048];

	if (argc < 2)
	{
		printf("usage: port_mutators_test <a folder for the data root>\n");
		return 2;
	}
	memcpy(stock_words, STOCK_TEXT, sizeof(STOCK_TEXT) - 1);
	snprintf(data_root, sizeof(data_root), "%s", argv[1]);
	mkdir(data_root, 0755);
	snprintf(path, sizeof(path), "%s/mutators", data_root);
	mkdir(path, 0755);
	mutators_make();
	mutators_setting = "falcon,hook,dmr,sixteen_off,stocky";
	port_mutators_scan();
	test_refusals();
	test_addons_on();
	if (failures)
	{
		printf("%d checks failed\n", failures);
		return 1;
	}
	printf("ok\n");
	return 0;
}

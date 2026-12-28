/*
ADDONS.H

Add-ons (GulchCE's docs/addons.md): the tags of the .cevehicle and .ceweapon
files of the mutators that are on, added to a multiplayer map's as it loads
(port/common/content/game/addons.c).
*/

#ifndef __ADDONS_H
#define __ADDONS_H
#pragma once

/* ---------- constants */

/* the builds that play them: the mutators', with Halo PC's conversions
(ce_models.c) and the validator's check of other tags than the map's */
#if defined(HALO_PORT_MUTATORS) && defined(HALO_CUSTOM_EDITION) && !defined(HALO_XBOX_CONSOLE) && \
	!defined(HALO_CONSOLE_NO_FORGE)
#define ADDONS_PLAYED
#endif

/* ---------- prototypes/ADDONS.C */

/* (each does nothing in a build that plays no add-ons) */

/* (cache_files.c) an Xbox map's tags loaded and checked, before the menus'
tags are added: the add-ons' tags added after the map's, the seats their
riders need added to the map's animation graphs, and their vehicles and
weapons placed in its scenario (scenario_index) where the mutators say */
void addons_tags_loaded(char const *map_name, long scenario_index);
/* (cache_files.c) after the menus' tags went: all of it taken back */
void addons_tags_unloaded(void);

/* (cache_file_read) a read of an add-on's tag's pixels or samples, made at
once from its file: FALSE if the tag is not an add-on's */
boolean addons_read(long tag_index, long offset, long size, void *buffer);
/* (xbox_texture_cache.c) whether a bitmap (bitmap_data) is an add-on's,
whose pixels are Halo PC's */
boolean addons_bitmap_contains(void const *bitmap);
/* (game_engine.c) whether a vehicle definition is an add-on's vehicle, which
the game type's vehicle sets let be placed where its mutator places it */
boolean addons_vehicle(long definition_index);

/* (game_engine.c) the definition of the add-on weapon at slot among those
the custom loadout offers, on this map: NONE if it has none there */
long addons_weapon_definition(short slot);

/* (the custom loadout's menus) the add-on weapons it offers, from the
mutators on, and the name of each: none in a build without add-ons */
short addons_loadout_weapon_count(void);
char const *addons_loadout_weapon_name(short slot);

/* ---------- network games (docs/delta/peer.md, Mutators) */

#ifdef HALO_PORT_MUTATORS
/* (a host's) the set its clients are sent: the add-ons its game plays
(playing: the map's; else the mutators on now) by their files' names, sizes
and SHA-256s, and their places, then the edits (edits_size bytes): into out,
at most maximum; how many bytes */
long addons_network_set(unsigned char *out, long maximum, unsigned char const *edits, long edits_size,
	boolean playing);
/* (a client's) the host's set's edits (*edits): their size, NONE if this
build cannot play the set */
long addons_network_edits(unsigned char const *set, long size, unsigned char const **edits);
/* (a client's, as its game begins) the name of an add-on its host plays that
its map was not given ("" if it cannot be said), else NULL */
char const *addons_network_missing(void);
#endif

#endif // __ADDONS_H

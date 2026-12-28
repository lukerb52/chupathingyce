# Mine

I'd like to

# AI
# Mutators: port GulchCE's mutators to Chupathingy

This pull request brings GulchCE's mutators into Chupathingy. It grows a
feature at a time: the work happens on my working branch,
[`lukerb52/chupathingyce:mutators`](https://github.com/lukerb52/chupathingyce/tree/mutators),
and each feature moves to this branch (`mutators-pr`) once it has been played
and tested. "In this pull request" below says which have. The scope, the Delta
numbers, the licence and the module are set out here so they can be agreed on
early. The code was largely written by an AI agent.

## What a mutator is

A mutator changes the rules of a game. It sets values in the tags of the map
being played, for example a weapon's rate of fire, a projectile's speed or a
decal's colour. It can also scale the nodes of objects (Big head) and turn on
a few effects the game has built in, such as how a player dies or the mark an
explosion leaves.

A mutator is only data: a `mutator.toml`. It can set nothing but a fixed list
of fields, and each value is checked against its field's type and range. So a
game with a mutator is no more than a map built with those values would be.

A mutator isn't a mod. A mod (`docs/mods.md`) changes what a map looks and
sounds like on one machine. A mutator changes how the game plays, so every
machine in a game has to play the same ones. The two are kept apart in code,
folders, settings and menus.

The design and the `mutator.toml` format are GulchCE's
(`mutators-playground-gulchce`, my own commits on GulchCE main). The four
stock mutators (`accurized_ma5b`, `big_head`, `paintball`,
`revolved_plasma_rifle`) are GulchCE's, byte for byte. The mutators in
[clmb-mutator-repo](https://github.com/lukerb52/clmb-mutator-repo) should keep
playing in both games: the same folders, the same keys and the same index
format.

## Scope

### Built on the working branch

- **Files and tag edits, local games.** `mutators/` and `stock_mutators/`,
  `mutator.toml` read and checked on top of `tag_schema`, and the edits made
  after a map's tags load and undone before the next map's. Tags a mutator
  adds or copies get room in the free end of the tag cache, inside the Xbox
  window, so LP64 builds work. Settings: `game.mutators`,
  `game.mutator_options`, and the `HALO_PORT_MUTATORS` build gate (off on
  consoles).
- **Poses, deaths, explosions and options.** Node scaling (with a memo for the
  node matrices it makes stale), death behaviours, explosion decals, and
  `[[option]]` percentages. Paintball is built in, as in GulchCE.
- **Menus.** MUTATORS in GAME SETUP (both menu sets, before the lobby and from
  the lobby's GAME SETUP row), and a MUTATORS section on the Guide's MODS
  page. The Guide's MODS page also gets a LOAD ORDER list, so mods can be
  turned on and off and reordered there.
- **Network games over Delta Peer.** The host's mutators are the game's (see
  below).
- **Dedicated server.** It hosts and sends the mutators in its
  `game.mutators`.

A mutator that needs something not built yet (an add-on or a script) shows
CAN'T PLAY, with the reason. It's refused whole and never half played.

### Later

1. **Add-ons and stock tags.** `.cevehicle`/`.ceweapon` files that add a
   vehicle or weapon with all its tags, and the game's hooks for placing them
   and offering them in ITEM OPTIONS and VEHICLE OPTIONS. Prototypes come
   first: tags in the Xbox window on 64-bit, whether GulchCE's file layouts
   can be converted on load, and the converters onto `ce_models.c`,
   `ce_resources.c`, `ce_hud.c` and `content_vorbis.c`.
2. **Native HS scripts.** Mutator scripts with their own compiler tables,
   stack and context. Map scripts compile and run exactly as before. These
   need a prototype against client prediction before anything else.
3. **Downloads and repositories.** Install mutators from a repository's
   `mutator-index.toml`, checking each file's size and SHA-256. The
   downloads are quarantined, as map downloads are.
4. **Dedicated server.** Playlists and game types that name mutators, and the
   web UI and `rcon` showing them.

### Not ported

- GulchCE's session agreement: network versions 32747/32748, its admission
  envelope, distributed messages 112/113, script input in relayed actions,
  and mutator files over map sharing. **The legacy protocol doesn't change.**
  Networked mutators use Delta Peer only.
- GulchCE's `network_mutators.c`, `mutator_share.c` and `mutator_protocol.c`,
  MCC sharing, the web port and the camera-protocol changes.
- `tools/harness`. Its tests are rewritten as `port/linux/tests/*_test.c` and
  `tools/test_*.py`.

## Delta numbers

All the capability bits are taken, and sending the edits themselves means a
client needs no files. So I'm asking for:

- **Mode bit `0x10`** (bit 4) of the modes field of HELLO and WELCOME, as
  `DELTA_WIRE_MODES_MUTATORS`, after the game modes' bits 0–3. As of
  `4536851a0` it's still free. `NETWORK_RULES_MODE_HEADHUNTER` has no mode
  bit yet. If Headhunter needs one, I'd like us to agree here which one it
  takes.
- **Message type 48, MUTATORS**, host to client. It carries the host's
  resolved edit bytes (at most 32 KiB) in 1 KiB pieces, with a generation
  number. When the set changes, all pieces are sent at once, at most 4 to a
  client a frame. Then the whole set is sent again every 5 seconds.

How it plays:

- The client's own build checks every edit with the same rules as a local
  `mutator.toml`, before any edit is made. It then plays the host's set in
  place of its own `game.mutators`. So a host can send nothing a
  `mutator.toml` couldn't say.
- The mutators are room-wide. A host whose set isn't empty drops machines
  without Delta or without the bit after their handshake window ends, with
  "This game plays mutators, which only a newer Chupathingy plays". A
  machine joining a game in progress waits until it has the whole set, for
  at most 10 s.
- A host that sends no set (OpenCE, an older Chupathingy) plays no mutators to
  its clients.

Both are written up in `docs/delta/peer.md` "Mutators" and in
`registry.md`/`.json` as "proposal, built in Chupathingy, not released".
They're tested by `delta_mutators_test.c`, `delta_fuzz.c` and
`tools/test_delta_mutators.py`.

Later phases will need two more numbers, which I'll ask for when they're
ready: a MUTATORS version 2 record that names add-ons by file name, size and
SHA-256, and a client-to-host MUTATOR_INPUT message (type 49) for script
controls.

## Licence

GulchCE is AGPL-3.0-or-later. Only my own lines in GulchCE come over, and I
relicense them to GPL-3.0-or-later. This pull request adds this row to
`docs/permissions.md`:

| Who | What | Terms | Permission since |
| --- | --- | --- | --- |
| clmb | His own code in GulchCE's mutators and add-ons (`mutators-playground-gulchce`): mutators, tag edits, poses, deaths, explosions, add-ons, mutator scripts and their tools | Relicensed by him to GPL-3.0-or-later; his lines only, others' code in GulchCE is not included | (date agreed) |

Anything in those files written by chestahh, OpenCE or other contributors is
either rewritten or covered by an existing row. No OpenCE code from after its
licence change is read. Most of the code is written new against Chupathingy's
own `tag_schema*`, `ce_*`, `pal_tags.c` and Delta code, not copied from
GulchCE.

## Rules this pull request keeps

- **Inert when off.** With no mutator on, nothing new is sent and no tag
  changes. The only file written is `stock_mutators/`.
  `tools/test_determinism.py` replays a stock game identically.
- **`source/` hooks.** Each one goes under `HALO_PORT_MUTATORS`, calls one
  function, and returns at once when no mutator is on. Every changed
  `source/` unit is listed below.
- **New units.** Every new compiled file gets a row in `tools/modules.txt`
  and the compile-flags baseline.
- **Commits.** `Mutators: what changed, in plain words`.

## In this pull request

Features come in this order. Each is ticked once it's on this branch.

- [ ] **mutator.toml files and their tag edits, in local games**, with the
  parser fuzzer (`port/linux/tests/mutators_fuzz.c`), `docs/mutators.md`
  without its network section, and the permissions row.
- [ ] **Poses, deaths, explosions and options.**
- [ ] **MUTATORS in GAME SETUP and the Guide's MODS page.**
- [ ] **Network games play the host's mutators, over Delta Peer**, with the
  `peer.md` and registry rows and `tools/crossplay_test.py`. Our builds play
  together, and OpenCE and 1.0.10 clients are refused cleanly.

Then add-ons, scripts, downloads and the server, as above.

Changed `source/` units: none yet.

Built and run on: none yet.

## Questions

1. **Module.** Should the units stay in `content` (`port/common/content/{game,host}/`,
   beside `mods.c` and `port_mods.c`, as now), or go in a new `modes/mutators`
   (`port/common/modes/mutators/`)?
2. **Delta numbers.** Can type 48 and mode bit `0x10` be registered?
3. **32-bit builds.** `HALO_PORT_MUTATORS` is on in the 32-bit desktop build.
   `tools/port_neutrality_check.py` shows 917 of 935 units byte-identical, but
   nine `source/` units differ: `cache_files`, `effects`, `game`,
   `network_client_manager`, `network_server_manager`, `object_types`,
   `objects`, `render_objects` (through `objects.h`'s inline
   `object_get_render_bounding_sphere`) and `units`. Should the gate be off
   in 32-bit builds, or does "byte-identical" mean only the byte-matching
   build, with the nine units listed in this pull request?
4. **Add-on bytes.** Should an add-on (10–14 MB) ever go over Delta, or only
   come from repositories? At TABLE's rate, Delta would take over 40 minutes
   for the 13.4 MB DMR.
5. **Scripts online.** Should the set carry a script's source (at most 32,767
   bytes) with its SHA-256, or should the client need the file locally,
   matched by SHA-256?

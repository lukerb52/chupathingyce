**What it does**

Brings gameplay mutators to Chupathingy. A mutator changes the rules of a
game. It sets values in the map's tags (a weapon's rate of fire, a
projectile's speed, a decal's colour), scales objects' nodes (Big head), and
turns on a few effects the game has built in (how a player dies, the mark an
explosion leaves).

A mutator is only data: a `mutator.toml`. It can set only a fixed list of
fields, and each value is checked against the field's type and range. So a
game with a mutator is no more than a map built with those values would be.
It isn't a mod: a mod changes how a map looks and sounds on one machine, while
a mutator changes how the game plays, so every machine in a game plays the
same ones. Mods and mutators are kept apart in code, folders, settings and
menus.

The design, the `mutator.toml` format and the four stock mutators
(`accurized_ma5b`, `big_head`, `paintball`, `revolved_plasma_rifle`, byte for
byte) are from my own work on GulchCE. The folders and keys are the same, so
a mutator written for GulchCE (such as those in
[clmb-mutator-repo](https://github.com/lukerb52/clmb-mutator-repo)) plays
here too, unless it needs an add-on or a script (see below).

This pull request grows a feature at a time. Work happens on
[`lukerb52/chupathingyce:mutators`](https://github.com/lukerb52/chupathingyce/tree/mutators),
and each feature moves to this branch once it has been played and tested:

- [ ] **Mutator files and their tag edits, in local games.** `mutators/` and
  `stock_mutators/`. Each `mutator.toml` is read and checked against
  `tag_schema`. The edits are made after a map's tags load and are undone
  before the next map's. Tags a mutator adds or copies get room at the free
  end of the tag cache, inside the Xbox window, so 64-bit builds work.
  Settings `game.mutators` and `game.mutator_options`. Build gate
  `HALO_PORT_MUTATORS`, off on consoles. `docs/mutators.md`, a parser fuzzer,
  and the permissions row below.
- [ ] **Poses, deaths, explosions and options.** Node scaling, death
  behaviours, explosion decals and `[[option]]` percentages. Paintball is
  built in, as in GulchCE.
- [ ] **Menus.** MUTATORS in GAME SETUP, in both menu sets, both before the
  lobby and from it. A MUTATORS section and a mods LOAD ORDER list on the
  Guide's MODS page.
- [ ] **Network games over Delta Peer.** The host's mutators are the game's,
  and the dedicated server sends its own.

A mutator that needs something not built yet (an add-on or a script) shows
CAN'T PLAY, with the reason. It is refused whole, never half played. Add-ons,
scripts, downloading mutators from repositories, and server playlists that
name mutators will come later.

With no mutator on, nothing new is sent and no tag changes. Every `source/`
hook is under `HALO_PORT_MUTATORS` and calls one function, which returns at
once when no mutator is on.

Not ported from GulchCE: its session agreement (network versions
32747/32748, the admission envelope, messages 112/113, mutator files over map
sharing), MCC sharing and the web port. The legacy protocol doesn't change.
Networked mutators use Delta Peer only.

*Delta numbers (proposed).* These are in `docs/delta/peer.md` "Mutators" and
`registry.md`/`.json` as "proposal, built in Chupathingy, not released":

- Mode bit `0x10` (bit 4) of HELLO's and WELCOME's modes field, after the
  game modes' bits 0–3. Headhunter has no mode bit yet; if it needs one, can
  we agree here which?
- Message type 48, MUTATORS, host to client. It sends the host's checked edit
  bytes (at most 32 KiB) in 1 KiB pieces, with a generation number. All
  pieces go out at once on a change, at most 4 to a client a frame, then the
  whole set again every 5 s. The client checks every edit with the same rules
  as a local `mutator.toml` before making any, then plays the host's set in
  place of its own.
- A host with mutators on drops machines without Delta or without the bit,
  with "This game plays mutators, which only a newer Chupathingy plays". A
  machine joining a game in progress waits up to 10 s for the whole set.

*Licence.* GulchCE is AGPL-3.0-or-later. Only my own lines come over, and I
relicense them to GPL-3.0-or-later. This adds a row to `docs/permissions.md`:

| Who | What | Terms | Permission since |
| --- | --- | --- | --- |
| clmb | His own code in GulchCE's mutators and add-ons (`mutators-playground-gulchce`) | Relicensed by him to GPL-3.0-or-later; his lines only, others' code in GulchCE is not included | (date) |

Most of the code is new, written against Chupathingy's own `tag_schema*`,
`ce_*` and Delta code. It was largely written by an AI agent.

*Questions:*

1. Should the units stay in the `content` module
   (`port/common/content/{game,host}/`, beside `mods.c`), or go in a new
   `port/common/modes/mutators/`?
2. Can type 48 and mode bit `0x10` be registered?
3. `HALO_PORT_MUTATORS` is on in the 32-bit desktop build, so nine `source/`
   units no longer build byte-identical: `cache_files`, `effects`, `game`,
   `network_client_manager`, `network_server_manager`, `object_types`,
   `objects`, `render_objects` and `units`. Should the gate be off in 32-bit
   builds, or is byte-identical only required of the byte-matching build?

**How it was tested** (platforms built and run)

Built on Linux, on `main` `ae73b0c88`:

- `ninja linux linux64 server` builds and links, with no warnings in the
  mutators' units.
- `tools/test_mutators.py` and `tools/test_delta_mutators.py` pass. Their C
  checks were run with UBSan only, because ASan couldn't start in the build
  sandbox. The maps test was skipped (no maps).
- `tools/test_port_config.py` (328 ok), `tools/test_console_gates.py` (44
  passed), `tools/modules.py check` and `tools/compile_flags.py check` pass.
- `tools/port_neutrality_check.py`: 917 of 935 units byte-identical. The
  nine `source/` units are those in question 3.

Not yet:

- The windows64, macos and android64_apk builds.
- `tools/test_determinism.py` and the fuzzers.
- Playing in a game, locally or online.
- The latest commit (copies kept past a BSP switch), made after the checks
  above.

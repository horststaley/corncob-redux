# Embedded original resources

`cockpit.img` is the unmodified `IMG/3D.IMG` from Corncob 3D 3.42.
SHA-256: `ead2f72e60ee99ab84ff47e8e0e00d7ed5aca67e0bb109923dc0d4a90cfa7c48`.
The shareware and Personal Companion retail 3.42 distributions share this resource.
Original game graphics and data are by Pie in the Sky Software and retain their
original copyright; any licence for the new C++ code does not relicense them.

CMake embeds the compressed bytes in the executable. No game installation or
Python interpreter is required to build or run it. The decoder follows RIMG's
repeat/literal stream; the regression check matches the 28,000 decoded bytes
previously verified against execution of the original DOS decoder.

`engine.dat` contains the original 3.42 data segment: model primitives, object
templates and tuning tables. It contains no executed original engine code.
The four `.cct` files are the unmodified base-game theatres. Their start positions,
objects and packed six-bit sky/ground colours are decoded by the C++ loader.
[provenance.json](provenance.json) records every source and SHA-256.

`tools/import_assets.py` refreshes these files from the sibling research workspace;
it is a development tool, not a build or runtime dependency.
`music/*.ogg` contains compact mono Vorbis recordings of the three original
AdLib scores. They are rendered offline from unchanged DOS music-driver commands,
with lossless FLAC masters retained in the research workspace. The recordings are
streamed from memory at runtime; the flight effects are still synthesized live.
Music is by James L. Collymore, copyright 1986–1991, and retains its original terms.
[music/provenance.json](music/provenance.json) records the source hashes, native
score boundaries and encoding settings.

`other_worlds.dat` contains the standalone expansion's original definitions,
briefings, demonstration recordings, documentation, artwork, palette files and
sound patches. Common fonts and unchanged resources fall back to the base pack.
[other_worlds_provenance.json](other_worlds_provenance.json) lists every included
file and its SHA-256. `tools/import_other_worlds.py` refreshes the pack.

`music/other_worlds/*.ogg` supplies VOYAGE3, HEAVENS and DAYBREAK, recorded with the
same original AdLib driver and the expansion's BNK835.BNK instrument bank.
[music/other_worlds/provenance.json](music/other_worlds/provenance.json) records
complete score boundaries and source/capture/master hashes. The original game
and music copyrights remain applicable to these resources.

The data-only source branches for slalom are bundled in
`src/resources/source_models.h`: farm, tree/detail helpers, tall Tet and blue
crater geometry, preserving all eight painter lists. The generated header is
935 bytes of model data plus identifiers; it does not contain engine instructions.
[source_models_provenance.json](source_models_provenance.json) records the
preserved source hashes. Regenerate it with the research workspace's
`tools/extract_source_models.py --cpp ../corncob-cpp`; it is not a build dependency.

# The app icon

`icon/` holds Corncob Redux's app icon: a corncob plane with leaf wings and a
propeller in a blue sky. It is original work made for this fork, drawn by
`tools/make_icon.py`, and takes nothing from the original game's assets. The
builds use `Corncob.icns` in macOS's `Corncob.app`, `corncob.ico` in Windows'
`corncob.exe`, and the PNGs from 16 to 512 px in the Linux package's hicolor
icon theme; `corncob-icon-1024.png` is the master the others are scaled from.
`corncob-icon-ios-1024.png`, the iOS app's icon, is the same picture without
the rounded square's frame and margin: the sky square alone, filling the image
with no transparency, as iOS rounds the corners itself.
[icon/provenance.json](icon/provenance.json) lists every file and its SHA-256.
`python3 tools/make_icon.py --check` confirms, with Pillow 11.2 or later, that
each file holds, pixel for pixel, what the generator draws; it is a
development tool, not a build dependency.

# COBWORKS, GEN-94's store

`worlds/cobworks/` holds COBWORKS, Home & Yard, GEN-94's giant
home-improvement store to fly through: its objects, the roof's forcefield
slabs among them (`cobworks.cct`), its briefing (`cobworks.twr`), and its
buildings and fittings as [world scenery](../docs/world-scenery.md)
(`cobworks.scenery`). It is written for this fork by `tools/make_cobworks.py`.
Its scenery, layout and briefing's text are original work and take nothing from
the original game's assets or from any real store; the briefing's first line,
the sun, gravity, air, stars and atmosphere, is Morning's, from the original's
`morning.twr`. Its objects place the original game's own object types, drawn
with their own models, as the original's worlds do: the runway pieces and ends,
the aircraft, the UFOs, the orb, the aliens, the ground vehicles and the roof's
forcefield slabs; none of those models is copied here. With replacement models
on, as in the GPU stills, the fork's own replacement models (models/) stand in
where it has one, such as the orb.
[worlds/cobworks/provenance.json](worlds/cobworks/provenance.json) lists every
file and its SHA-256; `python3 tools/make_cobworks.py --check` confirms that
each holds what the script writes. [docs/cobworks](../docs/cobworks) shows the
store.

# Stanfrost Shopping Center, GEN-245's mall

`worlds/snowmall/` holds GEN-245's open-air shopping centre at Christmas, under
falling snow: its objects (`snowmall.cct`), its briefing (`snowmall.twr`),
its shops, walkways, car parks, roads, trees and cars, and the snow, as [world
scenery](../docs/world-scenery.md) (`snowmall.scenery`), and the [models](../docs/replacement-models.md)
of the presents and the parked saucer of its missions on foot, GEN-323's
(`present.model`, `parked_saucer.model`). It is written for this
fork by `tools/make_snowmall.py`.

Its layout, where the buildings, walkways, car parks and roads are, follows a
real open-air mall's, from OpenStreetMap's data, simplified, turned and scaled:
© [OpenStreetMap contributors](https://www.openstreetmap.org/copyright), under
the [Open Database License 1.0](https://opendatacommons.org/licenses/odbl/1-0/).
The outlines in `tools/make_snowmall.py` and the layout in `snowmall.scenery` are
derived from that data and are under the same licence. Everything else is
original work: the names and signs are made up, and no real mall's, shop's or
city's name, logo or sign is used. The briefing's first line, the sun, gravity,
air, stars and atmosphere, is Morning's, from the original's `morning.twr`, but
for a smaller, paler sun. Its objects place the original game's own object types
as COBWORKS's do.
[worlds/snowmall/provenance.json](worlds/snowmall/provenance.json) lists every
file and its SHA-256; `python3 tools/make_snowmall.py --check` confirms that
each holds what the script writes. [docs/snowmall](../docs/snowmall) shows the
mall.

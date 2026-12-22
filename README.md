# Dynamic Wards - SKSE plugin

Copyright (C) 2026 izzydoingit. GPL-3.0-or-later, see `LICENSE`.

The plugin of Dynamic Wards; it ships with the mod and is required by it.

## What it does
- One neutral set of ward meshes, colored in memory: any color for any ward, a ladder per rank, opacity and
  transparency (the palettes are rebuilt on the graphics card, the glow set on the cached model). No plugin file,
  nothing in the save.
- The ward lights, made by the plugin on Community Shaders, ENB or Vanilla.
- A pick for each shield that raises a ward (Spellbreaker, the Shield of the Crusader, the Shield of Reman Cyrodiil):
  off (no ward), the normal dome or the 360 dome.
- Other casters' wards: followers, enemies, neutral casters and 18 faction groups can each wear a look of their own.
- A list of the mods whose wards were found; a ticked mod's wards keep their own look.
- An Advanced Settings file for the fine light values the menu does not show.

## Requires
SKSE and Address Library for SKSE Plugins; SKSE Menu Framework for the menu; powerofthree's Tweaks (editor IDs).
The 360 dome needs 360 Ward and 360 Ward Universal Patch SKSE.

## Settings
SKSE Menu Framework > Dynamic Wards, saved to `DynamicWards.ini` at once.

## Credits
The ward lights are made and registered the way [ReLight](https://github.com/TrumanGIT/ReLight) by Truman makes its
lights, used with his permission. Hooking an art effect's start to act before its model loads follows
[Light Placer](https://github.com/powerof3/LightPlacer) by powerofthree (GPL-3.0), used with his permission. Hearing
every character's graph events through the sink in his own vtable follows
[valhallaCombat](https://github.com/D7ry/valhallaCombat) by D7ry (BSD-3-Clause) and
[TK Dodge RE](https://github.com/max-su-2019/TK_Dodge_RE) by max-su-2019 (MIT); ours is written from the game's own call.

## Third-party files
`src/ReticleArcsAPI.h` is Reticle Arcs' add-on interface by Chiktabba, MIT licensed (the notice at its top), copied
unchanged. Reticle Arcs is not required.

`src/DevBenchAPI.h` and `src/DevBenchAPI.cpp` are devbench's own interface files, MIT licensed by
their author (see `src/DevBenchAPI.LICENSE.txt`) and copied unchanged. devbench is not required.

`src/SKSEMenuFramework.h` is SKSE Menu Framework's own header by Thiago Kaique, copied unchanged from
[SKSE-Menu-Framework-3-Example](https://github.com/QTR-Modding/SKSE-Menu-Framework-3-Example), MIT licensed
(see `src/SKSEMenuFramework.LICENSE.txt`).

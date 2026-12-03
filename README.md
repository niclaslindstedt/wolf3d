# Wolfenstein 3-D for macOS and Linux (id Software source release) — vanilla reference

Native macOS (Apple Silicon / x86_64) and Linux (x86_64 / aarch64) build of the original
Wolfenstein 3-D source released by id Software (https://github.com/id-Software/wolf3d, commit
`0516778`; the DOS game, v1.4). It is meant as a **vanilla reference**: you can check how the
original game works, looks and sounds. The game code in `wolf3d-src/WOLFSRC/` is id's, with only the
changes needed for a 32/64 bit compiler. The hardware it was written for is emulated in
`wolf3d-src/sdl/`: planar VGA (Mode X) memory and registers, the PIT timer interrupts, the keyboard
controller, the mouse driver, an AdLib (OPL2, via Nuked OPL3), a Sound Blaster Pro and the PC
speaker. The assembly routines (ray caster, sound interrupts, screen updates) are translated to C,
and the compiled sprite/wall scalers the game generates at run time are interpreted.

The first commit is the pristine upstream import, so `git diff <first commit>` shows every change.

## Requirements

macOS (Homebrew):

    brew install sdl2

Debian / Ubuntu:

    sudo apt install build-essential libsdl2-dev

## Game data (not included)

This repository contains source code only. Wolfenstein 3-D's game data is copyrighted: copy it
from your own copy of the full game (the `*.WL6` files):

    make data                            # from ~/Games/wolf3d
    make data GAMEDIR="/path/to/wolf3d"  # VSWAP.WL6, VGAGRAPH.WL6, GAMEMAPS.WL6, AUDIOT.WL6, ...

No full copy? The v1.4 shareware episode is free: `make shareware` downloads id's official
`1wolf14.zip` (md5-checked; needs `curl`, `unzip`, `7z`) into `wl1/`, and `make WOLF_VERSION=wl1`
builds for it.

The build matches the data's release: `WOLF_VERSION=apogee` (default; Apogee's v1.4, with "Read
This!") or `WOLF_VERSION=gt` (GT Interactive / id / Activision v1.4, which is what Steam and GOG
sell, and what id's source is configured for), or `WOLF_VERSION=wl1` (the shareware episode).

## Build and run

    make                      # build ./wolf3d  (make WOLF_VERSION=gt for GT/Activision data)
    make run                  # build if needed, then play (ARGS="-nowait -tedlevel 0")
    ./run.sh --fullscreen     # same as make run

The game's own command line parameters work as in DOS: `-nowait` (skip the intro screens),
`-tedlevel N -hard` (start on map N, 0 = E1M1), `-goobers` (debug keys: Tab+key), `-noal`, `-nosb`,
`-nomouse`, `-nojoys`. Port options start with `--` (`./wolf3d --help`): `--fullscreen`,
`--scale N`, `--nosound`, `--volume N`, `--datadir`, `--writedir`.

The picture is 320x200 shown 4:3, as on a VGA monitor. Alt/Cmd+Enter toggles fullscreen, Cmd+Q
quits (macOS), the mouse is captured while the window has focus. `CONFIG.WL6` and saved games
are written to `wl6/`. They are not compatible with the DOS version's files (different int sizes).

## Automation

    tools/agentshot.py --map e1m1 --pos 29.5 57.5 --angle 90 --weapon chaingun --pause --out /tmp/shot

This warps to the map, places the player, writes `/tmp/shot.png` and `/tmp/shot.json` (frame
timing, player and level state). See `AGENTS.md`.

## License

GPL v2: see `LICENSE` (id's source release, its GPL re-release, and Nuked OPL3 under LGPL 2.1).

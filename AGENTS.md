# Wolfenstein 3-D — vanilla reference

## Purpose

This directory is a **reference copy of the original Wolfenstein 3-D (1992; id Software's source
release of the DOS game, v1.4)**. Use it to check how the original game does things, and how it
looks, sounds and behaves: the ray caster, the compiled scalers, actors and their state machines,
doors and pushwalls, the menus, the sound manager (AdLib music, PC speaker and digitized sound
effects), file formats. Its value depends on it staying vanilla:

- **Do not "improve" the game code.** No gameplay or bug fixes, no renderer upgrades, no new
  features, no modernised defaults. Answer "how does Wolfenstein 3-D do X" from the code as id
  wrote it.
- The only acceptable changes are those needed to compile and run on modern macOS and Linux:
  64-bit correctness, compiler fixes, and the hardware layer. Keep them minimal and comment them
  (`// SDL port: ...`). Add any new deviation to the list below.
- When you cite behavior, cite file and function (e.g. `wolf3d-src/WOLFSRC/WL_ACT2.C:T_Chase`).

## Layout

```
wolf3d/
  Makefile           make / make data / make run / make clean  (wraps wolf3d-src/Makefile.sdl)
  run.sh             starts ./wolf3d (builds first if missing); extra args are passed through
  tools/agentshot.py automation: warp to a map, place the player, screenshot, frame timing, state
  .github/workflows/build.yml  CI: compile on Linux (gcc, clang, x86_64 + aarch64) and macOS; no game data
  wolf3d             built executable
  wl1/               shareware data (make shareware), git-ignored like wl6/
  wl6/               game data: local only, git-ignored, NEVER commit or publish
    *.WL6            VSWAP, VGAGRAPH, VGAHEAD, VGADICT, GAMEMAPS, MAPHEAD, AUDIOT, AUDIOHED (make data)
    CONFIG.WL6, SAVEGAM?.WL6   written by the game (your settings, saved games)
    agent/home/      write directory of tools/agentshot.py (its own config and saves)
  wolf3d-src/        source of https://github.com/id-Software/wolf3d (commit 0516778) + SDL2 port
    README.rst       id's release notes and the original license text
    WOLFSRC/         id's code (Borland C++ 3.1 project WOLF3D.PRJ); built files:
                     ID_CA ID_IN ID_SD ID_US_1 ID_VH ID_VL WL_ACT1 WL_ACT2 WL_AGENT WL_DEBUG WL_DRAW
                     WL_GAME WL_INTER WL_MAIN WL_MENU WL_PLAY WL_SCALE WL_STATE WL_TEXT (.C)
                     not built: ID_MM.C, ID_PM.C (replaced, see below), the *.ASM files (translated),
                     CONTIGSC.C, OLDSCALE.C, WOLFHACK.C, MUNGE.C, DETECT.C (not in the project)
    WOLFSRC/OBJ/     GAMEPAL.OBJ (the palette), SIGNON.OBJ (the signon screen): converted to C by
                     sdl/obj2c.c at build time
    Makefile.sdl     build file for this port (detects Darwin/Linux); output in wolf3d-src/build-darwin/
                     or build-linux/
    sdl/             the port (all new code lives here)
```

## Game data (never committed)

The repository contains **source code only**. The `*.WL6` files, configs and saved games are
git-ignored (`.gitignore` ignores the top-level `wl6/` and every `*.WL6`). Never add them, not
even with `git add -f`. Check `git status` before committing. To set up a checkout:

```
make data                          # GAMEDIR defaults to ~/Games/wolf3d
make data GAMEDIR=/path/to/wolf3d
```

This copies the `*.WL6` data files (not CONFIG.WL6 or saved games: the DOS files have 16 bit ints,
this build's have 32). On this machine the original install is `~/Games/wolf3d`: the registered
Apogee v1.4 (`WOLF3D.EXE` says "Please select Read This!"), six episodes.

`WOLF_VERSION` picks the release the build matches: `apogee` (default), `wl1` (below) or `gt` (`make
WOLF_VERSION=gt`; GT Interactive / id / Activision v1.4, the version Steam and GOG sell, and what
id's `VERSION.H` is set to: `GOODTIMES`). Both use the same file names and chunk counts; the
difference is in the menus (Read This!, F1 help vs. the boss key). The GT build shows a tenth main
menu line "None": with `GOODTIMES` the main menu has 9 items but `MainItems` says 10, so
`WL_MENU.C:DrawMenu` reads into `SndMenu`. That is how id's source behaves; left as is.

Without the full game (CI, cloud), use the **v1.4 shareware episode** (freely distributable by
id/Apogee):

```
make shareware                     # wl1/*.WL1 from ftp.gamers.org/pub/games/wolf3d/official/1wolf14.zip
make WOLF_VERSION=wl1              # build for it (UPLOAD defined, data in wl1/, maps e1m1..e1m10)
tools/agentshot.py --map e1m1 --out /tmp/w3d/sw     # agentshot follows ./wolf3d --version
```

`make shareware` checks the zip's md5 (`e6d75d885e408003d2f4751d8dfd1cb0`, as the Arch `wolf3d-shareware`
package) and unpacks the DeIce archive inside with `7z` (p7zip). Never commit the files either.
id's source has no graphics header for v1.4 shareware (its `GFXV_WL1.H` is an older 556-chunk
layout), so `sdl/GFXV_SW14.H` was made from `GFXV_WL6.H`: 156 chunks = the WL6 chunks plus the
twelve "Read This!" pictures of the README lump (names from `GFXV_WL1.H`) and only `T_ENDART1`;
every picture size in the shareware's pic table matches. Its sounds use `AUDIOWL6.H` (288 chunks;
the missing songs are stubs). CI runs the shareware build headless (`smoke` job, screenshots as an
artifact).

## Build and run

macOS: Homebrew `sdl2`. Linux (Debian/Ubuntu; x86_64 and aarch64, gcc or clang):
`sudo apt install build-essential libsdl2-dev`.

```
make                                   # build ./wolf3d
make CC=gcc                            # pick the compiler (Linux: gcc or clang)
make run                               # build if needed, then play (fails if wl6/VSWAP.WL6 is missing)
make run ARGS="-nowait -tedlevel 0 -hard"
./run.sh --fullscreen --scale 3
```

- Game parameters as in DOS (id's `US_CheckParm`/`MS_CheckParm`): `-nowait` (skip signon key, PG-13,
  title loop), `-tedlevel N` (start map N = (episode-1)*10 + map-1 and quit after it) with
  `-baby/-easy/-normal/-hard`, `-goobers` (Tab+key debug keys: G god, I items, W warp, N noclip, ...),
  `-noal -nosb -nopro -noss` (sound card detection), `-nomouse -nojoys`, `-nospr`.
- Port options (`--help`): `--datadir`, `--writedir`, `--fullscreen`, `--scale N`, `--nosound`
  (no audio device: AdLib and Sound Blaster are then not detected, sound is PC speaker, silent),
  `--volume N`, `--nomouse`, `--hidden` (no window), `--agent-*` (below).
- Display: 320x200 at 70 Hz, shown 4:3 (integer nearest upscale, then linear to the window).
  Alt/Cmd+Enter toggles fullscreen, Cmd+Q quits (macOS; no config written). Closing the window
  quits the same way. Quitting from the game's menu writes CONFIG.WL6 and prints the end screen
  (the text mode ad) to the terminal.
- Timing is the original's: `TimeCount` runs at 70 Hz from the timer interrupt, the game renders
  as fast as tics allow (at most 70 fps). Mouse motion is passed 1:1 as mickeys.

## Agent tooling

Use this to look at how the original game renders a place, or to measure it.
`screencapture` does not work from the agent sandbox, so always use these tools.
No display is needed: `--hidden` creates no window (works on headless Linux), sound goes to SDL's
`dummy` audio driver (the emulated sound cards still run, at real time).

### tools/agentshot.py (start here)

```
tools/agentshot.py --map e1m1 --out /tmp/w3d/e1m1
tools/agentshot.py --map e1m1 --pos 29.5 57.5 --angle 90 --weapon chaingun --pause --bench 200 --out /tmp/w3d/shot
tools/agentshot.py --map e2m3 --skill baby --viewsize 20 --scale 2 --out /tmp/w3d/big
tools/agentshot.py --map e1m1 --cmd "press up 35" --cmd "press space 2" --settle 70 --ents --out /tmp/w3d/door
tools/agentshot.py --menu --settle-ms 1500 --out /tmp/w3d/signon     # no map: the screen after N ms
```

It runs `./wolf3d --hidden --writedir wl6/agent/home -nowait -tedlevel N -hard` (your CONFIG.WL6 is
not read: view size 15, default keys) with an agent script that:

1. waits for the first 3-D frame (`ready`), enables god mode (`--no-god` to skip)
2. selects the weapon (`weapon`, giving it if needed, + 99 ammo), sets `--viewsize`
3. runs `setpos`, then any `--cmd` lines
4. waits `--settle` frames (default 35: the fizzle-in after the level loads), `setpos` again
5. with `--pause`, freezes the world (the game logic stops; only ThreeDRefresh runs)
6. measures `--bench` frames (default 70), writes `--ents`, captures the screenshot, quits

Outputs: `<out>.png` (320x200 as in video memory; `--scale N` = 320x240*N, 4:3), `<out>.json`,
`<out>.log` (the game's stdout: every agent command), `<out>.ents.json` with `--ents`. The JSON is
also printed. Exit code 0 means success. A run takes about 1-3 s.

- `--map`: `e1m1`..`e6m10` (m10 is the secret level) or the tedlevel number 0-59. `--skill`
  baby/easy/normal/hard or 0-3 (default hard: all actors present).
- Positions are in tiles, x east, y south; the middle of tile (29,57) is 29.5 57.5 (fixed point
  `x_fixed`/65536 in the JSON). `--angle` in degrees: 0 east, 90 north, 180 west, 270 south
  (`WL_DEF.H` ANGLES 360). `state.setpos` in the JSON is a ready-to-use command. E1M1 starts at
  29.5 57.5 facing 0 (east).
- `setpos` moves the player without thrust: sets x/y/angle and calls `WL_AGENT.C:Thrust (0,0)`
  for the tile and area number (it doesn't clip against walls: a position inside a wall shows the
  wall's inside).

JSON fields:
- `bench`: `frames`, `seconds`, `fps`. Running: `frame_ms` (time between frames shown; capped at
  70 fps by `WL_DRAW.C:CalcTics`, which waits for a tic). With `--pause`: `render_ms` = time of
  one `WL_DRAW.C:ThreeDRefresh` (clear, ray cast + walls, sprites, weapon, page flip), and `fps`
  is uncapped. `visible_actors_avg` / `visible_statics_avg`: actors with FL_VISABLE and statics
  on traced tiles (spotvis), per frame.
- `state`: episode/level/map/tedlevel, `mapname` (from GAMEMAPS), difficulty, x/y/angle,
  x_fixed/y_fixed, tilex/tiley, areanumber, setpos, health/ammo/lives/score/keys, weapon,
  bestweapon, weaponframe, kills/secrets/treasure and their totals, actors, visible counts,
  playstate (`exit_t`), godmode, noclip, paused, level_time_tics (gamestate.TimeCount), frames,
  timecount, viewsize/viewwidth/viewheight.
- `ents` (`--ents`): every actor in the object list (player first): class (`classtype` without
  `obj`), x/y, tile, dir, angle, hitpoints, shape (the state's sprite number), active, shootable,
  visible, attackmode, ambush, area.

### Agent commands (wolf3d-src/sdl/agent.c; not in vanilla)

`./wolf3d --hidden --agent-script FILE` or `--agent-cmd "CMD"` (repeatable). The script runs on its
own thread; commands that touch the game run on the game thread between frames (the port's
`PM_NextFrame`, called once per frame by `ThreeDRefresh`, calls `Agent_Frame`).

| Command | Effect |
|---|---|
| `ready` | Wait for the first 3-D frame. |
| `wait N` | Wait N 3-D frames (also counts frames while paused). |
| `sleep MS` | Wait MS milliseconds (menus, intro screens). |
| `key K down\|up` | XT scan code make/break on the keyboard port + IRQ 1 (id's `INL_KeyService` sees it). Keys: up down left right ctrl/fire alt/strafe shift/run space/use enter esc tab backspace pageup pagedown home end f1-f10 0-9 a-z, or `0x..` (0x100 = E0 prefix). |
| `press K N` | Hold K for N frames. |
| `tap K [MS]` | Press and release (60 ms): for menus. |
| `setpos X Y [ANGLE]` | Move the player (tiles, degrees). |
| `god [0\|1]`, `noclip [0\|1]` | The debug flags `godmode`, `noclip`. |
| `give ammo [N]` / `health [N]` / `keys` / `all` / WEAPON | Through `GiveAmmo`, `HealSelf`, `GiveKey`, `GiveWeapon`. |
| `weapon NAME` | Select knife/pistol/machinegun/chaingun (or 1-4); gives it if needed. |
| `viewsize N` | `NewViewSize (N)` + `DrawPlayScreen` (4-20). |
| `pause [0\|1]` | Freeze: Agent_Frame keeps calling `ThreeDRefresh` without returning to `PlayLoop`. |
| `bench N [FILE]` | Measure N frames, write bench + state JSON. |
| `info [FILE]`, `ents [FILE]` | State / actor JSON (stdout without FILE). |
| `capture FILE.png [SCALE]` | The displayed picture (CRTC start address, DAC palette). |
| `quit` | Exit now (no CONFIG.WL6 written). |

Other options: `--agent-seed N` (start index of the random table, `US_InitRndT`; default the
clock, as in DOS; same seed + same inputs gives the same `US_RndT` sequence, but the game is
real-time, so runs are not frame-exact), `--agent-timeout SEC` (exit 3 if not done; default 60).
`WOLF_SNDDUMP=file.raw` writes the mixed audio (s16 stereo 44.1 kHz) for checking sound.

## The emulated PC (wolf3d-src/sdl/)

| File | What |
|---|---|
| `port.h` | What Borland C/DOS gave: `far/near/huge/_seg/interrupt` (empty), `MK_FP`/`peek`/`poke` on 1 MB of low memory (BIOS data area, interrupt table, text screen B800), `inportb/outportb`, `setvect/getvect`, `geninterrupt` + `_AX`.. pseudo registers, `findfirst`, `itoa`, `_fmemcpy`, conio, `puts`/`printf` to the text screen. Included by `ID_HEADS.H`. |
| `pc.c` | VGA (4 planes x 64 KB, map mask, read map, write modes 0/1 with latches, bit mask, CRTC start/offset, pel panning, DAC, 3DAh retrace at 70.086 Hz from the clock, int 10h modes 13h/3), PIT channels 0/2, PIC mask/vectors, CLI/STI as a recursive lock, the timer thread (IRQ 0 at the rate the game programs: 140/700/7000 Hz), keyboard port 60h + IRQ 1, int 33h mouse, int 21h time, the text screen dump on exit. |
| `snd_sdl.c` | AdLib (Nuked OPL3 `opl3.c`, OPL2 mode, timer status bits for detection), Sound Blaster Pro (DSP reset/commands 40h/14h/D0h/D4h/D1h, mixer: voice volume = stereo position, IRQ 7 per DMA block), PC speaker (PIT ch2 square wave gated by port 61h). Writes are timestamped (the timer tick's time) and replayed sample-accurately ~30 ms behind. |
| `sys_sdl.c` | `main`: SDL window, scan-out (planes at the CRTC start -> 4:3), events -> XT scan codes (E0/E1 prefixes, Pause), mouse -> int 33h; files (data dir / write dir, case-insensitive DOS names); runs id's `main` (renamed `id_main`) on a game thread. |
| `id_mm.c` | Replaces `ID_MM.C`: blocks are `calloc`ed and never move or get purged (same interface; `mminfo.mainmem` reports 576 KB; the Tab+M memory map, `MM_ShowMemory`, shows nothing). |
| `id_pm.c` | Replaces `ID_PM.C`: VSWAP pages are loaded on first use (`PM_Preload` loads the rest, driving the "Get Psyched" bar), no EMS/XMS; `PM_NextFrame` calls the agent hook. |
| `wl_dr_a.c` | `WL_DR_A.ASM:AsmRefresh`, the ray caster, with the assembly's 16/32 bit arithmetic. |
| `scaler.c` | Interprets the compiled scalers `WL_SCALE.C:BuildCompScale` generates (`mov al,[si+n]` / `mov [es:di+n],al` / `retf`), including the RETF patching of `ScaleLine`. |
| `id_vl_a.c`, `id_vh_a.c`, `id_sd_a.c`, `id_us_a.c`, `wl_asm.c` | `ID_VL_A.ASM` (VL_WaitVBL, VL_SetCRTC, VL_SetScreen, VL_ScreenToScreen, VL_VideoID), `ID_VH_A.ASM` (VH_UpdateScreen), `ID_SD_A.ASM` (the three timer ISRs: time, sound effects, music sequencer, PC digitized sound), `ID_US_A.ASM` (rndtable, US_RndT), `WL_ASM.ASM` (CheckIs386, jabhack2: no-ops). |
| `obj2c.c` | Build tool: `OBJ/GAMEPAL.OBJ` and `OBJ/SIGNON.OBJ` (OMF) to C arrays. |
| `agent.c` | The agent commands above. |

Threads: main (display, input), game (id's code), pit (timer interrupts), SDL audio (OPL/SB/speaker
mixing; the SB end-of-block interrupt), agent. id's code was written for interrupts arriving at any
time, and that is what these threads do; "interrupts disabled" (`asm cli`, `pushf/cli/popf`) is a
recursive lock that every interrupt takes.

## Deviations from upstream id source

To see the exact edits, diff against the first commit (pristine import of id-Software/wolf3d
0516778). Every edited line in id's files carries a `SDL port` comment, except the mechanical
ones listed first.

Mechanical (all files):
- Borland headers (`<ALLOC.H>`, `<DOS.H>`, `<IO.H>`, `<MEM.H>`, `<CONIO.H>`, `<VALUES.H>`, `<DIR.H>`,
  `<BIOS.H>`) replaced by `sdl/port.h`; `#include "wl_def.h"` upper-cased; the DOS end-of-file
  bytes (0x1A) removed from `VERSION.H`, `FOREIGN.H`, `F_SPEAR.H`, `WOLFGTV.H`.
- `ID_HEADS.H`/`ID_HEAD.H`: `#define long int` (Borland's long is 32 bits), `word` = `unsigned short`,
  `longword` = `unsigned int`. Pointers to `unsigned` data (`unsigned far *` / `huge *` / `_seg *`:
  map planes, shape tables, RLEW/Carmack data) became `word` pointers.
- Borland lvalue casts rewritten: `&(memptr)x` -> `(memptr *)&x`; `(unsigned)actorat[x][y] = v` ->
  `*(uintptr_t *)&actorat[x][y] = v` (reads cast to `uintptr_t`).
- Compiler flags: `-fwrapv` (16/32 bit wrap-around arithmetic), `-fcommon`, `-fno-strict-aliasing`.

64 bit / file formats:
- On-disk structures keep their 16 bit fields: `pictabletype`, `fontstruct` (`short`), `maptype`,
  `mapfiletype` (packed), `huffnode`, `t_compshape`, `t_compscale`, the sound chunk headers in
  `ID_SD.H` (packed).
- `ID_CA.C`: `CA_FarRead/CA_FarWrite` use read/write; `CAL_OptimizeNodes` keeps node numbers
  (a pointer doesn't fit a 16 bit node) and `CAL_HuffExpand` follows them as indexes; HuffExpand,
  RLEWexpand and the Carmack expander's byte reads in C; `CA_CacheScreen` decompresses straight
  into the four planes as before (screenhack).
- `ID_SD.C`: `SoundTable` is `byte **` (was `word *` holding segments); `SD_PlaySound` and
  `SDL_SetupDigi` use the pointers instead of `MK_FP(seg,0)`; `SDL_SBPlaySeg` hands the buffer to
  the emulated DMA controller (no physical address, no 64 KB page split).
- `WL_MAIN.C`: saved games store `actorat[][]`, `laststatobj`, the statics' `visspot` and the
  actors' `state/next/prev` as offsets (the DOS executable always loaded at the same address; a
  64 bit one doesn't); `LoadTheGame` copies an actor without its links using
  `sizeof - 2*sizeof(pointer)` (was `- 4`). Saves and configs are not compatible with DOS's.
- `WL_DRAW.C`: `postsource` (a far pointer: page segment + texture offset) is `postsourcepage` +
  the offset; `FixedByFrac`, the `idiv [nx+1]` height divides, `ScalePost`, `VGAClearScreen`, the
  spotvis clear and the CRTC flip in C. `WL_SCALE.C`: `fullscalefarcall`/`linescale` point at the
  scaler (`sdl/scaler.c` runs it), `linecmds` split into shape + offset.
- `WL_STATE.C:TryWalk`: `temp` (an `actorat` value: pointer or tile) is `uintptr_t`.
- `ID_US_1.C`: `ParmStrings`/`ParmStrings2` get the `""` terminator `US_CheckParm` needs (it read
  into whatever followed); `US_Print`/`US_CPrint` cut lines in a copy of the string (they wrote
  into string literals, which are read-only now).
- `WL_MAIN.C:Quit` treats `Quit (NULL)` (menu quit, `-tedlevel` end, debug keys) as `""`: it read
  `*error`, which in DOS was DS:0, kept zero by Borland's startup code; here it was a NULL
  dereference (segmentation fault on quit).
- `ID_VL.C:VL_MaskedToScreen` (unused) initialises `mask` like `VL_MemToScreen` (it was
  uninitialised).

Hardware access (`ID_VL.C`, `ID_VH.C`, `ID_IN.C`, `ID_SD.C`, `WL_DRAW.C`, `WL_SCALE.C`,
`WL_DEBUG.C`, `WL_MAIN.C`, `ID_US_1.C`): inline assembly translated to C that uses the same ports
(`outportb/inportb`, `geninterrupt(0x10)`), video memory through `VGA_Read/VGA_Write` (offsets
instead of `byte far *` into A000), `asm pushf/cli/popf` -> `PC_Cli/PC_Popf`; the
`VGAMAPMASK/VGAREADMAP/VGAWRITEMODE` macros in C; `movedata` to B800 -> `memcpy(MK_FP(0xb800,..))`;
`main` -> `id_main`. Variables an interrupt writes and a loop polls are `volatile`: `TimeCount`,
`Keyboard[]`, `LastScan`, `LastASCII`, `Paused`, `SoundNumber`, `DigiNumber`, `DigiPlaying`,
`pcSound`, `alSound`.

Build configuration: `VERSION.H` defines `GOODTIMES` unless `WOLF_APOGEE` (`make
WOLF_VERSION=apogee`, the default here), and `UPLOAD` with `WOLF_SHAREWARE` (`WOLF_VERSION=wl1`,
which also sets `WOLF_APOGEE`); `ID_HEADS.H` then includes `sdl/GFXV_SW14.H` instead of
`GFXV_WL6.H`.

## Where things are

| Area | Files |
|---|---|
| Startup, config, save/load, tables, Quit | `WL_MAIN.C` (`InitGame`, `ReadConfig`, `SaveTheGame`, `BuildTables`, `CalcProjection`, `DemoLoop`) |
| Game loop, levels, demos, status bar | `WL_GAME.C` (`GameLoop`, `SetupGameLevel`, `ScanInfoPlane`, `DrawPlayScreen`, `PlayDemo`) |
| Frame loop, input, palette shifts, music | `WL_PLAY.C` (`PlayLoop`, `PollControls`, `DoActor`, `StartMusic`) |
| Renderer | `WL_DRAW.C` (`ThreeDRefresh`, `WallRefresh`, `Hit*Wall/Door/PWall`, `ScalePost`, `DrawScaleds`, `CalcTics`), `sdl/wl_dr_a.c` (ray caster), `WL_SCALE.C` (`BuildCompScale`, `ScaleShape`), `sdl/scaler.c` |
| Player | `WL_AGENT.C` (movement `ClipMove`/`Thrust`, weapons `T_Attack`/`GunAttack`/`KnifeAttack`, items `GetBonus`, status bar drawing) |
| Actors | `WL_ACT2.C` (state tables, `T_Chase`, `T_Shoot`, bosses), `WL_STATE.C` (`SelectChaseDir`, `SightPlayer`, `CheckLine`, `DamageActor`, `KillActor`) |
| Doors, pushwalls, statics, areas | `WL_ACT1.C` |
| Menus, sound options, save slots | `WL_MENU.C`, `WL_MENU.H` |
| Intermission, high scores, Get Psyched | `WL_INTER.C`; help/end texts `WL_TEXT.C`; debug keys `WL_DEBUG.C` |
| Data files | `ID_CA.C` (VGAGRAPH huffman, GAMEMAPS Carmack+RLEW, AUDIOT), `sdl/id_pm.c` (VSWAP pages) |
| Video | `ID_VL.C` (Mode X primitives, palette, fades), `ID_VH.C` (fonts, latches, `FizzleFade`, update blocks), `sdl/pc.c` (the VGA) |
| Sound | `ID_SD.C` (sound manager), `sdl/id_sd_a.c` (timer ISRs), `sdl/snd_sdl.c` (the cards) |
| Input | `ID_IN.C` (keyboard ISR `INL_KeyService`, mouse, joystick, demo record/playback) |
| Data layout | `WL_DEF.H` (objtype, statetype, gamestate, sprite numbers), `GFXV_WL6.H`, `AUDIOWL6.H`, `MAPSWL6.H` |

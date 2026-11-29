#!/bin/sh
# Launch Wolfenstein 3-D (id Software source release, SDL2 port for macOS and Linux). Extra args go to
# the game, e.g.  ./run.sh -nowait   or   ./run.sh -tedlevel 0 -hard   or   ./run.sh --fullscreen
cd "$(dirname "$0")" || exit 1
[ -x ./wolf3d ] || make || exit 1
exec ./wolf3d "$@"

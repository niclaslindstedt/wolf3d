# Wolfenstein 3-D (id Software source release) -- SDL2 build for macOS and Linux, kept as a vanilla reference.
#   make              build ./wolf3d
#   make data         copy game data from your own Wolfenstein 3-D install (GAMEDIR) into wl6/
#   make run          build (if needed) and start the game
#   make clean        remove build output
# Pass game parameters with ARGS, e.g.  make run ARGS="-nowait -tedlevel 0"
# WOLF_VERSION=apogee (default: Apogee's v1.4 data) or gt (GT / id / Activision v1.4, e.g. Steam, GOG)
# Game data is copyrighted and is never part of this repository.

SRC          := wolf3d-src
WOLF_VERSION ?= apogee
MAKE_W3D      = $(MAKE) -s -C $(SRC) -f Makefile.sdl INSTALLDIR=$(CURDIR) WOLF_VERSION=$(WOLF_VERSION)
GAMEDIR      ?= $(HOME)/Games/wolf3d
ARGS         ?=

all:
	$(MAKE_W3D) install

data:
	@mkdir -p wl6
	@set -e; found=0; for f in "$(GAMEDIR)"/*.[wW][lL]6; do \
		[ -f "$$f" ] || continue; \
		n=$$(basename "$$f" | tr 'a-z' 'A-Z'); \
		case "$$n" in CONFIG.WL6|SAVEGAM*) continue;; esac; \
		found=1; echo "copy $$f -> wl6/$$n"; cp -p "$$f" "wl6/$$n"; done; \
	[ $$found = 1 ] || { echo "no *.WL6 files in $(GAMEDIR) (set GAMEDIR=...)"; exit 1; }

run: all
	@[ -f wl6/VSWAP.WL6 ] || { echo "wl6/VSWAP.WL6 missing: run 'make data' (GAMEDIR=/path/to/wolf3d)"; exit 1; }
	./wolf3d $(ARGS)

clean:
	$(MAKE_W3D) clean
	rm -f wolf3d

.PHONY: all data run clean

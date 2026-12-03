# Wolfenstein 3-D (id Software source release) -- SDL2 build for macOS and Linux, kept as a vanilla reference.
#   make              build ./wolf3d
#   make data         copy game data from your own Wolfenstein 3-D install (GAMEDIR) into wl6/
#   make shareware    download the free v1.4 shareware episode into wl1/ (use with WOLF_VERSION=wl1)
#   make run          build (if needed) and start the game
#   make clean        remove build output
# Pass game parameters with ARGS, e.g.  make run ARGS="-nowait -tedlevel 0"
# WOLF_VERSION: apogee (default: Apogee's v1.4 *.WL6), gt (GT / id / Activision v1.4 *.WL6, e.g.
#               Steam, GOG) or wl1 (the v1.4 shareware episode *.WL1)
# Game data is copyrighted and is never part of this repository.

SRC          := wolf3d-src
WOLF_VERSION ?= apogee
MAKE_W3D      = $(MAKE) -s -C $(SRC) -f Makefile.sdl INSTALLDIR=$(CURDIR) WOLF_VERSION=$(WOLF_VERSION)
GAMEDIR      ?= $(HOME)/Games/wolf3d
ARGS         ?=

ifeq ($(WOLF_VERSION),wl1)
DATADIR      := wl1
EXT          := WL1
else
DATADIR      := wl6
EXT          := WL6
endif

# id's shareware release, distributed freely (see READ1ST.TXT / VENDOR.DOC in the archive)
SHAREWARE_URL := https://ftp.gamers.org/pub/games/wolf3d/official/1wolf14.zip
SHAREWARE_MD5 := e6d75d885e408003d2f4751d8dfd1cb0

all:
	$(MAKE_W3D) install

data:
	@mkdir -p $(DATADIR)
	@set -e; found=0; for f in "$(GAMEDIR)"/*.$(EXT) "$(GAMEDIR)"/*.$$(echo $(EXT) | tr 'A-Z' 'a-z'); do \
		[ -f "$$f" ] || continue; \
		n=$$(basename "$$f" | tr 'a-z' 'A-Z'); \
		case "$$n" in CONFIG.*|SAVEGAM*) continue;; esac; \
		found=1; echo "copy $$f -> $(DATADIR)/$$n"; cp -p "$$f" "$(DATADIR)/$$n"; done; \
	[ $$found = 1 ] || { echo "no *.$(EXT) files in $(GAMEDIR) (set GAMEDIR=...)"; exit 1; }

# needs curl, unzip and 7z (p7zip) for the DeIce self-extracting archive inside the zip
shareware:
	@mkdir -p wl1/download
	@set -e; z=wl1/download/1wolf14.zip; \
	[ -f $$z ] || curl -fsSL -o $$z $(SHAREWARE_URL); \
	sum=$$( (md5sum $$z 2>/dev/null || md5 -r $$z) | cut -d' ' -f1); \
	[ "$$sum" = "$(SHAREWARE_MD5)" ] || { echo "1wolf14.zip: md5 $$sum, expected $(SHAREWARE_MD5)"; rm -f $$z; exit 1; }; \
	cd wl1/download && unzip -oq 1wolf14.zip WOLF3D1.1 WOLF3D1.2 WOLF3D1.3 && \
	cat WOLF3D1.1 WOLF3D1.2 WOLF3D1.3 > wolf3d1.exe && 7z x -y -o.. wolf3d1.exe '*.WL1' >/dev/null && \
	rm -f WOLF3D1.1 WOLF3D1.2 WOLF3D1.3 wolf3d1.exe; \
	cd .. && ls *.WL1

run: all
	@[ -f $(DATADIR)/VSWAP.$(EXT) ] || { echo "$(DATADIR)/VSWAP.$(EXT) missing: run 'make data' (GAMEDIR=/path/to/wolf3d)$(if $(filter wl1,$(WOLF_VERSION)), or 'make shareware')"; exit 1; }
	./wolf3d $(ARGS)

clean:
	$(MAKE_W3D) clean
	rm -f wolf3d

.PHONY: all data shareware run clean

//#define SPEAR
//#define JAPAN
// SDL port: GOODTIMES is the GT Interactive / id / Activision release (the
// source as released).  Building for Apogee's v1.4 data ("Read This!", F1
// help) leaves it out: make WOLF_VERSION=apogee (sdl/Makefile.sdl).
#ifndef WOLF_APOGEE
#define GOODTIMES
#endif
#define ARTSEXTERN
#define DEMOSEXTERN
//#define MYPROFILE
//#define DEBCHECK
#define CARMACIZED
//#define UPLOAD
#ifdef WOLF_SHAREWARE		// SDL port: make WOLF_VERSION=wl1 (the shareware episode)
#define UPLOAD
#endif

/*
 * sys_sdl.c -- SDL port: the program entry point and the "monitor and
 * keyboard" of the emulated PC.
 *
 *   main thread   SDL window, events -> XT scan codes on the keyboard port,
 *                 mouse motion/buttons -> int 33h, and the display: the VGA
 *                 planes are scanned out at the CRTC start address with the
 *                 DAC palette, shown 4:3 like on a CRT
 *   game thread   id's main() (WL_MAIN.C:id_main), unchanged control flow
 *   pit thread    timer interrupts (pc.c), audio thread (snd_sdl.c)
 *
 * Files: data is read from the data directory (default: wl6/ next to the
 * executable); what the game writes (CONFIG.WL6, SAVEGAM?.WL6, ...) goes to
 * the write directory (default: the same directory).  DOS file names are
 * case insensitive, so are the lookups here.
 */

#include <SDL.h>
#include <dirent.h>
#include <fnmatch.h>
#include <limits.h>
#include <signal.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "port.h"
#include "pc.h"
#include "snd_sdl.h"
#include "agent.h"

#undef open
#undef unlink
#undef creat
#undef printf
#undef puts

void id_main (void);

#if defined(WOLF_SHAREWARE)
#define WOLF_BUILD	"wl1"
#elif defined(WOLF_APOGEE)
#define WOLF_BUILD	"apogee"
#else
#define WOLF_BUILD	"gt"
#endif

static char		sys_datadir[PATH_MAX];
static char		sys_writedir[PATH_MAX];
static int		sys_hidden, sys_nosound, sys_fullscreen, sys_scale = 2, sys_volume = 100;
static int		sys_nomouse;

/* ======================================================================= */
/* files                                                                   */
/* ======================================================================= */

/* dir/name, matching name case insensitively against what is there */
static void SYS_Path(char *out, size_t size, const char *dir, const char *name)
{
	DIR *d;
	struct dirent *e;

	snprintf(out, size, "%s/%s", dir, name);
	if (access(out, F_OK) == 0 || strchr(name, '/'))
		return;
	d = opendir(dir);
	if (!d)
		return;
	while ((e = readdir(d)))
	{
		if (!strcasecmp(e->d_name, name))
		{
			snprintf(out, size, "%s/%s", dir, e->d_name);
			break;
		}
	}
	closedir(d);
}

int SYS_Open(const char *name, int flags, ...)
{
	char path[PATH_MAX];
	int mode = 0644, fd;
	va_list ap;

	if (flags & O_CREAT)
	{
		va_start(ap, flags);
		mode = va_arg(ap, int) & 0777;
		va_end(ap);
		mode |= 0600;
	}
	if (flags & (O_WRONLY | O_RDWR | O_CREAT))
	{
		SYS_Path(path, sizeof(path), sys_writedir, name);
		return open(path, flags, mode);
	}
	SYS_Path(path, sizeof(path), sys_writedir, name);
	fd = open(path, flags);
	if (fd == -1 && strcmp(sys_writedir, sys_datadir))
	{
		SYS_Path(path, sizeof(path), sys_datadir, name);
		fd = open(path, flags);
	}
	return fd;
}

int SYS_Creat(const char *name, int mode)
{
	return SYS_Open(name, O_CREAT | O_TRUNC | O_WRONLY, mode);
}

int SYS_Unlink(const char *name)
{
	char path[PATH_MAX];
	SYS_Path(path, sizeof(path), sys_writedir, name);
	return unlink(path);
}

long filelength(int handle)
{
	struct stat st;
	if (fstat(handle, &st))
		return -1;
	return st.st_size;
}

typedef struct
{
	char	names[64][13];
	int		count, pos;
} sys_find_t;

static void SYS_FindIn(sys_find_t *f, const char *dir, const char *pattern)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int i;

	if (!d)
		return;
	while ((e = readdir(d)) && f->count < 64)
	{
		if (strlen(e->d_name) > 12 || fnmatch(pattern, e->d_name, FNM_CASEFOLD))
			continue;
		for (i = 0; i < f->count; i++)
			if (!strcasecmp(f->names[i], e->d_name))
				break;
		if (i == f->count)
		{
			for (i = 0; e->d_name[i]; i++)
				f->names[f->count][i] = toupper((unsigned char)e->d_name[i]);
			f->names[f->count][i] = 0;
			f->count++;
		}
	}
	closedir(d);
}

int findnext(struct ffblk *ff)
{
	sys_find_t *f = ff->ff_dir;
	if (!f || f->pos >= f->count)
	{
		free(f);
		ff->ff_dir = NULL;
		return -1;
	}
	strcpy(ff->ff_name, f->names[f->pos++]);
	return 0;
}

int findfirst(const char *pattern, struct ffblk *ff, int attrib)
{
	sys_find_t *f = calloc(1, sizeof(*f));
	(void)attrib;
	SYS_FindIn(f, sys_writedir, pattern);
	if (strcmp(sys_writedir, sys_datadir))
		SYS_FindIn(f, sys_datadir, pattern);
	ff->ff_dir = f;
	return findnext(ff);
}

unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *df)
{
	(void)drive;
	df->total_clusters = df->avail_clusters = 0xffff;
	df->sectors_per_cluster = 64;
	df->bytes_per_sector = 512;
	return 0;
}

void _dos_gettime(struct dostime_t *t)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	t->hour = tm->tm_hour;
	t->minute = tm->tm_min;
	t->second = tm->tm_sec;
	t->hsecond = (SDL_GetTicks() / 10) % 100;
}

void _dos_getdate(struct dosdate_t *d)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	d->day = tm->tm_mday;
	d->month = tm->tm_mon + 1;
	d->year = tm->tm_year + 1900;
	d->dayofweek = tm->tm_wday;
}

void harderr(int (*handler)())
{
	(void)handler;
}

static char *SYS_ToA(unsigned long v, int neg, char *str, int radix)
{
	char tmp[40];
	int n = 0, i = 0;
	do
	{
		int d = v % radix;
		tmp[n++] = d < 10 ? '0' + d : 'a' + d - 10;
		v /= radix;
	} while (v);
	if (neg)
		str[i++] = '-';
	while (n)
		str[i++] = tmp[--n];
	str[i] = 0;
	return str;
}

char *itoa(int value, char *str, int radix)
{
	if (radix == 10 && value < 0)
		return SYS_ToA(-(long)value, 1, str, radix);
	return SYS_ToA(radix == 10 ? (unsigned)value : (unsigned)value, 0, str, radix);
}

char *ltoa(long value, char *str, int radix)
{
	int32_t v = (int32_t)value;		// Borland long: 32 bits
	if (radix == 10 && v < 0)
		return SYS_ToA(-(long)v, 1, str, radix);
	return SYS_ToA((uint32_t)v, 0, str, radix);
}

char *ultoa(unsigned long value, char *str, int radix)
{
	return SYS_ToA((uint32_t)value, 0, str, radix);
}

/* ======================================================================= */
/* keyboard: SDL scan codes -> XT (set 1) make codes, 0x100 = E0 prefix    */
/* ======================================================================= */

static unsigned short sys_xt[SDL_NUM_SCANCODES];

static void SYS_InitKeys(void)
{
	static const struct { int sdl; unsigned short xt; } map[] =
	{
		{SDL_SCANCODE_ESCAPE,0x01},{SDL_SCANCODE_1,0x02},{SDL_SCANCODE_2,0x03},{SDL_SCANCODE_3,0x04},
		{SDL_SCANCODE_4,0x05},{SDL_SCANCODE_5,0x06},{SDL_SCANCODE_6,0x07},{SDL_SCANCODE_7,0x08},
		{SDL_SCANCODE_8,0x09},{SDL_SCANCODE_9,0x0a},{SDL_SCANCODE_0,0x0b},{SDL_SCANCODE_MINUS,0x0c},
		{SDL_SCANCODE_EQUALS,0x0d},{SDL_SCANCODE_BACKSPACE,0x0e},{SDL_SCANCODE_TAB,0x0f},
		{SDL_SCANCODE_Q,0x10},{SDL_SCANCODE_W,0x11},{SDL_SCANCODE_E,0x12},{SDL_SCANCODE_R,0x13},
		{SDL_SCANCODE_T,0x14},{SDL_SCANCODE_Y,0x15},{SDL_SCANCODE_U,0x16},{SDL_SCANCODE_I,0x17},
		{SDL_SCANCODE_O,0x18},{SDL_SCANCODE_P,0x19},{SDL_SCANCODE_LEFTBRACKET,0x1a},
		{SDL_SCANCODE_RIGHTBRACKET,0x1b},{SDL_SCANCODE_RETURN,0x1c},{SDL_SCANCODE_LCTRL,0x1d},
		{SDL_SCANCODE_A,0x1e},{SDL_SCANCODE_S,0x1f},{SDL_SCANCODE_D,0x20},{SDL_SCANCODE_F,0x21},
		{SDL_SCANCODE_G,0x22},{SDL_SCANCODE_H,0x23},{SDL_SCANCODE_J,0x24},{SDL_SCANCODE_K,0x25},
		{SDL_SCANCODE_L,0x26},{SDL_SCANCODE_SEMICOLON,0x27},{SDL_SCANCODE_APOSTROPHE,0x28},
		{SDL_SCANCODE_GRAVE,0x29},{SDL_SCANCODE_LSHIFT,0x2a},{SDL_SCANCODE_BACKSLASH,0x2b},
		{SDL_SCANCODE_Z,0x2c},{SDL_SCANCODE_X,0x2d},{SDL_SCANCODE_C,0x2e},{SDL_SCANCODE_V,0x2f},
		{SDL_SCANCODE_B,0x30},{SDL_SCANCODE_N,0x31},{SDL_SCANCODE_M,0x32},{SDL_SCANCODE_COMMA,0x33},
		{SDL_SCANCODE_PERIOD,0x34},{SDL_SCANCODE_SLASH,0x35},{SDL_SCANCODE_RSHIFT,0x36},
		{SDL_SCANCODE_KP_MULTIPLY,0x37},{SDL_SCANCODE_LALT,0x38},{SDL_SCANCODE_SPACE,0x39},
		{SDL_SCANCODE_CAPSLOCK,0x3a},{SDL_SCANCODE_F1,0x3b},{SDL_SCANCODE_F2,0x3c},
		{SDL_SCANCODE_F3,0x3d},{SDL_SCANCODE_F4,0x3e},{SDL_SCANCODE_F5,0x3f},{SDL_SCANCODE_F6,0x40},
		{SDL_SCANCODE_F7,0x41},{SDL_SCANCODE_F8,0x42},{SDL_SCANCODE_F9,0x43},{SDL_SCANCODE_F10,0x44},
		{SDL_SCANCODE_NUMLOCKCLEAR,0x45},{SDL_SCANCODE_SCROLLLOCK,0x46},{SDL_SCANCODE_KP_7,0x47},
		{SDL_SCANCODE_KP_8,0x48},{SDL_SCANCODE_KP_9,0x49},{SDL_SCANCODE_KP_MINUS,0x4a},
		{SDL_SCANCODE_KP_4,0x4b},{SDL_SCANCODE_KP_5,0x4c},{SDL_SCANCODE_KP_6,0x4d},
		{SDL_SCANCODE_KP_PLUS,0x4e},{SDL_SCANCODE_KP_1,0x4f},{SDL_SCANCODE_KP_2,0x50},
		{SDL_SCANCODE_KP_3,0x51},{SDL_SCANCODE_KP_0,0x52},{SDL_SCANCODE_KP_PERIOD,0x53},
		{SDL_SCANCODE_NONUSBACKSLASH,0x56},{SDL_SCANCODE_F11,0x57},{SDL_SCANCODE_F12,0x58},
		{SDL_SCANCODE_KP_ENTER,0x11c},{SDL_SCANCODE_RCTRL,0x11d},{SDL_SCANCODE_KP_DIVIDE,0x135},
		{SDL_SCANCODE_PRINTSCREEN,0x137},{SDL_SCANCODE_RALT,0x138},{SDL_SCANCODE_HOME,0x147},
		{SDL_SCANCODE_UP,0x148},{SDL_SCANCODE_PAGEUP,0x149},{SDL_SCANCODE_LEFT,0x14b},
		{SDL_SCANCODE_RIGHT,0x14d},{SDL_SCANCODE_END,0x14f},{SDL_SCANCODE_DOWN,0x150},
		{SDL_SCANCODE_PAGEDOWN,0x151},{SDL_SCANCODE_INSERT,0x152},{SDL_SCANCODE_DELETE,0x153},
	};
	unsigned i;
	for (i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		sys_xt[map[i].sdl] = map[i].xt;
}

/* make (down) or break (up) code of an XT key, 0x100 = E0 prefixed */
void SYS_SendKey(unsigned xt, int down)
{
	if (xt & 0x100)
		PC_KeyboardByte(0xe0);
	PC_KeyboardByte((xt & 0x7f) | (down ? 0 : 0x80));
}

static void SYS_SendPause(void)
{
	static const unsigned char seq[] = {0xe1, 0x1d, 0x45, 0xe1, 0x9d, 0xc5};
	unsigned i;
	for (i = 0; i < sizeof(seq); i++)
		PC_KeyboardByte(seq[i]);
}

/* ======================================================================= */
/* display                                                                 */
/* ======================================================================= */

static SDL_Window	*sys_window;
static SDL_Renderer	*sys_renderer;
static SDL_Texture	*sys_screen, *sys_scaled;
static int			sys_scaledk;
static int			sys_grabbed;

static void SYS_SetGrab(int grab)
{
	if (sys_nomouse)
		grab = 0;
	if (grab == sys_grabbed)
		return;
	sys_grabbed = grab;
	SDL_SetRelativeMouseMode(grab ? SDL_TRUE : SDL_FALSE);
}

static void SYS_InitVideo(void)
{
	Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;

	if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_EVENTS) < 0)
	{
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		exit(1);
	}
	if (sys_fullscreen)
		flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
	sys_window = SDL_CreateWindow("Wolfenstein 3-D", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
		320 * sys_scale, 240 * sys_scale, flags);
	if (!sys_window)
	{
		fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
		exit(1);
	}
	sys_renderer = SDL_CreateRenderer(sys_window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if (!sys_renderer)
		sys_renderer = SDL_CreateRenderer(sys_window, -1, 0);
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
	sys_screen = SDL_CreateTexture(sys_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 320, 200);
}

/* 320x200 shown 4:3: scale up by an integer (nearest), then down to the
 * window (linear), so pixels stay sharp and rows stay even */
static void SYS_Present(void)
{
	static unsigned char pixels[320 * 200], pal[256][3];
	Uint32 *dst;
	int pitch, x, y, w, h, k;
	SDL_Rect r;

	VGA_Scanout(pixels, pal);
	if (SDL_LockTexture(sys_screen, NULL, (void **)&dst, &pitch) == 0)
	{
		for (y = 0; y < 200; y++)
		{
			Uint32 *row = (Uint32 *)((Uint8 *)dst + y * pitch);
			for (x = 0; x < 320; x++)
			{
				const unsigned char *c = pal[pixels[y * 320 + x]];
				row[x] = 0xff000000u | (c[0] << 16) | (c[1] << 8) | c[2];
			}
		}
		SDL_UnlockTexture(sys_screen);
	}

	SDL_GetRendererOutputSize(sys_renderer, &w, &h);
	if (w * 3 > h * 4)
	{
		r.h = h;
		r.w = h * 4 / 3;
	}
	else
	{
		r.w = w;
		r.h = w * 3 / 4;
	}
	r.x = (w - r.w) / 2;
	r.y = (h - r.h) / 2;

	k = (r.h + 199) / 200;
	if (k < 1)
		k = 1;
	if (k != sys_scaledk)
	{
		if (sys_scaled)
			SDL_DestroyTexture(sys_scaled);
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
		sys_scaled = SDL_CreateTexture(sys_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 320 * k, 200 * k);
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
		sys_scaledk = k;
	}
	SDL_SetRenderDrawColor(sys_renderer, 0, 0, 0, 255);
	if (sys_scaled && SDL_SetRenderTarget(sys_renderer, sys_scaled) == 0)
	{
		SDL_RenderCopy(sys_renderer, sys_screen, NULL, NULL);
		SDL_SetRenderTarget(sys_renderer, NULL);
		SDL_RenderClear(sys_renderer);
		SDL_RenderCopy(sys_renderer, sys_scaled, NULL, &r);
	}
	else
	{
		SDL_RenderClear(sys_renderer);
		SDL_RenderCopy(sys_renderer, sys_screen, NULL, &r);
	}
	SDL_RenderPresent(sys_renderer);
}

static void SYS_ToggleFullscreen(void)
{
	Uint32 f = SDL_GetWindowFlags(sys_window);
	SDL_SetWindowFullscreen(sys_window, (f & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

static void SYS_Events(void)
{
	SDL_Event ev;
	static int buttons;

	while (SDL_PollEvent(&ev))
	{
		switch (ev.type)
		{
		case SDL_QUIT:
			exit(0);
		case SDL_WINDOWEVENT:
			if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST)
				SYS_SetGrab(0);
			else if (ev.window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
				SYS_SetGrab(1);
			break;
		case SDL_KEYDOWN:
		case SDL_KEYUP:
		{
			SDL_Keymod mod = SDL_GetModState();
			int down = ev.type == SDL_KEYDOWN;
			SDL_Scancode sc = ev.key.keysym.scancode;

			if (down && sc == SDL_SCANCODE_RETURN && (mod & (KMOD_ALT | KMOD_GUI)))
			{
				SYS_ToggleFullscreen();
				break;
			}
#ifdef __APPLE__
			if (down && sc == SDL_SCANCODE_Q && (mod & KMOD_GUI))
				exit(0);
#endif
			if (sc == SDL_SCANCODE_PAUSE)
			{
				if (down && !ev.key.repeat)
					SYS_SendPause();
				break;
			}
			if (sys_xt[sc])
				SYS_SendKey(sys_xt[sc], down);
			break;
		}
		case SDL_MOUSEMOTION:
			if (sys_grabbed)
				PC_MouseMotion(ev.motion.xrel, ev.motion.yrel);
			break;
		case SDL_MOUSEBUTTONDOWN:
		case SDL_MOUSEBUTTONUP:
		{
			int bit = ev.button.button == SDL_BUTTON_LEFT ? 1 :
				ev.button.button == SDL_BUTTON_RIGHT ? 2 :
				ev.button.button == SDL_BUTTON_MIDDLE ? 4 : 0;
			if (ev.type == SDL_MOUSEBUTTONDOWN)
			{
				if (!sys_grabbed)
				{
					SYS_SetGrab(1);
					break;
				}
				buttons |= bit;
			}
			else
				buttons &= ~bit;
			PC_MouseButtons(buttons);
			break;
		}
		}
	}
}

/* ======================================================================= */
/* startup                                                                 */
/* ======================================================================= */

static int SDLCALL SYS_GameThread(void *unused)
{
	(void)unused;
	Agent_Startup();
	id_main();
	exit(0);
	return 0;
}

static void SYS_AtExit(void)
{
	PC_TextModeExit();
}

static void SYS_ExeDir(char *out, size_t size, const char *argv0)
{
	char buf[PATH_MAX], *slash;
#ifdef __APPLE__
	uint32_t n = sizeof(buf);
	if (_NSGetExecutablePath(buf, &n) != 0)
		snprintf(buf, sizeof(buf), "%s", argv0);
#else
	ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if (n > 0)
		buf[n] = 0;
	else
		snprintf(buf, sizeof(buf), "%s", argv0);
#endif
	if (!realpath(buf, out))
		snprintf(out, size, "%s", buf);
	slash = strrchr(out, '/');
	if (slash)
		*slash = 0;
	else
		snprintf(out, size, ".");
}

static void SYS_Usage(void)
{
	fprintf(stderr,
		"usage: wolf3d [port options] [game parameters]\n"
		"port options:\n"
		"  --datadir DIR     game data (default: wl6/, or wl1/ for the shareware build, next to the executable)\n"
		"  --writedir DIR    where CONFIG.WL6 and saved games go (default: the data dir)\n"
		"  --fullscreen      start fullscreen (Alt/Cmd+Enter toggles)\n"
		"  --scale N         window size 320x240 * N (default 2)\n"
		"  --nosound         no audio device (and so no AdLib / Sound Blaster detected)\n"
		"  --volume N        output volume in percent (default 100)\n"
		"  --nomouse         don't capture the mouse\n"
		"  --hidden          no window (automation, see tools/agentshot.py)\n"
		"  --agent-...       automation options, see AGENTS.md\n"
		"  --version         print which data the build reads: apogee, gt (*.WL6) or wl1\n"
		"game parameters (vanilla): -nowait, -tedlevel N, -baby/-easy/-normal/-hard,\n"
		"  -goobers (debug keys), -nojoys, -nomouse, -noal, -nosb, -nopro, -noss, -nospr ...\n");
}

int main(int argc, char **argv)
{
	char exedir[PATH_MAX];
	int i, n;
	SDL_Thread *game;

	SYS_ExeDir(exedir, sizeof(exedir), argv[0]);
#ifdef WOLF_SHAREWARE
	snprintf(sys_datadir, sizeof(sys_datadir), "%s/wl1", exedir);
#else
	snprintf(sys_datadir, sizeof(sys_datadir), "%s/wl6", exedir);
#endif

	// split port options from the game's DOS command line
	_argv = calloc(argc + 1, sizeof(char *));
	_argv[_argc++] = argv[0];
	for (i = 1; i < argc; i++)
	{
		const char *a = argv[i];
		if (strncmp(a, "--", 2))
		{
			_argv[_argc++] = argv[i];
			continue;
		}
		if (!strcmp(a, "--datadir") && i + 1 < argc)
			snprintf(sys_datadir, sizeof(sys_datadir), "%s", argv[++i]);
		else if (!strcmp(a, "--writedir") && i + 1 < argc)
			snprintf(sys_writedir, sizeof(sys_writedir), "%s", argv[++i]);
		else if (!strcmp(a, "--fullscreen"))
			sys_fullscreen = 1;
		else if (!strcmp(a, "--scale") && i + 1 < argc)
			sys_scale = atoi(argv[++i]) > 0 ? atoi(argv[i]) : 2;
		else if (!strcmp(a, "--nosound"))
			sys_nosound = 1;
		else if (!strcmp(a, "--volume") && i + 1 < argc)
			sys_volume = atoi(argv[++i]);
		else if (!strcmp(a, "--nomouse"))
			sys_nomouse = 1;
		else if (!strcmp(a, "--hidden"))
			sys_hidden = 1;
		else if (!strncmp(a, "--agent", 7) && (n = Agent_Option(argc, argv, i)) > 0)
			i += n - 1;
		else if (!strcmp(a, "--version"))
		{
			printf("%s\n", WOLF_BUILD);	// the data this build reads
			return 0;
		}
		else if (!strcmp(a, "--help"))
		{
			SYS_Usage();
			return 0;
		}
		else
		{
			fprintf(stderr, "unknown option %s\n", a);
			SYS_Usage();
			return 1;
		}
	}
	if (!sys_writedir[0])
		snprintf(sys_writedir, sizeof(sys_writedir), "%s", sys_datadir);

	{
		char probe[PATH_MAX];
#ifdef WOLF_SHAREWARE
		const char *vswap = "VSWAP.WL1";
#else
		const char *vswap = "VSWAP.WL6";
#endif
		SYS_Path(probe, sizeof(probe), sys_datadir, vswap);
		if (access(probe, R_OK))
		{
			fprintf(stderr, "no game data: %s/%s is missing (run 'make data', or --datadir DIR)\n", sys_datadir, vswap);
			return 1;
		}
	}
	mkdir(sys_writedir, 0755);

	if (SDL_Init(SDL_INIT_TIMER) < 0)
	{
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 1;
	}
	SYS_InitKeys();
	if (sys_hidden || sys_nomouse)
		PC_MousePresent = 0;
	if (!sys_hidden)
		SYS_InitVideo();

	PC_Startup();
	SND_Startup(!sys_nosound);
	SND_SetVolume(sys_volume);
	atexit(SYS_AtExit);

	game = SDL_CreateThread(SYS_GameThread, "wolf3d", NULL);
	if (!game)
	{
		fprintf(stderr, "SDL_CreateThread: %s\n", SDL_GetError());
		return 1;
	}

	if (!sys_hidden)
	{
		SYS_SetGrab(1);
		for (;;)
		{
			SYS_Events();
			SYS_Present();		// vsync paced
		}
	}
	for (;;)
		SDL_Delay(100);			// the game thread exits the process
	return 0;
}

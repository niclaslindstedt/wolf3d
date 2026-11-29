/*
 * agent.c -- SDL port: automation for agents and scripts (not in vanilla).
 *
 * A script of commands runs on the game thread, between 3-D frames: id's
 * ThreeDRefresh calls PM_NextFrame once per frame it shows, and the port's
 * PM_NextFrame calls Agent_Frame.  Commands can move the player, give items,
 * press keys, wait, freeze the world, measure frames, capture the screen and
 * dump the game state as JSON.  Nothing here changes how the game plays or
 * renders; "pause" just stops calling back into the game logic.
 *
 * Options (sys_sdl.c passes --agent-* here):
 *   --agent-script FILE   commands, one per line (# comments)
 *   --agent-cmd "CMD"     one command (repeatable, after the script)
 *   --agent-seed N        US_InitRndT start index (default: the clock, as in DOS)
 *   --agent-timeout SEC   exit with status 3 if the script hasn't finished (default 60)
 *
 * Commands: see AGENTS.md ("Agent commands").
 */

#include <SDL.h>
#include "WL_DEF.H"
#undef long			/* id's long is int (ID_HEADS.H); this file's are LP64 long */
#include "agent.h"
#include "pc.h"

#undef printf
#undef puts

void SYS_SendKey(unsigned xt, int down);

#define MAXCMDS		512

static char		*agent_cmds[MAXCMDS];
static int		agent_numcmds, agent_pc;
static int		agent_seed = -1;
static double	agent_timeout = 60;
static int		agent_active;

static int		agent_paused;
static volatile long agent_frames;		// 3-D frames shown so far
static double	agent_lastframe;
static int		agent_inframe;

static SDL_mutex	*agent_lock;
static SDL_cond		*agent_cond;
static char			*agent_mail;		// command for the game thread
static volatile int	agent_busy;			// game thread command (bench) not finished

/* bench in progress */
static long		bench_left, bench_total;
static double	bench_start, bench_sum, bench_max, bench_last;
static char		bench_file[512];
static long		bench_visobjs, bench_visstats, bench_posts;

/* ======================================================================= */

int Agent_RndSeed(void) { return agent_seed; }
int Agent_Active(void) { return agent_active; }

static void Agent_Add(const char *cmd)
{
	while (*cmd == ' ' || *cmd == '\t')
		cmd++;
	if (!*cmd || *cmd == '#' || agent_numcmds >= MAXCMDS)
		return;
	agent_cmds[agent_numcmds++] = strdup(cmd);
	agent_active = 1;
}

int Agent_Option(int argc, char **argv, int i)
{
	const char *a = argv[i];

	if (i + 1 >= argc)
		return 0;
	if (!strcmp(a, "--agent-script"))
	{
		char line[1024];
		FILE *f = fopen(argv[i + 1], "r");
		if (!f)
		{
			fprintf(stderr, "agent: can't open %s\n", argv[i + 1]);
			exit(1);
		}
		while (fgets(line, sizeof(line), f))
		{
			line[strcspn(line, "\r\n")] = 0;
			Agent_Add(line);
		}
		fclose(f);
		return 2;
	}
	if (!strcmp(a, "--agent-cmd"))
	{
		Agent_Add(argv[i + 1]);
		return 2;
	}
	if (!strcmp(a, "--agent-seed"))
	{
		agent_seed = atoi(argv[i + 1]);
		return 2;
	}
	if (!strcmp(a, "--agent-timeout"))
	{
		agent_timeout = atof(argv[i + 1]);
		return 2;
	}
	return 0;
}

static int SDLCALL Agent_Watchdog(void *unused)
{
	(void)unused;
	SDL_Delay((Uint32)(agent_timeout * 1000));
	fprintf(stderr, "agent: timeout after %g s (%ld frames shown, command %d of %d)\n",
		agent_timeout, agent_frames, agent_pc, agent_numcmds);
	fflush(stdout);
	_exit(3);
	return 0;
}

static int SDLCALL Agent_Script(void *unused);

void Agent_Startup(void)
{
	if (!agent_active)
		return;
	agent_lock = SDL_CreateMutex();
	agent_cond = SDL_CreateCond();
	if (agent_timeout > 0)
		SDL_DetachThread(SDL_CreateThread(Agent_Watchdog, "agentwatchdog", NULL));
	SDL_DetachThread(SDL_CreateThread(Agent_Script, "agent", NULL));
}

/* ======================================================================= */
/* PNG                                                                     */
/* ======================================================================= */

static unsigned long Agent_Crc(unsigned long crc, const unsigned char *b, size_t n)
{
	static unsigned long table[256];
	size_t i;
	if (!table[1])
	{
		unsigned long c;
		int k, j;
		for (k = 0; k < 256; k++)
		{
			c = k;
			for (j = 0; j < 8; j++)
				c = (c & 1) ? 0xedb88320UL ^ (c >> 1) : c >> 1;
			table[k] = c;
		}
	}
	crc ^= 0xffffffffUL;
	for (i = 0; i < n; i++)
		crc = table[(crc ^ b[i]) & 0xff] ^ (crc >> 8);
	return crc ^ 0xffffffffUL;
}

static void Agent_Be32(unsigned char *p, unsigned long v)
{
	p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void Agent_Chunk(FILE *f, const char *type, const unsigned char *data, size_t n)
{
	unsigned char hdr[8], crcb[4];
	unsigned long crc;

	Agent_Be32(hdr, n);
	memcpy(hdr + 4, type, 4);
	crc = Agent_Crc(0, hdr + 4, 4);
	crc = Agent_Crc(crc, data, n);
	Agent_Be32(crcb, crc);
	fwrite(hdr, 1, 8, f);
	fwrite(data, 1, n, f);
	fwrite(crcb, 1, 4, f);
}

/* 8 bit RGB PNG, zlib "stored" blocks (no compression library needed) */
static int Agent_WritePNG(const char *path, const unsigned char *rgb, int w, int h)
{
	size_t raw = (size_t)(w * 3 + 1) * h, blocks = (raw + 65534) / 65535;
	size_t zlen = 2 + raw + blocks * 5 + 4, pos = 0, i;
	unsigned char *z = malloc(zlen), ihdr[13];
	unsigned long a = 1, b = 0;
	FILE *f;
	int y;

	z[pos++] = 0x78;
	z[pos++] = 0x01;
	{
		unsigned char *line = malloc(raw);
		for (y = 0; y < h; y++)
		{
			line[y * (w * 3 + 1)] = 0;
			memcpy(line + y * (w * 3 + 1) + 1, rgb + y * w * 3, w * 3);
		}
		for (i = 0; i < raw; i++)
		{
			a = (a + line[i]) % 65521;
			b = (b + a) % 65521;
		}
		for (i = 0; i < raw; i += 65535)
		{
			size_t n = raw - i > 65535 ? 65535 : raw - i;
			z[pos++] = (i + n == raw);
			z[pos++] = n & 0xff;
			z[pos++] = n >> 8;
			z[pos++] = ~n & 0xff;
			z[pos++] = (~n >> 8) & 0xff;
			memcpy(z + pos, line + i, n);
			pos += n;
		}
		free(line);
	}
	Agent_Be32(z + pos, (b << 16) | a);
	pos += 4;

	f = fopen(path, "wb");
	if (!f)
	{
		free(z);
		return 0;
	}
	fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
	Agent_Be32(ihdr, w);
	Agent_Be32(ihdr + 4, h);
	ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
	Agent_Chunk(f, "IHDR", ihdr, 13);
	Agent_Chunk(f, "IDAT", z, pos);
	Agent_Chunk(f, "IEND", NULL, 0);
	fclose(f);
	free(z);
	return 1;
}

/* the displayed frame, as the monitor shows it; scale > 0: scale x (4:3) */
static int Agent_Capture(const char *path, int scale)
{
	static unsigned char pixels[320 * 200], pal[256][3];
	unsigned char *rgb;
	int w = 320, h = 200, x, y, ok;

	VGA_Scanout(pixels, pal);
	if (scale > 0)
	{
		w = 320 * scale;
		h = 240 * scale;
	}
	rgb = malloc(w * h * 3);
	for (y = 0; y < h; y++)
	{
		int sy = scale > 0 ? y * 200 / h : y;
		for (x = 0; x < w; x++)
		{
			int sx = scale > 0 ? x / scale : x;
			memcpy(rgb + (y * w + x) * 3, pal[pixels[sy * 320 + sx]], 3);
		}
	}
	ok = Agent_WritePNG(path, rgb, w, h);
	free(rgb);
	printf("agent: capture %s %dx%d%s\n", path, w, h, ok ? "" : " FAILED");
	return ok;
}

/* ======================================================================= */
/* state                                                                   */
/* ======================================================================= */

static const char *classnames[] = {
	"nothing","player","inert","guard","officer","ss","dog","boss","schabbs","fake",
	"mechahitler","mutant","needle","fire","bj","ghost","realhitler","gretel","gift","fat",
	"rocket","spectre","angel","trans","uber","will","death","hrocket","spark"
};
static const char *weaponnames[] = {"knife","pistol","machinegun","chaingun"};
static const char *dirnames[] = {"east","northeast","north","northwest","west","southwest","south","southeast","none"};

static double Fix(long v) { return v / 65536.0; }

static void Agent_StateJSON(FILE *f)
{
	int visobjs = 0, visstats = 0, actors = 0;
	objtype *ob;
	statobj_t *st;

	for (ob = player->next; ob; ob = ob->next)
	{
		actors++;
		if (ob->flags & FL_VISABLE)
			visobjs++;
	}
	for (st = &statobjlist[0]; st != laststatobj; st++)
		if (st->shapenum != -1 && *st->visspot)
			visstats++;

	fprintf(f, "{\n");
	fprintf(f, "  \"episode\": %d, \"level\": %d, \"map\": \"e%dm%d\", \"tedlevel\": %d,\n",
		gamestate.episode + 1, gamestate.mapon + 1, gamestate.episode + 1, gamestate.mapon + 1,
		gamestate.episode * 10 + gamestate.mapon);
	if (mapheaderseg[gamestate.episode * 10 + gamestate.mapon])
		fprintf(f, "  \"mapname\": \"%.16s\",\n", mapheaderseg[gamestate.episode * 10 + gamestate.mapon]->name);
	fprintf(f, "  \"difficulty\": %d,\n", gamestate.difficulty);
	fprintf(f, "  \"x\": %.4f, \"y\": %.4f, \"angle\": %d,\n", Fix(player->x), Fix(player->y), player->angle);
	fprintf(f, "  \"x_fixed\": %d, \"y_fixed\": %d, \"tilex\": %u, \"tiley\": %u, \"areanumber\": %d,\n",
		player->x, player->y, player->tilex, player->tiley, player->areanumber);
	fprintf(f, "  \"setpos\": \"setpos %.4f %.4f %d\",\n", Fix(player->x), Fix(player->y), player->angle);
	fprintf(f, "  \"health\": %d, \"ammo\": %d, \"lives\": %d, \"score\": %d, \"keys\": %d,\n",
		gamestate.health, gamestate.ammo, gamestate.lives, gamestate.score, gamestate.keys);
	fprintf(f, "  \"weapon\": \"%s\", \"bestweapon\": \"%s\", \"weaponframe\": %d,\n",
		gamestate.weapon >= 0 && gamestate.weapon < 4 ? weaponnames[gamestate.weapon] : "none",
		gamestate.bestweapon >= 0 && gamestate.bestweapon < 4 ? weaponnames[gamestate.bestweapon] : "none",
		gamestate.weaponframe);
	fprintf(f, "  \"kills\": %d, \"killtotal\": %d, \"secrets\": %d, \"secrettotal\": %d, \"treasure\": %d, \"treasuretotal\": %d,\n",
		gamestate.killcount, gamestate.killtotal, gamestate.secretcount, gamestate.secrettotal,
		gamestate.treasurecount, gamestate.treasuretotal);
	fprintf(f, "  \"actors\": %d, \"visible_actors\": %d, \"visible_statics\": %d,\n", actors, visobjs, visstats);
	fprintf(f, "  \"playstate\": %d, \"godmode\": %d, \"noclip\": %d, \"paused\": %d,\n",
		playstate, godmode, noclip, agent_paused);
	fprintf(f, "  \"level_time_tics\": %d, \"frames\": %ld, \"timecount\": %u,\n",
		gamestate.TimeCount, agent_frames, (unsigned)TimeCount);
	fprintf(f, "  \"viewsize\": %d, \"viewwidth\": %d, \"viewheight\": %d\n", viewsize, viewwidth, viewheight);
	fprintf(f, "}");
}

static void Agent_EntsJSON(FILE *f)
{
	objtype *ob;
	int first = 1;

	fprintf(f, "[\n");
	for (ob = player; ob; ob = ob->next)
	{
		fprintf(f, "%s  {\"class\": \"%s\", \"x\": %.4f, \"y\": %.4f, \"tilex\": %u, \"tiley\": %u, "
			"\"dir\": \"%s\", \"angle\": %d, \"hitpoints\": %d, \"shape\": %d, \"active\": %d, "
			"\"shootable\": %d, \"visible\": %d, \"attackmode\": %d, \"ambush\": %d, \"area\": %d}",
			first ? "" : ",\n",
			ob->obclass < (int)(sizeof(classnames) / sizeof(*classnames)) ? classnames[ob->obclass] : "?",
			Fix(ob->x), Fix(ob->y), ob->tilex, ob->tiley,
			ob->dir <= nodir ? dirnames[ob->dir] : "?", ob->angle, ob->hitpoints,
			ob->state ? ob->state->shapenum : 0, ob->active,
			!!(ob->flags & FL_SHOOTABLE), !!(ob->flags & FL_VISABLE),
			!!(ob->flags & FL_ATTACKMODE), !!(ob->flags & FL_AMBUSH), ob->areanumber);
		first = 0;
	}
	fprintf(f, "\n]\n");
}

static FILE *Agent_Open(const char *path)
{
	FILE *f = fopen(path, "w");
	if (!f)
		fprintf(stderr, "agent: can't write %s\n", path);
	return f;
}

/* ======================================================================= */
/* commands                                                                */
/* ======================================================================= */

static unsigned Agent_KeyCode(const char *name)
{
	static const struct { const char *n; unsigned xt; } keys[] = {
		{"up",0x148},{"down",0x150},{"left",0x14b},{"right",0x14d},
		{"ctrl",0x1d},{"fire",0x1d},{"alt",0x38},{"strafe",0x38},{"shift",0x2a},{"run",0x2a},
		{"space",0x39},{"use",0x39},{"enter",0x1c},{"return",0x1c},{"esc",0x01},{"escape",0x01},
		{"tab",0x0f},{"backspace",0x0e},{"pageup",0x149},{"pagedown",0x151},{"home",0x147},{"end",0x14f},
		{"f1",0x3b},{"f2",0x3c},{"f3",0x3d},{"f4",0x3e},{"f5",0x3f},{"f6",0x40},{"f7",0x41},
		{"f8",0x42},{"f9",0x43},{"f10",0x44},
		{"1",0x02},{"2",0x03},{"3",0x04},{"4",0x05},{"5",0x06},{"6",0x07},{"7",0x08},{"8",0x09},
		{"9",0x0a},{"0",0x0b},
		{"a",0x1e},{"b",0x30},{"c",0x2e},{"d",0x20},{"e",0x12},{"f",0x21},{"g",0x22},{"h",0x23},
		{"i",0x17},{"j",0x24},{"k",0x25},{"l",0x26},{"m",0x32},{"n",0x31},{"o",0x18},{"p",0x19},
		{"q",0x10},{"r",0x13},{"s",0x1f},{"t",0x14},{"u",0x16},{"v",0x2f},{"w",0x11},{"x",0x2d},
		{"y",0x15},{"z",0x2c},
	};
	unsigned i;
	for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (!strcasecmp(name, keys[i].n))
			return keys[i].xt;
	if (!strncasecmp(name, "0x", 2))
		return strtoul(name, NULL, 16);
	return 0;
}

static int Agent_Weapon(const char *name)
{
	int i;
	if (isdigit((unsigned char)name[0]))
		return atoi(name) - 1;
	for (i = 0; i < 4; i++)
		if (!strcasecmp(name, weaponnames[i]))
			return i;
	if (!strcasecmp(name, "mg"))
		return wp_machinegun;
	if (!strcasecmp(name, "gatling") || !strcasecmp(name, "cg"))
		return wp_chaingun;
	return -1;
}

/* move the player like setviewpos would: no thrust, no telefrag */
static void Agent_SetPos(double x, double y, int angle, int hasangle)
{
	player->x = (long)(x * 65536.0);
	player->y = (long)(y * 65536.0);
	if (hasangle)
	{
		while (angle < 0)
			angle += ANGLES;
		player->angle = angle % ANGLES;
	}
	player->tilex = player->x >> TILESHIFT;
	player->tiley = player->y >> TILESHIFT;
	Thrust (0,0);			// tile, area number (WL_AGENT.C)
}

static void Agent_BenchFinish(void)
{
	FILE *f;
	double secs = bench_last - bench_start;

	f = Agent_Open(bench_file);
	if (!f)
		return;
	// running: the time between frames shown (capped at 70 by CalcTics);
	// paused: the time ThreeDRefresh takes (walls, sprites, weapon, flip)
	fprintf(f, "{\n  \"bench\": {\"frames\": %ld, \"seconds\": %.4f, \"fps\": %.2f, \"paused\": %d, "
		"\"%s\": %.4f, \"%s_max\": %.4f, \"visible_actors_avg\": %.2f, \"visible_statics_avg\": %.2f},\n  \"state\": ",
		bench_total, secs, secs > 0 ? bench_total / secs : 0, agent_paused,
		agent_paused ? "render_ms" : "frame_ms", bench_total ? bench_sum * 1000 / bench_total : 0,
		agent_paused ? "render_ms" : "frame_ms", bench_max * 1000,
		bench_total ? (double)bench_visobjs / bench_total : 0,
		bench_total ? (double)bench_visstats / bench_total : 0);
	Agent_StateJSON(f);
	fprintf(f, "\n}\n");
	fclose(f);
	printf("agent: bench %ld frames, %.3f s: %.1f fps, %.3f ms/frame (%s)\n", bench_total, secs,
		secs > 0 ? bench_total / secs : 0, bench_total ? bench_sum * 1000 / bench_total : 0,
		agent_paused ? "ThreeDRefresh, paused" : "between frames");
	fflush(stdout);
}

static void Agent_BenchSample(double rendertime)
{
	objtype *ob;
	statobj_t *st;

	bench_sum += rendertime;
	if (rendertime > bench_max)
		bench_max = rendertime;
	for (ob = player->next; ob; ob = ob->next)
		if (ob->flags & FL_VISABLE)
			bench_visobjs++;
	for (st = &statobjlist[0]; st != laststatobj; st++)
		if (st->shapenum != -1 && *st->visspot)
			bench_visstats++;
	bench_last = PC_Now();
	if (--bench_left == 0)
		Agent_BenchFinish();
}


/* a command that touches the game: runs on the game thread (Agent_Frame) */
static void Agent_GameCommand(char *line)
{
	char cmd[64] = "", a[256] = "", b[256] = "", c[256] = "";
	int n = sscanf(line, "%63s %255s %255s %255s", cmd, a, b, c);

	if (!strcmp(cmd, "setpos"))
	{
		if (n >= 3)
			Agent_SetPos(atof(a), atof(b), n > 3 ? atoi(c) : 0, n > 3);
	}
	else if (!strcmp(cmd, "god"))
		godmode = n > 1 ? atoi(a) : 1;
	else if (!strcmp(cmd, "noclip"))
		noclip = n > 1 ? atoi(a) : 1;
	else if (!strcmp(cmd, "give"))
	{
		if (!strcmp(a, "ammo"))
			GiveAmmo (n > 2 ? atoi(b) : 99);
		else if (!strcmp(a, "health"))
			HealSelf (n > 2 ? atoi(b) : 100);
		else if (!strcmp(a, "keys"))
		{
			GiveKey (0);
			GiveKey (1);
		}
		else if (!strcmp(a, "all"))
		{
			GiveWeapon (wp_chaingun);
			GiveAmmo (99);
			GiveKey (0);
			GiveKey (1);
			HealSelf (100);
		}
		else if (Agent_Weapon(a) >= 0)
			GiveWeapon (Agent_Weapon(a));
	}
	else if (!strcmp(cmd, "weapon"))
	{
		int w = Agent_Weapon(a);
		if (w >= 0)
		{
			if (w > gamestate.bestweapon)
				GiveWeapon (w);
			gamestate.weapon = gamestate.chosenweapon = w;
			DrawWeapon ();
		}
	}
	else if (!strcmp(cmd, "viewsize"))
	{
		int v = atoi(a);
		if (v >= 4 && v <= 20)
		{
			NewViewSize (v);
			DrawPlayScreen ();
		}
	}
	else if (!strcmp(cmd, "pause"))
		agent_paused = n > 1 ? atoi(a) : 1;
	else if (!strcmp(cmd, "info") || !strcmp(cmd, "ents"))
	{
		FILE *f = n > 1 ? Agent_Open(a) : stdout;
		if (f)
		{
			if (!strcmp(cmd, "info"))
			{
				Agent_StateJSON(f);
				fprintf(f, "\n");
			}
			else
				Agent_EntsJSON(f);
			if (f != stdout)
				fclose(f);
			else
				fflush(f);
		}
	}
	else if (!strcmp(cmd, "bench"))
	{
		bench_total = bench_left = n > 1 ? atol(a) : 60;
		snprintf(bench_file, sizeof(bench_file), "%s", n > 2 ? b : "/dev/stdout");
		bench_sum = bench_max = 0;
		bench_visobjs = bench_visstats = bench_posts = 0;
		bench_start = bench_last = PC_Now();
		if (bench_left > 0)
			agent_busy = 1;
	}
}

static void Agent_WaitFrames(long frames)
{
	long target = agent_frames + frames;
	SDL_LockMutex(agent_lock);
	while (agent_frames < target)
		SDL_CondWait(agent_cond, agent_lock);
	SDL_UnlockMutex(agent_lock);
}

static void Agent_Post(char *line)
{
	SDL_LockMutex(agent_lock);
	agent_mail = line;
	while (agent_mail || agent_busy)
		SDL_CondWait(agent_cond, agent_lock);
	SDL_UnlockMutex(agent_lock);
}

/* the script, on its own thread */
static int SDLCALL Agent_Script(void *unused)
{
	(void)unused;
	for (agent_pc = 0; agent_pc < agent_numcmds; agent_pc++)
	{
		char *line = agent_cmds[agent_pc];
		char cmd[64] = "", a[256] = "", b[256] = "";
		int n = sscanf(line, "%63s %255s %255s", cmd, a, b);

		printf("agent: %s\n", line);
		fflush(stdout);
		if (n < 1)
			continue;
		if (!strcmp(cmd, "ready"))
			Agent_WaitFrames(agent_frames ? 0 : 1);
		else if (!strcmp(cmd, "wait"))
			Agent_WaitFrames(n > 1 ? atol(a) : 1);
		else if (!strcmp(cmd, "sleep"))
			SDL_Delay(n > 1 ? atoi(a) : 100);
		else if (!strcmp(cmd, "key"))
		{
			unsigned xt = Agent_KeyCode(a);
			if (xt)
				SYS_SendKey(xt, strcmp(b, "up") != 0);
		}
		else if (!strcmp(cmd, "press"))		// hold for N frames (in the game)
		{
			unsigned xt = Agent_KeyCode(a);
			if (xt)
			{
				SYS_SendKey(xt, 1);
				Agent_WaitFrames(n > 2 ? atol(b) : 1);
				SYS_SendKey(xt, 0);
			}
		}
		else if (!strcmp(cmd, "tap"))		// press and release (menus)
		{
			unsigned xt = Agent_KeyCode(a);
			if (xt)
			{
				SYS_SendKey(xt, 1);
				SDL_Delay(n > 2 ? atoi(b) : 60);
				SYS_SendKey(xt, 0);
			}
		}
		else if (!strcmp(cmd, "capture"))
			Agent_Capture(a, n > 2 ? atoi(b) : 0);
		else if (!strcmp(cmd, "quit"))
		{
			fflush(stdout);
			_exit(0);
		}
		else if (!strcmp(cmd, "setpos") || !strcmp(cmd, "god") || !strcmp(cmd, "noclip") ||
			!strcmp(cmd, "give") || !strcmp(cmd, "weapon") || !strcmp(cmd, "viewsize") ||
			!strcmp(cmd, "pause") || !strcmp(cmd, "info") || !strcmp(cmd, "ents") ||
			!strcmp(cmd, "bench"))
			Agent_Post(line);
		else
			fprintf(stderr, "agent: unknown command: %s\n", line);
	}
	return 0;
}

static void Agent_Mail(void)
{
	SDL_LockMutex(agent_lock);
	if (agent_mail)
	{
		char *line = agent_mail;
		SDL_UnlockMutex(agent_lock);
		Agent_GameCommand(line);
		SDL_LockMutex(agent_lock);
		agent_mail = NULL;
		SDL_CondBroadcast(agent_cond);
	}
	SDL_UnlockMutex(agent_lock);
}

static void Agent_FrameShown(void)
{
	SDL_LockMutex(agent_lock);
	agent_frames++;
	if (bench_left <= 0 && agent_busy)
		agent_busy = 0;
	SDL_CondBroadcast(agent_cond);
	SDL_UnlockMutex(agent_lock);
}

/*
=====================
=
= Agent_Frame: end of ThreeDRefresh (the page was just flipped)
=
=====================
*/

void Agent_Frame(void)
{
	double now;

	if (!agent_active || agent_inframe)
		return;
	agent_inframe = 1;

	now = PC_Now();
	if (bench_left > 0 && !agent_paused && agent_frames > 0)
		Agent_BenchSample(now - agent_lastframe);
	agent_lastframe = now;
	Agent_FrameShown();
	Agent_Mail();

	// frozen world: show the same view again and again; no game logic runs
	while (agent_paused)
	{
		double t0 = PC_Now();
		ThreeDRefresh ();			// re-enters Agent_Frame, which returns at once
		if (bench_left > 0)
			Agent_BenchSample(PC_Now() - t0);
		Agent_FrameShown();
		Agent_Mail();
	}
	agent_lastframe = PC_Now();
	agent_inframe = 0;
}

/*
 * pc.c -- SDL port: the PC that Wolfenstein 3-D was written for.
 *
 * id's code programs the hardware directly; instead of rewriting it, this
 * file emulates the parts it touches:
 *
 *   VGA      256 KB of planar video memory, sequencer map mask, graphics
 *            controller (read map, write modes 0/1, bit mask, latches), CRTC
 *            start address / offset, attribute controller pel panning, the
 *            DAC (palette), the input status register (vertical retrace at
 *            70 Hz, from the wall clock), mode 13h / text mode via int 10h
 *   PIT      channel 0 (the timer interrupt, any rate the game programs) and
 *            channel 2 (PC speaker tone, see snd_sdl.c)
 *   PIC      interrupt vectors (setvect/getvect), CLI/STI as a lock that the
 *            "hardware" threads take before they call an interrupt handler
 *   keyboard port 60h + IRQ 1 (vector 9), fed with XT scan codes by sys_sdl.c
 *   mouse    int 33h functions 0, 3, 11 (reset, buttons, motion counters)
 *   BIOS     data area, interrupt table, text screen at B800, int 21h time
 *
 * The display (sys_sdl.c) scans the planes out like the CRTC would.
 */

#include <SDL.h>
#include "port.h"
#include "pc.h"
#include "snd_sdl.h"

unsigned char	PC_LowMem[0x110000];
PC_Regs			PC_regs;
int				_argc;
char			**_argv;

/* ======================================================================= */
/* time                                                                    */
/* ======================================================================= */

static Uint64	pc_t0, pc_freq;
static SDL_TLSID pc_timetls;

double PC_Now(void)
{
	return (double)(SDL_GetPerformanceCounter() - pc_t0) / (double)pc_freq;
}

/* the time of the "hardware event" being serviced on this thread (a timer
 * tick); writes to the sound chips are timestamped with it */
double PC_EventTime(void)
{
	double *t = SDL_TLSGet(pc_timetls);
	if (t && *t >= 0)
		return *t;
	return PC_Now();
}

/* ======================================================================= */
/* interrupts                                                              */
/* ======================================================================= */

static SDL_mutex	*pc_cpulock;
static PC_ISR		pc_vectors[256];
volatile int		PC_IntsDisabled;		/* nesting depth on the owner thread */

void PC_Cli(void)
{
	SDL_LockMutex(pc_cpulock);
	PC_IntsDisabled++;
}

void PC_Popf(void)
{
	PC_IntsDisabled--;
	SDL_UnlockMutex(pc_cpulock);
}

void setvect(int vec, PC_ISR isr)
{
	PC_Cli();
	pc_vectors[vec & 0xff] = isr;
	PC_Popf();
}

PC_ISR getvect(int vec)
{
	return pc_vectors[vec & 0xff];
}

void PC_Interrupt(int vec)
{
	PC_ISR isr;

	PC_Cli();
	isr = pc_vectors[vec & 0xff];
	if (isr)
		isr();
	PC_Popf();
}

/* BIOS timer tick (int 8 before the sound manager hooks it) */
static void PC_BiosTimer(void)
{
	unsigned t = PC_Peek(0x40, 0x6c) | (PC_Peek(0x40, 0x6e) << 16);
	t++;
	PC_Poke(0x40, 0x6c, t & 0xffff);
	PC_Poke(0x40, 0x6e, t >> 16);
}

static volatile int pc_bioskey;

static void PC_BiosKeyboard(void)
{
	unsigned char k = inportb(0x60);
	if (k < 0x80 && k != 0xe0 && k != 0xe1)
		pc_bioskey = k << 8;
}

int bioskey(int cmd)
{
	int k;
	if (cmd == 1)
		return pc_bioskey;
	while (!(k = pc_bioskey))
		SDL_Delay(5);
	pc_bioskey = 0;
	return k;
}

unsigned _dos_write(int handle, void *buf, unsigned len, unsigned *written)
{
	int n = write(handle, buf, len);
	*written = n < 0 ? 0 : n;
	return n < 0 ? 5 : 0;
}

/* ======================================================================= */
/* low memory                                                              */
/* ======================================================================= */

void *PC_MK_FP(unsigned seg, unsigned ofs)
{
	if (seg == 0xa000)
	{
		fprintf(stderr, "SDL port: MK_FP(0xa000,0x%x): video memory is planar, use VGA_Read/VGA_Write\n", ofs);
		abort();
	}
	return &PC_LowMem[((seg << 4) + ofs) & 0xfffff];
}

unsigned PC_Peek(unsigned seg, unsigned ofs)
{
	unsigned a = ((seg << 4) + ofs) & 0xfffff;
	return PC_LowMem[a] | (PC_LowMem[a + 1] << 8);
}

unsigned char PC_PeekB(unsigned seg, unsigned ofs)
{
	if (seg == 0xa000)
		return VGA_Read(ofs);
	return PC_LowMem[((seg << 4) + ofs) & 0xfffff];
}

void PC_Poke(unsigned seg, unsigned ofs, unsigned v)
{
	unsigned a = ((seg << 4) + ofs) & 0xfffff;
	PC_LowMem[a] = v & 0xff;
	PC_LowMem[a + 1] = (v >> 8) & 0xff;
}

void PC_PokeB(unsigned seg, unsigned ofs, unsigned char v)
{
	if (seg == 0xa000)
	{
		VGA_Write(ofs, v);
		return;
	}
	PC_LowMem[((seg << 4) + ofs) & 0xfffff] = v;
}

/* ======================================================================= */
/* VGA                                                                     */
/* ======================================================================= */

PC_VGA	vga;

static inline unsigned char VGA_Combine(int plane, unsigned char value)
{
	unsigned char bitmask = vga.gc[8];

	if ((vga.gc[5] & 3) == 1)			// write mode 1: latches
		return vga.latch[plane];
	if (bitmask == 0xff)
		return value;
	return (value & bitmask) | (vga.latch[plane] & ~bitmask);
}

void VGA_Write(unsigned ofs, unsigned char value)
{
	unsigned char mask = vga.seq[2];
	ofs &= 0xffff;
	if (mask & 1) vga.planes[0][ofs] = VGA_Combine(0, value);
	if (mask & 2) vga.planes[1][ofs] = VGA_Combine(1, value);
	if (mask & 4) vga.planes[2][ofs] = VGA_Combine(2, value);
	if (mask & 8) vga.planes[3][ofs] = VGA_Combine(3, value);
}

unsigned char VGA_Read(unsigned ofs)
{
	ofs &= 0xffff;
	vga.latch[0] = vga.planes[0][ofs];
	vga.latch[1] = vga.planes[1][ofs];
	vga.latch[2] = vga.planes[2][ofs];
	vga.latch[3] = vga.planes[3][ofs];
	return vga.planes[vga.gc[4] & 3][ofs];
}

void VGA_Fill(unsigned ofs, unsigned char value, unsigned count)
{
	while (count--)
		VGA_Write(ofs++, value);
}

void VGA_Copy(unsigned dest, unsigned src, unsigned count)
{
	while (count--)
		VGA_Write(dest++, VGA_Read(src++));
}

void VGA_WriteBlock(unsigned dest, const unsigned char *src, unsigned count)
{
	while (count--)
		VGA_Write(dest++, *src++);
}

static void VGA_SetMode(int mode)
{
	vga.mode = mode;
	PC_LowMem[0x449] = mode;
	memset(vga.seq, 0, sizeof(vga.seq));
	memset(vga.gc, 0, sizeof(vga.gc));
	memset(vga.crtc, 0, sizeof(vga.crtc));
	vga.seq[2] = 15;
	vga.seq[4] = 0x0e;					// chain 4, odd/even off
	vga.gc[5] = 0x40;
	vga.gc[6] = 0x05;
	vga.gc[8] = 0xff;
	vga.crtc[0x09] = 0x41;				// double scan
	vga.crtc[0x13] = 40;				// offset
	vga.crtc[0x14] = 0x40;				// doubleword mode
	vga.crtc[0x17] = 0xa3;
	vga.crtc[0x18] = 0xff;
	vga.atr[0x13] = 0;
	vga.pelmask = 0xff;
	if (mode == 0x13)
	{
		// int 10h only clears what mode 13h addresses (16 K a plane)
		int p;
		for (p = 0; p < 4; p++)
			memset(vga.planes[p], 0, 0x4000);
	}
	else
	{
		int i;
		for (i = 0; i < 80 * 25; i++)
		{
			PC_LowMem[0xb8000 + i * 2] = ' ';
			PC_LowMem[0xb8000 + i * 2 + 1] = 7;
		}
		vga.cursorx = vga.cursory = 0;
	}
}

/* the input status register: vertical retrace from the wall clock */
#define VGA_HZ			70.086
#define VGA_LINES		449
#define VGA_VBLANKLINE	400
#define VGA_VSYNCLINE	412
#define VGA_VSYNCEND	414

int VGA_ScanLine(double t)
{
	double frame = t * VGA_HZ;
	return (int)((frame - floor(frame)) * VGA_LINES);
}

static unsigned char VGA_Status(void)
{
	int line = VGA_ScanLine(PC_Now());
	unsigned char s = 0;

	if (line >= VGA_VBLANKLINE)
		s |= 1;							// display disabled
	if (line >= VGA_VSYNCLINE && line < VGA_VSYNCEND)
		s |= 8;							// vertical retrace
	vga.atrflip = 0;
	return s;
}

static void VGA_PortOut(unsigned port, unsigned char v)
{
	switch (port)
	{
	case 0x3c0:
		if (!vga.atrflip)
			vga.atrindex = v & 0x1f;
		else
			vga.atr[vga.atrindex] = v;
		vga.atrflip ^= 1;
		break;
	case 0x3c4: vga.seqindex = v & 7; break;
	case 0x3c5: vga.seq[vga.seqindex] = v; break;
	case 0x3c6: vga.pelmask = v; break;
	case 0x3c7: vga.dacread = v; vga.dacreadsub = 0; break;
	case 0x3c8: vga.dacwrite = v; vga.dacwritesub = 0; break;
	case 0x3c9:
		vga.dac[vga.dacwrite][vga.dacwritesub] = v & 63;
		if (++vga.dacwritesub == 3)
		{
			vga.dacwritesub = 0;
			vga.dacwrite++;
		}
		break;
	case 0x3ce: vga.gcindex = v & 15; break;
	case 0x3cf: vga.gc[vga.gcindex] = v; break;
	case 0x3d4: vga.crtcindex = v & 31; break;
	case 0x3d5: vga.crtc[vga.crtcindex] = v; break;
	}
}

static unsigned char VGA_PortIn(unsigned port)
{
	unsigned char v;

	switch (port)
	{
	case 0x3c1: return vga.atr[vga.atrindex];
	case 0x3c5: return vga.seq[vga.seqindex];
	case 0x3c6: return vga.pelmask;
	case 0x3c9:
		v = vga.dac[vga.dacread][vga.dacreadsub];
		if (++vga.dacreadsub == 3)
		{
			vga.dacreadsub = 0;
			vga.dacread++;
		}
		return v;
	case 0x3cc: return 0x63;
	case 0x3cf: return vga.gc[vga.gcindex];
	case 0x3d5: return vga.crtc[vga.crtcindex];
	case 0x3da: return VGA_Status();
	}
	return 0xff;
}

/* the picture the CRTC sends to the monitor: 320x200 8 bit + the DAC */
int VGA_Scanout(unsigned char *pixels, unsigned char palette[256][3])
{
	unsigned start, rowbytes, pel, x, y, a;
	int i;

	for (i = 0; i < 256; i++)
	{
		palette[i][0] = (vga.dac[i][0] << 2) | (vga.dac[i][0] >> 4);
		palette[i][1] = (vga.dac[i][1] << 2) | (vga.dac[i][1] >> 4);
		palette[i][2] = (vga.dac[i][2] << 2) | (vga.dac[i][2] >> 4);
	}
	if (vga.mode != 0x13)
	{
		memset(pixels, 0, 320 * 200);
		return 0;
	}
	start = (vga.crtc[0x0c] << 8) | vga.crtc[0x0d];
	rowbytes = vga.crtc[0x13] * 2;
	pel = vga.atr[0x13] & 3;
	for (y = 0; y < 200; y++)
	{
		unsigned char *out = pixels + y * 320;
		a = start + y * rowbytes;
		for (x = 0; x < 320; x++)
		{
			unsigned px = x + pel;
			out[x] = vga.planes[px & 3][(a + (px >> 2)) & 0xffff] & vga.pelmask;
		}
	}
	return 1;
}

/* ======================================================================= */
/* PIT, keyboard controller, PC speaker gate                               */
/* ======================================================================= */

static struct
{
	unsigned	reload[3];
	int			lowbyte[3];		// next write is the low byte
	int			access[3];		// 1 lo, 2 hi, 3 lo/hi
} pit;

volatile unsigned	PC_TimerDivisor = 0x10000;
static unsigned char pc_port61;
static unsigned char pc_kbdata;
static unsigned char pc_picmask = 0xb8;

static void PIT_Out(unsigned port, unsigned char v)
{
	int ch;

	if (port == 0x43)
	{
		ch = v >> 6;
		if (ch == 3)
			return;
		pit.access[ch] = (v >> 4) & 3;
		pit.lowbyte[ch] = 1;
		return;
	}
	ch = port - 0x40;
	switch (pit.access[ch])
	{
	case 1: pit.reload[ch] = (pit.reload[ch] & 0xff00) | v; break;
	case 2: pit.reload[ch] = (pit.reload[ch] & 0x00ff) | (v << 8); break;
	default:
		if (pit.lowbyte[ch])
			pit.reload[ch] = (pit.reload[ch] & 0xff00) | v;
		else
			pit.reload[ch] = (pit.reload[ch] & 0x00ff) | (v << 8);
		pit.lowbyte[ch] ^= 1;
		if (!pit.lowbyte[ch])
			return;				// wait for the high byte
		break;
	}
	if (ch == 0)
		PC_TimerDivisor = pit.reload[0] ? pit.reload[0] : 0x10000;
	else if (ch == 2)
		SND_SpeakerTimer(pit.reload[2] ? pit.reload[2] : 0x10000);
}

/* ======================================================================= */
/* port I/O                                                                */
/* ======================================================================= */

void outportb(unsigned port, unsigned char v)
{
	port &= 0xffff;
	if (port >= 0x3c0 && port <= 0x3df)
		VGA_PortOut(port, v);
	else if (port >= 0x40 && port <= 0x43)
		PIT_Out(port, v);
	else if (port == 0x61)
	{
		pc_port61 = v;
		SND_SpeakerGate(v & 3);
	}
	else if (port == 0x21)
		pc_picmask = v;
	else if (port == 0x20)
		;						// end of interrupt
	else if (port == 0x388 || port == 0x389 || (port >= 0x200 && port <= 0x2ff))
		SND_PortOut(port, v);
}

void outport(unsigned port, unsigned v)
{
	outportb(port, v & 0xff);
	outportb(port + 1, (v >> 8) & 0xff);
}

unsigned char inportb(unsigned port)
{
	port &= 0xffff;
	if (port >= 0x3c0 && port <= 0x3df)
		return VGA_PortIn(port);
	if (port == 0x60)
		return pc_kbdata;
	if (port == 0x61)
		return pc_port61;
	if (port == 0x21)
		return pc_picmask;
	if (port == 0x201)
		return 0xf0;			// game port: no joystick, buttons up
	if (port == 0x388 || port == 0x389 || (port >= 0x200 && port <= 0x2ff))
		return SND_PortIn(port);
	return 0xff;
}

unsigned inport(unsigned port)
{
	return inportb(port) | (inportb(port + 1) << 8);
}

int PC_IRQMasked(int irq)
{
	return (pc_picmask >> irq) & 1;
}

/* a scan code byte from the keyboard: port 60h + IRQ 1 */
void PC_KeyboardByte(unsigned char code)
{
	PC_Cli();
	pc_kbdata = code;
	PC_Interrupt(9);
	PC_Popf();
}

/* ======================================================================= */
/* mouse driver                                                            */
/* ======================================================================= */

static SDL_SpinLock	pc_mouselock;
static int			pc_mousedx, pc_mousedy, pc_mousebuttons, pc_mousex, pc_mousey;
int					PC_MousePresent = 1;

void PC_MouseMotion(int dx, int dy)
{
	SDL_AtomicLock(&pc_mouselock);
	pc_mousedx += dx;
	pc_mousedy += dy;
	SDL_AtomicUnlock(&pc_mouselock);
}

void PC_MouseButtons(int buttons)
{
	SDL_AtomicLock(&pc_mouselock);
	pc_mousebuttons = buttons;
	SDL_AtomicUnlock(&pc_mouselock);
}

static void PC_Int33(void)
{
	SDL_AtomicLock(&pc_mouselock);
	switch (_AX)
	{
	case 0:						// reset
		_AX = PC_MousePresent ? 0xffff : 0;
		_BX = 2;
		pc_mousedx = pc_mousedy = 0;
		break;
	case 3:						// buttons and position
		_BX = pc_mousebuttons;
		_CX = pc_mousex;
		_DX = pc_mousey;
		break;
	case 4:
		pc_mousex = _CX;
		pc_mousey = _DX;
		break;
	case 11:					// motion counters (mickeys) since last call
		_CX = (uint16_t)pc_mousedx;
		_DX = (uint16_t)pc_mousedy;
		pc_mousedx = pc_mousedy = 0;
		break;
	}
	SDL_AtomicUnlock(&pc_mouselock);
}

/* ======================================================================= */
/* software interrupts                                                     */
/* ======================================================================= */

void geninterrupt(int intno)
{
	time_t now;
	struct tm *tm;

	switch (intno)
	{
	case 0x10:					// video BIOS
		switch (_AH)
		{
		case 0x00:
			VGA_SetMode(_AL & 0x7f);
			break;
		case 0x0f:
			_AL = vga.mode;
			_AH = 80;
			_BH = 0;
			break;
		case 0x10:
			if (_AL == 1)
				vga.atr[0x11] = _BH;
			break;
		case 0x1a:
			_AL = 0x1a;
			_BL = 8;			// VGA with analog color display
			_BH = 0;
			break;
		}
		break;
	case 0x21:					// DOS
		now = time(NULL);
		tm = localtime(&now);
		if (_AH == 0x2c)
		{
			Uint64 ms = SDL_GetTicks64();
			_CH = tm->tm_hour;
			_CL = tm->tm_min;
			_DH = tm->tm_sec;
			_DL = (ms / 10) % 100;
		}
		else if (_AH == 0x2a)
		{
			_CX = tm->tm_year + 1900;
			_DH = tm->tm_mon + 1;
			_DL = tm->tm_mday;
			_AL = tm->tm_wday;
		}
		break;
	case 0x33:
		PC_Int33();
		break;
	}
}

/* ======================================================================= */
/* text mode: CONIO, stdout, the end screen                                */
/* ======================================================================= */

static int pc_textattr = 7;

void clrscr(void)
{
	int i;
	for (i = 0; i < 80 * 25; i++)
	{
		PC_LowMem[0xb8000 + i * 2] = ' ';
		PC_LowMem[0xb8000 + i * 2 + 1] = pc_textattr;
	}
	vga.cursorx = vga.cursory = 0;
}

void gotoxy(int x, int y)
{
	vga.cursorx = x - 1;
	vga.cursory = y - 1;
}

void textcolor(int color) { pc_textattr = (pc_textattr & 0xf0) | (color & 15); }
void textbackground(int color) { pc_textattr = (pc_textattr & 0x0f) | ((color & 7) << 4); }

static void PC_TextScroll(void)
{
	int i;
	memmove(&PC_LowMem[0xb8000], &PC_LowMem[0xb8000 + 160], 160 * 24);
	for (i = 0; i < 80; i++)
	{
		PC_LowMem[0xb8000 + 24 * 160 + i * 2] = ' ';
		PC_LowMem[0xb8000 + 24 * 160 + i * 2 + 1] = 7;
	}
}

static void PC_TextPutc(int c)
{
	if (c == '\n')
	{
		vga.cursorx = 0;
		vga.cursory++;
	}
	else if (c == '\r')
		vga.cursorx = 0;
	else
	{
		if (vga.cursorx >= 80)
		{
			vga.cursorx = 0;
			vga.cursory++;
		}
		if (vga.cursory >= 25)
		{
			PC_TextScroll();
			vga.cursory = 24;
		}
		PC_LowMem[0xb8000 + (vga.cursory * 80 + vga.cursorx) * 2] = c;
		vga.cursorx++;
	}
	if (vga.cursory >= 25)
	{
		PC_TextScroll();
		vga.cursory = 24;
	}
}

int PC_Puts(const char *s)
{
	if (vga.mode == 0x13)
		return fprintf(stderr, "%s\n", s);
	while (*s)
		PC_TextPutc((unsigned char)*s++);
	PC_TextPutc('\n');
	return 0;
}

int PC_Printf(const char *fmt, ...)
{
	char buf[1024], *s;
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (vga.mode == 0x13)
		return fprintf(stderr, "%s", buf);
	for (s = buf; *s; s++)
		PC_TextPutc((unsigned char)*s);
	return n;
}

/* code page 437 upper half */
static const char *cp437[128] = {
	"Ç","ü","é","â","ä","à","å","ç","ê","ë","è","ï","î","ì","Ä","Å",
	"É","æ","Æ","ô","ö","ò","û","ù","ÿ","Ö","Ü","¢","£","¥","₧","ƒ",
	"á","í","ó","ú","ñ","Ñ","ª","º","¿","⌐","¬","½","¼","¡","«","»",
	"░","▒","▓","│","┤","╡","╢","╖","╕","╣","║","╗","╝","╜","╛","┐",
	"└","┴","┬","├","─","┼","╞","╟","╚","╔","╩","╦","╠","═","╬","╧",
	"╨","╤","╥","╙","╘","╒","╓","╫","╪","┘","┌","█","▄","▌","▐","▀",
	"α","ß","Γ","π","Σ","σ","µ","τ","Φ","Θ","Ω","δ","∞","φ","ε","∩",
	"≡","±","≥","≤","⌠","⌡","÷","≈","°","∙","·","√","ⁿ","²","■"," "
};

/* what DOS left on the screen when the game exited (the ENDSCREEN ad or
 * the error box): printed to stdout with ANSI colors */
void PC_TextModeExit(void)
{
	static const int ansi[8] = {0, 4, 2, 6, 1, 5, 3, 7};	// CGA -> ANSI order
	int x, y, last, rows;
	FILE *out = stdout;

	if (vga.mode == 0x13)
		return;
	rows = 25;
	while (rows > 0)
	{
		const unsigned char *r = &PC_LowMem[0xb8000 + (rows - 1) * 160];
		for (x = 0; x < 80; x++)
			if (r[x * 2] != ' ' && r[x * 2] != 0)
				break;
		for (last = 0; last < 80; last++)
			if (r[last * 2 + 1] & 0x70)
				break;
		if (x < 80 || last < 80)
			break;
		rows--;
	}
	for (y = 0; y < rows; y++)
	{
		int attr = -1;
		for (x = 0; x < 80; x++)
		{
			unsigned char c = PC_LowMem[0xb8000 + (y * 80 + x) * 2];
			unsigned char a = PC_LowMem[0xb8000 + (y * 80 + x) * 2 + 1];
			if (isatty(fileno(out)) && a != attr)
			{
				fprintf(out, "\033[0;%s3%d;4%dm", (a & 8) ? "1;" : "", ansi[a & 7], ansi[(a >> 4) & 7]);
				attr = a;
			}
			if (c >= 128)
				fputs(cp437[c - 128], out);
			else if (c < 32)
				fputc(' ', out);
			else
				fputc(c, out);
		}
		if (isatty(fileno(out)))
			fputs("\033[0m", out);
		fputc('\n', out);
	}
	fflush(out);
}

/* ======================================================================= */
/* the timer: PIT channel 0 -> IRQ 0 (vector 8)                            */
/* ======================================================================= */

static SDL_Thread	*pc_timerthread;
static volatile int	pc_running;

static int SDLCALL PC_TimerThread(void *unused)
{
	double next = PC_Now(), period, *tick;

	(void)unused;
	tick = malloc(sizeof(double));
	*tick = -1;
	SDL_TLSSet(pc_timetls, tick, free);
	SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
	while (pc_running)
	{
		double now;

		period = PC_TimerDivisor / 1193182.0;
		next += period;
		now = PC_Now();
		if (next > now)
		{
			// sleep until the tick is due (no spinning: the game thread
			// already spins in its own wait loops, as it did in DOS)
			double wait = next - now;
			struct timespec ts;
			ts.tv_sec = (time_t)wait;
			ts.tv_nsec = (long)((wait - ts.tv_sec) * 1e9);
			nanosleep(&ts, NULL);
		}
		else if (now - next > 0.1)
			next = now;			// fell far behind (debugger, sleep): don't race
		*tick = next;
		if (!PC_IRQMasked(0))
			PC_Interrupt(8);
		*tick = -1;
	}
	return 0;
}

/* ======================================================================= */

void PC_Startup(void)
{
	pc_freq = SDL_GetPerformanceFrequency();
	pc_t0 = SDL_GetPerformanceCounter();
	pc_timetls = SDL_TLSCreate();
	pc_cpulock = SDL_CreateMutex();

	pc_vectors[8] = PC_BiosTimer;
	pc_vectors[9] = PC_BiosKeyboard;
	// int 33h vector: points at a far jump (not an IRET) when a mouse driver is loaded
	if (PC_MousePresent)
	{
		PC_Poke(0, 0x33 * 4, 0xe000);
		PC_Poke(0, 0x33 * 4 + 2, 0xf000);
		PC_LowMem[0xfe000] = 0xea;
	}
	VGA_SetMode(3);
	pit.access[0] = pit.access[2] = 3;
	pit.lowbyte[0] = pit.lowbyte[2] = 1;

	pc_running = 1;
	pc_timerthread = SDL_CreateThread(PC_TimerThread, "pit", NULL);
}

void PC_Shutdown(void)
{
	pc_running = 0;
}

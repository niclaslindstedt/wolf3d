/*
 * port.h -- SDL port: what Borland C++ 3.1 and DOS gave id's code.
 *
 * Included by ID_HEADS.H / ID_HEAD.H in place of <ALLOC.H>, <DOS.H>, <IO.H>,
 * <MEM.H>, <CONIO.H>, <VALUES.H>, <DIR.H> and friends.  The PC hardware the
 * code talks to (VGA, PIT, PIC, 8042 keyboard, AdLib, Sound Blaster, mouse
 * driver, BIOS) is emulated in pc.c / snd_sdl.c: port I/O, interrupt
 * vectors, software interrupts and pseudo registers go there, so id's C
 * code keeps doing what it did on the real machine.
 */
#ifndef WOLF_SDL_PORT_H
#define WOLF_SDL_PORT_H

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* ---- Borland keywords -------------------------------------------------- */
#define far
#define near
#define huge
#define _seg
#define interrupt
#define cdecl
#define pascal

/* ---- memory models: segments ------------------------------------------- */
/* 1 MB of "conventional memory" for the BIOS data area, interrupt vector
 * table and the text mode screen at B800 (peek/poke, MK_FP with a number).
 * Video memory at A000 is planar and lives in the VGA emulation (pc.c);
 * pointers into it are never formed (VGA_Read/VGA_Write instead). */
extern unsigned char PC_LowMem[0x110000];
void *PC_MK_FP(unsigned seg, unsigned ofs);
#define MK_FP(seg,ofs)	PC_MK_FP((unsigned)(seg),(unsigned)(ofs))
unsigned PC_Peek(unsigned seg, unsigned ofs);
unsigned char PC_PeekB(unsigned seg, unsigned ofs);
void PC_Poke(unsigned seg, unsigned ofs, unsigned v);
void PC_PokeB(unsigned seg, unsigned ofs, unsigned char v);
#define peek(s,o)		PC_Peek(s,o)
#define peekb(s,o)		PC_PeekB(s,o)
#define poke(s,o,v)		PC_Poke(s,o,v)
#define pokeb(s,o,v)	PC_PokeB(s,o,v)

/* ---- port I/O, interrupts ---------------------------------------------- */
typedef void (*PC_ISR)(void);
void outportb(unsigned port, unsigned char value);
void outport(unsigned port, unsigned value);		/* 16 bit out: low byte to port, high to port+1 */
unsigned char inportb(unsigned port);
unsigned inport(unsigned port);
void setvect(int vec, PC_ISR isr);
PC_ISR getvect(int vec);

/* CLI / STI and PUSHF / CLI ... POPF.  Hardware interrupts of the emulated
 * machine (timer, keyboard, Sound Blaster) run on other threads; they take
 * the same (recursive) lock, so "interrupts disabled" means what it did. */
void PC_Cli(void);			/* pushf + cli, or cli */
void PC_Popf(void);			/* popf, or sti after a cli */
#define disable()	PC_Cli()
#define enable()	PC_Popf()

/* Borland pseudo registers and geninterrupt() (int 10h video BIOS, int 21h
 * time, int 33h mouse driver) */
typedef union
{
	struct { uint16_t ax, bx, cx, dx, si, di, bp; } x;
	struct { uint8_t al, ah, bl, bh, cl, ch, dl, dh; } h;
} PC_Regs;
extern PC_Regs PC_regs;
#define _AX PC_regs.x.ax
#define _BX PC_regs.x.bx
#define _CX PC_regs.x.cx
#define _DX PC_regs.x.dx
#define _SI PC_regs.x.si
#define _DI PC_regs.x.di
#define _AL PC_regs.h.al
#define _AH PC_regs.h.ah
#define _BL PC_regs.h.bl
#define _BH PC_regs.h.bh
#define _CL PC_regs.h.cl
#define _CH PC_regs.h.ch
#define _DL PC_regs.h.dl
#define _DH PC_regs.h.dh
void geninterrupt(int intno);
union REGS { PC_Regs r; };

/* ---- VGA memory -------------------------------------------------------- */
/* CPU accesses to the A000 segment, as the VGA's sequencer and graphics
 * controller handle them (map mask, read map, write modes 0/1, latches) */
void VGA_Write(unsigned ofs, unsigned char value);
unsigned char VGA_Read(unsigned ofs);
void VGA_Fill(unsigned ofs, unsigned char value, unsigned count);	/* rep stosb */
void VGA_Copy(unsigned dest, unsigned src, unsigned count);		/* rep movsb inside A000 */
void VGA_WriteBlock(unsigned dest, const unsigned char *src, unsigned count);	/* rep movsb to A000 */

/* ---- libc / DOS ------------------------------------------------------- */
#ifndef O_BINARY
#define O_BINARY 0
#endif
#ifndef O_TEXT
#define O_TEXT 0
#endif
#ifndef S_IREAD
#define S_IREAD S_IRUSR
#endif
#ifndef S_IWRITE
#define S_IWRITE S_IWUSR
#endif

/* files: data files are read from the data directory, files the game writes
 * (config, saves, demos, debug output) go to the write directory (sys_sdl.c) */
int SYS_Open(const char *name, int flags, ...);
int SYS_Unlink(const char *name);
#define open	SYS_Open
#define unlink	SYS_Unlink
#define _open	SYS_Open
int SYS_Creat(const char *name, int mode);
#define creat	SYS_Creat
long filelength(int handle);

/* DIR.H */
struct ffblk
{
	char	ff_reserved[21];
	char	ff_attrib;
	unsigned short ff_ftime, ff_fdate;
	long	ff_fsize;
	char	ff_name[13];
	void	*ff_dir;		/* SDL port: search state */
	char	ff_pattern[64];
};
#define FA_ARCH	0x20
int findfirst(const char *pattern, struct ffblk *ff, int attrib);
int findnext(struct ffblk *ff);

/* DOS.H */
struct diskfree_t { unsigned total_clusters, avail_clusters, sectors_per_cluster, bytes_per_sector; };
struct dostime_t { unsigned char hour, minute, second, hsecond; };
struct dosdate_t { unsigned char day, month; unsigned short year; unsigned char dayofweek; };
unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *df);
void _dos_gettime(struct dostime_t *t);
void _dos_getdate(struct dosdate_t *d);
void harderr(int (*handler)());
unsigned _dos_write(int handle, void *buf, unsigned len, unsigned *written);
int bioskey(int cmd);			/* BIOS keyboard: 0 = wait for a key */
#define EINVFMT	EINVAL

extern int _argc;
extern char **_argv;

/* STDLIB.H / STRING.H */
char *itoa(int value, char *str, int radix);
char *ltoa(long value, char *str, int radix);
char *ultoa(unsigned long value, char *str, int radix);
#define stricmp		strcasecmp
#define strnicmp	strncasecmp
#define _fstricmp	strcasecmp
#define _fstrcpy	strcpy
#define _fstrcat	strcat
#define _fstrlen	strlen
#define _fstrcmp	strcmp
#define _fmemcpy	memcpy
#define _fmemset	memset
#define _fmemcmp	memcmp
#define _fmemmove	memmove
#define farmalloc	malloc
#define farfree		free
#define min(a,b)	(((a) < (b)) ? (a) : (b))
#define max(a,b)	(((a) > (b)) ? (a) : (b))

/* CONIO.H: the text mode screen at B800 */
void clrscr(void);
void gotoxy(int x, int y);
void textcolor(int color);
void textbackground(int color);

/* VALUES.H (16 bit int, 32 bit long, as Borland had them) */
#define MAXSHORT	0x7fff
#define MAXINT		0x7fff
#define MAXLONG		0x7fffffff

/* ---- the rest of the emulated machine ------------------------------------ */
void PC_TextModeExit(void);		/* show the text screen on stdout (Quit) */
int PC_Puts(const char *s);		/* DOS console output: the text screen */
int PC_Printf(const char *fmt, ...);
#define puts	PC_Puts
#define printf	PC_Printf

#endif

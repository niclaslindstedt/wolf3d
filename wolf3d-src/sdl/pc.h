/*
 * pc.h -- SDL port: emulated PC hardware, the side the platform layer sees.
 */
#ifndef WOLF_SDL_PC_H
#define WOLF_SDL_PC_H

typedef struct
{
	unsigned char	planes[4][0x10000];
	unsigned char	latch[4];
	unsigned char	seq[8], seqindex;
	unsigned char	gc[16], gcindex;
	unsigned char	crtc[32], crtcindex;
	unsigned char	atr[32], atrindex, atrflip;
	unsigned char	dac[256][3], dacwrite, dacwritesub, dacread, dacreadsub, pelmask;
	int				mode;				// 0x13 or 3 (text)
	int				cursorx, cursory;	// text mode
} PC_VGA;

extern PC_VGA	vga;
extern int		PC_MousePresent;
extern volatile unsigned PC_TimerDivisor;

void	PC_Startup(void);
void	PC_Shutdown(void);
double	PC_Now(void);					// seconds since startup
double	PC_EventTime(void);				// time of the interrupt being serviced, or now
void	PC_Interrupt(int vec);
int		PC_IRQMasked(int irq);
void	PC_KeyboardByte(unsigned char code);
void	PC_MouseMotion(int dx, int dy);
void	PC_MouseButtons(int buttons);
int		PC_Puts(const char *s);
int		PC_Printf(const char *fmt, ...);
int		VGA_Scanout(unsigned char *pixels, unsigned char palette[256][3]);
int		VGA_ScanLine(double t);

#endif

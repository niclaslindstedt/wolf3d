/*
 * snd_sdl.c -- SDL port: the sound hardware Wolfenstein 3-D drives.
 *
 *   AdLib         an OPL2 at 388h/389h (Nuked OPL3 in OPL2 mode, opl3.c), with
 *                 the timer status bits the detection code checks
 *   Sound Blaster Pro at 220h: DSP reset/read/write/status ports, commands
 *                 40h (time constant), 14h (8 bit single cycle DMA), D0h/D4h,
 *                 D1h/D3h, the mixer (voice volume = stereo position), IRQ 7
 *                 at the end of each DMA block; FM at 228h/229h is the AdLib
 *   PC speaker    PIT channel 2 square wave gated by port 61h
 *
 * Writes are queued with the time they happen (the timer interrupt's tick
 * time when they come from the sound ISR) and replayed sample-accurately in
 * the SDL audio callback, a fixed latency behind the wall clock.
 */

#include <SDL.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "opl3.h"
#include "pc.h"
#include "snd_sdl.h"

#define RATE		44100
#define SAMPLES		512
#define MAXEVENTS	8192

enum { ev_opl, ev_spktimer, ev_spkgate };

typedef struct
{
	double			time;
	int				type;
	unsigned		a, b;
} sndevent_t;

static SDL_AudioDeviceID	snd_dev;
static int					snd_present;
static SDL_mutex			*snd_lock;
static sndevent_t			snd_events[MAXEVENTS];
static unsigned				snd_head, snd_tail;		// ring buffer
static double				snd_clock = -1;			// time of the next output sample
static double				snd_latency;
static float				snd_volume = 1.0f;
static FILE					*snd_dump;		// WOLF_SNDDUMP=file: raw s16 stereo 44.1 kHz copy of the output

// OPL
static opl3_chip	opl;
static unsigned		opl_addr;
static unsigned char opl_timerctl, opl_status;

// PC speaker
static unsigned		spk_divisor = 0x10000;
static int			spk_gate;
static double		spk_phase;
static float		spk_level, spk_hp;

// Sound Blaster
#define SB_BASE		0x220
static struct
{
	int				resetstate;
	unsigned char	readbuf[16];
	int				readcount;
	int				cmd, needparams, nparams;
	unsigned char	params[4];
	int				speaker;
	unsigned		rate;				// samples per second
	// DMA
	const unsigned char *dmaptr;
	unsigned		dmalen;				// bytes the DMA controller will transfer
	unsigned		dmacount;			// bytes the DSP will request (command 14h)
	unsigned		dmapos;
	int				dmaactive, dmapaused;
	double			dmafrac;
	int				irqpending;
	// mixer
	unsigned char	mixindex, mixer[256];
} sb;

/* ======================================================================= */

static void SND_Queue(int type, unsigned a, unsigned b)
{
	unsigned next;

	SDL_LockMutex(snd_lock);
	next = (snd_head + 1) % MAXEVENTS;
	if (next != snd_tail)
	{
		snd_events[snd_head].time = PC_EventTime();
		snd_events[snd_head].type = type;
		snd_events[snd_head].a = a;
		snd_events[snd_head].b = b;
		snd_head = next;
	}
	SDL_UnlockMutex(snd_lock);
}

void SND_SpeakerTimer(unsigned divisor)
{
	SND_Queue(ev_spktimer, divisor, 0);
}

void SND_SpeakerGate(int bits)
{
	SND_Queue(ev_spkgate, bits, 0);
}

void SND_DMASetup(const unsigned char *data, unsigned length)
{
	SDL_LockMutex(snd_lock);
	sb.dmaptr = data;
	sb.dmalen = length;
	SDL_UnlockMutex(snd_lock);
}

void SND_SetVolume(int percent)
{
	snd_volume = percent / 100.0f;
}

/* ======================================================================= */
/* the DSP command interface                                               */
/* ======================================================================= */

static void SB_Command(void)
{
	switch (sb.cmd)
	{
	case 0x40:					// set time constant
		sb.rate = 1000000 / (256 - sb.params[0]);
		break;
	case 0x14:					// 8 bit single cycle DMA output
		sb.dmacount = (sb.params[0] | (sb.params[1] << 8)) + 1;
		sb.dmapos = 0;
		sb.dmafrac = 0;
		sb.dmaactive = 1;
		sb.dmapaused = 0;
		break;
	case 0xd0: sb.dmapaused = 1; break;
	case 0xd4: sb.dmapaused = 0; break;
	case 0xd1: sb.speaker = 1; break;
	case 0xd3: sb.speaker = 0; break;
	case 0xe1:					// DSP version 3.02 (SB Pro)
		sb.readbuf[0] = 3;
		sb.readbuf[1] = 2;
		sb.readcount = 2;
		break;
	}
}

static int SB_ParamCount(int cmd)
{
	switch (cmd)
	{
	case 0x10: case 0x40: return 1;
	case 0x14: case 0x16: case 0x17: case 0x74: case 0x75: case 0x76: case 0x77: case 0x48: return 2;
	}
	return 0;
}

static void SB_Write(unsigned char v)
{
	if (sb.needparams)
	{
		sb.params[sb.nparams++] = v;
		if (sb.nparams == sb.needparams)
		{
			sb.needparams = 0;
			SB_Command();
		}
		return;
	}
	sb.cmd = v;
	sb.nparams = 0;
	sb.needparams = SB_ParamCount(v);
	if (!sb.needparams)
		SB_Command();
}

void SND_PortOut(unsigned port, unsigned char v)
{
	if (!snd_present)
		return;

	if (port == 0x388 || port == SB_BASE + 8)
	{
		opl_addr = v;
		return;
	}
	if (port == 0x389 || port == SB_BASE + 9)
	{
		if (opl_addr == 4)		// timer control: only the status bits matter here
		{
			if (v & 0x80)
				opl_status = 0;
			else
			{
				opl_timerctl = v;
				if (v & 1)		// timer 1 started: it expires (80 us later)
					opl_status |= 0xc0;
				if (v & 2)
					opl_status |= 0xa0;
				if (v & 0x40)
					opl_status &= ~0x40;
				if (v & 0x20)
					opl_status &= ~0x20;
				if (!(opl_status & 0x60))
					opl_status = 0;
			}
			return;
		}
		SND_Queue(ev_opl, opl_addr, v);
		return;
	}

	SDL_LockMutex(snd_lock);
	switch (port - SB_BASE)
	{
	case 0x6:					// DSP reset
		if (v & 1)
			sb.resetstate = 1;
		else if (sb.resetstate)
		{
			sb.resetstate = 0;
			sb.readbuf[0] = 0xaa;
			sb.readcount = 1;
			sb.dmaactive = 0;
			sb.needparams = 0;
		}
		break;
	case 0xc:
		SB_Write(v);
		break;
	case 0x4:
		sb.mixindex = v;
		break;
	case 0x5:
		sb.mixer[sb.mixindex] = v;
		if (sb.mixindex == 0)	// mixer reset
		{
			memset(sb.mixer, 0, sizeof(sb.mixer));
			sb.mixer[0x04] = sb.mixer[0x22] = sb.mixer[0x26] = 0x99;
		}
		break;
	}
	SDL_UnlockMutex(snd_lock);
}

unsigned char SND_PortIn(unsigned port)
{
	unsigned char v = 0xff;

	if (!snd_present)
		return 0xff;
	if (port == 0x388 || port == SB_BASE + 8)
		return opl_status;

	SDL_LockMutex(snd_lock);
	switch (port - SB_BASE)
	{
	case 0xa:					// read data
		if (sb.readcount)
		{
			v = sb.readbuf[0];
			memmove(sb.readbuf, sb.readbuf + 1, --sb.readcount);
		}
		break;
	case 0xc:					// write status: always ready
		v = 0x7f;
		break;
	case 0xe:					// read status, acknowledges the IRQ
		v = sb.readcount ? 0xff : 0x7f;
		sb.irqpending = 0;
		break;
	case 0x5:
		v = sb.mixer[sb.mixindex];
		break;
	}
	SDL_UnlockMutex(snd_lock);
	return v;
}

/* ======================================================================= */
/* mixing                                                                  */
/* ======================================================================= */

static void SND_ApplyEvent(const sndevent_t *e)
{
	switch (e->type)
	{
	case ev_opl:
		OPL3_WriteReg(&opl, e->a, e->b);
		break;
	case ev_spktimer:
		spk_divisor = e->a;
		break;
	case ev_spkgate:
		spk_gate = e->a;
		break;
	}
}

static void SDLCALL SND_Callback(void *unused, Uint8 *stream, int len)
{
	Sint16 *out = (Sint16 *)stream;
	int frames = len / 4, i;
	double target = PC_Now() - snd_latency;
	double dt = 1.0 / RATE;
	int16_t opl_out[2];

	(void)unused;
	SDL_LockMutex(snd_lock);
	if (snd_clock < 0 || fabs(snd_clock - target) > 0.1)
		snd_clock = target;

	for (i = 0; i < frames; i++)
	{
		float l, r, s;
		double t = snd_clock + i * dt;

		while (snd_tail != snd_head && snd_events[snd_tail].time <= t)
		{
			SND_ApplyEvent(&snd_events[snd_tail]);
			snd_tail = (snd_tail + 1) % MAXEVENTS;
		}

		// AdLib
		OPL3_GenerateResampled(&opl, opl_out);
		l = opl_out[0] * 4.0f;
		r = opl_out[1] * 4.0f;

		// PC speaker
		s = 0;
		if ((spk_gate & 3) == 3)
		{
			double f = 1193182.0 / spk_divisor;
			spk_phase += f * dt;
			spk_phase -= floor(spk_phase);
			s = spk_phase < 0.5 ? 1.0f : -1.0f;
		}
		else if (spk_gate & 2)
			s = 1.0f;
		spk_level += (s - spk_level) * 0.5f;			// a speaker is no square wave
		spk_hp += (spk_level - spk_hp) * 0.002f;		// DC block
		l += (spk_level - spk_hp) * 5000.0f;
		r += (spk_level - spk_hp) * 5000.0f;

		// Sound Blaster DAC
		if (sb.dmaactive && !sb.dmapaused && sb.dmaptr)
		{
			if (sb.dmapos < sb.dmacount && sb.dmapos < sb.dmalen)
			{
				if (sb.speaker)
				{
					float d = (sb.dmaptr[sb.dmapos] - 128) * 160.0f;
					int vl = (sb.mixer[0x04] >> 4) & 15, vr = sb.mixer[0x04] & 15;
					l += d * vl / 15.0f;
					r += d * vr / 15.0f;
				}
				sb.dmafrac += (double)sb.rate * dt;
				while (sb.dmafrac >= 1.0)
				{
					sb.dmafrac -= 1.0;
					sb.dmapos++;
				}
			}
			if (sb.dmapos >= sb.dmacount || sb.dmapos >= sb.dmalen)
			{
				// end of the block: the DSP raises its IRQ; the handler programs
				// the next block or stops (id_sd.c:SDL_SBService)
				sb.dmaactive = 0;
				sb.irqpending = 1;
				SDL_UnlockMutex(snd_lock);
				if (!PC_IRQMasked(7))
					PC_Interrupt(0x0f);
				SDL_LockMutex(snd_lock);
			}
		}

		l *= snd_volume;
		r *= snd_volume;
		out[i * 2] = (Sint16)(l > 32767 ? 32767 : (l < -32768 ? -32768 : l));
		out[i * 2 + 1] = (Sint16)(r > 32767 ? 32767 : (r < -32768 ? -32768 : r));
	}
	snd_clock += frames * dt;
	SDL_UnlockMutex(snd_lock);
	if (snd_dump)
		fwrite(stream, 1, len, snd_dump);
}

int SND_Startup(int enable)
{
	SDL_AudioSpec want, have;

	snd_lock = SDL_CreateMutex();
	OPL3_Reset(&opl, RATE);
	sb.rate = 22050;
	sb.mixer[0x04] = sb.mixer[0x22] = sb.mixer[0x26] = 0x99;

	if (!enable)
		return 0;
	if (SDL_InitSubSystem(SDL_INIT_AUDIO) < 0)
	{
		fprintf(stderr, "SDL audio: %s (no sound cards)\n", SDL_GetError());
		return 0;
	}
	SDL_zero(want);
	want.freq = RATE;
	want.format = AUDIO_S16SYS;
	want.channels = 2;
	want.samples = SAMPLES;
	want.callback = SND_Callback;
	snd_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
	if (!snd_dev)
	{
		fprintf(stderr, "SDL_OpenAudioDevice: %s (no sound cards)\n", SDL_GetError());
		return 0;
	}
	snd_latency = 2.0 * have.samples / have.freq + 0.005;
	snd_present = 1;
	if (getenv("WOLF_SNDDUMP"))
		snd_dump = fopen(getenv("WOLF_SNDDUMP"), "wb");
	SDL_PauseAudioDevice(snd_dev, 0);
	return 1;
}

void SND_Shutdown(void)
{
	if (snd_dev)
		SDL_CloseAudioDevice(snd_dev);
	snd_dev = 0;
}

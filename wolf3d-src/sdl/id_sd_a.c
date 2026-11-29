/*
 * id_sd_a.c -- SDL port: C translation of ID_SD_A.ASM, the sound manager's
 * timer 0 interrupt service routines.
 *
 * SDL_t0SlowAsmService      140 Hz: time, PC speaker / AdLib sound effects
 * SDL_t0FastAsmService      700 Hz: + the AdLib music sequencer, Sound Source
 * SDL_t0ExtremeAsmService  7000 Hz: digitized sound on the PC speaker
 *
 * They run on the emulated PIT's interrupt (pc.c), with interrupts disabled.
 * TimeCount advances at 70 Hz in all three.  Every 64K of TimerDivisor the
 * BIOS clock handler is chained, as before.
 */

#include "ID_HEADS.H"

// ID_SD.C's variables (the assembly's EXTRN list)
extern	boolean				sqActive;
extern	volatile byte		*ssSample;
extern	volatile longword	ssLengthLeft;
extern	word				ssControl,ssStatus,ssData;
extern	byte				ssOn,ssOff;
extern	volatile byte		pcLastSample,* volatile pcSound;
extern	longword			pcLengthLeft;
extern	word				pcSoundLookup[255];
extern	byte				* volatile alSound;
extern	word				alBlock;
extern	longword			alLengthLeft;
extern	longword			alTimeCount;
extern	word				*sqHack,*sqHackPtr,sqHackLen,sqHackSeqLen;
extern	long				sqHackTime;
extern	word				HackCount;
extern	long				LocalTime;
extern	longword			TimerCount,TimerDivisor;
extern	void				(*t0OldService)(void);
extern	volatile soundnames	SoundNumber;
extern	word				SoundPriority;
extern	void				SDL_DigitizedDone(void);

static	word	count_time,count_fx;
static	word	pcindicate,extreme;

static	byte	pcdtab[256];	// 00b for 0-127, 10b for 128-255

void SDL_SetDS (void)
{
	int	i;

	for (i = 0;i < 256;i++)
		pcdtab[i] = (i >= 128) ? 2 : 0;
}

void SDL_IndicatePC (boolean on)
{
	pcindicate = on;
}

//
//	DOFX
//	Used to do the sound effects code
//
static void DOFX (void)
{
	byte	bl,al;
	word	bx;

	if (pcSound)					// PC sound effects
	{
		bl = *pcSound;				// Get the byte
		pcSound++;					// Increment pointer
		if (pcLastSample != bl)		// Is this sample the same as last?
		{
			pcLastSample = bl;		// No, save it for next time
			if (bl)
			{
				bx = pcSoundLookup[bl];	// Use byte as index into frequency table
				outportb(pcTAccess,0xb6);	// Write to channel 2 (speaker) timer
				outportb(pcTimer,bx & 0xff);	// Low byte
				outportb(pcTimer,bx >> 8);		// High byte
				outportb(pcSpeaker,inportb(pcSpeaker) | 3);	// Turn the speaker & gate on
			}
			else					// If 0, turn sounds off
				outportb(pcSpeaker,inportb(pcSpeaker) & 0xfc);
		}
		if (!--pcLengthLeft)		// Decrement length
		{
			pcSound = 0;			// Zero the pointer
			SoundNumber = 0;		// Indicate no sound
			SoundPriority = 0;		//  with no priority
			outportb(pcSpeaker,inportb(pcSpeaker) & 0xfd);	// Turn the speaker off
		}
	}

	if (alSound)					// AdLib sound effects
	{
		al = *alSound;
		if (al)
		{
			alOut(alFreqL,al);
			al = alBlock;
		}
		alOut(alFreqH,al);
		alSound++;
		if (!--alLengthLeft)
		{
			alSound = 0;			// Zero the pointer
			SoundNumber = 0;		// Indicate no sound
			SoundPriority = 0;		//  with no priority
			alOut(alFreqH,0);		// Turn off the sound
		}
	}
}

static void TIME (void)
{
	if (count_time >= 2)
	{
		LocalTime++;
		TimeCount++;
		count_time = 0;
	}
}

static void COMMONEND (void)
{
	word	before = TimerCount;

	TimerCount = (word)(before + TimerDivisor);
	if ((word)TimerCount < before)	// carry out of the word: time for the BIOS clock
		t0OldService();
	// else outportb(0x20,0x20): end of interrupt
}

//
//	SDL_t0FastAsmService
//	Timer 0 ISR for 700Hz interrupts
//
void SDL_t0FastAsmService (void)
{
	word	w;

	HackCount++;

	count_fx++;						// Time to do PC/AdLib effects & time?
	if (count_fx < 5 && !sqActive && !ssSample)
	{
		COMMONEND();
		return;
	}

	if (count_fx >= 5)
	{
		count_fx = 0;
		DOFX();
		count_time++;
		TIME();
	}

	if (sqActive)
	{
		if (sqHackLen)
		{
			while (sqHackTime <= (long)alTimeCount)
			{
				sqHackTime = alTimeCount + sqHackPtr[1];	// Get time to next event
				w = sqHackPtr[0];							// Get register/value pair
				alOut(w & 0xff,w >> 8);
				sqHackPtr += 2;
				sqHackLen -= 4;
				if (!sqHackLen)
					break;
			}
		}
		alTimeCount++;
		if (!sqHackLen)
		{
			sqHackPtr = sqHack;			// Copy pointer
			sqHackLen = sqHackSeqLen;	// Copy length
			alTimeCount = 0;			// Reset time counts
			sqHackTime = 0;
		}
	}

	while (ssSample)				// Sound Source sample
	{
		if (inportb(ssStatus) & 0x40)	// Check to see if FIFO has any empty slots
			break;					// Nope - don't push any more data out
		outportb(ssData,*ssSample);	// Pump the value out
		outportb(ssControl,ssOff);	// Pulse printer select
		outportb(ssControl,ssOn);
		ssSample++;
		if (!--ssLengthLeft)
		{
			ssSample = 0;			// We're done with this sample
			SDL_DigitizedDone();
		}
	}

	COMMONEND();
}

//
//	SDL_t0ExtremeAsmService
//	Timer 0 ISR 7000Hz interrupts
//
void SDL_t0ExtremeAsmService (void)
{
	byte	bl;

	if (pcindicate && pcSound)
	{
		bl = *pcSound;				// Get the byte
		pcSound++;
		bl &= 0xe0;					// Nuke some of the precision (DEBUG - do this in the table)
		outportb(pcSpeaker,(inportb(pcSpeaker) & 0xfc) | pcdtab[bl]);	// Translate the byte
		if (!--pcLengthLeft)
		{
			pcSound = 0;			// We're done with this sample
			outportb(pcSpeaker,inportb(pcSpeaker) & 0xfc);
			SDL_DigitizedDone();
		}
	}

	if (++extreme < 10)
		return;						// ack, iret
	extreme = 0;
	SDL_t0FastAsmService();			// Drops through to SDL_t0FastAsmService
}

//
//	SDL_t0SlowAsmService
//	Timer 0 ISR for 140Hz interrupts
//
void SDL_t0SlowAsmService (void)
{
	count_time++;
	TIME();

	if (pcSound || alSound)
		DOFX();

	COMMONEND();
}

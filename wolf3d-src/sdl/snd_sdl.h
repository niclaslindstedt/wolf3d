/*
 * snd_sdl.h -- SDL port: emulated sound hardware (AdLib, Sound Blaster Pro,
 * PC speaker) mixed into an SDL audio stream.
 */
#ifndef WOLF_SDL_SND_H
#define WOLF_SDL_SND_H

int		SND_Startup(int enable);			// opens the audio device; 0 = no sound cards
void	SND_Shutdown(void);
void	SND_PortOut(unsigned port, unsigned char v);	// 388h/389h, 2x0h-2xfh
unsigned char SND_PortIn(unsigned port);
void	SND_SpeakerTimer(unsigned divisor);			// PIT channel 2
void	SND_SpeakerGate(int bits);					// port 61h bits 0-1
void	SND_DMASetup(const unsigned char *data, unsigned length);	// DMA channel 1, 8 bit
void	SND_SetVolume(int percent);

#endif

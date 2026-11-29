/*
 * scaler.c -- SDL port: runs the compiled scalers that WL_SCALE.C builds.
 *
 * BuildCompScale writes 8086 code for each scaled height:
 *     mov al,[si+src]             8A 44 src        (for each source pixel)
 *     mov [es:di+row*80],al       26 88 85 lo hi   (for each screen row it covers)
 *     retf                        CB
 * ScalePost/ScaleLine call into that code (patching a RETF after the last
 * pixel of a sprite segment).  This interprets exactly those instructions,
 * with es:di in video memory (VGA_Write, through the current map mask) and
 * ds:si the wall or sprite data.
 */

#include "WL_DEF.H"

void SDL_CallScaler (t_compscale *scaler, int entry, byte *source, unsigned dest)
{
	byte	*code, *ip, al = 0;

	if (!scaler)
	{
		BadScale ();
		return;
	}
	code = (byte *)scaler;
	ip = code + (entry < 0 ? scaler->codeofs[0] : (unsigned)entry);
	for (;;)
	{
		switch (ip[0])
		{
		case 0x8a:			// mov al,[si+disp8]
			al = source[(signed char)ip[2]];
			ip += 3;
			break;
		case 0x26:			// mov [es:di+disp16],al
			VGA_Write(dest + (ip[3] | (ip[4] << 8)), al);
			ip += 5;
			break;
		case 0xcb:			// retf
			return;
		default:
			Quit ("SDL_CallScaler: unknown instruction in a compiled scaler");
		}
	}
}

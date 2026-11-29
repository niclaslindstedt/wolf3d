/*
 * id_vl_a.c -- SDL port: C translation of ID_VL_A.ASM.
 *
 * The routines talk to the (emulated) VGA through the same ports as the
 * assembly did; see pc.c.
 */

#include "ID_HEADS.H"

/*
==============
=
= VL_WaitVBL
=
= Wait for the vertical retrace (returns before the actual vertical sync)
=
==============
*/

void VL_WaitVBL (int num)
{
	while (num--)
	{
		// wait for a display signal to make sure the raster isn't in the middle
		// of a sync
		while (inportb(STATUS_REGISTER_1) & 8)
			;
		while (!(inportb(STATUS_REGISTER_1) & 8))
			;
	}
}

/*
==============
=
= VL_SetCRTC
=
==============
*/

void VL_SetCRTC (int crtc)
{
	PC_Cli();

	// wait for a display signal to make sure the raster isn't in the middle
	// of a sync
	while (inportb(STATUS_REGISTER_1) & 1)	// 1 = display is disabled (HBL / VBL)
		;

	outportb(CRTC_INDEX,0x0c);			// start address high register
	outportb(CRTC_INDEX+1,(crtc >> 8) & 0xff);
	outportb(CRTC_INDEX,0x0d);			// start address low register
	outportb(CRTC_INDEX+1,crtc & 0xff);

	PC_Popf();
}

/*
==============
=
= VL_SetScreen
=
==============
*/

void VL_SetScreen (int crtc, int pel)
{
	longword	timecount;
	byte		status;
	int			i;

	timecount = TimeCount + 2;		// if timecount goes up by two, the retrace
									// period was missed (an interrupt covered it)

waitdisplay:
	// wait for a display signal to make sure the raster isn't in the middle
	// of a sync
	while (inportb(STATUS_REGISTER_1) & 1)	// 1 = display is disabled (HBL / VBL)
		;

	for (;;)
	{
		// (the assembly lets interrupts through here: sti / jmp $+2 / cli)
		PC_Cli();
		if (TimeCount >= timecount)	// will only happen if an interrupt is
			break;					// straddling the entire retrace period

		// when several succesive display not enableds occur,
		// the bottom of the screen has been hit
		for (i = 0;i < 5;i++)
		{
			status = inportb(STATUS_REGISTER_1);
			if (status & 8)
			{
				PC_Popf();
				goto waitdisplay;
			}
			if (!(status & 1))
				break;
		}
		if (i == 5)
			break;
		PC_Popf();
	}

	// set CRTC start
	outportb(CRTC_INDEX,0x0c);			// start address high register
	outportb(CRTC_INDEX+1,(crtc >> 8) & 0xff);
	outportb(CRTC_INDEX,0x0d);			// start address low register
	outportb(CRTC_INDEX+1,crtc & 0xff);

	// set horizontal panning
	outportb(ATR_INDEX,ATR_PELPAN | 0x20);
	outportb(ATR_INDEX,pel);

	PC_Popf();
}

/*
============================================================================
=
= VL_ScreenToScreen
=
= Basic block copy routine.  Copies one block of screen memory to another,
= using write mode 1 (sets it and returns with write mode 0).  bufferofs is
= NOT accounted for.
=
============================================================================
*/

void VL_ScreenToScreen (unsigned source, unsigned dest,int wide, int height)
{
	int	y;

	PC_Cli();
	outport(SC_INDEX,SC_MAPMASK+15*256);
	outportb(GC_INDEX,GC_MODE);
	outportb(GC_INDEX+1,(inportb(GC_INDEX+1) & ~3) | 1);
	PC_Popf();

	for (y = 0;y < height;y++)
	{
		VGA_Copy(dest,source,wide);
		source += linewidth;
		dest += linewidth;
	}

	outportb(GC_INDEX+1,inportb(GC_INDEX+1) & ~3);
}

/*
============================================================================
=
= VL_VideoID
=
= Detects the presence of various video subsystems: id used the routine
= from "Programmer's Guide to PC Video Systems" (int 10h function 1Ah
= first).  Returns 5 for a VGA.
=
============================================================================
*/

int VL_VideoID (void)
{
	static const byte dcctable[13][2] =
	{
		{0,0},{1,1},{2,2},{0,0},{3,3},{3,1},{0,0},{5,4},{5,5},{0,0},{4,3},{4,4},{4,5}
	};

	_AX = 0x1a00;
	geninterrupt(0x10);			// call video BIOS for info
	if (_AL != 0x1a || _BL > 12)
		return 0;
	return dcctable[_BL][0];
}

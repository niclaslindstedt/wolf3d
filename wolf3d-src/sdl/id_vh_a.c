/*
 * id_vh_a.c -- SDL port: C translation of ID_VH_A.ASM.
 */

#include "ID_HEADS.H"

extern	byte	update[UPDATEHIGH][UPDATEWIDE];

/*
=================
=
= VH_UpdateScreen
=
= Copies every 16x16 tile marked in update[] from bufferofs to displayofs
= through the latches (write mode 1)
=
=================
*/

void VH_UpdateScreen (void)
{
	int			bx,y;
	unsigned	si,di;
	byte		*marks = &update[0][0];

	outport(SC_INDEX,SC_MAPMASK+15*256);
	outportb(GC_INDEX,GC_MODE);
	outportb(GC_INDEX+1,(inportb(GC_INDEX+1) & 252) | 1);

	for (bx = UPDATEWIDE*UPDATEHIGH-1;bx >= 0;bx--)	// bx is the tile number
	{
		if (!(marks[bx] & 1))
			continue;
		marks[bx] = 0;
		si = blockstarts[bx];
		di = si + displayofs;
		si += bufferofs;
		for (y = 0;y < 16;y++)
		{
			VGA_Write(di,VGA_Read(si));
			VGA_Write(di+1,VGA_Read(si+1));
			VGA_Write(di+2,VGA_Read(si+2));
			VGA_Write(di+3,VGA_Read(si+3));
			si += linewidth;
			di += linewidth;
		}
	}

	outportb(GC_INDEX+1,(inportb(GC_INDEX+1) & ~3) | 0);
}

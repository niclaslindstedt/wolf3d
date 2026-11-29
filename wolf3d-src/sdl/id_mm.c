/*
 * id_mm.c -- SDL port: replaces ID_MM.C (memory manager).
 *
 * id's manager hands out 16 byte aligned segments from the near heap, the
 * far heap, EMS and XMS, moves blocks to compact memory (MM_SortMem) and
 * purges purgable blocks when it runs out.  Here every block is a malloc'd
 * buffer that stays where it is; nothing is ever purged (there is plenty of
 * memory), so purge levels and locks are recorded but have no effect.
 * Same interface as ID_MM.H.
 */

#include "ID_HEADS.H"

mminfotype	mminfo;
memptr		bufferseg;
boolean		mmerror;

void		(* beforesort) (void);
void		(* aftersort) (void);

static boolean	mmstarted;
static boolean	bombonerror = true;

void MM_Startup (void)
{
	if (mmstarted)
		MM_Shutdown ();
	mmstarted = true;
	bombonerror = true;

	// what a well equipped 1992 PC reported (WL_MAIN.C:InitGame wants >= 235000)
	mminfo.nearheap = 0x10000;
	mminfo.farheap = 0x80000;
	mminfo.EMSmem = 0;
	mminfo.XMSmem = 0;
	mminfo.mainmem = mminfo.nearheap + mminfo.farheap;

	MM_GetPtr (&bufferseg,BUFFERSIZE);
}

void MM_Shutdown (void)
{
	if (!mmstarted)
		return;
	mmstarted = false;
}

void MM_MapEMS (void)
{
}

void MM_GetPtr (memptr *baseptr,unsigned long size)
{
	mmerror = false;
	*baseptr = calloc (1,size ? size : 1);
	if (!*baseptr)
	{
		if (bombonerror)
			Quit ("MM_GetPtr: Out of memory!");
		mmerror = true;
	}
}

void MM_FreePtr (memptr *baseptr)
{
	free (*baseptr);
	*baseptr = NULL;
}

void MM_SetPurge (memptr *baseptr, int purge)
{
	(void)baseptr;
	(void)purge;
}

void MM_SetLock (memptr *baseptr, boolean locked)
{
	(void)baseptr;
	(void)locked;
}

void MM_SortMem (void)
{
	// nothing moves; the hooks run as they did around a sort
	if (beforesort)
		beforesort();
	if (aftersort)
		aftersort();
}

void MM_ShowMemory (void)
{
}

void MM_DumpData (void)
{
}

long MM_UnusedMemory (void)
{
	return mminfo.mainmem;
}

long MM_TotalFree (void)
{
	return mminfo.mainmem;
}

void MM_BombOnError (boolean bomb)
{
	bombonerror = bomb;
}

void MML_UseSpace (unsigned segstart, unsigned seglength)
{
	(void)segstart;
	(void)seglength;
}

/*
 * id_pm.c -- SDL port: replaces ID_PM.C (page manager).
 *
 * id's manager keeps the 4 KB pages of VSWAP.WL6 (walls, sprites, digitized
 * sounds) in main memory, EMS or XMS and swaps them by least recent use.
 * Here every page is loaded into its own buffer the first time it is asked
 * for (PM_GetPage) or by PM_Preload, and stays loaded: main memory never runs
 * out, so the EMS/XMS and thrashing logic has nothing to do.  The page list
 * (PMPages), the frame counter and the interface are those of ID_PM.H.
 */

#include "ID_HEADS.H"
#include "agent.h"

boolean			XMSPresent,EMSPresent;
word			XMSPagesAvail,EMSPagesAvail;

char			PageFileName[13] = {"VSWAP."};
int				PageFile = -1;
word			ChunksInFile;
word			PMSpriteStart,PMSoundStart;

boolean			PMStarted;
word			MainPagesUsed,PMNumBlocks;
long			PMFrameCount;
PageListStruct	far *PMPages;

static	memptr	*PMBuffers;

static void PML_ReadFromFile (byte *buf,long offset,word length)
{
	if (!buf)
		Quit("PML_ReadFromFile: Null pointer");
	if (!offset)
		Quit("PML_ReadFromFile: Zero offset");
	if (lseek(PageFile,offset,SEEK_SET) != offset)
		Quit("PML_ReadFromFile: Seek failed");
	if (!CA_FarRead(PageFile,buf,length))
		Quit("PML_ReadFromFile: Read failed");
}

static void PML_OpenPageFile (void)
{
	int				i;
	long			size;
	longword		*offsetptr;
	word			*lengthptr;
	PageListStruct	*page;
	word			header[3];

	PageFile = open(PageFileName,O_RDONLY + O_BINARY);
	if (PageFile == -1)
		Quit("PML_OpenPageFile: Unable to open page file");

	// Read in header variables
	read(PageFile,header,sizeof(header));
	ChunksInFile = header[0];
	PMSpriteStart = header[1];
	PMSoundStart = header[2];

	// Allocate and clear the page list
	PMNumBlocks = ChunksInFile;
	PMPages = calloc(PMNumBlocks,sizeof(PageListStruct));
	PMBuffers = calloc(PMNumBlocks,sizeof(memptr));

	// Read in the chunk offsets
	size = sizeof(longword) * ChunksInFile;
	offsetptr = malloc(size);
	if (!CA_FarRead(PageFile,(byte *)offsetptr,size))
		Quit("PML_OpenPageFile: Offset read failed");
	for (i = 0,page = PMPages;i < ChunksInFile;i++,page++)
		page->offset = offsetptr[i];
	free(offsetptr);

	// Read in the chunk lengths
	size = sizeof(word) * ChunksInFile;
	lengthptr = malloc(size);
	if (!CA_FarRead(PageFile,(byte *)lengthptr,size))
		Quit("PML_OpenPageFile: Length read failed");
	for (i = 0,page = PMPages;i < ChunksInFile;i++,page++)
		page->length = lengthptr[i];
	free(lengthptr);
}

void PM_SetMainMemPurge (int level)
{
	(void)level;
}

void PM_CheckMainMem (void)
{
}

memptr PM_GetPageAddress (int pagenum)
{
	return PMBuffers[pagenum];
}

memptr PM_GetPage (int pagenum)
{
	PageListStruct	*page;

	if (pagenum >= ChunksInFile)
		Quit("PM_GetPage: Invalid page request");

	page = &PMPages[pagenum];
	if (!PMBuffers[pagenum])
	{
		if (!page->offset)	// JDC: sparse page
			Quit ("Tried to load a sparse page!");
		PMBuffers[pagenum] = calloc(1,PMPageSize > page->length ? PMPageSize : page->length);
		PML_ReadFromFile(PMBuffers[pagenum],page->offset,page->length);
		page->mainPage = MainPagesUsed++;
	}
	page->lastHit = PMFrameCount;
	return PMBuffers[pagenum];
}

void PM_SetPageLock (int pagenum,PMLockType lock)
{
	if (pagenum < PMSoundStart)
		Quit("PM_SetPageLock: Locking/unlocking non-sound page");

	PMPages[pagenum].locked = lock;
}

void PM_Preload (boolean (*update)(word current,word total))
{
	int		i;
	word	current,total;

	total = 0;
	for (i = 0;i < ChunksInFile;i++)
		if (PMPages[i].offset && !PMBuffers[i])
			total++;

	if (!total)
		return;

	current = 0;
	for (i = 0;i < ChunksInFile;i++)
	{
		if (!PMPages[i].offset || PMBuffers[i])
			continue;
		PM_GetPage(i);
		current++;
		update(current,total);
	}

	update(total,total);
}

void PM_NextFrame (void)
{
	int	i;

	// Frame count overrun - kill the LRU hit entries & reset frame count
	if (++PMFrameCount >= MAXLONG - 4)
	{
		for (i = 0;i < PMNumBlocks;i++)
			PMPages[i].lastHit = 0;
		PMFrameCount = 0;
	}

	// SDL port: ThreeDRefresh calls this once per frame it shows; the agent
	// tooling hooks in here (sdl/agent.c)
	Agent_Frame ();
}

void PM_Reset (void)
{
	int				i;
	PageListStruct	*page;

	XMSPagesAvail = EMSPagesAvail = 0;
	for (i = 0,page = PMPages;i < PMNumBlocks;i++,page++)
	{
		page->mainPage = PMBuffers[i] ? page->mainPage : -1;
		page->emsPage = -1;
		page->xmsPage = -1;
		page->locked = false;
	}
}

void PM_Startup (void)
{
	if (PMStarted)
		return;

	PML_OpenPageFile();
	PM_Reset();
	PMStarted = true;
}

void PM_Shutdown (void)
{
	if (!PMStarted)
		return;

	close(PageFile);
	PMStarted = false;
}

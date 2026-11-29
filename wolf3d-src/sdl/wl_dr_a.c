/*
 * wl_dr_a.c -- SDL port: C translation of WL_DR_A.ASM, the ray caster.
 *
 * AsmRefresh traces one ray per view column through the tile map and calls
 * the Hit* routines in WL_DRAW.C when it hits a wall, a door or a pushwall.
 * The translation keeps the assembly's arithmetic: 32 bit intercepts whose
 * high words are the tile coordinates (16 bit registers), signed magnitude
 * partial-step multiplies, the half step door test, the 6 bit pushwall
 * multiply, and which globals are stored (and which are left stale) before
 * each Hit* call.  The self-modified jle/jge (horizop/vertop) are flags.
 *
 * One deviation: tile map indexes are masked to the 64x64 map.  A ray that
 * leaves the map (noclip outside the walls) read whatever followed tilemap
 * in the data segment; here it wraps around inside the map.
 */

#include "WL_DEF.H"

#define DEG90		900
#define DEG180		1800
#define DEG270		2700
#define DEG360		3600

extern	int			midangle;
extern	unsigned	xpartialup,xpartialdown,ypartialup,ypartialdown;
extern	unsigned	tilehit,pixx;
extern	int			xtile,ytile,xtilestep,ytilestep;
extern	long		xintercept,yintercept,xstep,ystep;
extern	int			focaltx,focalty;

void HitHorizWall (void);
void HitVertWall (void);
void HitHorizDoor (void);
void HitVertDoor (void);
void HitHorizPWall (void);
void HitVertPWall (void);

/*
-------------------
=
= xpartialbyystep / ypartialbyxstep
=
= multiplies long step (possibly negative) by word partial:
= sign(step) * ((|step| * partial) >> 16), 32 bit result
=
-------------------
*/

static int32_t PartialByStep (int32_t step, uint16_t partial)
{
	uint32_t	m,r;

	m = (step < 0) ? 0u - (uint32_t)step : (uint32_t)step;
	r = (uint32_t)(((uint64_t)m * partial) >> 16);
	return (step < 0) ? (int32_t)(0u - r) : (int32_t)r;
}

#define HIGH(v)		((int16_t)((uint32_t)(v) >> 16))
#define LOW(v)		((uint16_t)(v))
#define MAKE(h,l)	((int32_t)(((uint32_t)(uint16_t)(h) << 16) | (uint16_t)(l)))
#define SPOT(t,i)	((uint16_t)(((t) << 6) + (i)) & (MAPSIZE*MAPSIZE-1))

/* pushwall: (step * pwallpos) mod 2^32, arithmetic shift right 6 */
static int32_t PWallStep (int32_t step)
{
	uint32_t prod = (uint32_t)step * (uint16_t)pwallpos;
	return (int32_t)prod >> 6;
}

void AsmRefresh (void)
{
	int			angle;
	uint16_t	xpartial,ypartial;
	int			horizge,vertge;		// horizop / vertop: 1 = jge, 0 = jle
	int16_t		bx,cx,dx,bp;		// xtile, xintercept high, yintercept high, ytile
	uint16_t	si,di;				// xspot, yspot
	int32_t		xint,yint;			// full intercepts (low words live in memory)
	int32_t		sum;
	byte		*map = &tilemap[0][0];
	byte		*vis = &spotvis[0][0];
	byte		al;
	unsigned	door;

	pixx = 0;

pixxloop:
	angle = midangle + pixelangle[pixx];	// center of view area + delta for this pixel
	if (angle < 0)
		angle += FINEANGLES;				// -90 is the same as 270
	else if (angle >= DEG360)
		angle -= FINEANGLES;				// -449 is the same as 89

	if (angle < DEG90)
	{
	// 0-89 degree arc
		xtilestep = 1;
		ytilestep = -1;
		horizge = 1;
		vertge = 0;
		xstep = finetangent[DEG90-1-angle];
		ystep = -finetangent[angle];
		xpartial = xpartialup;
		ypartial = ypartialdown;
	}
	else if (angle < DEG180)
	{
	// 90-179 degree arc
		xtilestep = -1;
		ytilestep = -1;
		horizge = 0;
		vertge = 0;
		xstep = -finetangent[angle-DEG90];
		ystep = -finetangent[DEG180-1-angle];
		xpartial = xpartialdown;
		ypartial = ypartialdown;
	}
	else if (angle < DEG270)
	{
	// 180-269 degree arc
		xtilestep = -1;
		ytilestep = 1;
		horizge = 0;
		vertge = 1;
		xstep = -finetangent[DEG270-1-angle];
		ystep = finetangent[angle-DEG180];
		xpartial = xpartialdown;
		ypartial = ypartialup;
	}
	else
	{
	// 270-359 degree arc
		xtilestep = 1;
		ytilestep = 1;
		horizge = 1;
		vertge = 1;
		xstep = finetangent[angle-DEG270];
		ystep = finetangent[DEG360-1-angle];
		xpartial = xpartialup;
		ypartial = ypartialup;
	}

//
// initialise variables for intersection testing
//
	yint = PartialByStep(ystep,xpartial) + viewy;
	yintercept = yint;
	bx = focaltx + xtilestep;
	xtile = bx;								// xtile = focaltx+xtilestep
	dx = HIGH(yint);
	si = SPOT(bx,dx);						// xspot = (xtile<<6) + yinttile

	xint = PartialByStep(xstep,ypartial) + viewx;
	xintercept = xint;
	cx = HIGH(xint);

	bp = focalty + ytilestep;				// ytile = focalty+ytilestep
	di = SPOT(cx,bp);						// yspot = (xinttile<<6) + ytile

//
// trace along this angle until we hit a wall
//
vertcheck:
	if (vertge ? (dx >= bp) : (dx <= bp))
		goto horizentry;
vertentry:
	if (map[si])
		goto hitvert;
passvert:
	vis[si] = 1;
	bx += xtilestep;						// xtile+=xtilestep
	yint += ystep;							// yintercept += ystep
	yintercept = MAKE(HIGH(yintercept),LOW(yint));	// only the low word is stored
	dx = HIGH(yint);
	si = SPOT(bx,dx);						// xspot = (xtile<<6)+yinttile
	goto vertcheck;

hitvert:
	al = map[si];
	tilehit = (tilehit & 0xff00) | al;
	if (al & 0x80)
		goto vertdoor;
	xintercept = MAKE(bx,0);
	xtile = bx;
	yintercept = MAKE(dx,LOW(yintercept));
	ytile = dx;
	HitVertWall ();
	goto nextpix;

horizcheck:
	if (horizge ? (cx >= bx) : (cx <= bx))
		goto vertentry;
horizentry:
	if (map[di])
		goto hithoriz;
passhoriz:
	vis[di] = 1;
	bp += ytilestep;						// ytile+=ytilestep
	xint += xstep;							// xintercept += xstep
	xintercept = MAKE(HIGH(xintercept),LOW(xint));
	cx = HIGH(xint);
	di = SPOT(cx,bp);						// yspot = (xinttile<<6)+ytile
	goto horizcheck;

hithoriz:
	al = map[di];
	tilehit = (tilehit & 0xff00) | al;
	if (al & 0x80)
		goto horizdoor;
	xintercept = MAKE(cx,LOW(xintercept));
	xtile = cx;
	yintercept = MAKE(bp,0);
	ytile = bp;
	HitHorizWall ();
	goto nextpix;

//
// next pixel over
//
nextpix:
	pixx++;
	if ((int)pixx >= viewwidth)
		return;
	goto pixxloop;

//
// hit a special horizontal wall, so find which coordinate a door would be
// intersected at, and check to see if the door is open past that point
//
horizdoor:
	xtile = bx;								// save off live register variables
	yintercept = MAKE(dx,LOW(yintercept));

	if (al & 0x40)							// both high bits set == pushable wall
		goto horizpushwall;

	door = al & 0x7f;						// strip high bit
	sum = (xstep >> 1) + MAKE(cx,LOW(xintercept));	// half a step gets to door position
	if (HIGH(sum) != cx)					// is it still in the same tile?
	{
continuehoriz:
		// midpoint is outside tile, so it hit the side of the wall before a door
		bx = xtile;							// reload register variables
		dx = HIGH(yintercept);
		goto passhoriz;						// continue tracing
	}
	// the trace hit the door plane at pixel position AX, see if the door is
	// closed that much
	if (LOW(sum) < (uint16_t)doorposition[door])	// position of leading edge of door
		goto continuehoriz;
	// draw the door
	xintercept = MAKE(cx,LOW(sum));			// save pixel intercept position
	yintercept = MAKE(bp,0x8000);			// intercept in middle of tile
	HitHorizDoor ();
	goto nextpix;

//
// hit a sliding horizontal wall
//
horizpushwall:
	sum = PWallStep(xstep) + MAKE(cx,LOW(xintercept));	// add partial step to current intercept
	if (HIGH(sum) != cx)					// is it still in the same tile?
		goto continuehoriz;					// no, it hit the side
	// draw the pushable wall at the new height
	xintercept = sum;						// save pixel intercept position
	yintercept = MAKE(bp,0);
	HitHorizPWall ();
	goto nextpix;

//
// hit a special vertical wall, so find which coordinate a door would be
// intersected at, and check to see if the door is open past that point
//
vertdoor:
	xtile = bx;								// save off live register variables
	yintercept = MAKE(dx,LOW(yintercept));

	if (al & 0x40)							// both high bits set == pushable wall
		goto vertpushwall;

	door = al & 0x7f;						// strip high bit
	sum = (ystep >> 1) + yintercept;		// half a step gets to door position
	if (HIGH(yintercept) != HIGH(sum))		// is it still in the same tile?
	{
continuevert:
		// midpoint is outside tile, so it hit the side of the wall before a door
		bx = xtile;							// reload register variables
		dx = HIGH(yintercept);
		goto passvert;						// continue tracing
	}
	// the trace hit the door plane at pixel position AX, see if the door is
	// closed that much
	if (LOW(sum) < (uint16_t)doorposition[door])	// position of leading edge of door
		goto continuevert;
	// draw the door
	yintercept = MAKE(HIGH(yintercept),LOW(sum));	// save pixel intercept position
	xintercept = MAKE(xtile,0x8000);		// intercept in middle of tile
	HitVertDoor ();
	goto nextpix;

//
// hit a sliding vertical wall
//
vertpushwall:
	sum = PWallStep(ystep) + yintercept;	// add partial step to current intercept
	if (HIGH(yintercept) != HIGH(sum))		// is it still in the same tile?
		goto continuevert;					// no, it hit the side
	// draw the pushable wall at the new height
	yintercept = sum;						// save pixel intercept position
	xintercept = MAKE(xtile,0);
	HitVertPWall ();
	goto nextpix;
}

/*
 * wl_asm.c -- SDL port: C translation of WL_ASM.ASM.
 *
 * CheckIs386 reported a 386 (or better) CPU, jabhack2 then patched Borland's
 * long division helper (H_LDIV.ASM) to use 32 bit instructions.  Every CPU
 * this runs on is a "386", and long division is the compiler's.
 */

int CheckIs386 (void)
{
	return 1;
}

void jabhack2 (void)
{
}

/*
 * agent.h -- SDL port: automation hooks (agent.c).  Debug aids, not original.
 */
#ifndef WOLF_SDL_AGENT_H
#define WOLF_SDL_AGENT_H

int		Agent_Option(int argc, char **argv, int i);	// consumes a --agent-... option; returns args used
void	Agent_Startup(void);			// game thread, before id_main
void	Agent_Frame(void);				// game thread, once per 3-D frame shown (PM_NextFrame)
int		Agent_RndSeed(void);			// --seed, or -1
int		Agent_Active(void);

#endif

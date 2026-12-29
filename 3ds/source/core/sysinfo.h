/* What the app knows about a system by the server's own folder name: who made it, when, and whether a New 3DS runs
   its games well (the Console view shows only those unless asked for all). Names are the ones in frontend/common/systems.js. */
#ifndef RM_SYSINFO_H
#define RM_SYSINFO_H

typedef enum { FAM_OTHER, FAM_NINTENDO, FAM_SEGA, FAM_SONY, FAM_ATARI, FAM_NEC, FAM_SNK, FAM_COMPUTER, FAM_ARCADE } SysFamily;

typedef struct {
    const char *maker;     /* "" when not known */
    int year;              /* 0 when not known */
    SysFamily family;
    int runs_well;         /* on a New 3DS: natively, or by a good emulator */
} SysInfo;

/* Never NULL: an unknown system gets an "other" entry that isn't run-well. Case doesn't matter. */
const SysInfo *sysinfo_for(const char *folder);

#endif

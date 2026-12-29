/* Putting a downloaded build in place: a .cia through the console's title installer, a .3dsx over the file the app was started from. */
#ifndef RM_UPDATE_3DS_H
#define RM_UPDATE_3DS_H
#include <stddef.h>

/* 1 when running as an installed title (HOME menu), 0 when started from the Homebrew Launcher. */
int update_running_as_title(void);

/* Both return 0 on success; on failure `err` says why and the app on the card is as it was. */
int update_install_cia(const char *file, char *err, size_t err_size);
int update_install_3dsx(const char *file, const char *self_path, char *err, size_t err_size);

/* After a .3dsx update: start the new file. Returns 0 if a restart is lined up (quit the app to take it). */
int update_restart_self(void);

#endif

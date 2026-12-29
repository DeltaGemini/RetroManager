#include "update_3ds.h"

#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int update_running_as_title(void) { return !envIsHomebrew(); }

static void say(char *err, size_t n, const char *what, Result rc) {
    if (rc) snprintf(err, n, "%s (0x%08lX)", what, (unsigned long)rc);
    else snprintf(err, n, "%s", what);
}

int update_install_cia(const char *file, char *err, size_t err_size) {
    FILE *in = fopen(file, "rb");
    if (!in) { say(err, err_size, "Can't read the download", 0); return -1; }
    fseek(in, 0, SEEK_END);
    u64 size = (u64)ftell(in);
    fseek(in, 0, SEEK_SET);

    Result rc = amInit();
    if (R_FAILED(rc)) { fclose(in); say(err, err_size, "The title installer isn't available", rc); return -1; }
    Handle cia;
    rc = AM_StartCiaInstall(MEDIATYPE_SD, &cia);
    if (R_FAILED(rc)) { fclose(in); amExit(); say(err, err_size, "The installer wouldn't start", rc); return -1; }

    u8 *buf = malloc(128 * 1024);
    u64 done = 0;
    int ok = buf != NULL;
    while (ok && done < size) {
        size_t n = fread(buf, 1, 128 * 1024, in);
        if (!n) { ok = 0; say(err, err_size, "Couldn't read the download", 0); break; }
        u32 written = 0;
        rc = FSFILE_Write(cia, &written, done, buf, (u32)n, 0);
        if (R_FAILED(rc) || written != n) { ok = 0; say(err, err_size, "The installer refused the data", rc); break; }
        done += n;
    }
    free(buf);
    fclose(in);
    if (ok) {
        rc = AM_FinishCiaInstall(cia);   /* the old version stays until this succeeds */
        if (R_FAILED(rc)) { ok = 0; say(err, err_size, "The installer didn't accept it", rc); }
    } else {
        AM_CancelCIAInstall(cia);
        if (!err[0]) say(err, err_size, "Out of memory", 0);
    }
    amExit();
    return ok ? 0 : -1;
}

int update_install_3dsx(const char *file, const char *self_path, char *err, size_t err_size) {
    if (strncmp(self_path, "sdmc:/", 6) || strlen(self_path) > 200) { say(err, err_size, "This copy wasn't started from the SD card, so it can't replace itself", 0); return -1; }
    char fresh[260], old[260];
    snprintf(fresh, sizeof fresh, "%s.new", self_path);
    snprintf(old, sizeof old, "%s.old", self_path);
    FILE *in = fopen(file, "rb"), *out = in ? fopen(fresh, "wb") : NULL;
    if (!in || !out) { if (in) fclose(in); say(err, err_size, "Can't write next to the app", 0); return -1; }
    char buf[8192];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) if (fwrite(buf, 1, n, out) != n) { ok = 0; break; }
    fclose(in);
    if (fclose(out)) ok = 0;
    if (!ok) { remove(fresh); say(err, err_size, "The SD card is full or can't be written", 0); return -1; }
    remove(old);
    if (rename(self_path, old)) { remove(fresh); say(err, err_size, "Can't move the old app aside", 0); return -1; }
    if (rename(fresh, self_path)) {
        rename(old, self_path);   /* put the old one back */
        remove(fresh);
        say(err, err_size, "Can't put the new app in place; the old one is back", 0);
        return -1;
    }
    return 0;   /* the old file stays beside it as .old, a way back */
}

int update_restart_self(void) {
    if (!envIsHomebrew()) return -1;
    aptSetChainloaderToSelf();
    return 0;
}

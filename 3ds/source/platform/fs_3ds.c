#include <3ds.h>

#include "fs.h"

long long fs_free_space(const char *path) {
    (void)path;   /* the app only ever writes to the SD card */
    FS_ArchiveResource res;
    if (R_FAILED(FSUSER_GetSdmcArchiveResource(&res))) return -1;
    return (long long)res.freeClusters * (long long)res.clusterSize;
}

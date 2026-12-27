#include <sys/statvfs.h>

#include "fs.h"

long long fs_free_space(const char *path) {
    struct statvfs s;
    if (statvfs(path, &s)) return -1;
    return (long long)s.f_bavail * (long long)s.f_frsize;
}

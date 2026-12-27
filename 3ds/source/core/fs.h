/* What fetching needs from the file system that plain C doesn't give. platform/fs_3ds.c and the tests supply it. */
#ifndef RM_FS_H
#define RM_FS_H

/* Bytes free on the card (the volume holding `path`), or -1 if unknown. */
long long fs_free_space(const char *path);

#endif

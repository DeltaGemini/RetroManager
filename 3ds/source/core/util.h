#ifndef RM_UTIL_H
#define RM_UTIL_H
#include <stddef.h>

/* Percent-encode every byte of `in` except unreserved characters (and '/' when keep_slash). Returns bytes written (excluding NUL), or -1 if out is too small. */
int url_encode(char *out, size_t out_size, const char *in, int keep_slash);

/* Is this a relative path a server may give us to write under a folder? No "..", no leading '/', no ':' or '\\', no dot-files. */
int path_is_safe(const char *rel);

/* Make "http://host:port" out of what a person typed ("192.168.1.10", "host:5000/", "http://host"): adds http://, adds :5000 when no port is typed, trims slashes. 0 if nothing usable. */
int normalise_server(char *out, size_t out_size, const char *typed);

/* snprintf-style append that never overruns; returns the new length. */
size_t str_cat(char *dst, size_t dst_size, const char *src);

/* Copy at most dst_size-1 bytes and always terminate. */
void str_copy(char *dst, size_t dst_size, const char *src);

/* Human sizes: "1.5 MB". */
void format_size(char *out, size_t out_size, long long bytes);

/* Case-insensitive substring test; empty needle matches. */
int contains_nocase(const char *hay, const char *needle);

/* Case-insensitive compare, for sorting names. */
int compare_nocase(const char *a, const char *b);

/* The folder holding `path` ("sdmc:/roms/nds" -> "sdmc:/roms", "sdmc:/roms" -> "sdmc:/"; the root stays itself). */
void path_parent(char *out, size_t out_size, const char *path);

/* dir + "/" + name, without doubling a slash ("sdmc:/" + "roms" -> "sdmc:/roms"). */
void path_join(char *out, size_t out_size, const char *dir, const char *name);

/* A GPU texture is stored in 8x8 tiles, each in Z order, tiles left to right and then down from memory row 0. This is where texel
   (x, memory row) goes, in texels, for a texture `tw` wide (a multiple of 8). */
size_t tex_tile_offset(unsigned tw, unsigned x, unsigned mem_row);

/* The memory row a picture's row y is written to. The GPU samples v = 1 at memory row 0 (the way tex3ds/citro2d textures are
   made), so a picture drawn with subtexture top = 1, bottom = 1 - h/th has its first row in memory row 0. */
unsigned tex_memory_row(unsigned y, unsigned th);

#endif

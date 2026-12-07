#pragma once
/*
 * zipx.h - read one file out of a .zip held in memory (v1.2.6)
 * Stored (0) and deflate (8) entries; uses zlib for deflate.
 */

/* Find the first entry whose name ends with `suffix` (case-insensitive,
 * e.g. "vitacheat.skprx" or "font/font.dat") and unpack it into a new heap
 * buffer. Returns the buffer (free() it) and its size in *out_len, or NULL. */
char *zipx_get(const char *zip, int zip_len, const char *suffix, int *out_len);

/* Call fn for every file in the zip (folders are skipped), with its name
 * and unpacked contents. fn returns 0 to go on, anything else to stop
 * (that value is returned). Returns 0 when all were visited, -1 for a
 * broken zip or a file that could not be unpacked. */
typedef int (*zipx_fn)(const char *name, const char *data, int len, void *ctx);
int zipx_foreach(const char *zip, int zip_len, zipx_fn fn, void *ctx);

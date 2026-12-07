/*
 * zipx.c - read one file out of a .zip held in memory (v1.2.6). See zipx.h.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <zlib.h>
#include "zipx.h"

static uint32_t rd16(const unsigned char *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const unsigned char *p) {
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

char *zipx_get(const char *zip, int zip_len, const char *suffix, int *out_len) {
    const unsigned char *z = (const unsigned char *)zip;
    if (!zip || zip_len < 22) return NULL;

    /* end of central directory: last "PK\5\6" within the final 64 KB */
    int eocd = -1;
    int stop = zip_len - 22 - 65535;
    if (stop < 0) stop = 0;
    for (int i = zip_len - 22; i >= stop; i--)
        if (z[i] == 'P' && z[i + 1] == 'K' && z[i + 2] == 5 && z[i + 3] == 6) { eocd = i; break; }
    if (eocd < 0) return NULL;

    uint32_t count = rd16(z + eocd + 10);
    uint32_t cd    = rd32(z + eocd + 16);
    int slen = (int)strlen(suffix);

    for (uint32_t k = 0; k < count; k++) {
        if (cd + 46 > (uint32_t)zip_len || rd32(z + cd) != 0x02014b50) return NULL;
        uint32_t method = rd16(z + cd + 10);
        uint32_t csize  = rd32(z + cd + 20);
        uint32_t usize  = rd32(z + cd + 24);
        uint32_t nlen   = rd16(z + cd + 28);
        uint32_t xlen   = rd16(z + cd + 30);
        uint32_t clen   = rd16(z + cd + 32);
        uint32_t lho    = rd32(z + cd + 42);
        const char *name = (const char *)z + cd + 46;
        if (cd + 46 + nlen > (uint32_t)zip_len) return NULL;

        int match = (int)nlen >= slen &&
                    !strncasecmp(name + nlen - slen, suffix, (size_t)slen) &&
                    ((int)nlen == slen || name[nlen - slen - 1] == '/');
        if (match && usize > 0) {
            if (lho + 30 > (uint32_t)zip_len || rd32(z + lho) != 0x04034b50) return NULL;
            uint32_t data = lho + 30 + rd16(z + lho + 26) + rd16(z + lho + 28);
            if (data + csize > (uint32_t)zip_len || usize > 64u * 1024 * 1024) return NULL;
            char *out = malloc(usize + 1);
            if (!out) return NULL;
            if (method == 0) {
                if (csize != usize) { free(out); return NULL; }
                memcpy(out, z + data, usize);
            } else if (method == 8) {
                z_stream s;
                memset(&s, 0, sizeof(s));
                if (inflateInit2(&s, -MAX_WBITS) != Z_OK) { free(out); return NULL; }
                s.next_in   = (Bytef *)(z + data);
                s.avail_in  = csize;
                s.next_out  = (Bytef *)out;
                s.avail_out = usize;
                int r = inflate(&s, Z_FINISH);
                inflateEnd(&s);
                if (r != Z_STREAM_END || s.total_out != usize) { free(out); return NULL; }
            } else {
                free(out);
                return NULL;
            }
            out[usize] = '\0';
            if (out_len) *out_len = (int)usize;
            return out;
        }
        cd += 46 + nlen + xlen + clen;
    }
    return NULL;
}

/* Unpack the entry whose central directory record starts at cd. */
static char *unpack_at(const unsigned char *z, int zip_len, uint32_t cd, int *out_len) {
    uint32_t method = rd16(z + cd + 10);
    uint32_t csize  = rd32(z + cd + 20);
    uint32_t usize  = rd32(z + cd + 24);
    uint32_t lho    = rd32(z + cd + 42);
    if (lho + 30 > (uint32_t)zip_len || rd32(z + lho) != 0x04034b50) return NULL;
    uint32_t data = lho + 30 + rd16(z + lho + 26) + rd16(z + lho + 28);
    if (data + csize > (uint32_t)zip_len || usize > 64u * 1024 * 1024) return NULL;
    char *out = malloc(usize + 1);
    if (!out) return NULL;
    if (method == 0) {
        if (csize != usize) { free(out); return NULL; }
        memcpy(out, z + data, usize);
    } else if (method == 8) {
        z_stream s;
        memset(&s, 0, sizeof(s));
        if (inflateInit2(&s, -MAX_WBITS) != Z_OK) { free(out); return NULL; }
        s.next_in = (Bytef *)(z + data); s.avail_in = csize;
        s.next_out = (Bytef *)out;       s.avail_out = usize;
        int r = (usize == 0) ? Z_STREAM_END : inflate(&s, Z_FINISH);
        inflateEnd(&s);
        if (r != Z_STREAM_END || s.total_out != usize) { free(out); return NULL; }
    } else {
        free(out);
        return NULL;
    }
    out[usize] = '\0';
    *out_len = (int)usize;
    return out;
}

int zipx_foreach(const char *zip, int zip_len, zipx_fn fn, void *ctx) {
    const unsigned char *z = (const unsigned char *)zip;
    if (!zip || zip_len < 22) return -1;
    int eocd = -1;
    int stop = zip_len - 22 - 65535;
    if (stop < 0) stop = 0;
    for (int i = zip_len - 22; i >= stop; i--)
        if (z[i] == 'P' && z[i + 1] == 'K' && z[i + 2] == 5 && z[i + 3] == 6) { eocd = i; break; }
    if (eocd < 0) return -1;
    uint32_t count = rd16(z + eocd + 10);
    uint32_t cd    = rd32(z + eocd + 16);
    for (uint32_t k = 0; k < count; k++) {
        if (cd + 46 > (uint32_t)zip_len || rd32(z + cd) != 0x02014b50) return -1;
        uint32_t nlen = rd16(z + cd + 28);
        uint32_t xlen = rd16(z + cd + 30);
        uint32_t clen = rd16(z + cd + 32);
        if (cd + 46 + nlen > (uint32_t)zip_len || nlen == 0 || nlen > 255) return -1;
        char name[256];
        memcpy(name, z + cd + 46, nlen);
        name[nlen] = '\0';
        if (name[nlen - 1] != '/') {                    /* a file, not a folder */
            int len = 0;
            char *d = unpack_at(z, zip_len, cd, &len);
            if (!d) return -1;
            int r = fn(name, d, len, ctx);
            free(d);
            if (r) return r;
        }
        cd += 46 + nlen + xlen + clen;
    }
    return 0;
}

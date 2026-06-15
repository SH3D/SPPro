/*
 * This is an OpenSSL-compatible implementation of the RSA Data Security, Inc.
 * MD5 Message-Digest Algorithm (RFC 1321).
 *
 * Written by Alexander Peslyak (Solar Designer) in 2001 and placed in the
 * public domain. There are absolutely no warranties.
 *
 * See md5.c for the full notice. Trimmed to the API used by sppro.
 */
#ifndef SPPRO_MD5_H
#define SPPRO_MD5_H

#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t lo, hi;
    uint32_t a, b, c, d;
    unsigned char buffer[64];
    uint32_t block[16];
} MD5_CTX;

void MD5_Init(MD5_CTX *ctx);
void MD5_Update(MD5_CTX *ctx, const void *data, unsigned long size);
void MD5_Final(unsigned char *result, MD5_CTX *ctx);

/* Convenience one-shot: digest must point to 16 bytes. */
void sppro_md5(const void *data, size_t size, unsigned char digest[16]);

#endif /* SPPRO_MD5_H */

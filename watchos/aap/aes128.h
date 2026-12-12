/*
 * aes128.h - Portable C99 AES-128 single-block ECB encryption and decryption.
 *
 * Adapted from n7airpods (integration/aes128.h), Copyright (c) 2026 Danilo Fragoso.
 * Licensed under the MIT License; see NOTICE.md for full license text.
 */
#ifndef AAP_AES128_H
#define AAP_AES128_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Encrypt one 16-byte block with a 16-byte key (AES-128, ECB).
 * Safe when in == out. Stateless and reentrant. */
void aes128_encrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

/* Decrypt one 16-byte block with a 16-byte key (AES-128, ECB).
 * Safe when in == out. Stateless and reentrant. */
void aes128_decrypt_block(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

#ifdef __cplusplus
}
#endif

#endif /* AAP_AES128_H */

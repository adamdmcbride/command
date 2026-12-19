/* The two functions the libsodium files in use refer to outside themselves.
 * Their own files (core.c, the ChaCha20 stream) would bring in the rest of the
 * library. */
#include <stdlib.h>

void sodium_misuse(void);
int crypto_stream_chacha20_ietf(unsigned char *c, unsigned long long clen, const unsigned char *n, const unsigned char *k);

void
sodium_misuse(void)
{
    abort();
}

/* (only randombytes_buf_deterministic calls it, and nothing calls that) */
int
crypto_stream_chacha20_ietf(unsigned char *c, unsigned long long clen, const unsigned char *n, const unsigned char *k)
{
    (void) c;
    (void) clen;
    (void) n;
    (void) k;
    abort();
}

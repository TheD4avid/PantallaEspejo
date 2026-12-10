/* RSA / SHA-1 / PEM-DER para la autenticación ADB.
 * Bignum propio con multiplicación de Montgomery (sin divisiones grandes).
 */
#include "rsa.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================= SHA-1 ================= */
static uint32_t rol32(uint32_t x, int b) { return (x << b) | (x >> (32 - b)); }

void pe_sha1(const uint8_t *data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t total = ((len + 9 + 63) / 64) * 64;
    uint8_t *msg = (uint8_t *)calloc(1, total);
    if (!msg) return;
    memcpy(msg, data, len);
    msg[len] = 0x80;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) msg[total - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t off = 0; off < total; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)msg[off + 4 * i] << 24) | ((uint32_t)msg[off + 4 * i + 1] << 16)
                 | ((uint32_t)msg[off + 4 * i + 2] << 8) | (uint32_t)msg[off + 4 * i + 3];
        for (int i = 16; i < 80; i++) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d;             k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;             k = 0xCA62C1D6u; }
            uint32_t t = rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol32(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    free(msg);
    for (int i = 0; i < 5; i++) {
        out[4 * i] = (uint8_t)(h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(h[i] >> 8);
        out[4 * i + 3] = (uint8_t)h[i];
    }
}

/* ================= Bignum (limbs de 32 bits, little-endian) ================= */
#define BN_LIMBS 128 /* 4096 bits */

typedef struct {
    uint32_t d[BN_LIMBS];
    int n; /* limbs usados (sin ceros a la izquierda) */
} bn;

static void bn_zero(bn *a) { memset(a->d, 0, sizeof(a->d)); a->n = 0; }

static void bn_trim(bn *a) {
    while (a->n > 0 && a->d[a->n - 1] == 0) a->n--;
}

static int bn_from_bytes(bn *a, const uint8_t *b, size_t len) {
    bn_zero(a);
    if (len > BN_LIMBS * 4) return -1;
    a->n = (int)((len + 3) / 4);
    for (size_t i = 0; i < len; i++) {
        int limb = (int)((len - 1 - i) / 4);
        int sh = (int)((len - 1 - i) % 4) * 8;
        a->d[limb] |= (uint32_t)b[i] << sh;
    }
    bn_trim(a);
    return 0;
}

/* Escribe el número como big-endian con exactamente `len` bytes. */
static void bn_to_bytes(const bn *a, uint8_t *out, size_t len) {
    memset(out, 0, len);
    for (int limb = 0; limb < a->n; limb++) {
        for (int k = 0; k < 4; k++) {
            size_t pos = len - 1 - (size_t)limb * 4 - (size_t)k;
            if (pos >= len) break;
            out[pos] = (uint8_t)(a->d[limb] >> (8 * k));
        }
    }
}

static int bn_cmp(const bn *a, const bn *b) {
    if (a->n != b->n) return a->n > b->n ? 1 : -1;
    for (int i = a->n - 1; i >= 0; i--)
        if (a->d[i] != b->d[i]) return a->d[i] > b->d[i] ? 1 : -1;
    return 0;
}

/* a -= b (se asume a >= b). */
static void bn_sub(bn *a, const bn *b) {
    uint64_t borrow = 0;
    for (int i = 0; i < a->n; i++) {
        uint64_t bv = i < b->n ? b->d[i] : 0;
        uint64_t cur = (uint64_t)a->d[i] - bv - borrow;
        a->d[i] = (uint32_t)cur;
        borrow = (cur >> 63) & 1; /* 1 si hubo préstamo */
    }
    bn_trim(a);
}

/* c = a * b (schoolbook). c tiene hasta 2*BN_LIMBS limbs. */
static void bn_mul_raw(const uint32_t *a, int an, const uint32_t *b, int bn_,
                       uint32_t *c) {
    memset(c, 0, sizeof(uint32_t) * (an + bn_ + 1));
    for (int i = 0; i < an; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < bn_; j++) {
            uint64_t t = (uint64_t)a[i] * b[j] + c[i + j] + carry;
            c[i + j] = (uint32_t)t;
            carry = t >> 32;
        }
        c[i + bn_] = (uint32_t)carry;
    }
}

/* ================= Montgomery ================= */
typedef struct {
    bn m;          /* módulo (impar) */
    int n;         /* limbs del módulo */
    uint32_t mprime; /* -m[0]^{-1} mod 2^32 */
} mont_ctx;

/* Inversa de x mod 2^32 (Newton). */
static uint32_t inv32(uint32_t x) {
    uint32_t inv = 1;
    for (int i = 0; i < 5; i++) inv = inv * (2 - x * inv);
    return inv;
}

static void mont_setup(mont_ctx *ctx, const bn *m) {
    ctx->m = *m;
    ctx->n = m->n;
    ctx->mprime = (uint32_t)(0 - inv32(m->d[0]));
}

/* Reducción de Montgomery: T tiene 2n+2 limbs; devuelve T*R^{-1} mod m. */
static void mont_red(uint32_t *T, const mont_ctx *ctx, bn *out) {
    int n = ctx->n;
    for (int i = 0; i < n; i++) {
        uint32_t u = T[i] * ctx->mprime;
        uint64_t carry = 0;
        for (int j = 0; j < n; j++) {
            uint64_t t = (uint64_t)u * ctx->m.d[j] + T[i + j] + carry;
            T[i + j] = (uint32_t)t;
            carry = t >> 32;
        }
        uint64_t t = (uint64_t)T[i + n] + carry;
        T[i + n] = (uint32_t)t;
        int k = i + n + 1;
        while (t >> 32) {
            t = (uint64_t)T[k] + (t >> 32);
            T[k] = (uint32_t)t;
            k++;
        }
    }
    /* Resultado en T[n..2n] */
    bn_zero(out);
    out->n = n + 1;
    for (int i = 0; i <= n; i++) out->d[i] = T[n + i];
    bn_trim(out);
    if (bn_cmp(out, &ctx->m) >= 0) bn_sub(out, &ctx->m);
}

/* out = a*b*R^{-1} mod m (a, b < m). */
static void mont_mul(const bn *a, const bn *b, const mont_ctx *ctx, bn *out) {
    uint32_t T[2 * BN_LIMBS + 2];
    memset(T, 0, sizeof(T));
    bn_mul_raw(a->d, a->n, b->d, b->n, T);
    mont_red(T, ctx, out);
}

/* (x * 2^k) mod m, con x < m: duplicar y restar (2x < 2m, basta una resta). */
static void bn_lshift_mod(const bn *x, int k, const bn *m, bn *out) {
    bn r = *x;
    for (int i = 0; i < k; i++) {
        uint32_t carry = 0;
        for (int j = 0; j < r.n; j++) {
            uint64_t t = ((uint64_t)r.d[j] << 1) | carry;
            r.d[j] = (uint32_t)t;
            carry = (uint32_t)(t >> 32);
        }
        if (carry) {
            r.d[r.n] = carry;
            r.n++;
        }
        if (bn_cmp(&r, m) >= 0) bn_sub(&r, m);
    }
    *out = r;
}

/* out = base^exp mod m. */
static void bn_modexp(const bn *base, const bn *exp, const bn *mod, bn *out) {
    mont_ctx ctx;
    mont_setup(&ctx, mod);
    int n = ctx.n;

    /* R mod m = 2^(32n) mod m (por duplicación con resta). */
    bn one;
    bn_zero(&one);
    one.d[0] = 1;
    one.n = 1;
    bn r;
    bn_lshift_mod(&one, 32 * n, mod, &r);

    /* base en forma Montgomery: base*R mod m. */
    bn base_m;
    bn_lshift_mod(base, 32 * n, mod, &base_m);

    /* resultado = 1 en forma Montgomery (= R). */
    bn res = r;

    int bits = 0;
    for (int i = exp->n - 1; i >= 0; i--)
        for (int k = 31; k >= 0; k--)
            if ((exp->d[i] >> k) & 1) { bits = i * 32 + k + 1; goto found; }
found:
    for (int i = bits - 1; i >= 0; i--) {
        bn tmp;
        mont_mul(&res, &res, &ctx, &tmp);
        res = tmp;
        int limb = i / 32, bit = i % 32;
        if ((exp->d[limb] >> bit) & 1) {
            mont_mul(&res, &base_m, &ctx, &tmp);
            res = tmp;
        }
    }
    /* Salir de Montgomery: mont_red(res) */
    uint32_t T[2 * BN_LIMBS + 2];
    memset(T, 0, sizeof(T));
    for (int i = 0; i < res.n; i++) T[i] = res.d[i];
    mont_red(T, &ctx, out);
}

/* ================= Base64 ================= */
static int b64val(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static uint8_t *pem_to_der(const char *pem, size_t *der_len) {
    const char *start = strstr(pem, "-----BEGIN");
    if (!start) return NULL;
    start = strchr(start, '\n');
    if (!start) return NULL;
    start++;
    const char *end = strstr(start, "-----END");
    if (!end) return NULL;
    size_t cap = (size_t)(end - start);
    uint8_t *der = (uint8_t *)malloc(cap);
    size_t n = 0;
    int acc = 0, nbits = 0;
    for (const char *p = start; p < end; p++) {
        int v = b64val((unsigned char)*p);
        if (v < 0) continue;
        acc = (acc << 6) | v;
        nbits += 6;
        if (nbits >= 8) {
            nbits -= 8;
            der[n++] = (uint8_t)(acc >> nbits);
        }
    }
    *der_len = n;
    return der;
}

/* ================= DER ================= */
static int der_tlv(const uint8_t **p, const uint8_t *end,
                   uint8_t *tag, const uint8_t **val, size_t *vlen) {
    if (*p >= end) return -1;
    *tag = **p;
    (*p)++;
    if (*p >= end) return -1;
    size_t len = **p;
    (*p)++;
    if (len & 0x80) {
        int nbytes = (int)(len & 0x7F);
        if (nbytes < 1 || nbytes > 4 || *p + nbytes > end) return -1;
        len = 0;
        for (int i = 0; i < nbytes; i++) len = (len << 8) | **p, (*p)++;
    }
    if (*p + len > end) return -1;
    *val = *p;
    *vlen = len;
    *p += len;
    return 0;
}

/* Lee un INTEGER DER; salta el 0x00 inicial si lo hay. */
static int der_int(const uint8_t **p, const uint8_t *end,
                   const uint8_t **val, size_t *vlen) {
    uint8_t tag;
    if (der_tlv(p, end, &tag, val, vlen) != 0 || tag != 0x02) return -1;
    while (*vlen > 0 && **val == 0x00) { (*val)++; (*vlen)--; }
    return 0;
}

/* ================= Firma PKCS#1 v1.5 (SHA-1) ================= */
static const uint8_t SHA1_DER_PREFIX[] = {
    0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e,
    0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14
};

int pe_rsa_sign_file(const char *pem_path, const uint8_t token[20],
                     uint8_t *sig, size_t *sig_len) {
    FILE *f = fopen(pem_path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsize <= 0 || fsize > 65536) { fclose(f); return -1; }
    char *pem = (char *)malloc((size_t)fsize + 1);
    if (fread(pem, 1, (size_t)fsize, f) != (size_t)fsize) { fclose(f); free(pem); return -1; }
    fclose(f);
    pem[fsize] = 0;

    size_t der_len = 0;
    uint8_t *der = pem_to_der(pem, &der_len);
    free(pem);
    if (!der) return -1;

    /* PKCS#8: SEQUENCE { INTEGER, SEQUENCE, OCTET STRING } */
    const uint8_t *p = der, *end = der + der_len;
    uint8_t tag;
    const uint8_t *val;
    size_t vlen;
    if (der_tlv(&p, end, &tag, &val, &vlen) != 0 || tag != 0x30) { free(der); return -1; }
    const uint8_t *seq = val, *seq_end = val + vlen;
    const uint8_t *tmp;
    size_t tlen;
    if (der_int(&seq, seq_end, &tmp, &tlen) != 0) { free(der); return -1; } /* version */
    if (der_tlv(&seq, seq_end, &tag, &tmp, &tlen) != 0 || tag != 0x30) { free(der); return -1; } /* alg */
    if (der_tlv(&seq, seq_end, &tag, &val, &vlen) != 0 || tag != 0x04) { free(der); return -1; } /* octet string */

    /* RSAPrivateKey: SEQUENCE { INTEGER, n, e, d, ... } */
    p = val; end = val + vlen;
    if (der_tlv(&p, end, &tag, &val, &vlen) != 0 || tag != 0x30) { free(der); return -1; }
    seq = val; seq_end = val + vlen;
    if (der_int(&seq, seq_end, &tmp, &tlen) != 0) { free(der); return -1; } /* version */
    const uint8_t *n_b, *d_b;
    size_t n_len, d_len;
    if (der_int(&seq, seq_end, &n_b, &n_len) != 0) { free(der); return -1; }
    if (der_int(&seq, seq_end, &tmp, &tlen) != 0) { free(der); return -1; } /* e */
    if (der_int(&seq, seq_end, &d_b, &d_len) != 0) { free(der); return -1; }

    bn n, d;
    if (bn_from_bytes(&n, n_b, n_len) != 0) { free(der); return -1; }
    if (bn_from_bytes(&d, d_b, d_len) != 0) { free(der); return -1; }
    free(der); /* n_b/d_b ya están copiados en n y d */

    size_t k = (size_t)((n.n * 32 + 7) / 8); /* tamaño del módulo en bytes */
    if (k < 35 + 11) return -1;

    /* EM = 0x00 0x01 FF... 0x00 || DigestInfo || H(token) */
    uint8_t hash[20];
    pe_sha1(token, 20, hash);
    uint8_t *em = (uint8_t *)calloc(1, k);
    em[0] = 0x00;
    em[1] = 0x01;
    size_t ps = k - sizeof(SHA1_DER_PREFIX) - 20 - 3;
    memset(em + 2, 0xFF, ps);
    size_t pos = 2 + ps;
    em[pos++] = 0x00;
    memcpy(em + pos, SHA1_DER_PREFIX, sizeof(SHA1_DER_PREFIX));
    pos += sizeof(SHA1_DER_PREFIX);
    memcpy(em + pos, hash, 20);

    bn m, s;
    if (bn_from_bytes(&m, em, k) != 0) { free(em); return -1; }
    free(em);
    bn_modexp(&m, &d, &n, &s);
    bn_to_bytes(&s, sig, k);
    *sig_len = k;
    return 0;
}

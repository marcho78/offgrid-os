#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"

// Compact, constant-time, public-domain TweetNaCl-derived Curve25519 (X25519, RFC 7748)
// and Ed25519 (RFC 8032) + Ed25519->X25519 public key conversion for Meshtastic PKI & MeshCore.

namespace lily::core::crypto {

namespace c25519 {

using Gf = int64_t[16];

inline constexpr Gf kGf0 = {0};
inline constexpr Gf kGf1 = {1};
inline constexpr Gf k121665 = {0xDB41, 1};
inline constexpr Gf kD = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
                          0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203};
inline constexpr Gf kD2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
                           0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406};
inline constexpr Gf kX = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
                          0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169};
inline constexpr Gf kY = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
                          0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666};
inline constexpr Gf kI = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
                          0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};

inline constexpr uint8_t kL[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7,
                                   0xa2, 0xde, 0xf9, 0xde, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10};

inline void setGf(Gf r, const Gf a) {
  for (int i = 0; i < 16; ++i) r[i] = a[i];
}

inline void car25519(Gf o) {
  for (int i = 0; i < 16; ++i) {
    o[i] += (1LL << 16);
    const int64_t c = o[i] >> 16;
    o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
    o[i] -= c << 16;
  }
}

inline void sel25519(Gf p, Gf q, int b) {
  const int64_t c = ~(static_cast<int64_t>(b) - 1);
  for (int i = 0; i < 16; ++i) {
    const int64_t t = c & (p[i] ^ q[i]);
    p[i] ^= t;
    q[i] ^= t;
  }
}

inline void pack25519(uint8_t o[32], const Gf n) {
  Gf m, t;
  setGf(t, n);
  car25519(t);
  car25519(t);
  car25519(t);
  for (int j = 0; j < 2; ++j) {
    m[0] = t[0] - 0xffed;
    for (int i = 1; i < 15; ++i) {
      m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
      m[i - 1] &= 0xffff;
    }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    const int b = static_cast<int>((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    sel25519(t, m, 1 - b);
  }
  for (int i = 0; i < 16; ++i) {
    o[2 * i] = static_cast<uint8_t>(t[i] & 0xff);
    o[2 * i + 1] = static_cast<uint8_t>(t[i] >> 8);
  }
}

inline int neq25519(const Gf a, const Gf b) {
  uint8_t c[32], d[32];
  pack25519(c, a);
  pack25519(d, b);
  return ctEqual(c, d, 32) ? 0 : 1;
}

inline uint8_t par25519(const Gf a) {
  uint8_t d[32];
  pack25519(d, a);
  return d[0] & 1U;
}

inline void unpack25519(Gf o, const uint8_t n[32]) {
  for (int i = 0; i < 16; ++i) {
    o[i] = static_cast<int64_t>(n[2 * i]) + (static_cast<int64_t>(n[2 * i + 1]) << 8);
  }
  o[15] &= 0x7fff;
}

inline void A(Gf o, const Gf a, const Gf b) {
  for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i];
}

inline void Z(Gf o, const Gf a, const Gf b) {
  for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i];
}

inline void M(Gf o, const Gf a, const Gf b) {
  int64_t t[31]{};
  for (int i = 0; i < 16; ++i) {
    for (int j = 0; j < 16; ++j) t[i + j] += a[i] * b[j];
  }
  for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
  for (int i = 0; i < 16; ++i) o[i] = t[i];
  car25519(o);
  car25519(o);
}

inline void S(Gf o, const Gf a) { M(o, a, a); }

inline void inv25519(Gf o, const Gf i) {
  Gf c;
  setGf(c, i);
  for (int a = 253; a >= 0; --a) {
    S(c, c);
    if (a != 2 && a != 4) M(c, c, i);
  }
  setGf(o, c);
}

inline void pow2523(Gf o, const Gf i) {
  Gf c;
  setGf(c, i);
  for (int a = 250; a >= 0; --a) {
    S(c, c);
    if (a != 1) M(c, c, i);
  }
  setGf(o, c);
}

inline void addPt(Gf p[4], Gf q[4]) {
  Gf a, b, c, d, t, e, f, g, h;
  Z(a, p[1], p[0]);
  Z(t, q[1], q[0]);
  M(a, a, t);
  A(b, p[0], p[1]);
  A(t, q[0], q[1]);
  M(b, b, t);
  M(c, p[3], q[3]);
  M(c, c, kD2);
  M(d, p[2], q[2]);
  A(d, d, d);
  Z(e, b, a);
  Z(f, d, c);
  A(g, d, c);
  A(h, b, a);
  M(p[0], e, f);
  M(p[1], h, g);
  M(p[2], g, f);
  M(p[3], e, h);
}

inline void cswapPt(Gf p[4], Gf q[4], uint8_t b) {
  for (int i = 0; i < 4; ++i) sel25519(p[i], q[i], b);
}

inline void packPt(uint8_t r[32], Gf p[4]) {
  Gf tx, ty, zi;
  inv25519(zi, p[2]);
  M(tx, p[0], zi);
  M(ty, p[1], zi);
  pack25519(r, ty);
  r[31] ^= static_cast<uint8_t>(par25519(tx) << 7);
}

inline void scalarmultEd(Gf p[4], Gf q[4], const uint8_t s[32]) {
  setGf(p[0], kGf0);
  setGf(p[1], kGf1);
  setGf(p[2], kGf1);
  setGf(p[3], kGf0);
  for (int i = 255; i >= 0; --i) {
    const uint8_t b = (s[i / 8] >> (i & 7)) & 1U;
    cswapPt(p, q, b);
    addPt(q, p);
    addPt(p, p);
    cswapPt(p, q, b);
  }
}

inline void scalarbaseEd(Gf p[4], const uint8_t s[32]) {
  Gf q[4];
  setGf(q[0], kX);
  setGf(q[1], kY);
  setGf(q[2], kGf1);
  M(q[3], kX, kY);
  scalarmultEd(p, q, s);
}

inline int unpackneg(Gf r[4], const uint8_t p[32]) {
  Gf t, chk, num, den, den2, den4, den6;
  setGf(r[2], kGf1);
  unpack25519(r[1], p);
  S(num, r[1]);
  M(den, num, kD);
  Z(num, num, r[2]);
  A(den, r[2], den);
  S(den2, den);
  S(den4, den2);
  M(den6, den4, den2);
  M(t, den6, num);
  M(t, t, den);
  pow2523(t, t);
  M(t, t, num);
  M(t, t, den);
  M(t, t, den);
  M(r[0], t, den);
  S(chk, r[0]);
  M(chk, chk, den);
  if (neq25519(chk, num)) M(r[0], r[0], kI);
  S(chk, r[0]);
  M(chk, chk, den);
  if (neq25519(chk, num)) return -1;
  if (par25519(r[0]) == (p[31] >> 7)) Z(r[0], kGf0, r[0]);
  M(r[3], r[0], r[1]);
  return 0;
}

inline void modL(uint8_t r[32], int64_t x[64]) {
  for (int i = 63; i >= 32; --i) {
    int64_t carry = 0;
    int j = i - 32;
    for (; j < i - 12; ++j) {
      x[j] += carry - 16 * x[i] * kL[j - (i - 32)];
      carry = (x[j] + 128) >> 8;
      x[j] -= carry << 8;
    }
    x[j] += carry;
    x[i] = 0;
  }
  int64_t carry = 0;
  for (int j = 0; j < 32; ++j) {
    x[j] += carry - (x[31] >> 4) * kL[j];
    carry = x[j] >> 8;
    x[j] &= 255;
  }
  for (int j = 0; j < 32; ++j) x[j] -= carry * kL[j];
  for (int i = 0; i < 32; ++i) {
    x[i + 1] += x[i] >> 8;
    r[i] = static_cast<uint8_t>(x[i] & 255);
  }
}

inline void reduceL(uint8_t r[64]) {
  int64_t x[64];
  for (int i = 0; i < 64; ++i) x[i] = r[i];
  for (int i = 0; i < 64; ++i) r[i] = 0;
  modL(r, x);
}

}  // namespace c25519

// ============================================================
// Public X25519 (RFC 7748) & Ed25519 (RFC 8032) APIs
// ============================================================

inline void x25519Clamp(uint8_t scalar32[32]) {
  scalar32[0] &= 248U;
  scalar32[31] &= 127U;
  scalar32[31] |= 64U;
}

inline void x25519(uint8_t out32[32], const uint8_t scalar32[32], const uint8_t point32[32]) {
  uint8_t z[32];
  std::memcpy(z, scalar32, 32);
  x25519Clamp(z);

  c25519::Gf x, a, b, c, d, e, f;
  c25519::unpack25519(x, point32);
  c25519::setGf(a, c25519::kGf1);
  c25519::setGf(b, x);
  c25519::setGf(c, c25519::kGf0);
  c25519::setGf(d, c25519::kGf1);

  for (int i = 254; i >= 0; --i) {
    const int r = (z[i >> 3] >> (i & 7)) & 1;
    c25519::sel25519(a, b, r);
    c25519::sel25519(c, d, r);
    c25519::A(e, a, c);
    c25519::Z(a, a, c);
    c25519::A(c, b, d);
    c25519::Z(b, b, d);
    c25519::S(d, e);
    c25519::S(f, a);
    c25519::M(a, c, a);
    c25519::M(c, b, e);
    c25519::A(e, a, c);
    c25519::Z(a, a, c);
    c25519::S(b, a);
    c25519::Z(c, d, f);
    c25519::M(a, c, c25519::k121665);
    c25519::A(a, a, d);
    c25519::M(c, c, a);
    c25519::M(a, d, f);
    c25519::M(d, b, x);
    c25519::S(b, e);
    c25519::sel25519(a, b, r);
    c25519::sel25519(c, d, r);
  }
  c25519::inv25519(c, c);
  c25519::M(a, a, c);
  c25519::pack25519(out32, a);
}

inline void x25519PublicFromPrivate(uint8_t pubOut32[32], const uint8_t priv32[32]) {
  static constexpr uint8_t kBase[32] = {9};
  x25519(pubOut32, priv32, kBase);
}

// Convert Ed25519 public key (Edwards y) -> Montgomery X25519 u = (1 + y) / (1 - y) mod p
// (used by MeshCore to derive X25519 DM shared secrets from peer ADVERT Ed25519 pubkeys).
inline void ed25519PubToX25519(uint8_t xPubOut32[32], const uint8_t edPub32[32]) {
  c25519::Gf y, num, den, u;
  c25519::unpack25519(y, edPub32);
  c25519::A(num, c25519::kGf1, y);
  c25519::Z(den, c25519::kGf1, y);
  c25519::inv25519(den, den);
  c25519::M(u, num, den);
  c25519::pack25519(xPubOut32, u);
}

// Derive Ed25519 public key and clamped private scalar (used for X25519 ECDH in MeshCore) from 32B seed
inline void ed25519KeypairFromSeed(const uint8_t seed32[32],
                                   uint8_t pubOut32[32],
                                   uint8_t clampedScalarOut32[32] = nullptr) {
  uint8_t d[64];
  sha512(seed32, 32, d);
  x25519Clamp(d);
  if (clampedScalarOut32 != nullptr) {
    std::memcpy(clampedScalarOut32, d, 32);
  }
  c25519::Gf p[4];
  c25519::scalarbaseEd(p, d);
  c25519::packPt(pubOut32, p);
}

inline void ed25519Sign(const uint8_t seed32[32],
                        const uint8_t pub32[32],
                        const uint8_t* msg,
                        size_t msgLen,
                        uint8_t sigOut64[64]) {
  uint8_t d[64];
  sha512(seed32, 32, d);
  x25519Clamp(d);

  // r = H(d[32..63] || msg) mod L
  uint8_t rHash[64];
  Sha512 h;
  h.update(d + 32, 32);
  h.update(msg, msgLen);
  h.finalize(rHash);
  c25519::reduceL(rHash);

  c25519::Gf p[4];
  c25519::scalarbaseEd(p, rHash);
  c25519::packPt(sigOut64, p);

  // hram = H(R || pub || msg) mod L
  uint8_t hram[64];
  h.reset();
  h.update(sigOut64, 32);
  h.update(pub32, 32);
  h.update(msg, msgLen);
  h.finalize(hram);
  c25519::reduceL(hram);

  int64_t x[64]{};
  for (int i = 0; i < 32; ++i) x[i] = rHash[i];
  for (int i = 0; i < 32; ++i) {
    for (int j = 0; j < 32; ++j) {
      x[i + j] += static_cast<int64_t>(hram[i]) * static_cast<int64_t>(d[j]);
    }
  }
  c25519::modL(sigOut64 + 32, x);
}

inline bool ed25519Verify(const uint8_t pub32[32],
                          const uint8_t* msg,
                          size_t msgLen,
                          const uint8_t sig64[64]) {
  c25519::Gf p[4], q[4];
  if (c25519::unpackneg(q, pub32) != 0) {
    return false;
  }

  uint8_t h[64];
  Sha512 sha;
  sha.update(sig64, 32);
  sha.update(pub32, 32);
  sha.update(msg, msgLen);
  sha.finalize(h);
  c25519::reduceL(h);

  c25519::scalarmultEd(p, q, h);
  c25519::scalarbaseEd(q, sig64 + 32);
  c25519::addPt(p, q);

  uint8_t t[32];
  c25519::packPt(t, p);
  return ctEqual(sig64, t, 32);
}

}  // namespace lily::core::crypto

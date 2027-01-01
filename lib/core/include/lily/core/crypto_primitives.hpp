#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lily::core::crypto {

// ============================================================
// Constant-time memory compare
// ============================================================

inline bool ctEqual(const uint8_t* a, const uint8_t* b, size_t len) {
  uint8_t diff = 0;
  for (size_t i = 0; i < len; ++i) {
    diff |= static_cast<uint8_t>(a[i] ^ b[i]);
  }
  return diff == 0;
}

// ============================================================
// Hex & Base64 helpers
// ============================================================

inline int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

inline size_t hexDecode(const char* hex, uint8_t* out, size_t maxOut) {
  if (hex == nullptr || out == nullptr) return 0;
  size_t count = 0;
  while (*hex != '\0') {
    while (*hex == ' ' || *hex == ':' || *hex == '-') ++hex;
    if (*hex == '\0') break;
    const int hi = hexVal(hex[0]);
    const int lo = (hex[1] != '\0') ? hexVal(hex[1]) : -1;
    if (hi < 0 || lo < 0 || count >= maxOut) return 0;
    out[count++] = static_cast<uint8_t>((hi << 4) | lo);
    hex += 2;
  }
  return count;
}

inline void hexEncode(const uint8_t* data, size_t len, char* out, size_t outCap) {
  static constexpr char kHex[17] = "0123456789abcdef";
  if (out == nullptr || outCap == 0) return;
  size_t pos = 0;
  for (size_t i = 0; i < len && pos + 2 < outCap; ++i) {
    out[pos++] = kHex[(data[i] >> 4) & 0x0F];
    out[pos++] = kHex[data[i] & 0x0F];
  }
  out[pos] = '\0';
}

inline int base64CharVal(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
  if (c >= '0' && c <= '9') return 52 + (c - '0');
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

inline bool base64Decode(const char* str, uint8_t* out, size_t maxOut, size_t& outLen) {
  outLen = 0;
  if (str == nullptr || out == nullptr) return false;
  uint32_t acc = 0;
  int bits = 0;
  for (const char* p = str; *p != '\0'; ++p) {
    if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') continue;
    if (*p == '=') break;
    const int v = base64CharVal(*p);
    if (v < 0) return false;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (outLen >= maxOut) return false;
      out[outLen++] = static_cast<uint8_t>((acc >> bits) & 0xFFU);
    }
  }
  return true;
}

inline size_t base64Encode(const uint8_t* data, size_t len, char* out, size_t outCap) {
  static constexpr char kB64[65] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (out == nullptr || outCap == 0) return 0;
  size_t pos = 0;
  for (size_t i = 0; i < len; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0U;
    const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0U;
    const uint32_t v = (b0 << 16) | (b1 << 8) | b2;
    if (pos + 4 >= outCap) break;
    out[pos++] = kB64[(v >> 18) & 0x3FU];
    out[pos++] = kB64[(v >> 12) & 0x3FU];
    out[pos++] = (i + 1 < len) ? kB64[(v >> 6) & 0x3FU] : '=';
    out[pos++] = (i + 2 < len) ? kB64[v & 0x3FU] : '=';
  }
  out[pos] = '\0';
  return pos;
}

// ============================================================
// SHA-256 (FIPS 180-4) & HMAC-SHA256 (RFC 2104)
// ============================================================

namespace detail {

inline constexpr uint32_t kSha256K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U,
};

inline uint32_t rotr32(uint32_t x, uint32_t n) { return (x >> n) | (x << (32U - n)); }

inline uint64_t rotr64(uint64_t x, uint32_t n) { return (x >> n) | (x << (64U - n)); }

inline constexpr uint64_t kSha512K[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

inline constexpr uint8_t kAesSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

inline constexpr uint8_t kAesInvSbox[256] = {
    0x52, 0x09, 0x6a, 0xd5, 0x30, 0x36, 0xa5, 0x38, 0xbf, 0x40, 0xa3, 0x9e, 0x81, 0xf3, 0xd7, 0xfb,
    0x7c, 0xe3, 0x39, 0x82, 0x9b, 0x2f, 0xff, 0x87, 0x34, 0x8e, 0x43, 0x44, 0xc4, 0xde, 0xe9, 0xcb,
    0x54, 0x7b, 0x94, 0x32, 0xa6, 0xc2, 0x23, 0x3d, 0xee, 0x4c, 0x95, 0x0b, 0x42, 0xfa, 0xc3, 0x4e,
    0x08, 0x2e, 0xa1, 0x66, 0x28, 0xd9, 0x24, 0xb2, 0x76, 0x5b, 0xa2, 0x49, 0x6d, 0x8b, 0xd1, 0x25,
    0x72, 0xf8, 0xf6, 0x64, 0x86, 0x68, 0x98, 0x16, 0xd4, 0xa4, 0x5c, 0xcc, 0x5d, 0x65, 0xb6, 0x92,
    0x6c, 0x70, 0x48, 0x50, 0xfd, 0xed, 0xb9, 0xda, 0x5e, 0x15, 0x46, 0x57, 0xa7, 0x8d, 0x9d, 0x84,
    0x90, 0xd8, 0xab, 0x00, 0x8c, 0xbc, 0xd3, 0x0a, 0xf7, 0xe4, 0x58, 0x05, 0xb8, 0xb3, 0x45, 0x06,
    0xd0, 0x2c, 0x1e, 0x8f, 0xca, 0x3f, 0x0f, 0x02, 0xc1, 0xaf, 0xbd, 0x03, 0x01, 0x13, 0x8a, 0x6b,
    0x3a, 0x91, 0x11, 0x41, 0x4f, 0x67, 0xdc, 0xea, 0x97, 0xf2, 0xcf, 0xce, 0xf0, 0xb4, 0xe6, 0x73,
    0x96, 0xac, 0x74, 0x22, 0xe7, 0xad, 0x35, 0x85, 0xe2, 0xf9, 0x37, 0xe8, 0x1c, 0x75, 0xdf, 0x6e,
    0x47, 0xf1, 0x1a, 0x71, 0x1d, 0x29, 0xc5, 0x89, 0x6f, 0xb7, 0x62, 0x0e, 0xaa, 0x18, 0xbe, 0x1b,
    0xfc, 0x56, 0x3e, 0x4b, 0xc6, 0xd2, 0x79, 0x20, 0x9a, 0xdb, 0xc0, 0xfe, 0x78, 0xcd, 0x5a, 0xf4,
    0x1f, 0xdd, 0xa8, 0x33, 0x88, 0x07, 0xc7, 0x31, 0xb1, 0x12, 0x10, 0x59, 0x27, 0x80, 0xec, 0x5f,
    0x60, 0x51, 0x7f, 0xa9, 0x19, 0xb5, 0x4a, 0x0d, 0x2d, 0xe5, 0x7a, 0x9f, 0x93, 0xc9, 0x9c, 0xef,
    0xa0, 0xe0, 0x3b, 0x4d, 0xae, 0x2a, 0xf5, 0xb0, 0xc8, 0xeb, 0xbb, 0x3c, 0x83, 0x53, 0x99, 0x61,
    0x17, 0x2b, 0x04, 0x7e, 0xba, 0x77, 0xd6, 0x26, 0xe1, 0x69, 0x14, 0x63, 0x55, 0x21, 0x0c, 0x7d,
};

inline uint8_t xtime(uint8_t x) {
  return static_cast<uint8_t>((x << 1) ^ ((x & 0x80U) ? 0x1BU : 0x00U));
}

inline uint8_t gfMul(uint8_t a, uint8_t b) {
  uint8_t p = 0;
  for (int i = 0; i < 8; ++i) {
    if (b & 1U) p ^= a;
    a = xtime(a);
    b >>= 1;
  }
  return p;
}

}  // namespace detail

class Sha256 {
 public:
  Sha256() { reset(); }

  void reset() {
    state_[0] = 0x6a09e667U;
    state_[1] = 0xbb67ae85U;
    state_[2] = 0x3c6ef372U;
    state_[3] = 0xa54ff53aU;
    state_[4] = 0x510e527fU;
    state_[5] = 0x9b05688cU;
    state_[6] = 0x1f83d9abU;
    state_[7] = 0x5be0cd19U;
    totalLen_ = 0;
    bufLen_ = 0;
  }

  void update(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0) return;
    totalLen_ += len;
    size_t i = 0;
    if (bufLen_ > 0) {
      while (i < len && bufLen_ < 64) {
        buf_[bufLen_++] = data[i++];
      }
      if (bufLen_ == 64) {
        compress(buf_);
        bufLen_ = 0;
      }
    }
    while (i + 64 <= len) {
      compress(data + i);
      i += 64;
    }
    while (i < len) {
      buf_[bufLen_++] = data[i++];
    }
  }

  void finalize(uint8_t out32[32]) {
    const uint64_t bitLen = totalLen_ * 8ULL;
    buf_[bufLen_++] = 0x80U;
    if (bufLen_ > 56) {
      while (bufLen_ < 64) buf_[bufLen_++] = 0x00U;
      compress(buf_);
      bufLen_ = 0;
    }
    while (bufLen_ < 56) buf_[bufLen_++] = 0x00U;
    for (int i = 7; i >= 0; --i) {
      buf_[bufLen_++] = static_cast<uint8_t>((bitLen >> (i * 8)) & 0xFFU);
    }
    compress(buf_);
    for (int i = 0; i < 8; ++i) {
      out32[i * 4 + 0] = static_cast<uint8_t>((state_[i] >> 24) & 0xFFU);
      out32[i * 4 + 1] = static_cast<uint8_t>((state_[i] >> 16) & 0xFFU);
      out32[i * 4 + 2] = static_cast<uint8_t>((state_[i] >> 8) & 0xFFU);
      out32[i * 4 + 3] = static_cast<uint8_t>(state_[i] & 0xFFU);
    }
  }

 private:
  void compress(const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
      w[i] = (static_cast<uint32_t>(block[i * 4 + 0]) << 24) |
             (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
             (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
             static_cast<uint32_t>(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
      const uint32_t s0 = detail::rotr32(w[i - 15], 7) ^ detail::rotr32(w[i - 15], 18) ^
                          (w[i - 15] >> 3);
      const uint32_t s1 = detail::rotr32(w[i - 2], 17) ^ detail::rotr32(w[i - 2], 19) ^
                          (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 64; ++i) {
      const uint32_t S1 = detail::rotr32(e, 6) ^ detail::rotr32(e, 11) ^ detail::rotr32(e, 25);
      const uint32_t ch = (e & f) ^ ((~e) & g);
      const uint32_t t1 = h + S1 + ch + detail::kSha256K[i] + w[i];
      const uint32_t S0 = detail::rotr32(a, 2) ^ detail::rotr32(a, 13) ^ detail::rotr32(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2 = S0 + maj;
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
  }

  uint32_t state_[8]{};
  uint64_t totalLen_ = 0;
  uint8_t buf_[64]{};
  size_t bufLen_ = 0;
};

inline void sha256(const uint8_t* data, size_t len, uint8_t out32[32]) {
  Sha256 ctx;
  ctx.update(data, len);
  ctx.finalize(out32);
}

inline void hmacSha256(const uint8_t* key,
                       size_t keyLen,
                       const uint8_t* data,
                       size_t dataLen,
                       uint8_t out32[32]) {
  uint8_t kBlock[64]{};
  if (keyLen > 64) {
    sha256(key, keyLen, kBlock);
  } else if (key != nullptr && keyLen > 0) {
    std::memcpy(kBlock, key, keyLen);
  }
  uint8_t ipad[64], opad[64];
  for (int i = 0; i < 64; ++i) {
    ipad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x36U);
    opad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x5CU);
  }
  uint8_t inner[32];
  Sha256 ctx;
  ctx.update(ipad, 64);
  ctx.update(data, dataLen);
  ctx.finalize(inner);

  ctx.reset();
  ctx.update(opad, 64);
  ctx.update(inner, 32);
  ctx.finalize(out32);
}

// ============================================================
// SHA-512 (FIPS 180-4 — required for RFC 8032 Ed25519)
// ============================================================

class Sha512 {
 public:
  Sha512() { reset(); }

  void reset() {
    state_[0] = 0x6a09e667f3bcc908ULL;
    state_[1] = 0xbb67ae8584caa73bULL;
    state_[2] = 0x3c6ef372fe94f82bULL;
    state_[3] = 0xa54ff53a5f1d36f1ULL;
    state_[4] = 0x510e527fade682d1ULL;
    state_[5] = 0x9b05688c2b3e6c1fULL;
    state_[6] = 0x1f83d9abfb41bd6bULL;
    state_[7] = 0x5be0cd19137e2179ULL;
    totalLen_ = 0;
    bufLen_ = 0;
  }

  void update(const uint8_t* data, size_t len) {
    if (data == nullptr || len == 0) return;
    totalLen_ += len;
    size_t i = 0;
    if (bufLen_ > 0) {
      while (i < len && bufLen_ < 128) buf_[bufLen_++] = data[i++];
      if (bufLen_ == 128) {
        compress(buf_);
        bufLen_ = 0;
      }
    }
    while (i + 128 <= len) {
      compress(data + i);
      i += 128;
    }
    while (i < len) buf_[bufLen_++] = data[i++];
  }

  void finalize(uint8_t out64[64]) {
    const uint64_t bitLenLo = totalLen_ * 8ULL;
    const uint64_t bitLenHi = totalLen_ >> 61;
    buf_[bufLen_++] = 0x80U;
    if (bufLen_ > 112) {
      while (bufLen_ < 128) buf_[bufLen_++] = 0x00U;
      compress(buf_);
      bufLen_ = 0;
    }
    while (bufLen_ < 112) buf_[bufLen_++] = 0x00U;
    for (int i = 7; i >= 0; --i) buf_[bufLen_++] = static_cast<uint8_t>((bitLenHi >> (i * 8)) & 0xFFU);
    for (int i = 7; i >= 0; --i) buf_[bufLen_++] = static_cast<uint8_t>((bitLenLo >> (i * 8)) & 0xFFU);
    compress(buf_);
    for (int i = 0; i < 8; ++i) {
      for (int b = 0; b < 8; ++b) {
        out64[i * 8 + b] = static_cast<uint8_t>((state_[i] >> (56 - b * 8)) & 0xFFU);
      }
    }
  }

 private:
  void compress(const uint8_t block[128]) {
    uint64_t w[80];
    for (int i = 0; i < 16; ++i) {
      uint64_t v = 0;
      for (int b = 0; b < 8; ++b) v = (v << 8) | block[i * 8 + b];
      w[i] = v;
    }
    for (int i = 16; i < 80; ++i) {
      const uint64_t s0 = detail::rotr64(w[i - 15], 1) ^ detail::rotr64(w[i - 15], 8) ^
                          (w[i - 15] >> 7);
      const uint64_t s1 = detail::rotr64(w[i - 2], 19) ^ detail::rotr64(w[i - 2], 61) ^
                          (w[i - 2] >> 6);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint64_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    uint64_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (int i = 0; i < 80; ++i) {
      const uint64_t S1 = detail::rotr64(e, 14) ^ detail::rotr64(e, 18) ^ detail::rotr64(e, 41);
      const uint64_t ch = (e & f) ^ ((~e) & g);
      const uint64_t t1 = h + S1 + ch + detail::kSha512K[i] + w[i];
      const uint64_t S0 = detail::rotr64(a, 28) ^ detail::rotr64(a, 34) ^ detail::rotr64(a, 39);
      const uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint64_t t2 = S0 + maj;
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
  }

  uint64_t state_[8]{};
  uint64_t totalLen_ = 0;
  uint8_t buf_[128]{};
  size_t bufLen_ = 0;
};

inline void sha512(const uint8_t* data, size_t len, uint8_t out64[64]) {
  Sha512 ctx;
  ctx.update(data, len);
  ctx.finalize(out64);
}

// ============================================================
// AES-128 & AES-256 (FIPS-197: ECB, CTR, RFC 3610 CCM)
// ============================================================

class AesCipher {
 public:
  bool init(const uint8_t* key, size_t keyLen) {
    if (key == nullptr || (keyLen != 16 && keyLen != 32)) {
      rounds_ = 0;
      return false;
    }
    const size_t nk = keyLen / 4;
    rounds_ = (keyLen == 16) ? 10 : 14;
    const size_t totalWords = 4 * (rounds_ + 1);
    std::memcpy(rk_, key, keyLen);

    static constexpr uint8_t kRcon[11] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10,
                                          0x20, 0x40, 0x80, 0x1b, 0x36};
    for (size_t i = nk; i < totalWords; ++i) {
      uint8_t tmp[4];
      std::memcpy(tmp, rk_ + (i - 1) * 4, 4);
      if (i % nk == 0) {
        const uint8_t t0 = tmp[0];
        tmp[0] = static_cast<uint8_t>(detail::kAesSbox[tmp[1]] ^ kRcon[i / nk]);
        tmp[1] = detail::kAesSbox[tmp[2]];
        tmp[2] = detail::kAesSbox[tmp[3]];
        tmp[3] = detail::kAesSbox[t0];
      } else if (nk == 8 && (i % nk == 4)) {
        for (int j = 0; j < 4; ++j) tmp[j] = detail::kAesSbox[tmp[j]];
      }
      for (int j = 0; j < 4; ++j) {
        rk_[i * 4 + j] = static_cast<uint8_t>(rk_[(i - nk) * 4 + j] ^ tmp[j]);
      }
    }
    return true;
  }

  void encryptBlock(const uint8_t in[16], uint8_t out[16]) const {
    uint8_t s[16];
    std::memcpy(s, in, 16);
    addRoundKey(s, 0);
    for (size_t r = 1; r < rounds_; ++r) {
      for (int i = 0; i < 16; ++i) s[i] = detail::kAesSbox[s[i]];
      shiftRows(s);
      mixColumns(s);
      addRoundKey(s, r);
    }
    for (int i = 0; i < 16; ++i) s[i] = detail::kAesSbox[s[i]];
    shiftRows(s);
    addRoundKey(s, rounds_);
    std::memcpy(out, s, 16);
  }

  void decryptBlock(const uint8_t in[16], uint8_t out[16]) const {
    uint8_t s[16];
    std::memcpy(s, in, 16);
    addRoundKey(s, rounds_);
    for (size_t r = rounds_ - 1; r >= 1; --r) {
      invShiftRows(s);
      for (int i = 0; i < 16; ++i) s[i] = detail::kAesInvSbox[s[i]];
      addRoundKey(s, r);
      invMixColumns(s);
    }
    invShiftRows(s);
    for (int i = 0; i < 16; ++i) s[i] = detail::kAesInvSbox[s[i]];
    addRoundKey(s, 0);
    std::memcpy(out, s, 16);
  }

 private:
  void addRoundKey(uint8_t s[16], size_t round) const {
    const uint8_t* k = rk_ + round * 16;
    for (int i = 0; i < 16; ++i) s[i] ^= k[i];
  }

  static void shiftRows(uint8_t s[16]) {
    uint8_t t = s[1];
    s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
    t = s[2]; s[2] = s[10]; s[10] = t;
    t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
  }

  static void invShiftRows(uint8_t s[16]) {
    uint8_t t = s[13];
    s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
    t = s[2]; s[2] = s[10]; s[10] = t;
    t = s[6]; s[6] = s[14]; s[14] = t;
    t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
  }

  static void mixColumns(uint8_t s[16]) {
    for (int c = 0; c < 4; ++c) {
      uint8_t* col = s + c * 4;
      const uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
      const uint8_t t = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
      col[0] ^= t ^ detail::xtime(static_cast<uint8_t>(a0 ^ a1));
      col[1] ^= t ^ detail::xtime(static_cast<uint8_t>(a1 ^ a2));
      col[2] ^= t ^ detail::xtime(static_cast<uint8_t>(a2 ^ a3));
      col[3] ^= t ^ detail::xtime(static_cast<uint8_t>(a3 ^ a0));
    }
  }

  static void invMixColumns(uint8_t s[16]) {
    for (int c = 0; c < 4; ++c) {
      uint8_t* col = s + c * 4;
      const uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
      col[0] = detail::gfMul(a0, 0x0e) ^ detail::gfMul(a1, 0x0b) ^ detail::gfMul(a2, 0x0d) ^
               detail::gfMul(a3, 0x09);
      col[1] = detail::gfMul(a0, 0x09) ^ detail::gfMul(a1, 0x0e) ^ detail::gfMul(a2, 0x0b) ^
               detail::gfMul(a3, 0x0d);
      col[2] = detail::gfMul(a0, 0x0d) ^ detail::gfMul(a1, 0x09) ^ detail::gfMul(a2, 0x0e) ^
               detail::gfMul(a3, 0x0b);
      col[3] = detail::gfMul(a0, 0x0b) ^ detail::gfMul(a1, 0x0d) ^ detail::gfMul(a2, 0x09) ^
               detail::gfMul(a3, 0x0e);
    }
  }

  uint8_t rk_[240]{};
  size_t rounds_ = 0;
};

inline bool aes128EcbEncrypt(const uint8_t key16[16], const uint8_t* in, uint8_t* out, size_t len) {
  if (len % 16 != 0) return false;
  AesCipher aes;
  if (!aes.init(key16, 16)) return false;
  for (size_t i = 0; i < len; i += 16) {
    aes.encryptBlock(in + i, out + i);
  }
  return true;
}

inline bool aes128EcbDecrypt(const uint8_t key16[16], const uint8_t* in, uint8_t* out, size_t len) {
  if (len % 16 != 0) return false;
  AesCipher aes;
  if (!aes.init(key16, 16)) return false;
  for (size_t i = 0; i < len; i += 16) {
    aes.decryptBlock(in + i, out + i);
  }
  return true;
}

// AES-128/256-CTR with big-endian counter increment on the 16-byte counter block
// (matches Meshtastic CryptoEngine / rweather CTR behavior).
inline bool aesCtrCrypt(const uint8_t* key,
                        size_t keyLen,
                        const uint8_t nonce16[16],
                        const uint8_t* in,
                        uint8_t* out,
                        size_t len) {
  AesCipher aes;
  if (!aes.init(key, keyLen)) return false;
  uint8_t ctr[16];
  std::memcpy(ctr, nonce16, 16);
  uint8_t stream[16];
  size_t offset = 0;
  while (offset < len) {
    aes.encryptBlock(ctr, stream);
    const size_t chunk = (len - offset < 16) ? (len - offset) : 16;
    for (size_t i = 0; i < chunk; ++i) {
      out[offset + i] = static_cast<uint8_t>(in[offset + i] ^ stream[i]);
    }
    offset += chunk;
    // Big-endian increment on tail counter bytes
    for (int i = 15; i >= 12; --i) {
      if (++ctr[i] != 0) break;
    }
  }
  return true;
}

// RFC 3610 AES-256-CCM with 13-byte nonce (L=2), 8-byte auth tag (M=8), and zero AAD
// (exact parameters used by Meshtastic 2.5+ PKI DMs).
inline bool aes256CcmEncrypt(const uint8_t key32[32],
                             const uint8_t nonce13[13],
                             const uint8_t* plain,
                             size_t len,
                             uint8_t* cipherOut,
                             uint8_t tag8Out[8]) {
  if (len > 0xFFFFU) return false;
  AesCipher aes;
  if (!aes.init(key32, 32)) return false;

  // 1. CBC-MAC: B_0 = [flags=0x19 (Adata=0, M'=3 -> 8B tag, L'=1 -> 2B len) | nonce13 | len_be16]
  uint8_t x[16]{};
  uint8_t blk[16]{};
  blk[0] = 0x19U;
  std::memcpy(blk + 1, nonce13, 13);
  blk[14] = static_cast<uint8_t>((len >> 8) & 0xFFU);
  blk[15] = static_cast<uint8_t>(len & 0xFFU);
  aes.encryptBlock(blk, x);

  for (size_t off = 0; off < len; off += 16) {
    std::memset(blk, 0, 16);
    const size_t chunk = (len - off < 16) ? (len - off) : 16;
    std::memcpy(blk, plain + off, chunk);
    for (int i = 0; i < 16; ++i) blk[i] ^= x[i];
    aes.encryptBlock(blk, x);
  }

  // 2. CTR encryption of tag (A_0) and payload (A_1, A_2, ...)
  uint8_t a[16]{};
  uint8_t s[16]{};
  a[0] = 0x01U;  // L - 1 = 1
  std::memcpy(a + 1, nonce13, 13);
  a[14] = 0;
  a[15] = 0;
  aes.encryptBlock(a, s);
  for (int i = 0; i < 8; ++i) {
    tag8Out[i] = static_cast<uint8_t>(x[i] ^ s[i]);
  }

  uint16_t ctrVal = 1;
  for (size_t off = 0; off < len; off += 16, ++ctrVal) {
    a[14] = static_cast<uint8_t>((ctrVal >> 8) & 0xFFU);
    a[15] = static_cast<uint8_t>(ctrVal & 0xFFU);
    aes.encryptBlock(a, s);
    const size_t chunk = (len - off < 16) ? (len - off) : 16;
    for (size_t i = 0; i < chunk; ++i) {
      cipherOut[off + i] = static_cast<uint8_t>(plain[off + i] ^ s[i]);
    }
  }
  return true;
}

inline bool aes256CcmDecrypt(const uint8_t key32[32],
                             const uint8_t nonce13[13],
                             const uint8_t* cipher,
                             size_t len,
                             const uint8_t tag8[8],
                             uint8_t* plainOut) {
  if (len > 0xFFFFU) return false;
  AesCipher aes;
  if (!aes.init(key32, 32)) return false;

  // 1. Decrypt payload with A_1..A_k
  uint8_t a[16]{};
  uint8_t s[16]{};
  a[0] = 0x01U;
  std::memcpy(a + 1, nonce13, 13);

  uint16_t ctrVal = 1;
  for (size_t off = 0; off < len; off += 16, ++ctrVal) {
    a[14] = static_cast<uint8_t>((ctrVal >> 8) & 0xFFU);
    a[15] = static_cast<uint8_t>(ctrVal & 0xFFU);
    aes.encryptBlock(a, s);
    const size_t chunk = (len - off < 16) ? (len - off) : 16;
    for (size_t i = 0; i < chunk; ++i) {
      plainOut[off + i] = static_cast<uint8_t>(cipher[off + i] ^ s[i]);
    }
  }

  // 2. Recompute CBC-MAC over decrypted plaintext and verify tag in constant time
  uint8_t x[16]{};
  uint8_t blk[16]{};
  blk[0] = 0x19U;
  std::memcpy(blk + 1, nonce13, 13);
  blk[14] = static_cast<uint8_t>((len >> 8) & 0xFFU);
  blk[15] = static_cast<uint8_t>(len & 0xFFU);
  aes.encryptBlock(blk, x);

  for (size_t off = 0; off < len; off += 16) {
    std::memset(blk, 0, 16);
    const size_t chunk = (len - off < 16) ? (len - off) : 16;
    std::memcpy(blk, plainOut + off, chunk);
    for (int i = 0; i < 16; ++i) blk[i] ^= x[i];
    aes.encryptBlock(blk, x);
  }

  a[14] = 0;
  a[15] = 0;
  aes.encryptBlock(a, s);
  uint8_t expectedTag[8];
  for (int i = 0; i < 8; ++i) {
    expectedTag[i] = static_cast<uint8_t>(x[i] ^ s[i]);
  }
  if (!ctEqual(expectedTag, tag8, 8)) {
    std::memset(plainOut, 0, len);
    return false;
  }
  return true;
}

// ============================================================
// HKDF-SHA256 (RFC 5869 — matches RNS.Cryptography.HKDF.hkdf)
// ============================================================

inline bool hkdfSha256(const uint8_t* salt,
                       size_t saltLen,
                       const uint8_t* ikm,
                       size_t ikmLen,
                       const uint8_t* info,
                       size_t infoLen,
                       uint8_t* out,
                       size_t outLen) {
  if (ikm == nullptr || ikmLen == 0U || out == nullptr || outLen == 0U || outLen > 255U * 32U) {
    return false;
  }
  uint8_t zeroSalt[32]{};
  const uint8_t* effSalt = (salt != nullptr && saltLen > 0U) ? salt : zeroSalt;
  const size_t effSaltLen = (salt != nullptr && saltLen > 0U) ? saltLen : sizeof(zeroSalt);

  // Extract: PRK = HMAC-SHA256(salt, IKM)
  uint8_t prk[32]{};
  hmacSha256(effSalt, effSaltLen, ikm, ikmLen, prk);

  // Expand: T(i) = HMAC-SHA256(PRK, T(i-1) || info || counter)
  uint8_t kBlock[64]{};
  std::memcpy(kBlock, prk, 32);
  uint8_t ipad[64], opad[64];
  for (int i = 0; i < 64; ++i) {
    ipad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x36U);
    opad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x5CU);
  }

  uint8_t prevT[32]{};
  size_t prevLen = 0;
  size_t written = 0;
  uint8_t counter = 1;
  while (written < outLen) {
    uint8_t inner[32]{};
    Sha256 ctx;
    ctx.update(ipad, 64);
    if (prevLen > 0U) ctx.update(prevT, prevLen);
    if (info != nullptr && infoLen > 0U) ctx.update(info, infoLen);
    ctx.update(&counter, 1);
    ctx.finalize(inner);

    ctx.reset();
    ctx.update(opad, 64);
    ctx.update(inner, 32);
    ctx.finalize(prevT);
    prevLen = 32;

    const size_t take = (outLen - written < 32U) ? (outLen - written) : 32U;
    std::memcpy(out + written, prevT, take);
    written += take;
    ++counter;
  }
  return true;
}

// ============================================================
// AES-128/256-CBC with PKCS#7 padding (matches RNS Token AES)
// ============================================================

inline bool aesCbcPkcs7Encrypt(const uint8_t* key,
                               size_t keyLen,
                               const uint8_t iv16[16],
                               const uint8_t* plain,
                               size_t plainLen,
                               uint8_t* out,
                               size_t outCap,
                               size_t& outLen) {
  outLen = 0;
  if (key == nullptr || iv16 == nullptr || out == nullptr) return false;
  if (plainLen > 0U && plain == nullptr) return false;
  const size_t padLen = 16U - (plainLen % 16U);
  const size_t totalLen = plainLen + padLen;
  if (totalLen > outCap) return false;

  AesCipher aes;
  if (!aes.init(key, keyLen)) return false;

  uint8_t prev[16];
  std::memcpy(prev, iv16, 16);
  for (size_t off = 0; off < totalLen; off += 16U) {
    uint8_t blk[16];
    for (size_t i = 0; i < 16U; ++i) {
      const size_t idx = off + i;
      const uint8_t b = (idx < plainLen) ? plain[idx] : static_cast<uint8_t>(padLen);
      blk[i] = static_cast<uint8_t>(b ^ prev[i]);
    }
    aes.encryptBlock(blk, out + off);
    std::memcpy(prev, out + off, 16);
  }
  outLen = totalLen;
  return true;
}

inline bool aesCbcPkcs7Decrypt(const uint8_t* key,
                               size_t keyLen,
                               const uint8_t iv16[16],
                               const uint8_t* cipher,
                               size_t cipherLen,
                               uint8_t* out,
                               size_t outCap,
                               size_t& outLen) {
  outLen = 0;
  if (key == nullptr || iv16 == nullptr || cipher == nullptr || out == nullptr) return false;
  if (cipherLen == 0U || (cipherLen % 16U) != 0U || cipherLen > outCap) return false;

  AesCipher aes;
  if (!aes.init(key, keyLen)) return false;

  uint8_t prev[16];
  std::memcpy(prev, iv16, 16);
  for (size_t off = 0; off < cipherLen; off += 16U) {
    uint8_t dec[16];
    aes.decryptBlock(cipher + off, dec);
    for (size_t i = 0; i < 16U; ++i) {
      out[off + i] = static_cast<uint8_t>(dec[i] ^ prev[i]);
    }
    std::memcpy(prev, cipher + off, 16);
  }

  const uint8_t pad = out[cipherLen - 1U];
  if (pad == 0U || pad > 16U) {
    std::memset(out, 0, cipherLen);
    return false;
  }
  uint8_t bad = 0;
  for (size_t i = 0; i < pad; ++i) {
    bad |= static_cast<uint8_t>(out[cipherLen - 1U - i] ^ pad);
  }
  if (bad != 0U) {
    std::memset(out, 0, cipherLen);
    return false;
  }
  outLen = cipherLen - pad;
  return true;
}

}  // namespace lily::core::crypto

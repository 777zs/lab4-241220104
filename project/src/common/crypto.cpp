// SHA-256 与加盐口令摘要的实现（对照 FIPS 180-4 的伪代码逐段
// 写）。
#include "common/crypto.h"

#include <cstdint>
#include <cstring>
#include <random>
#include <sstream>
#include <ctime>
#include <string>

namespace crypto {
namespace {

const unsigned int kK[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
  0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
  0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
  0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
  0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
  0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
  0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
  0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
  0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

inline unsigned int Rotr(unsigned int x, int n) {
  return (x >> n) | (x << (32 - n));
}
inline unsigned int Ch(unsigned int x, unsigned int y, unsigned int z) {
  return (x & y) ^ (~x & z);
}
inline unsigned int Maj(unsigned int x, unsigned int y, unsigned int z) {
  return (x & y) ^ (x & z) ^ (y & z);
}
inline unsigned int Ep0(unsigned int x) {
  return Rotr(x, 2) ^ Rotr(x, 13) ^ Rotr(x, 22);
}
inline unsigned int Ep1(unsigned int x) {
  return Rotr(x, 6) ^ Rotr(x, 11) ^ Rotr(x, 25);
}
inline unsigned int Sig0(unsigned int x) {
  return Rotr(x, 7) ^ Rotr(x, 18) ^ (x >> 3);
}
inline unsigned int Sig1(unsigned int x) {
  return Rotr(x, 17) ^ Rotr(x, 19) ^ (x >> 10);
}

std::string ToHex(const unsigned char* data, size_t len) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out += kDigits[data[i] >> 4];
    out += kDigits[data[i] & 0x0f];
  }
  return out;
}

void Transform(unsigned int h[8], const unsigned char* block) {
  unsigned int w[64];
  for (int i = 0; i < 16; ++i) {
    w[i] = (static_cast<unsigned int>(block[i * 4]) << 24) |
           (static_cast<unsigned int>(block[i * 4 + 1]) << 16) |
           (static_cast<unsigned int>(block[i * 4 + 2]) << 8) |
           (static_cast<unsigned int>(block[i * 4 + 3]));
  }
  for (int i = 16; i < 64; ++i) {
    w[i] = Sig1(w[i - 2]) + w[i - 7] + Sig0(w[i - 15]) + w[i - 16];
  }
  unsigned int a = h[0], b = h[1], c = h[2], d = h[3];
  unsigned int e = h[4], f = h[5], g = h[6], hh = h[7];
  for (int i = 0; i < 64; ++i) {
    unsigned int t1 = hh + Ep1(e) + Ch(e, f, g) + kK[i] + w[i];
    unsigned int t2 = Ep0(a) + Maj(a, b, c);
    hh = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d;
  h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

}  // namespace

std::string Sha256Hex(const std::string& text) {
  unsigned int h[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
  };
  std::string msg = text;
  uint64_t bits = static_cast<uint64_t>(msg.size()) * 8;
  msg.push_back(static_cast<char>(0x80));
  while (msg.size() % 64 != 56) msg.push_back('\0');
  for (int i = 7; i >= 0; --i) {
    msg.push_back(static_cast<char>((bits >> (i * 8)) & 0xff));
  }
  for (size_t off = 0; off < msg.size(); off += 64) {
    Transform(h, reinterpret_cast<const unsigned char*>(msg.data()) + off);
  }
  unsigned char digest[32];
  for (int i = 0; i < 8; ++i) {
    digest[i * 4] = static_cast<unsigned char>(h[i] >> 24);
    digest[i * 4 + 1] = static_cast<unsigned char>(h[i] >> 16);
    digest[i * 4 + 2] = static_cast<unsigned char>(h[i] >> 8);
    digest[i * 4 + 3] = static_cast<unsigned char>(h[i]);
  }
  return ToHex(digest, sizeof(digest));
}

std::string MakeSalt() {
  std::random_device rd;
  std::mt19937 gen(rd() ^ static_cast<unsigned>(time(NULL)));
  std::uniform_int_distribution<int> dist(0, 255);
  unsigned char buf[8];
  for (int i = 0; i < 8; ++i) buf[i] = static_cast<unsigned char>(dist(gen));
  return ToHex(buf, sizeof(buf));
}

std::string HashPassword(const std::string& plain, const std::string& salt) {
  std::string acc = salt + plain + salt;
  for (int i = 0; i < 1000; ++i) {
    acc = Sha256Hex(acc + salt);
  }
  return acc;
}

bool SecureEqual(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  unsigned char diff = 0;
  for (size_t i = 0; i < a.size(); ++i) {
    diff |= static_cast<unsigned char>(a[i] ^ b[i]);
  }
  return diff == 0;
}

}  // namespace crypto

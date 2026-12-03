#include "project10/io/sha256.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace project10::io {
namespace {
using Word = std::uint32_t;
using Block = std::array<unsigned char, 64>;

// NIST FIPS 180-4 §4.2.2、§5、§6.2
constexpr std::array<Word, 64> k{
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

Word rotate(Word x, int n) { return (x >> n) | (x << (32 - n)); }

void compress(std::array<Word, 8>& state, const unsigned char* block) {
  std::array<Word, 64> w{};
  for (std::size_t i = 0; i < 16; ++i)
    for (std::size_t j = 0; j < 4; ++j) w[i] = (w[i] << 8) | block[4 * i + j];
  for (std::size_t i = 16; i < w.size(); ++i) {
    const Word x = w[i - 15], y = w[i - 2];
    const Word s0 = rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3);
    const Word s1 = rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  auto [a, b, c, d, e, f, g, h] = state;
  for (std::size_t i = 0; i < w.size(); ++i) {
    const Word sum1 = rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25);
    const Word choice = (e & f) ^ (~e & g);
    const Word t1 = h + sum1 + choice + k[i] + w[i];
    const Word sum0 = rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22);
    const Word majority = (a & b) ^ (a & c) ^ (b & c);
    h = g; g = f; f = e; e = d + t1;
    d = c; c = b; b = a; a = t1 + sum0 + majority;
  }
  const std::array<Word, 8> next{a, b, c, d, e, f, g, h};
  for (std::size_t i = 0; i < state.size(); ++i) state[i] += next[i];
}
}

std::string sha256File(const std::filesystem::path& path) {
  if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
    throw std::invalid_argument("入力には通常のファイルが必要です: " + path.string());
  std::ifstream file(path, std::ios::binary);
  std::array<Word, 8> state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                           0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  std::array<unsigned char, 65536> buffer{};
  std::uint64_t bytes = 0;
  for (;;) {
    file.read(reinterpret_cast<char*>(buffer.data()), buffer.size());
    if (file.bad() || (file.fail() && !file.eof()))
      throw std::runtime_error("SHA-256の入力を読めません: " + path.string());
    const auto count = static_cast<std::size_t>(file.gcount());
    if (count > std::numeric_limits<std::uint64_t>::max() / 8 - bytes)
      throw std::overflow_error("SHA-256の入力が長すぎます。");
    bytes += count;
    std::size_t offset = 0;
    for (; offset + 64 <= count; offset += 64) compress(state, buffer.data() + offset);
    if (!file.eof()) continue;

    Block tail{};
    const auto rest = count - offset;
    for (std::size_t i = 0; i < rest; ++i) tail[i] = buffer[offset + i];
    tail[rest] = 0x80;
    if (rest >= 56) {
      compress(state, tail.data());
      tail.fill(0);
    }
    const auto bits = bytes * 8;
    for (int i = 0; i < 8; ++i) tail[63 - i] = static_cast<unsigned char>(bits >> (i * 8));
    compress(state, tail.data());
    break;
  }
  constexpr char hex[] = "0123456789abcdef";
  std::string result;
  for (const Word word : state)
    for (int shift = 28; shift >= 0; shift -= 4) result += hex[(word >> shift) & 15];
  return result;
}
}

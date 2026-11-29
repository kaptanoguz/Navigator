// src/ops/hash.cpp: navigator/properties.hpp checksum and digest engine (v0.2.0).
//
// Pure C++20 implementations of CRC32 (IEEE 802.3, reflected 0xEDB88320), MD5 (RFC 1321),
// SHA-1 (FIPS 180-4), SHA-256 and SHA-512 (FIPS 180-4). No OpenSSL or any other external
// library. compute_hashes() streams the file once and feeds every requested algorithm from the
// same buffer, honouring std::stop_token between chunks and reporting progress.
//
// Thread-safety: no shared mutable state; every call owns its hasher objects.
#include <array>
#include <bit>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <navigator/properties.hpp>

namespace navigator::properties {
namespace {

constexpr std::size_t kChunkBytes = std::size_t{1} << 20U; // 1 MiB read unit (cancel granularity)

constexpr std::array<char, 16> kHexDigits = {'0', '1', '2', '3', '4', '5', '6', '7',
                                             '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

void append_hex(std::string& out, std::uint8_t byte) {
    out.push_back(kHexDigits[byte >> 4U]);
    out.push_back(kHexDigits[byte & 0x0FU]);
}

// ---------------------------------------------------------------------------------------------
// CRC32
// ---------------------------------------------------------------------------------------------

constexpr std::array<std::uint32_t, 256> make_crc_table() {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256U; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) {
            c = (c & 1U) != 0U ? 0xEDB88320U ^ (c >> 1U) : c >> 1U;
        }
        table[i] = c;
    }
    return table;
}

constexpr std::array<std::uint32_t, 256> kCrcTable = make_crc_table();

class Hasher {
public:
    Hasher() = default;
    Hasher(const Hasher&) = delete;
    Hasher& operator=(const Hasher&) = delete;
    Hasher(Hasher&&) = delete;
    Hasher& operator=(Hasher&&) = delete;
    virtual ~Hasher() = default;
    virtual void update(const std::uint8_t* data, std::size_t len) = 0;
    [[nodiscard]] virtual std::string finish_hex() = 0;
};

class Crc32 final : public Hasher {
public:
    void update(const std::uint8_t* data, std::size_t len) override {
        std::uint32_t c = crc_;
        for (std::size_t i = 0; i < len; ++i) {
            c = kCrcTable[(c ^ data[i]) & 0xFFU] ^ (c >> 8U);
        }
        crc_ = c;
    }
    std::string finish_hex() override {
        const std::uint32_t v = crc_ ^ 0xFFFFFFFFU;
        std::string out;
        out.reserve(8);
        for (int shift = 24; shift >= 0; shift -= 8) {
            append_hex(out, static_cast<std::uint8_t>(v >> static_cast<unsigned>(shift)));
        }
        return out;
    }

private:
    std::uint32_t crc_ = 0xFFFFFFFFU;
};

// ---------------------------------------------------------------------------------------------
// Merkle–Damgård block buffering shared by MD5 / SHA-1 / SHA-256 (64-byte blocks) and SHA-512
// (128-byte blocks).
// ---------------------------------------------------------------------------------------------

template <std::size_t BlockSize> class BlockHasher : public Hasher {
public:
    void update(const std::uint8_t* data, std::size_t len) final {
        total_bytes_ += len;
        if (fill_ > 0) {
            const std::size_t take = std::min(len, BlockSize - fill_);
            std::memcpy(buffer_.data() + fill_, data, take);
            fill_ += take;
            data += take;
            len -= take;
            if (fill_ == BlockSize) {
                compress(buffer_.data());
                fill_ = 0;
            }
        }
        while (len >= BlockSize) {
            compress(data);
            data += BlockSize;
            len -= BlockSize;
        }
        if (len > 0) {
            std::memcpy(buffer_.data(), data, len);
            fill_ = len;
        }
    }

protected:
    virtual void compress(const std::uint8_t* block) = 0;

    // Appends 0x80, zero padding and the message bit length (`length_bytes` wide; little endian
    // for MD5, big endian otherwise), then compresses the final block(s).
    void pad(std::size_t length_bytes, bool little_endian) {
        const std::uint64_t bits = total_bytes_ * 8U;
        std::array<std::uint8_t, BlockSize * 2> tail{};
        std::size_t n = fill_;
        std::memcpy(tail.data(), buffer_.data(), fill_);
        tail[n++] = 0x80U;
        const std::size_t limit = BlockSize - length_bytes;
        const std::size_t total = n <= limit ? BlockSize : BlockSize * 2;
        // The top 64 bits of SHA-512's 128-bit length stay zero (files < 2^61 bytes).
        for (std::size_t i = 0; i < 8; ++i) {
            const auto byte = static_cast<std::uint8_t>(bits >> (8U * i));
            if (little_endian) {
                tail[total - length_bytes + i] = byte;
            } else {
                tail[total - 1 - i] = byte;
            }
        }
        compress(tail.data());
        if (total == BlockSize * 2) {
            compress(tail.data() + BlockSize);
        }
        fill_ = 0;
    }

private:
    std::array<std::uint8_t, BlockSize> buffer_{};
    std::size_t fill_ = 0;
    std::uint64_t total_bytes_ = 0;
};

[[nodiscard]] constexpr std::uint32_t load_be32(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24U) | (static_cast<std::uint32_t>(p[1]) << 16U) |
           (static_cast<std::uint32_t>(p[2]) << 8U) | static_cast<std::uint32_t>(p[3]);
}

[[nodiscard]] constexpr std::uint32_t load_le32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);
}

[[nodiscard]] constexpr std::uint64_t load_be64(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint64_t>(load_be32(p)) << 32U) | load_be32(p + 4);
}

void append_be32(std::string& out, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        append_hex(out, static_cast<std::uint8_t>(v >> static_cast<unsigned>(shift)));
    }
}

void append_le32(std::string& out, std::uint32_t v) {
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
        append_hex(out, static_cast<std::uint8_t>(v >> shift));
    }
}

// ---------------------------------------------------------------------------------------------
// MD5 (RFC 1321)
// ---------------------------------------------------------------------------------------------

constexpr std::array<std::uint32_t, 64> kMd5K = {
    0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU, 0xf57c0fafU, 0x4787c62aU, 0xa8304613U,
    0xfd469501U, 0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU, 0x6b901122U, 0xfd987193U,
    0xa679438eU, 0x49b40821U, 0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU, 0xd62f105dU,
    0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U, 0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
    0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU, 0xfffa3942U, 0x8771f681U, 0x6d9d6122U,
    0xfde5380cU, 0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U, 0x289b7ec6U, 0xeaa127faU,
    0xd4ef3085U, 0x04881d05U, 0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U, 0xf4292244U,
    0x432aff97U, 0xab9423a7U, 0xfc93a039U, 0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
    0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U, 0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU,
    0xeb86d391U};

constexpr std::array<unsigned, 64> kMd5S = {
    7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22, 5,  9,  14, 20, 5,  9,
    14, 20, 5,  9,  14, 20, 5,  9,  14, 20, 4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23,
    4,  11, 16, 23, 6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21};

class Md5 final : public BlockHasher<64> {
public:
    std::string finish_hex() override {
        pad(8, true);
        std::string out;
        out.reserve(32);
        for (const std::uint32_t v : h_) {
            append_le32(out, v);
        }
        return out;
    }

protected:
    void compress(const std::uint8_t* block) override {
        std::array<std::uint32_t, 16> m{};
        for (std::size_t i = 0; i < 16; ++i) {
            m[i] = load_le32(block + (i * 4));
        }
        std::uint32_t a = h_[0];
        std::uint32_t b = h_[1];
        std::uint32_t c = h_[2];
        std::uint32_t d = h_[3];
        for (std::size_t i = 0; i < 64; ++i) {
            std::uint32_t f = 0;
            std::size_t g = 0;
            if (i < 16) {
                f = (b & c) | (~b & d);
                g = i;
            } else if (i < 32) {
                f = (d & b) | (~d & c);
                g = (5 * i + 1) % 16;
            } else if (i < 48) {
                f = b ^ c ^ d;
                g = (3 * i + 5) % 16;
            } else {
                f = c ^ (b | ~d);
                g = (7 * i) % 16;
            }
            const std::uint32_t tmp = d;
            d = c;
            c = b;
            b = b + std::rotl(a + f + kMd5K[i] + m[g], static_cast<int>(kMd5S[i]));
            a = tmp;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
    }

private:
    std::array<std::uint32_t, 4> h_ = {0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U};
};

// ---------------------------------------------------------------------------------------------
// SHA-1
// ---------------------------------------------------------------------------------------------

class Sha1 final : public BlockHasher<64> {
public:
    std::string finish_hex() override {
        pad(8, false);
        std::string out;
        out.reserve(40);
        for (const std::uint32_t v : h_) {
            append_be32(out, v);
        }
        return out;
    }

protected:
    void compress(const std::uint8_t* block) override {
        std::array<std::uint32_t, 80> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = load_be32(block + (i * 4));
        }
        for (std::size_t i = 16; i < 80; ++i) {
            w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        std::uint32_t a = h_[0];
        std::uint32_t b = h_[1];
        std::uint32_t c = h_[2];
        std::uint32_t d = h_[3];
        std::uint32_t e = h_[4];
        for (std::size_t i = 0; i < 80; ++i) {
            std::uint32_t f = 0;
            std::uint32_t k = 0;
            if (i < 20) {
                f = (b & c) | (~b & d);
                k = 0x5A827999U;
            } else if (i < 40) {
                f = b ^ c ^ d;
                k = 0x6ED9EBA1U;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d);
                k = 0x8F1BBCDCU;
            } else {
                f = b ^ c ^ d;
                k = 0xCA62C1D6U;
            }
            const std::uint32_t tmp = std::rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = std::rotl(b, 30);
            b = a;
            a = tmp;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
    }

private:
    std::array<std::uint32_t, 5> h_ = {0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U,
                                       0xC3D2E1F0U};
};

// ---------------------------------------------------------------------------------------------
// SHA-256
// ---------------------------------------------------------------------------------------------

constexpr std::array<std::uint32_t, 64> kSha256K = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U,
    0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU,
    0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU,
    0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
    0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U,
    0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U,
    0xc67178f2U};

class Sha256 final : public BlockHasher<64> {
public:
    std::string finish_hex() override {
        pad(8, false);
        std::string out;
        out.reserve(64);
        for (const std::uint32_t v : h_) {
            append_be32(out, v);
        }
        return out;
    }

protected:
    void compress(const std::uint8_t* block) override {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = load_be32(block + (i * 4));
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 =
                std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3U);
            const std::uint32_t s1 =
                std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::array<std::uint32_t, 8> v = h_;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t s1 = std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25);
            const std::uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const std::uint32_t t1 = v[7] + s1 + ch + kSha256K[i] + w[i];
            const std::uint32_t s0 = std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22);
            const std::uint32_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const std::uint32_t t2 = s0 + maj;
            v[7] = v[6];
            v[6] = v[5];
            v[5] = v[4];
            v[4] = v[3] + t1;
            v[3] = v[2];
            v[2] = v[1];
            v[1] = v[0];
            v[0] = t1 + t2;
        }
        for (std::size_t i = 0; i < 8; ++i) {
            h_[i] += v[i];
        }
    }

private:
    std::array<std::uint32_t, 8> h_ = {0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                                       0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
};

// ---------------------------------------------------------------------------------------------
// SHA-512
// ---------------------------------------------------------------------------------------------

constexpr std::array<std::uint64_t, 80> kSha512K = {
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
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};

class Sha512 final : public BlockHasher<128> {
public:
    std::string finish_hex() override {
        pad(16, false);
        std::string out;
        out.reserve(128);
        for (const std::uint64_t v : h_) {
            append_be32(out, static_cast<std::uint32_t>(v >> 32U));
            append_be32(out, static_cast<std::uint32_t>(v));
        }
        return out;
    }

protected:
    void compress(const std::uint8_t* block) override {
        std::array<std::uint64_t, 80> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            w[i] = load_be64(block + (i * 8));
        }
        for (std::size_t i = 16; i < 80; ++i) {
            const std::uint64_t s0 =
                std::rotr(w[i - 15], 1) ^ std::rotr(w[i - 15], 8) ^ (w[i - 15] >> 7U);
            const std::uint64_t s1 =
                std::rotr(w[i - 2], 19) ^ std::rotr(w[i - 2], 61) ^ (w[i - 2] >> 6U);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::array<std::uint64_t, 8> v = h_;
        for (std::size_t i = 0; i < 80; ++i) {
            const std::uint64_t s1 =
                std::rotr(v[4], 14) ^ std::rotr(v[4], 18) ^ std::rotr(v[4], 41);
            const std::uint64_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const std::uint64_t t1 = v[7] + s1 + ch + kSha512K[i] + w[i];
            const std::uint64_t s0 =
                std::rotr(v[0], 28) ^ std::rotr(v[0], 34) ^ std::rotr(v[0], 39);
            const std::uint64_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const std::uint64_t t2 = s0 + maj;
            v[7] = v[6];
            v[6] = v[5];
            v[5] = v[4];
            v[4] = v[3] + t1;
            v[3] = v[2];
            v[2] = v[1];
            v[1] = v[0];
            v[0] = t1 + t2;
        }
        for (std::size_t i = 0; i < 8; ++i) {
            h_[i] += v[i];
        }
    }

private:
    std::array<std::uint64_t, 8> h_ = {
        0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
        0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL};
};

// ---------------------------------------------------------------------------------------------

[[nodiscard]] std::unique_ptr<Hasher> make_hasher(HashAlgorithm algo) {
    switch (algo) {
    case HashAlgorithm::Crc32: return std::make_unique<Crc32>();
    case HashAlgorithm::Md5: return std::make_unique<Md5>();
    case HashAlgorithm::Sha1: return std::make_unique<Sha1>();
    case HashAlgorithm::Sha256: return std::make_unique<Sha256>();
    case HashAlgorithm::Sha512: return std::make_unique<Sha512>();
    }
    return std::make_unique<Sha256>();
}

// Requested algorithms in enum order, duplicates and unknown values dropped; empty = all.
[[nodiscard]] std::vector<HashAlgorithm> normalize_algorithms(Span<const HashAlgorithm> in) {
    std::array<bool, kHashAlgorithmCount> want{};
    if (in.empty()) {
        want.fill(true);
    }
    for (const HashAlgorithm a : in) {
        const auto idx = static_cast<std::size_t>(a);
        if (idx < kHashAlgorithmCount) {
            want[idx] = true;
        }
    }
    std::vector<HashAlgorithm> out;
    for (std::size_t i = 0; i < kHashAlgorithmCount; ++i) {
        if (want[i]) {
            out.push_back(static_cast<HashAlgorithm>(i));
        }
    }
    return out;
}

struct HasherSet {
    std::vector<HashAlgorithm> algos;
    std::vector<std::unique_ptr<Hasher>> hashers;

    explicit HasherSet(Span<const HashAlgorithm> requested)
        : algos(normalize_algorithms(requested)) {
        hashers.reserve(algos.size());
        for (const HashAlgorithm a : algos) {
            hashers.push_back(make_hasher(a));
        }
    }

    void update(const std::uint8_t* data, std::size_t len) {
        for (const auto& h : hashers) {
            h->update(data, len);
        }
    }

    [[nodiscard]] std::vector<HashDigest> finish() {
        std::vector<HashDigest> out;
        out.reserve(algos.size());
        for (std::size_t i = 0; i < algos.size(); ++i) {
            out.push_back(HashDigest{algos[i], hashers[i]->finish_hex()});
        }
        return out;
    }
};

[[nodiscard]] ErrorCode code_for_errno(int err) {
    switch (err) {
    case ENOENT:
    case ENOTDIR: return ErrorCode::NotFound;
    case EACCES:
    case EPERM: return ErrorCode::PermissionDenied;
    case ENOMEM: return ErrorCode::OutOfMemory;
    default: return ErrorCode::IoError;
    }
}

class FdGuard {
public:
    explicit FdGuard(int fd) noexcept : fd_(fd) {}
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    FdGuard(FdGuard&&) = delete;
    FdGuard& operator=(FdGuard&&) = delete;
    ~FdGuard() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    [[nodiscard]] int get() const noexcept { return fd_; }

private:
    int fd_;
};

} // namespace

Result<HashResult> compute_hashes(const Path& file, Span<const HashAlgorithm> algorithms,
                                  const HashProgressCallback& on_progress,
                                  const std::stop_token& stop) {
    if (file.empty() || !file.is_absolute()) {
        return fail(ErrorCode::InvalidArgument, "hash: path must be absolute");
    }
    if (stop.stop_requested()) {
        return fail(ErrorCode::Cancelled, "hash: cancelled");
    }
    const FdGuard fd(::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK));
    if (fd.get() < 0) {
        const int err = errno;
        return fail(code_for_errno(err), "hash: cannot open " + file.native() + ": " +
                                             std::strerror(err)); // NOLINT(concurrency-mt-unsafe)
    }
    struct stat st {};
    if (::fstat(fd.get(), &st) != 0) {
        const int err = errno;
        return fail(code_for_errno(err), "hash: cannot stat " + file.native());
    }
    if (!S_ISREG(st.st_mode)) {
        return fail(ErrorCode::InvalidArgument, "hash: not a regular file: " + file.native());
    }
    // Clear O_NONBLOCK (it only guarded against FIFOs blocking the open).
    const int flags = ::fcntl(fd.get(), F_GETFL);
    if (flags >= 0) {
        (void)::fcntl(fd.get(), F_SETFL, flags & ~O_NONBLOCK);
    }
    (void)::posix_fadvise(fd.get(), 0, 0, POSIX_FADV_SEQUENTIAL);

    HasherSet set(algorithms);
    HashProgress progress;
    progress.bytes_total = static_cast<std::uint64_t>(st.st_size);
    if (on_progress) {
        on_progress(progress);
    }
    std::vector<std::uint8_t> buffer(kChunkBytes);
    for (;;) {
        if (stop.stop_requested()) {
            return fail(ErrorCode::Cancelled, "hash: cancelled");
        }
        const ssize_t n = ::read(fd.get(), buffer.data(), buffer.size());
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            const int err = errno;
            return fail(ErrorCode::IoError,
                        "hash: read failed: " + file.native() + ": " +
                            std::strerror(err)); // NOLINT(concurrency-mt-unsafe)
        }
        if (n == 0) {
            break;
        }
        set.update(buffer.data(), static_cast<std::size_t>(n));
        progress.bytes_done += static_cast<std::uint64_t>(n);
        if (progress.bytes_done > progress.bytes_total) {
            progress.bytes_total = progress.bytes_done; // the file grew while hashing
        }
        if (on_progress) {
            on_progress(progress);
        }
    }
    HashResult result;
    result.path = file;
    result.bytes_hashed = progress.bytes_done;
    result.digests = set.finish();
    return result;
}

HashResult compute_hashes_memory(Span<const std::uint8_t> data,
                                 Span<const HashAlgorithm> algorithms) {
    HasherSet set(algorithms);
    set.update(data.data(), data.size());
    HashResult result;
    result.bytes_hashed = data.size();
    result.digests = set.finish();
    return result;
}

} // namespace navigator::properties

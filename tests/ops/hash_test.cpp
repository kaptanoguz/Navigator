// tests/ops/hash_test.cpp: src/ops/hash.cpp against published test vectors (RFC 1321, FIPS 180-4
// examples, the CRC-32 "123456789" check value). Files live in temporary fixtures only (S16).
#include <array>
#include <cstdint>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <navigator/properties.hpp>

#include "support.hpp"

namespace {

using navigator::ErrorCode;
using navigator::ops::test::Fixture;
using navigator::properties::compute_hashes;
using navigator::properties::compute_hashes_memory;
using navigator::properties::HashAlgorithm;
using navigator::properties::HashProgress;
using navigator::properties::HashResult;

HashResult hash_text(std::string_view text) {
    const auto* p = reinterpret_cast<const std::uint8_t*>(text.data()); // NOLINT
    return compute_hashes_memory({p, text.size()});
}

std::string digest(const HashResult& r, HashAlgorithm a) {
    const auto v = r.find(a);
    REQUIRE(v.has_value());
    if (!v.has_value()) {
        return {};
    }
    return std::string(*v);
}

struct Vector {
    std::string_view input;
    std::string_view crc32;
    std::string_view md5;
    std::string_view sha1;
    std::string_view sha256;
    std::string_view sha512;
};

constexpr std::array<Vector, 3> kVectors = {{
    {"", "00000000", "d41d8cd98f00b204e9800998ecf8427e", "da39a3ee5e6b4b0d3255bfef95601890afd80709",
     "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
     "cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877e"
     "ec2f63b931bd47417a81a538327af927da3e"},
    {"abc", "352441c2", "900150983cd24fb0d6963f7d28e17f72",
     "a9993e364706816aba3e25717850c26c9cd0d89d",
     "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
     "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3fe"
     "ebbd454d4423643ce80e2a9ac94fa54ca49f"},
    {"The quick brown fox jumps over the lazy dog", "414fa339", "9e107d9d372bb6826bd81d3542a419d6",
     "2fd4e1c67a2d28fced849ee1bb76e7391b93eb12",
     "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592",
     "07e547d9586f6a73f73fbac0435ed76951218fb7d0c8d788a309d785436bbb642e93a252a954f23912547d1e8a3b"
     "5ed6e1bfd7097821233fa0538f3db854fee6"},
}};

} // namespace

TEST_CASE("hash: known vectors for every algorithm", "[ops][hash]") {
    for (const Vector& v : kVectors) {
        const HashResult r = hash_text(v.input);
        INFO("input: \"" << v.input << '"');
        CHECK(r.digests.size() == 5);
        CHECK(r.bytes_hashed == v.input.size());
        CHECK(digest(r, HashAlgorithm::Crc32) == v.crc32);
        CHECK(digest(r, HashAlgorithm::Md5) == v.md5);
        CHECK(digest(r, HashAlgorithm::Sha1) == v.sha1);
        CHECK(digest(r, HashAlgorithm::Sha256) == v.sha256);
        CHECK(digest(r, HashAlgorithm::Sha512) == v.sha512);
    }
}

TEST_CASE("hash: CRC-32 check value and padding boundaries", "[ops][hash]") {
    CHECK(digest(hash_text("123456789"), HashAlgorithm::Crc32) == "cbf43926");

    // 56 bytes: the length field no longer fits in the first block (two-block padding).
    const HashResult r56 = hash_text("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq");
    CHECK(digest(r56, HashAlgorithm::Sha256) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(digest(r56, HashAlgorithm::Sha1) == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");

    // 112 bytes: SHA-512's two-block padding case.
    const HashResult r112 =
        hash_text("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopq"
                  "klmnopqrlmnopqrsmnopqrstnopqrstu");
    CHECK(digest(r112, HashAlgorithm::Sha512) ==
          "8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b99de"
          "c4b5433ac7d329eeb6dd26545e96e55b874be909");
}

TEST_CASE("hash: one million 'a' streamed from a file", "[ops][hash]") {
    Fixture fx;
    const auto file = fx.file("million.bin", std::string(1'000'000, 'a'));
    std::vector<HashProgress> seen;
    auto r = compute_hashes(file, {}, [&](const HashProgress& p) { seen.push_back(p); });
    REQUIRE(r.has_value());
    CHECK(r->path == file);
    CHECK(r->bytes_hashed == 1'000'000);
    CHECK(digest(*r, HashAlgorithm::Md5) == "7707d6ae4e027c70eea2a935c2296f21");
    CHECK(digest(*r, HashAlgorithm::Sha1) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    CHECK(digest(*r, HashAlgorithm::Sha256) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    CHECK(digest(*r, HashAlgorithm::Sha512) ==
          "e718483d0ce769644e2e42c7bc15b4638e1f98b13b2044285632a803afa973ebde0ff244877ea60a4cb0432c"
          "e577c31beb009c5c2c49aa2e4eadb217ad8cc09b");
    REQUIRE_FALSE(seen.empty());
    CHECK(seen.front().bytes_done == 0);
    CHECK(seen.back().bytes_done == 1'000'000);
    CHECK(seen.back().bytes_total == 1'000'000);
    CHECK(seen.back().fraction() == 1.0);
}

TEST_CASE("hash: file and memory digests agree across chunk boundaries", "[ops][hash]") {
    Fixture fx;
    std::string data;
    data.reserve(3U * 1024U * 1024U + 17U);
    for (std::size_t i = 0; i < data.capacity(); ++i) {
        data.push_back(static_cast<char>((i * 131U + 7U) & 0xFFU));
    }
    const auto file = fx.file("pattern.bin", data);
    auto from_file = compute_hashes(file);
    REQUIRE(from_file.has_value());
    const HashResult from_mem = hash_text(data);
    CHECK(from_file->digests == from_mem.digests);
}

TEST_CASE("hash: algorithm subset, order and duplicates", "[ops][hash]") {
    const std::array algos = {HashAlgorithm::Sha256, HashAlgorithm::Crc32, HashAlgorithm::Sha256};
    const auto* p = reinterpret_cast<const std::uint8_t*>("abc"); // NOLINT
    const HashResult r = compute_hashes_memory({p, 3}, algos);
    REQUIRE(r.digests.size() == 2);
    CHECK(r.digests[0].algorithm == HashAlgorithm::Crc32);
    CHECK(r.digests[1].algorithm == HashAlgorithm::Sha256);
    CHECK_FALSE(r.find(HashAlgorithm::Md5).has_value());
    for (const auto& d : r.digests) {
        CHECK(d.hex.size() == navigator::properties::hash_hex_length(d.algorithm));
    }
}

TEST_CASE("hash: cancellation and errors", "[ops][hash]") {
    Fixture fx;
    const auto file = fx.file("big.bin", std::string(std::size_t{4} * 1024U * 1024U, 'x'));

    SECTION("stop requested before start") {
        std::stop_source src;
        src.request_stop();
        auto r = compute_hashes(file, {}, {}, src.get_token());
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::Cancelled);
    }
    SECTION("stop requested from the progress callback") {
        std::stop_source src;
        int calls = 0;
        auto r = compute_hashes(
            file, {},
            [&](const HashProgress& p) {
                ++calls;
                if (p.bytes_done > 0) {
                    src.request_stop();
                }
            },
            src.get_token());
        REQUIRE_FALSE(r.has_value());
        CHECK(r.error().code == ErrorCode::Cancelled);
        CHECK(calls >= 2);
    }
    SECTION("missing file, relative path and directory") {
        auto missing = compute_hashes(fx / "nope.bin");
        REQUIRE_FALSE(missing.has_value());
        CHECK(missing.error().code == ErrorCode::NotFound);
        auto rel = compute_hashes("relative.bin");
        REQUIRE_FALSE(rel.has_value());
        CHECK(rel.error().code == ErrorCode::InvalidArgument);
        auto dir = compute_hashes(fx.dir("folder"));
        REQUIRE_FALSE(dir.has_value());
        CHECK(dir.error().code == ErrorCode::InvalidArgument);
    }
}

TEST_CASE("hash: paste-to-compare helpers", "[ops][hash]") {
    using navigator::properties::hashes_match;
    using navigator::properties::normalize_hash_hex;
    CHECK(normalize_hash_hex("  CBF43926\n") == "cbf43926");
    CHECK(normalize_hash_hex("xyz").empty());
    CHECK(hashes_match("CBF43926", "cbf43926 "));
    CHECK_FALSE(hashes_match("", ""));
}

// Unit tests for the huff codec core (Catch2 v3). Synthetic data only.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <string>

#include "huff/codec.hpp"
#include "huff/integrity.hpp"

namespace {

using huff::EncodeResult;
using huff::HuffWork;
using huff::kHuffMaxBits;

// HuffWork is ~14 KiB; keep it off the test stack frames.
std::unique_ptr<HuffWork> make_work() { return std::make_unique<HuffWork>(); }

std::string rep(char c, std::size_t n) { return std::string(n, c); }

// Exact Kraft sum scaled by 2^kHuffMaxBits (integer arithmetic, no float).
std::uint64_t kraft_scaled(const HuffWork& w) {
    std::uint64_t sum = 0;
    for (int s = 0; s < 256; ++s)
        if (w.len[s]) sum += std::uint64_t{1} << (kHuffMaxBits - w.len[s]);
    return sum;
}

unsigned max_len(const HuffWork& w) {
    unsigned m = 0;
    for (int s = 0; s < 256; ++s) m = w.len[s] > m ? w.len[s] : m;
    return m;
}

unsigned used_symbols(const HuffWork& w) {
    unsigned n = 0;
    for (int s = 0; s < 256; ++s) n += w.len[s] != 0;
    return n;
}

// Same generator as tests/golden/run_golden.py halving_pow2_19.bin:
// weights 1,1,2,4,...,2^17 over 19 symbols -> plain max length 18.
std::string halving_pow2_19() {
    std::string s;
    for (int i = 0; i < 19; ++i) s += rep(static_cast<char>(0x41 + i), i == 0 ? 1u : (1u << (i - 1)));
    return s;
}

void check_round_trip(const std::string& in) {
    auto w = make_work();
    const EncodeResult r = huff::encode(in, *w);
    std::string out = "garbage";
    REQUIRE(huff::decode(r, *w, out));
    REQUIRE(out == in);
}

}  // namespace

TEST_CASE("round-trip across input shapes", "[roundtrip]") {
    check_round_trip("");
    check_round_trip("a");
    check_round_trip("hello, huffman world");
    check_round_trip(std::string("\0a\0b\0", 5));
    check_round_trip(rep('A', 4096));
    check_round_trip("B" + rep('A', 4095));
    check_round_trip(halving_pow2_19());

    std::string all;
    for (int rep_i = 0; rep_i < 16; ++rep_i)
        for (int c = 0; c < 256; ++c) all += static_cast<char>(c);
    check_round_trip(all);

    std::string pseudo;  // deterministic LCG bytes (synthetic)
    std::uint32_t x = 20261102u;
    for (int i = 0; i < 20000; ++i) {
        x = x * 1664525u + 1013904223u;
        pseudo += static_cast<char>((x >> 24) & 0x0F);  // 16-symbol skewed alphabet
    }
    check_round_trip(pseudo);
}

TEST_CASE("empty input is STORED with empty ENCODED", "[edge]") {
    auto w = make_work();
    const EncodeResult r = huff::encode("", *w);
    CHECK(r.stored);
    CHECK(r.raw_size == 0);
    CHECK(r.bits.empty());
    CHECK(used_symbols(*w) == 0);
}

TEST_CASE("single-symbol input gets a 1-bit code", "[edge]") {
    auto w = make_work();
    const EncodeResult r = huff::encode(rep('Z', 4096), *w);
    CHECK(used_symbols(*w) == 1);
    CHECK(w->len[static_cast<unsigned char>('Z')] == 1);
    CHECK(w->code[static_cast<unsigned char>('Z')] == 0);
    CHECK_FALSE(r.stored);  // 1 + 128 + 512 < 4096
    CHECK(r.bits == rep('0', 4096));

    // Tiny single-symbol input does not pay for the 128-byte table -> STORED.
    auto w2 = make_work();
    CHECK(huff::encode(rep('Z', 64), *w2).stored);
    check_round_trip(rep('Z', 64));
}

TEST_CASE("code lengths are limited to 15 bits by (x+1)/2 halving", "[maxlen]") {
    const std::string in = halving_pow2_19();
    std::uint64_t freq[256] = {};
    for (unsigned char c : in) freq[c]++;

    auto w = make_work();
    unsigned plain_max = 0;
    huff::plain_lengths(freq, *w, plain_max);
    CHECK(plain_max == 18);  // unrestricted tree is too deep ...

    huff::code_lengths_ws(freq, kHuffMaxBits, *w);
    CHECK(max_len(*w) == 15);  // ... and flattening lands exactly on the limit

    auto w2 = make_work();
    const EncodeResult r = huff::encode(in, *w2);
    CHECK(max_len(*w2) <= kHuffMaxBits);
    CHECK_FALSE(r.stored);
    check_round_trip(in);
}

TEST_CASE("Kraft sum is exactly 1 for complete codes", "[kraft]") {
    const std::string inputs[] = {
        "ab",
        "aab",
        "hello, huffman world",
        std::string("B") + rep('A', 4095),
        halving_pow2_19(),
    };
    for (const auto& in : inputs) {
        auto w = make_work();
        huff::encode(in, *w);
        CAPTURE(in.size());
        CHECK(kraft_scaled(*w) == (std::uint64_t{1} << kHuffMaxBits));
        CHECK(max_len(*w) <= kHuffMaxBits);
    }
    // Single symbol is the documented exception: one 1-bit code, Kraft = 1/2.
    auto w = make_work();
    huff::encode("zzzz", *w);
    CHECK(kraft_scaled(*w) == (std::uint64_t{1} << (kHuffMaxBits - 1)));
}

TEST_CASE("canonical codes: ties break by symbol, codes assigned by (length, symbol)", "[canonical]") {
    auto w = make_work();
    huff::encode("abcdabcd", *w);  // four equal weights -> all length 2
    for (char c : std::string("abcd")) CHECK(w->len[static_cast<unsigned char>(c)] == 2);
    CHECK(w->code[static_cast<unsigned char>('a')] == 0);
    CHECK(w->code[static_cast<unsigned char>('b')] == 1);
    CHECK(w->code[static_cast<unsigned char>('c')] == 2);
    CHECK(w->code[static_cast<unsigned char>('d')] == 3);
}

TEST_CASE("STORED / HUFFMAN boundary is strict (packed < raw)", "[mode]") {
    // Two symbols, 1 bit each: packed = varint(n) (2 bytes for n >= 128) + 128 + ceil(n/8).
    // These mirror the pinned golden vectors two_149.bin / two_150.bin.
    {
        auto w = make_work();
        const EncodeResult r = huff::encode("B" + rep('A', 148), *w);  // n = 149
        CHECK(r.raw_size == 149);
        CHECK(r.huff_bits == 149);
        CHECK(r.packed_size == 2 + 128 + 19);  // == n  -> not strictly smaller
        CHECK(r.stored);
        CHECK(r.bits.size() == 8 * 149);  // STORED: raw bytes, 8 bits each
    }
    {
        auto w = make_work();
        const EncodeResult r = huff::encode("B" + rep('A', 149), *w);  // n = 150
        CHECK(r.raw_size == 150);
        CHECK(r.packed_size == 2 + 128 + 19);  // 149 < 150 -> HUFFMAN
        CHECK_FALSE(r.stored);
        CHECK(r.bits.size() == 150);  // HUFFMAN: 1 bit per symbol here
    }
    check_round_trip("B" + rep('A', 148));
    check_round_trip("B" + rep('A', 149));
}

TEST_CASE("packed_size varint and rounding", "[mode]") {
    CHECK(huff::packed_size(0, 0) == 1 + 128);
    CHECK(huff::packed_size(127, 8) == 1 + 128 + 1);
    CHECK(huff::packed_size(128, 8) == 2 + 128 + 1);   // varint grows at 128
    CHECK(huff::packed_size(16384, 9) == 3 + 128 + 2);  // ... and at 2^14
    CHECK(huff::packed_size(1, 1) == 1 + 128 + 1);
}

TEST_CASE("decoder rejects malformed bitstrings", "[decode]") {
    auto w = make_work();
    const EncodeResult r = huff::encode(rep('x', 600) + "y", *w);
    REQUIRE_FALSE(r.stored);
    std::string out;
    CHECK(huff::canonical_decode(r.bits, w->len, r.raw_size, out));
    CHECK_FALSE(huff::canonical_decode(r.bits + "0", w->len, r.raw_size, out));            // trailing bits
    CHECK_FALSE(huff::canonical_decode(r.bits.substr(0, r.bits.size() - 1), w->len, r.raw_size, out));  // truncated
    std::string bad = r.bits;
    bad[3] = '2';
    CHECK_FALSE(huff::canonical_decode(bad, w->len, r.raw_size, out));                    // non-binary char
    CHECK_FALSE(huff::stored_decode("0101", out));                                         // not a multiple of 8
    CHECK_FALSE(huff::stored_decode("0101010x", out));
    CHECK(huff::stored_decode("01000001", out));
    CHECK(out == "A");

    std::uint8_t too_long[256] = {};
    too_long[0] = static_cast<std::uint8_t>(kHuffMaxBits + 1);
    CHECK_FALSE(huff::canonical_decode("0", too_long, 1, out));
}

TEST_CASE("integrity seam: SHA-256 known answers", "[integrity]") {
    CHECK(std::string(huff::integrity::kMetadataKey) == "INTEGRITY_HASH");
    CHECK(huff::integrity::hash("") == "sha256:e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(huff::integrity::hash("a") == "sha256:ca978112ca1bbdcafac231b39a23dc4da786eff8147c4e72b9807785afee48bb");
    CHECK(huff::integrity::hash("abc") == "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(huff::integrity::hash("foobar") ==
          "sha256:c3ab8ff13720e8ad9047dd39466b3c8974e592c2fa383d4a3960714caef0c4f2");
    // NIST FIPS 180-4 example: 448-bit message (padding spills into a second block).
    CHECK(huff::integrity::hash("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "sha256:248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // NIST FIPS 180-4 example: one million 'a' (many blocks).
    CHECK(huff::integrity::hash(std::string(1000000, 'a')) ==
          "sha256:cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST_CASE("integrity seam: value format is sha256:<64 lowercase hex>", "[integrity]") {
    const std::string h = huff::integrity::hash(std::string("\x00\xff\x80 mixed bytes", 15));
    REQUIRE(h.size() == 7 + 64);
    CHECK(h.compare(0, 7, "sha256:") == 0);
    for (std::size_t i = 7; i < h.size(); ++i) {
        const char c = h[i];
        CHECK(((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')));
    }
}

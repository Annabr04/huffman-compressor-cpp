// huff/codec.hpp - canonical, length-limited Huffman codec core (C++17).
//
// Mirrors CT-01's huffman.cpp: deterministic (weight, node id) tie-breaking,
// max code length 15 via (x+1)/2 frequency halving (no package-merge),
// DEFLATE-style canonical codes by (length, symbol), and ct01's STORED bypass
// (Huffman only if varint(n) + 128 + ceil(bits/8) < n; empty input is STORED).
//
// Scope: Entropy-stage + verification reference. ENCODED is an ASCII '0'/'1'
// bitstring; there is no packed binary, frame or CRC here.
//
// Room for the future P4 frame/packing module: add include/huff/frame.hpp +
// src/frame.cpp (binary packing, Kraft <= 1 / len <= 15 / padding checks on
// *received* data) next to this file; nothing here needs to change.
#pragma once

#include <cstdint>
#include <string>

namespace huff {

constexpr unsigned kHuffMaxBits = 15;  // ct01 kHuffMaxBits

struct HuffWork {  // subset of ct01::HuffWork, same layout semantics
    struct Node {
        std::uint64_t w;
        int l, r;
    };
    struct Item {
        std::uint64_t w;
        int id;
    };
    std::uint64_t f[256];  // flattened copy during length limiting
    Node nodes[511];
    Item heap[256];
    int leaf[256];
    unsigned depth[511];
    std::uint8_t len[256];
    std::uint16_t code[256];
    unsigned cnt[kHuffMaxBits + 1];
    unsigned next[kHuffMaxBits + 2];
};

// Unrestricted Huffman code lengths into w.len (single symbol -> 1 bit).
void plain_lengths(const std::uint64_t* f, HuffWork& w, unsigned& max_len);

// Length-limited lengths of `freq` into w.len (halves weights with (x+1)/2
// until the longest code is <= max_bits).
void code_lengths_ws(const std::uint64_t* freq, unsigned max_bits, HuffWork& w);

// DEFLATE-style canonical codes from `len` (length, then symbol order).
void canonical_codes(const std::uint8_t* len, std::uint16_t* code, HuffWork& w);

// ct01 Huffman stream size: varint(n) + 128-byte length table + ceil(bits/8).
std::uint64_t packed_size(std::uint64_t n, std::uint64_t bits);

// Append the low `nbits` of `value`, MSB first, as ASCII '0'/'1'.
void append_bits(std::string& out, unsigned value, unsigned nbits);

// Canonical (puff-style) decode of `count` symbols from an ASCII bitstring
// using only the code lengths. False on any malformed input (bad length,
// non-0/1 character, truncated or trailing bits).
bool canonical_decode(const std::string& bits, const std::uint8_t* len, std::uint64_t count,
                      std::string& out);

// Decode a STORED payload (8 bits per raw byte, MSB first).
bool stored_decode(const std::string& bits, std::string& out);

// ---- convenience layer used by the CLI and the unit tests ------------------

struct EncodeResult {
    bool stored = true;              // MODE=STORED (true) or MODE=HUFFMAN
    std::uint64_t raw_size = 0;      // input bytes
    std::uint64_t huff_bits = 0;     // sum(freq * len), valid in both modes
    std::uint64_t packed_size = 0;   // ct01 Huffman stream size (see above)
    std::string bits;                // ENCODED bitstring for the chosen mode
};

// Fills w.len / w.code and returns the chosen encoding of `input`.
EncodeResult encode(const std::string& input, HuffWork& w);

// Decodes `r` using only r.bits and w.len (never encoder-side state).
bool decode(const EncodeResult& r, const HuffWork& w, std::string& out);

}  // namespace huff

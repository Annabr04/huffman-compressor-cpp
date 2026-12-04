// codec.cpp - canonical, length-limited (max 15 bits) Huffman codec core.
//
// Code lengths mirror CT-01's src/lib/huffman.cpp (plain_lengths /
// code_lengths_ws / canonical_codes) exactly; the function bodies below are the
// verbatim P2 code moved out of main.cpp (Wave 1 refactor, zero codec drift).
// Entropy-stage + verification reference only: no frame, no CRC (P4).
//
// The relative include (rather than <huff/codec.hpp>) lets the legacy
// single-command build `g++ -std=c++17 -O2 HuffmanCompressor/src/main.cpp`
// keep working without an -I flag (see the amalgamation block in main.cpp).
#include "../include/huff/codec.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace huff {

// Unrestricted Huffman code lengths (deterministic tie-breaking by node index).
// Verbatim port of ct01 plain_lengths(): a binary min-heap over unique
// (weight, node id) keys. Leaves get ids in symbol order, merged nodes get the
// next id in creation order, so equal-weight ties never depend on
// std::priority_queue's implementation.
void plain_lengths(const std::uint64_t* f, HuffWork& w, unsigned& max_len) {
    using Node = HuffWork::Node;
    using Item = HuffWork::Item;
    auto less = [](const Item& x, const Item& y) { return x.w != y.w ? x.w < y.w : x.id < y.id; };
    Node* const nodes = w.nodes;
    Item* const heap = w.heap;
    std::size_t nn = 0, hn = 0;
    auto push = [&](Item it) {
        std::size_t i = hn++;
        heap[i] = it;
        while (i > 0) {
            const std::size_t parent = (i - 1) / 2;
            if (!less(heap[i], heap[parent])) break;
            std::swap(heap[i], heap[parent]);
            i = parent;
        }
    };
    auto pop = [&]() {
        const Item top = heap[0];
        heap[0] = heap[--hn];
        std::size_t i = 0;
        for (;;) {
            const std::size_t l = 2 * i + 1, r = l + 1;
            std::size_t m = i;
            if (l < hn && less(heap[l], heap[m])) m = l;
            if (r < hn && less(heap[r], heap[m])) m = r;
            if (m == i) break;
            std::swap(heap[i], heap[m]);
            i = m;
        }
        return top;
    };
    int* const leaf = w.leaf;
    for (int s = 0; s < 256; ++s) {
        leaf[s] = -1;
        if (f[s]) {
            leaf[s] = static_cast<int>(nn);
            nodes[nn++] = {f[s], -1, -1};
            push({f[s], leaf[s]});
        }
    }
    std::uint8_t* const len = w.len;
    std::fill(len, len + 256, std::uint8_t{0});
    max_len = 0;
    if (nn == 0) return;
    if (nn == 1) {  // single symbol: 1-bit code
        for (int s = 0; s < 256; ++s)
            if (leaf[s] >= 0) len[s] = 1;
        max_len = 1;
        return;
    }
    while (hn > 1) {
        const Item a = pop();
        const Item b = pop();
        nodes[nn++] = {a.w + b.w, a.id, b.id};
        push({a.w + b.w, static_cast<int>(nn - 1)});
    }
    unsigned* const depth = w.depth;
    std::fill(depth, depth + 511, 0u);
    for (int i = static_cast<int>(nn) - 1; i >= 0; --i) {  // parents after children
        const Node& nd = nodes[static_cast<std::size_t>(i)];
        if (nd.l >= 0) {
            depth[static_cast<std::size_t>(nd.l)] = depth[static_cast<std::size_t>(i)] + 1;
            depth[static_cast<std::size_t>(nd.r)] = depth[static_cast<std::size_t>(i)] + 1;
        }
    }
    for (int s = 0; s < 256; ++s)
        if (leaf[s] >= 0) {
            const unsigned d = depth[static_cast<std::size_t>(leaf[s])];
            len[s] = static_cast<std::uint8_t>(d);
            max_len = std::max(max_len, d);
        }
}

// Length-limited lengths of `freq` into w.len (ct01 code_lengths_ws): if the
// longest code exceeds max_bits, halve every nonzero weight with (x+1)/2 and
// retry. Converges (all ones -> balanced tree, depth <= 8). No package-merge.
void code_lengths_ws(const std::uint64_t* freq, unsigned max_bits, HuffWork& w) {
    std::copy(freq, freq + 256, w.f);
    for (;;) {
        unsigned max_len = 0;
        plain_lengths(w.f, w, max_len);
        if (max_len <= max_bits) return;
        for (auto& x : w.f)
            if (x) x = (x + 1) / 2;
    }
}

// DEFLATE-style canonical codes, assigned by (length, symbol) (ct01 canonical_codes).
void canonical_codes(const std::uint8_t* len, std::uint16_t* code, HuffWork& w) {
    unsigned* const bl_count = w.cnt;
    std::fill(bl_count, bl_count + kHuffMaxBits + 1, 0u);
    for (int s = 0; s < 256; ++s) bl_count[len[s]]++;
    bl_count[0] = 0;
    unsigned* const next = w.next;
    std::fill(next, next + kHuffMaxBits + 2, 0u);
    unsigned c = 0;
    for (unsigned bits = 1; bits <= kHuffMaxBits; ++bits) {
        c = (c + bl_count[bits - 1]) << 1;
        next[bits] = c;
    }
    for (int s = 0; s < 256; ++s)
        if (len[s]) code[s] = static_cast<std::uint16_t>(next[len[s]]++);
}

// Size ct01's Huffman stream would have: varint(n) + 128-byte length table +
// packed code bits. ct01 takes Huffman only if this is strictly smaller than
// the raw input; otherwise (>=, or empty input) it takes the stored branch.
std::uint64_t packed_size(std::uint64_t n, std::uint64_t bits) {
    std::uint64_t vlen = 1;
    for (std::uint64_t v = n; v >= 0x80; v >>= 7) ++vlen;
    return vlen + 128 + (bits + 7) / 8;
}

void append_bits(std::string& out, unsigned value, unsigned nbits) {
    for (unsigned b = nbits; b-- > 0;) out += ((value >> b) & 1u) ? '1' : '0';
}

// Canonical (puff-style) decode of `count` symbols from an ASCII '0'/'1'
// bitstring, using only the code lengths. Returns false on any malformed input.
bool canonical_decode(const std::string& bits, const std::uint8_t* len, std::uint64_t count,
                      std::string& out) {
    unsigned cnt[kHuffMaxBits + 1] = {};
    for (int s = 0; s < 256; ++s)
        if (len[s] > kHuffMaxBits) return false;
        else cnt[len[s]]++;
    cnt[0] = 0;
    unsigned offs[kHuffMaxBits + 2] = {};
    for (unsigned b = 1; b <= kHuffMaxBits; ++b) offs[b + 1] = offs[b] + cnt[b];
    unsigned char sym[256] = {};
    for (int s = 0; s < 256; ++s)
        if (len[s]) sym[offs[len[s]]++] = static_cast<unsigned char>(s);
    unsigned start[kHuffMaxBits + 1] = {};
    for (unsigned b = 2; b <= kHuffMaxBits; ++b) start[b] = start[b - 1] + cnt[b - 1];
    std::size_t pos = 0;
    out.clear();
    out.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t k = 0; k < count; ++k) {
        int code = 0, first = 0;
        bool found = false;
        for (unsigned b = 1; b <= kHuffMaxBits; ++b) {
            if (pos >= bits.size()) return false;
            const char c = bits[pos++];
            if (c != '0' && c != '1') return false;
            code |= (c == '1');
            const int n = static_cast<int>(cnt[b]);
            if (code - first < n) {
                out += static_cast<char>(sym[start[b] + static_cast<unsigned>(code - first)]);
                found = true;
                break;
            }
            first = (first + n) << 1;
            code <<= 1;
        }
        if (!found) return false;
    }
    return pos == bits.size();  // no trailing bits
}

bool stored_decode(const std::string& bits, std::string& out) {
    if (bits.size() % 8) return false;
    out.clear();
    out.reserve(bits.size() / 8);
    for (std::size_t i = 0; i < bits.size(); i += 8) {
        unsigned v = 0;
        for (std::size_t j = 0; j < 8; ++j) {
            const char c = bits[i + j];
            if (c != '0' && c != '1') return false;
            v = (v << 1) | (c == '1');
        }
        out += static_cast<char>(v);
    }
    return true;
}

EncodeResult encode(const std::string& input, HuffWork& w) {
    std::uint64_t freq[256] = {};
    for (unsigned char c : input) freq[c]++;

    code_lengths_ws(freq, kHuffMaxBits, w);
    std::fill(w.code, w.code + 256, std::uint16_t{0});
    canonical_codes(w.len, w.code, w);

    EncodeResult r;
    for (int s = 0; s < 256; ++s) r.huff_bits += freq[s] * w.len[s];
    r.raw_size = input.size();
    r.packed_size = packed_size(r.raw_size, r.huff_bits);
    // ct01 choose(smaller, huffman, stored): Huffman only if strictly smaller.
    r.stored = r.raw_size == 0 || r.packed_size >= r.raw_size;

    if (r.stored) {
        r.bits.reserve(static_cast<std::size_t>(r.raw_size * 8));
        for (unsigned char c : input) append_bits(r.bits, c, 8);
    } else {
        r.bits.reserve(static_cast<std::size_t>(r.huff_bits));
        for (unsigned char c : input) append_bits(r.bits, w.code[c], w.len[c]);
    }
    return r;
}

bool decode(const EncodeResult& r, const HuffWork& w, std::string& out) {
    return r.stored ? stored_decode(r.bits, out) : canonical_decode(r.bits, w.len, r.raw_size, out);
}

}  // namespace huff

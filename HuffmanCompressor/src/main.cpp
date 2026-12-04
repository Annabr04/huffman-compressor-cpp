// main.cpp - thin CLI over the huff codec (huff/codec.hpp) and the integrity
// seam (huff/integrity.hpp). The codec itself lives in codec.cpp.
//
// Build with CMake (preferred): see README.md. The legacy one-liner
//   g++ -std=c++17 -O2 -Wall -o huff HuffmanCompressor/src/main.cpp
// still works: unless the build system links the huff_codec library
// (HUFF_USE_LIBRARY, defined by CMake), the codec sources are pulled into this
// translation unit below.
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include "../include/huff/codec.hpp"
#include "../include/huff/integrity.hpp"

#ifndef HUFF_USE_LIBRARY
#include "codec.cpp"
#include "integrity.cpp"
#endif

#if defined(_WIN32)
#include <io.h>
static bool stdin_is_tty() { return _isatty(0) != 0; }
#else
#include <unistd.h>
static bool stdin_is_tty() { return isatty(0) != 0; }
#endif

int main(int argc, char* argv[]) {
    std::string inputText;
    bool diagnosticMode = false;
    std::string inputFile, outputFile, decodedFile, dumpCodesFile;

    // Simple arg parsing for device/app connection style
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--diagnostic" || arg == "-d") {
            diagnosticMode = true;
        } else if (arg == "--input" && i + 1 < argc) {
            inputFile = argv[++i];
        } else if (arg == "--output" && i + 1 < argc) {
            outputFile = argv[++i];
        } else if (arg == "--decoded-output" && i + 1 < argc) {
            decodedFile = argv[++i];   // test hook: raw decoded bytes
        } else if (arg == "--dump-codes" && i + 1 < argc) {
            dumpCodesFile = argv[++i]; // test hook: "sym len" per used symbol
        }
    }

    if (!inputFile.empty()) {
        std::ifstream in(inputFile, std::ios::binary);
        if (!in) {
            std::cerr << "Cannot open input file: " << inputFile << "\n";
            return 1;
        }
        std::stringstream buffer;
        buffer << in.rdbuf();
        inputText = buffer.str();
    } else {
        // P2: read all of stdin as bytes until EOF (no getline, so 0x0A and
        // everything after it are kept). POSIX streams have no text mode.
        // Prompt only for an interactive terminal, and on stderr, so piped
        // stdout stays clean.
        if (stdin_is_tty())
            std::cerr << "Enter data to compress, end with EOF (Ctrl-D) (or use --input file): " << std::flush;
        inputText.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    }

    // Empty input (empty --input file or empty stdin) is a valid round-trip:
    // MODE=STORED, empty ENCODED, rc 0.

    const std::string originalHash = huff::integrity::hash(inputText);
    std::cout << "Original integrity hash: " << originalHash << "\n";

    if (diagnosticMode) {
        std::cout << "[DIAGNOSTIC LOCK] Lossless mode enforced. Lossy transforms disabled.\n";
    }

    huff::HuffWork w{};  // fixed-size arena; no heap nodes
    const huff::EncodeResult enc = huff::encode(inputText, w);
    const bool stored = enc.stored;
    const std::string& encoded = enc.bits;
    const std::uint64_t rawSize = enc.raw_size;
    const std::uint64_t packedSize = enc.packed_size;

    // Round-trip integrity check (mimics CT-01 SHA-256 style verification):
    // decode from the bitstring + code lengths only, never from encoder state.
    std::string decoded;
    const bool decodeOk = huff::decode(enc, w, decoded);

    const std::string decodedHash = huff::integrity::hash(decoded);
    bool integrityPass = decodeOk && (decoded == inputText) && (decodedHash == originalHash);

    std::cout << "Mode: " << (stored ? "STORED" : "HUFFMAN") << " (huffman " << packedSize
              << " bytes vs raw " << rawSize << " bytes)\n";
    std::cout << "Integrity check: " << (integrityPass ? "PASS" : "FAIL") << "\n";
    std::cout << "Decoded hash: " << decodedHash << "\n";
    std::cout << "Messages checked: 1 | Passed: " << (integrityPass ? 1 : 0) << "\n";

    if (!outputFile.empty()) {
        std::ofstream out(outputFile, std::ios::binary);
        out << "DIAGNOSTIC_MODE=" << (diagnosticMode ? "true" : "false") << "\n";
        out << huff::integrity::kMetadataKey << "=" << originalHash << "\n";
        out << "MODE=" << (stored ? "STORED" : "HUFFMAN") << "\n";
        out << "ENCODED=" << encoded << "\n";
        out << "INTEGRITY=" << (integrityPass ? "PASS" : "FAIL") << "\n";
        out.close();
        std::cout << "Wrote compressed payload + metadata to " << outputFile << "\n";
    } else {
        std::cout << "Encoded bitstring (truncated if long): "
                  << encoded.substr(0, 200) << (encoded.size() > 200 ? "..." : "") << "\n";
    }

    if (!integrityPass) {
        std::cout << "[FAULT] Integrity failed. In production device mode this would fall back to uncompressed.\n";
    }

    if (!decodedFile.empty()) {
        std::ofstream d(decodedFile, std::ios::binary);
        d.write(decoded.data(), static_cast<std::streamsize>(decoded.size()));
    }
    if (!dumpCodesFile.empty()) {
        // Huffman code lengths ct01 would use (dumped in STORED mode too).
        std::ofstream d(dumpCodesFile, std::ios::binary);
        for (int s = 0; s < 256; ++s)
            if (w.len[s]) d << s << " " << static_cast<unsigned>(w.len[s]) << "\n";
    }

    return integrityPass ? 0 : 2;  // nonzero rc on any round-trip mismatch
}

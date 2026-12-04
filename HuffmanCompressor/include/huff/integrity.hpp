// huff/integrity.hpp - integrity-hash seam.
//
// Everything hash-specific lives behind two things so that swapping the
// algorithm is a mechanical change in integrity.cpp (+ this constant):
//   * kMetadataKey - the KEY of the hash line in the --output metadata file
//   * hash(data)   - the printed/stored VALUE (opaque string, compared with ==)
//
// SHA-256 (FIPS 180-4) via the self-contained src/sha256.hpp: key
// "INTEGRITY_HASH", value "sha256:<64 lowercase hex>". It detects accidental
// corruption only; it is not a MAC (see the README for the authenticity scope).
// No other key is emitted (the former FNV-1a "ORIGINAL_HASH" is gone).
#pragma once

#include <string>

namespace huff {
namespace integrity {

inline constexpr const char* kMetadataKey = "INTEGRITY_HASH";

// Integrity value of `data`, in the form printed on stdout and written after
// "<kMetadataKey>=" in the metadata file: "sha256:" + 64 lowercase hex digits.
std::string hash(const std::string& data);

}  // namespace integrity
}  // namespace huff

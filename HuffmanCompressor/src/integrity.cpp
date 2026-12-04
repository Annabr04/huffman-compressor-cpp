// integrity.cpp - SHA-256 integrity hash (sha256.hpp, self-contained, no external deps).
#include "../include/huff/integrity.hpp"

#include <string>

#include "sha256.hpp"

namespace huff {
namespace integrity {

// Printed and written as "sha256:<64 hex>". Not a MAC: detects accidental
// corruption only.
std::string hash(const std::string& data) { return "sha256:" + sha256::hex(sha256::hash(data)); }

}  // namespace integrity
}  // namespace huff

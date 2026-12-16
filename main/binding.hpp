#pragma once
#include <string>
#include <cstdint>
#include <cstring>
#include "mbedtls/sha256.h"
#include "mbedtls/base64.h"

namespace binding {
// Bind a profile to its Garmin identity using a 128-bit SHA-256 fingerprint.
inline std::string tag(const uint8_t* digest) {
    unsigned char text[26]{};
    size_t n = 0;
    if (mbedtls_base64_encode(text, sizeof(text), &n, digest, 16) || n != 24)
        return {};
    return "~" + std::string((const char*)text, 22);
}
inline std::string fingerprint(const std::string& id) {
    if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
        return {};
    uint8_t hash[32];
    if (mbedtls_sha256((const unsigned char*)id.data(), id.size(), hash, 0))
        return {};
    return tag(hash);
}
inline bool matches(const std::string& stored, const std::string& current) {
    if (stored.empty() || current.empty() ||
        current.find_first_not_of("0123456789") != std::string::npos)
        return false;
    // Numeric bindings from earlier firmware remain valid after an upgrade.
    return stored[0] == '~' ? stored == fingerprint(current) : stored == current;
}
} // namespace binding

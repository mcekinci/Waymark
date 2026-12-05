#pragma once
#include <cstdint>
namespace face_native {
constexpr std::int32_t status(std::int32_t output, std::int32_t member, bool present) {
    // For the hash-pinned original CSMBIOS ABI only: its constructor never
    // stores output into its E_FAIL member. Never mask a real WMI/COM error.
    if (output < 0) return output;
    if (member == static_cast<std::int32_t>(0x80004005u) && present) return output;
    return member;
}
constexpr bool has_inventory(std::int32_t status, unsigned records, bool malformed) {
    return status >= 0 && records != 0 && !malformed;
}
}

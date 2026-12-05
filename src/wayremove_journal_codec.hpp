#pragma once

#include <string>
#include <vector>

namespace wayremove_journal {

// ASCII fields preserve Windows names, including raw UTF-16 and embedded NULs in saved data.
inline std::string encodeFields(const std::vector<std::wstring>& fields) {
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded;
    for (const auto& field : fields) {
        for (wchar_t ch : field) {
            const auto unit = static_cast<unsigned>(ch);
            for (int shift = 12; shift >= 0; shift -= 4) encoded += digits[(unit >> shift) & 15];
        }
        encoded += '\n';
    }
    encoded += '.';
    return encoded;
}

inline bool decodeFields(const std::string& encoded, std::vector<std::wstring>& fields) {
    if (encoded.empty() || encoded.back() != '.') return false;
    std::vector<std::wstring> decoded;
    size_t begin = 0;
    while (begin + 1 < encoded.size()) {
        const size_t end = encoded.find('\n', begin);
        if (end == std::string::npos || (end - begin) % 4 != 0) return false;
        std::wstring field;
        field.reserve((end - begin) / 4);
        for (size_t index = begin; index < end;) {
            unsigned unit = 0;
            for (int digit = 0; digit != 4; ++digit) {
                const char ch = encoded[index++];
                if (ch >= '0' && ch <= '9') unit = (unit << 4) | (ch - '0');
                else if (ch >= 'a' && ch <= 'f') unit = (unit << 4) | (ch - 'a' + 10);
                else return false;
            }
            field += static_cast<wchar_t>(unit);
        }
        decoded.push_back(std::move(field));
        begin = end + 1;
    }
    fields = std::move(decoded);
    return true;
}

}

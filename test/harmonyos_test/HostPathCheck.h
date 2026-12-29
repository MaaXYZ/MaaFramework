#pragma once

#include <cctype>
#include <string_view>

namespace harmonyos_test
{
inline bool is_windows_native_absolute_path(std::string_view raw)
{
    if (raw.find('/') != std::string_view::npos) {
        return false;
    }
    const bool drive_absolute = raw.size() >= 3 && std::isalpha(static_cast<unsigned char>(raw[0])) != 0 && raw[1] == ':' && raw[2] == '\\';
    const bool unc_absolute = raw.size() >= 3 && raw[0] == '\\' && raw[1] == '\\' && raw[2] != '\\';
    if (!drive_absolute && !unc_absolute) {
        return false;
    }
    // Both `X:\...` (prefix len 2) and `\\server\...` (prefix len 2) must not
    // contain redundant consecutive backslashes starting at index 2.
    return raw.find("\\\\", 2) == std::string_view::npos;
}

inline bool is_native_absolute_host_path(std::string_view raw)
{
#ifdef _WIN32
    return is_windows_native_absolute_path(raw);
#else
    return !raw.empty() && raw.front() == '/' && raw.find('\\') == std::string_view::npos && raw.find("//") == std::string_view::npos;
#endif
}
} // namespace harmonyos_test

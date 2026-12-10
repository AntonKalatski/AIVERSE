#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

namespace aiverse::build {

inline std::string quote(const std::filesystem::path& p) {
#if defined(_WIN32)
    return "\"" + p.string() + "\"";
#else
    std::string s = p.string(), o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
#endif
}

// remove_all for build trees. Gradle and CMake trees (app/build/intermediates, app/.cxx) go past MAX_PATH
// (260) on Windows, where remove_all with a plain path stops half way; the \\?\ form has no such limit.
// shortcut: MSVC only (the released Windows aiversebuild); MinGW's remove_all failed on \\?\ under Wine in CI,
// so it keeps the plain path and its 260 character limit; use Win32 calls there if a MinGW build ever ships.
inline std::uintmax_t removeTree(const std::filesystem::path& p, std::error_code& ec) {
#if defined(_MSC_VER)
    std::filesystem::path a = std::filesystem::absolute(p, ec);
    if (ec) return 0;
    a = a.lexically_normal();   // \\?\ takes backslashes only, no "." or ".."
    if (!a.has_filename() && a.has_relative_path()) a = a.parent_path();   // "dir\" -> "dir"
    std::wstring w = a.wstring();
    if (w.rfind(L"\\\\?\\", 0) == 0) return std::filesystem::remove_all(w, ec);
    if (w.rfind(L"\\\\", 0) == 0) return std::filesystem::remove_all(L"\\\\?\\UNC\\" + w.substr(2), ec);   // \\server\share
    return std::filesystem::remove_all(L"\\\\?\\" + w, ec);
#else
    return std::filesystem::remove_all(p, ec);
#endif
}
inline std::uintmax_t removeTree(const std::filesystem::path& p) {
    std::error_code ec;
    std::uintmax_t n = removeTree(p, ec);
    if (ec) throw std::filesystem::filesystem_error("remove_all", p, ec);
    return n;
}

} // namespace aiverse::build

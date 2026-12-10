#include "fsutil.h"
#include <cstring>

FILE* fopen_u(const std::filesystem::path& p, const char* mode) {
#ifdef _WIN32
    std::wstring m(mode, mode + strlen(mode));
    return _wfopen(p.c_str(), m.c_str());
#else
    return fopen(p.c_str(), mode);
#endif
}

std::filesystem::path path_from_utf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

std::string path_to_utf8(const std::filesystem::path& p) {
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#endif

std::filesystem::path exe_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    return std::filesystem::path(std::wstring(buf, n)).parent_path();
#else
    return std::filesystem::current_path();
#endif
}

std::vector<std::string> utf8_args(int argc, char** argv) {
    std::vector<std::string> v;
#ifdef _WIN32
    int n = 0;
    if (wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n)) {
        for (int i = 0; i < n; ++i) v.push_back(path_to_utf8(std::filesystem::path(w[i])));
        LocalFree(w);
        return v;
    }
#endif
    for (int i = 0; i < argc; ++i) v.push_back(argv[i]);
    return v;
}

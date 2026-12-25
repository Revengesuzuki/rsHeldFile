#include "windows_util.hpp"

#include <vector>

std::wstring wide(std::string_view s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string utf8(std::wstring_view s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::string systemText(DWORD error) {
    wchar_t buf[512];
    DWORD n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, buf, 512, nullptr);
    return utf8({buf, n});
}

std::wstring fullPath(const std::wstring& p) {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetFullPathNameW(p.c_str(), (DWORD)buf.size(), buf.data(), nullptr);
    std::wstring full(buf.data(), n);
    n = GetLongPathNameW(full.c_str(), buf.data(), (DWORD)buf.size());
    if (n && n < buf.size()) full.assign(buf.data(), n);
    while (full.size() > 3 && full.back() == L'\\') full.pop_back();
    return full;
}

static std::wstring volumeOf(const std::wstring& path) {
    std::vector<wchar_t> buf(32768);
    return GetVolumePathNameW(path.c_str(), buf.data(), (DWORD)buf.size()) ? buf.data() : L"";
}

std::string driveInfo(const std::wstring& path) {
    std::wstring volume = volumeOf(path);
    wchar_t type[64] = L"unknown file system";
    GetVolumeInformationW(volume.c_str(), nullptr, 0, nullptr, nullptr, nullptr, type, 64);
    while (!volume.empty() && volume.back() == L'\\') volume.pop_back();
    return utf8(volume) + " " + utf8(type);
}

bool sameDrive(const std::wstring& a, const std::wstring& b) { return _wcsicmp(volumeOf(a).c_str(), volumeOf(b).c_str()) == 0; }

std::string windowsVersion() {
    // GetVersionEx lies to programs without a manifest, ntdll does not
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    if (auto f = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) f(&v);
    return "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber);
}

bool removeTree(const std::wstring& dir) {
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, 0);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring name = f.cFileName;
            if (name == L"." || name == L"..") continue;
            std::wstring path = dir + L"\\" + name;
            bool folder = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, link = f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
            if (folder && !link) { removeTree(path); continue; }
            if (!link && (f.dwFileAttributes & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
            folder ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    return RemoveDirectoryW(dir.c_str());
}

bool makeNewFolder(std::wstring& path) {
    std::wstring first = path;
    for (int n = 2; !CreateDirectoryW(path.c_str(), nullptr); n++) {
        if (GetLastError() != ERROR_ALREADY_EXISTS || n > 1000) return false;
        path = first + L"-" + std::to_wstring(n);
    }
    return true;
}

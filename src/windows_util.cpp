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
    if (n >= buf.size()) return p;   // longer than Windows allows, so no call will find it
    std::wstring full(buf.data(), n);
    n = GetLongPathNameW(full.c_str(), buf.data(), (DWORD)buf.size());
    if (n && n < buf.size()) full.assign(buf.data(), n);
    while (full.size() > 3 && full.back() == L'\\') full.pop_back();
    return full;
}

std::wstring finalPath(const std::wstring& p) {
    const std::wstring full = fullPath(p);
    HANDLE h = CreateFileW(full.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return full;
    std::vector<wchar_t> buf(32768);
    const DWORD n = GetFinalPathNameByHandleW(h, buf.data(), (DWORD)buf.size(), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (!n || n >= buf.size()) return full;
    std::wstring out(buf.data(), n);
    if (out.starts_with(L"\\\\?\\UNC\\")) out.replace(0, 7, L"\\");
    else if (out.starts_with(L"\\\\?\\")) out.erase(0, 4);
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();
    return out;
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

bool within(const std::wstring& folder, const std::wstring& other) {
    const std::wstring start = other.ends_with(L"\\") ? other : other + L"\\";   // "C:\\" has one already
    return _wcsnicmp((folder + L"\\").c_str(), start.c_str(), start.size()) == 0;
}

std::string windowsVersion() {
    // GetVersionEx lies to programs without a manifest, ntdll does not
    using Fn = LONG(WINAPI*)(OSVERSIONINFOW*);
    OSVERSIONINFOW v{};
    v.dwOSVersionInfoSize = sizeof v;
    if (auto f = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) f(&v);
    return "Windows " + std::to_string(v.dwMajorVersion) + "." + std::to_string(v.dwMinorVersion) + "." + std::to_string(v.dwBuildNumber);
}

// Paths longer than 260 characters need this in front.
static std::wstring longPath(const std::wstring& p) {
    if (p.starts_with(L"\\\\?\\")) return p;
    return p.starts_with(L"\\\\") ? L"\\\\?\\UNC" + p.substr(1) : L"\\\\?\\" + p;
}

// A file may be a hard link to one of the user's, say in the cache of a package manager. Both have
// the same attributes, so the read-only one comes back after this name is gone.
static void removeFile(const std::wstring& path, DWORD attributes) {
    if (!(attributes & FILE_ATTRIBUTE_READONLY)) {
        DeleteFileW(path.c_str());
        return;
    }
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool shared = !GetFileInformationByHandle(h, &info) || info.nNumberOfLinks > 1;
    FILE_BASIC_INFO basic{};   // zero leaves the times alone
    basic.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    SetFileInformationByHandle(h, FileBasicInfo, &basic, sizeof basic);
    const bool gone = DeleteFileW(path.c_str());
    basic.FileAttributes = attributes & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE);
    if (shared || !gone) SetFileInformationByHandle(h, FileBasicInfo, &basic, sizeof basic);
    CloseHandle(h);
}

bool removeTree(const std::wstring& dir) {
    // Without recursion: a test can nest thousands of folders.
    struct Folder {
        size_t parent;
        std::wstring name;
    };
    std::vector<Folder> folders = {{0, longPath(dir)}};
    auto pathOf = [&](size_t i) {
        std::vector<size_t> chain = {i};
        while (i) chain.push_back(i = folders[i].parent);
        std::wstring path;
        for (size_t n = chain.size(); n-- > 0;) path += (path.empty() ? L"" : L"\\") + folders[chain[n]].name;
        return path;
    };
    for (size_t next = 0; next < folders.size(); next++) {
        const std::wstring here = pathOf(next);
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileExW((here + L"\\*").c_str(), FindExInfoBasic, &f, FindExSearchNameMatch, nullptr, 0);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            const std::wstring name = f.cFileName, path = here + L"\\" + name;
            if (name == L"." || name == L"..") continue;
            const bool folder = f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, link = f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT;
            if (folder && !link) folders.push_back({next, name});
            else if (folder) RemoveDirectoryW(path.c_str());
            else removeFile(path, f.dwFileAttributes);
        } while (FindNextFileW(h, &f));
        FindClose(h);
    }
    bool all = true;
    for (size_t i = folders.size(); i-- > 0;) {
        const std::wstring path = pathOf(i);
        all = RemoveDirectoryW(path.c_str());
        if (!all && GetLastError() == ERROR_ACCESS_DENIED) {   // a read-only folder
            SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
            all = RemoveDirectoryW(path.c_str());
        }
    }
    return all;
}

bool makeNewFolder(std::wstring& path) {
    std::wstring first = path;
    for (int n = 2; !CreateDirectoryW(path.c_str(), nullptr); n++) {
        if (GetLastError() != ERROR_ALREADY_EXISTS || n > 1000) return false;
        path = first + L"-" + std::to_wstring(n);
    }
    return true;
}

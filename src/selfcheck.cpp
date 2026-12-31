#include "selfcheck.hpp"

#include "holder.hpp"
#include "windows_util.hpp"

static bool writeFile(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_NEW, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n;
    WriteFile(h, "x", 1, &n, nullptr);
    CloseHandle(h);
    return true;
}

static std::string checkIn(const std::wstring& dir, bool allowDelete, bool tell) {
    Holder holder(allowDelete, 5000, {}, tell);
    std::string error;
    if (!holder.start({dir}, error)) return error;
    if (!writeFile(dir + L"\\held.txt")) return "cannot write there: " + systemText(GetLastError());
    for (int i = 0; i < 300 && holder.heldSoFar() == 0; i++) Sleep(10);
    if (holder.heldSoFar() == 0) return "a new file was not noticed within 3 seconds";

    // Renaming a file held without delete sharing gives 32. Replacing a held file gives 5 either way.
    BOOL moved;
    DWORD wanted = allowDelete ? ERROR_ACCESS_DENIED : ERROR_SHARING_VIOLATION;
    if (allowDelete) {
        if (!writeFile(dir + L"\\other.txt")) return "cannot write there: " + systemText(GetLastError());
        moved = MoveFileExW((dir + L"\\other.txt").c_str(), (dir + L"\\held.txt").c_str(), MOVEFILE_REPLACE_EXISTING);
    } else {
        moved = MoveFileExW((dir + L"\\held.txt").c_str(), (dir + L"\\moved.txt").c_str(), 0);
    }
    DWORD e = moved ? 0 : GetLastError();
    if (moved) return "a held file could still be renamed or replaced";
    if (e != wanted) return "expected error " + std::to_string(wanted) + " on a held file, got " + std::to_string(e);
    return {};
}

std::string selfCheck(const std::wstring& parent, bool allowDelete, bool tell) {
    std::wstring dir = parent + L"\\rsheldfile-check-" + std::to_wstring(GetCurrentProcessId());
    if (!makeNewFolder(dir)) return "cannot create " + utf8(dir) + ": " + systemText(GetLastError());
    std::string problem = checkIn(dir, allowDelete, tell);
    removeTree(dir);
    return problem;
}

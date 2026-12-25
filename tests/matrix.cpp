// Measures what Windows returns for a call on a file that is held open, and compares it with
// the table in the README. Run it alone to see the numbers: matrix.exe [folder]
#include <windows.h>

#include <cstdio>
#include <string>

using std::wstring;

static bool put(const wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n;
    WriteFile(h, "x", 1, &n, nullptr);
    CloseHandle(h);
    return true;
}

static HANDLE hold(const wstring& path, bool allowDelete) {
    return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | (allowDelete ? FILE_SHARE_DELETE : 0), nullptr, OPEN_EXISTING, 0, nullptr);
}

static DWORD result(BOOL ok) { return ok ? 0 : GetLastError(); }

// What Rust's standard library does since version 1.85: when a plain replace is denied, it asks with POSIX
// semantics, which NTFS allows as long as every open handle shares delete.
static DWORD renameAsRust(const wstring& from, const wstring& to) {
    DWORD first = result(MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING));
    if (first != ERROR_ACCESS_DENIED) return first;
    HANDLE h = CreateFileW(from.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return first;
    struct {   // FILE_RENAME_INFO with room for the name
        DWORD flags;
        HANDLE root;
        DWORD bytes;
        wchar_t name[MAX_PATH];
    } info{3, nullptr, (DWORD)(to.size() * sizeof(wchar_t)), {}};   // replace, POSIX
    to.copy(info.name, MAX_PATH - 1);
    BOOL ok = SetFileInformationByHandle(h, (FILE_INFO_BY_HANDLE_CLASS)22, &info, sizeof info);   // FileRenameInfoEx
    CloseHandle(h);
    return ok ? 0 : first;
}

// Each call gets a new folder with the held file "held" and a second file "other".
using Call = DWORD (*)(const wstring& dir);

struct Row {
    const char* name;
    Call call;
    int shared, strict;   // the README's numbers, -1 for a row that is not in it
};

static const Row rows[] = {
    {"rename the held file", [](const wstring& d) { return result(MoveFileExW((d + L"\\held").c_str(), (d + L"\\new").c_str(), 0)); }, 0, 32},
    {"rename another file onto it", [](const wstring& d) { return result(MoveFileExW((d + L"\\other").c_str(), (d + L"\\held").c_str(), MOVEFILE_REPLACE_EXISTING)); }, 5, 5},
    {"rename another file onto it, as Rust does", [](const wstring& d) { return renameAsRust(d + L"\\other", d + L"\\held"); }, 0, 5},
    {"rename its folder", [](const wstring& d) { return result(MoveFileExW(d.c_str(), (d + L"-new").c_str(), 0)); }, 5, 5},
    {"delete it", [](const wstring& d) { return result(DeleteFileW((d + L"\\held").c_str())); }, 0, 32},
    {"delete it, then remove its folder", [](const wstring& d) {
         DeleteFileW((d + L"\\held").c_str());
         DeleteFileW((d + L"\\other").c_str());
         return result(RemoveDirectoryW(d.c_str()));
     }, 0, 145},
    {"write it again (CREATE_ALWAYS)", [](const wstring& d) { return result(put(d + L"\\held")); }, -1, -1},
    {"delete it, then make it again", [](const wstring& d) {
         DeleteFileW((d + L"\\held").c_str());
         return result(put(d + L"\\held"));
     }, -1, -1},
    {"ReplaceFile onto it", [](const wstring& d) { return result(ReplaceFileW((d + L"\\held").c_str(), (d + L"\\other").c_str(), nullptr, 0, nullptr, nullptr)); }, -1, -1},
};

// A temp file that deletes itself when it is closed, as Python's NamedTemporaryFile makes on
// Windows. Its name stays taken until the holder lets go.
static DWORD deleteOnClose(const wstring& dir, bool allowDelete, bool& held) {
    wstring path = dir + L"\\temp";
    HANDLE own = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    HANDLE other = hold(path, allowDelete);
    held = other != INVALID_HANDLE_VALUE;
    CloseHandle(own);
    DWORD e = result(put(path));
    if (held) CloseHandle(other);
    return e;
}

int wmain(int argc, wchar_t** argv) {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    wstring root = argc > 1 ? argv[1] : wstring(temp) + L"rsheldfile-matrix-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(root.c_str(), nullptr);
    int wrong = 0, n = 0;
    printf("%-52s %8s %8s\n", "error code while another program holds the file", "shared", "strict");
    for (const Row& r : rows) {
        DWORD got[2];
        for (bool strict : {false, true}) {
            wstring dir = root + L"\\" + std::to_wstring(n++);
            CreateDirectoryW(dir.c_str(), nullptr);
            put(dir + L"\\held");
            put(dir + L"\\other");
            HANDLE h = hold(dir + L"\\held", !strict);
            got[strict] = r.call(dir);
            CloseHandle(h);
        }
        bool differs = r.shared >= 0 && ((int)got[0] != r.shared || (int)got[1] != r.strict);
        wrong += differs;
        printf("%-52s %8lu %8lu%s\n", r.name, got[0], got[1], differs ? "  the README says something else" : "");
    }
    bool sharedHeld, strictHeld;
    DWORD a = deleteOnClose(root, true, sharedHeld), b = deleteOnClose(root, false, strictHeld);
    bool differs = !sharedHeld || a != ERROR_ACCESS_DENIED || strictHeld || b != 0;
    wrong += differs;
    printf("%-52s %8lu %8s%s\n", "close a self-deleting temp file, then make it again", a, strictHeld ? "held" : "not held", differs ? "  the README says something else" : "");
    if (argc <= 1) _wsystem((L"rmdir /s /q \"" + root + L"\"").c_str());
    return wrong != 0;
}

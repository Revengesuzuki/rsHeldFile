// matrix.exe dir : what each operation returns while another handle is open on the file
#include <windows.h>
#include <cstdio>
#include <string>
using namespace std;
static wstring D;
static void put(const wstring& p, const char* s) { HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 7, 0, CREATE_ALWAYS, 0, 0); DWORD n; WriteFile(h, s, 1, &n, 0); CloseHandle(h); }
int wmain(int, wchar_t** v) {
    D = v[1]; const DWORD shares[] = {7, 3, 1, 0}; const char* sn[] = {"RWD", "RW", "R", "none"};
    const char* ops[] = {"rename held file", "rename onto held file", "delete held file", "delete then recreate", "delete then remove folder", "rename parent folder", "overwrite (CREATE_ALWAYS)", "open for read", "ReplaceFile onto held"};
    for (int s = 0; s < 4; s++) for (int o = 0; o < 9; o++) {
        wstring sub = D + L"\\m" + to_wstring(s) + L"_" + to_wstring(o); CreateDirectoryW(sub.c_str(), 0);
        wstring a = sub + L"\\a", b = sub + L"\\b"; put(a, "a"); if (o == 1 || o == 8) put(b, "b");
        HANDLE h = CreateFileW((o == 1 || o == 8 ? b : a).c_str(), GENERIC_READ, shares[s], 0, OPEN_EXISTING, 0, 0);
        BOOL ok = 0; HANDLE x = INVALID_HANDLE_VALUE; SetLastError(0);
        switch (o) {
        case 0: case 1: ok = MoveFileExW(a.c_str(), b.c_str(), 1); break;
        case 2: ok = DeleteFileW(a.c_str()); break;
        case 3: DeleteFileW(a.c_str()); x = CreateFileW(a.c_str(), GENERIC_WRITE, 7, 0, CREATE_NEW, 0, 0); ok = x != INVALID_HANDLE_VALUE; break;
        case 4: DeleteFileW(a.c_str()); ok = RemoveDirectoryW(sub.c_str()); break;
        case 5: ok = MoveFileExW(sub.c_str(), (sub + L"x").c_str(), 0); break;
        case 6: x = CreateFileW(a.c_str(), GENERIC_WRITE, 7, 0, CREATE_ALWAYS, 0, 0); ok = x != INVALID_HANDLE_VALUE; break;
        case 7: x = CreateFileW(a.c_str(), GENERIC_READ, 7, 0, OPEN_EXISTING, 0, 0); ok = x != INVALID_HANDLE_VALUE; break;
        case 8: ok = ReplaceFileW(b.c_str(), a.c_str(), 0, 0, 0, 0); break;
        }
        DWORD e = ok ? 0 : GetLastError(); if (x != INVALID_HANDLE_VALUE) CloseHandle(x);
        printf("holder shares %-4s | %-27s | %lu\n", sn[s], ops[o], e); CloseHandle(h);
    }
    return 0;
}

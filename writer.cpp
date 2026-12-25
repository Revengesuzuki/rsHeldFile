// writer.exe dir count bytes delete|rename|replace : writes files the way atomic writers do and counts errors by code
#include <windows.h>
#include <cstdio>
#include <map>
#include <string>
int wmain(int c, wchar_t** v) {
    std::wstring d = v[1]; int n = _wtoi(v[2]), bytes = _wtoi(v[3]); std::wstring m = v[4];
    std::string data(bytes, 'x'); std::map<DWORD, int> err; LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); double sum = 0;
    std::wstring dst = d + L"\\target.txt";
    for (int i = 0; i < n; i++) {
        std::wstring tmp = d + L"\\w" + std::to_wstring(i) + L".tmp";
        QueryPerformanceCounter(&a);
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 3, 0, CREATE_NEW, 0, 0); DWORD w; WriteFile(h, data.data(), bytes, &w, 0); CloseHandle(h);
        BOOL ok = m == L"delete" ? DeleteFileW(tmp.c_str()) : MoveFileExW(tmp.c_str(), m == L"replace" ? dst.c_str() : (d + L"\\d" + std::to_wstring(i)).c_str(), MOVEFILE_REPLACE_EXISTING);
        DWORD e = ok ? 0 : GetLastError(); QueryPerformanceCounter(&b); sum += double(b.QuadPart - a.QuadPart) * 1e6 / f.QuadPart; err[e]++;
        Sleep(5);
    }
    printf("%ls %dB n=%d mean_us=%.0f", m.c_str(), bytes, n, sum / n); for (auto& [e, k] : err) printf(" err%lu=%d", e, k); puts(""); return 0;
}

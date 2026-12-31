// TAP program: tests that save a file and try a stopped rename again in different ways. "retry together" runs them at the same time.
#include <windows.h>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <thread>
#include <vector>
using std::wstring;
using Wait = std::function<bool(int, DWORD&)>;   // try number and time since the first try; how long to wait, or stop
static bool save(int k, const Wait& wait) {
    wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t);
    // each in a folder of its own, because the tool lets the fourth file with a similar name in one folder pass
    const wstring dir = wstring(t) + L"case-" + wchar_t(L'a' + k) + L"\\", from = dir + L"data.json.tmp", to = dir + L"data.json";
    CreateDirectoryW(dir.c_str(), nullptr);
    HANDLE h = CreateFileW(from.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD n; WriteFile(h, "x", 1, &n, nullptr); CloseHandle(h);
    Sleep(5);
    const ULONGLONG begin = GetTickCount64();
    for (int i = 0;; i++) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        DWORD ms = DWORD(GetTickCount64() - begin);
        if (!wait(i, ms)) return false;
        Sleep(ms);
    }
}
int main(int argc, char**) {
    struct Case { const char* name; Wait wait; };
    const std::vector<Case> cases = {
        {"fixed 10 x 20 ms", [](int i, DWORD& m) { m = 20; return i < 10; }},
        {"doubling 1 to 128 ms", [](int i, DWORD& m) { m = 1u << i; return i < 8; }},
        {"random up to 250 ms", [](int, DWORD& m) { static thread_local std::mt19937 g(std::random_device{}()); static thread_local DWORD next = 1; const bool on = m < 250; next = m ? next + next / 2 + g() % (next + 1) : 1; m = next; return on; }},
        {"deadline 200 ms", [](int, DWORD& m) { const bool on = m < 200; m = 10; return on; }}};
    std::vector<int> ok(cases.size());
    std::vector<std::thread> threads;
    for (int k = 0; k < (int)cases.size(); k++) {
        auto run = [&, k] { ok[k] = save(k, cases[k].wait); };
        if (argc > 1) threads.emplace_back(run); else run();
    }
    for (auto& t : threads) t.join();
    int bad = 0;
    for (int k = 0; k < (int)cases.size(); k++) printf("%sok %d - %s\n", ok[k] ? "" : "not ", k + 1, cases[k].name), bad |= !ok[k];
    printf("1..%d\n", (int)cases.size());
    return bad;
}

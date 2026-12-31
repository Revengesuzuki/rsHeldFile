// Looks at the program that makes one file after the other: when is it silent for 50 ms, and why?
// noisy_probe <rsheldfile.exe> <sample.exe> <folder>
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

using std::wstring;

static double now() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / f.QuadPart;
}

static double cpu() {   // of this thread, in ms
    FILETIME a, b, k, u;
    GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u);
    auto n = [](FILETIME x) { return ((unsigned long long)x.dwHighDateTime << 32 | x.dwLowDateTime) / 1e4; };
    return n(k) + n(u);
}

static std::atomic<bool> stop;
static std::atomic<int> made;

// The same loop as in "sample noisy", with a clock around each part
static void maker(wstring folder, const char* name) {
    double worst = 0, sum = 0, began = now();
    int silent = 0, n = 0, slow = 0;
    for (; !stop; n++, made++) {
        const double t0 = now(), c0 = cpu();
        HANDLE h = CreateFileW((folder + L"\\noise" + std::to_wstring(n)).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
        const double t1 = now();
        CloseHandle(h);
        const double t2 = now();
        while (now() - t2 < 5) {}
        const double t3 = now();
        sum += t2 - t0;
        worst = std::max(worst, t3 - t0);
        slow += t3 - t0 > 20;
        if (t3 - t0 > 50 && ++silent <= 12) printf("    %s at %.0f ms: silent for %.0f ms, create %.0f, close %.0f, pause %.0f, thread used %.0f ms of cpu\n", name, t0 - began, t3 - t0, t1 - t0, t2 - t1, t3 - t2, cpu() - c0);
    }
    printf("  %s: %d files in %.0f ms, create and close %.2f ms on average, worst round %.0f ms, %d rounds over 20 ms, %d over 50 ms\n", name, n, now() - began, sum / n, worst, slow, silent);
}

static DWORD run(const wstring& command) {
    wstring line = command;
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    si.hStdOutput = si.hStdError = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    PROCESS_INFORMATION pi{};
    DWORD exit = 99;
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exit);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(si.hStdOutput);
    return exit;
}

int wmain(int, wchar_t** argv) {
    const wstring tool = L"\"" + wstring(argv[1]) + L"\"", sample = L"\"" + wstring(argv[2]) + L"\"", base = argv[3];
    int k = 0;
    auto round = [&](const char* name, auto&& during) {
        const wstring folder = base + L"\\n" + std::to_wstring(k++);
        CreateDirectoryW(folder.c_str(), nullptr);
        stop = false, made = 0;
        std::thread t(maker, folder, name);
        Sleep(500);
        during(folder);
        stop = true;
        t.join();
        fflush(stdout);
    };
    for (int part = 0; part < 2; part++) {
        puts(part ? "after limit" : "before limit");
        for (int i = 0; i < 2; i++) round("alone", [](const wstring&) { Sleep(5000); });
        for (int i = 0; i < 4; i++)
            round("with use", [&](const wstring& folder) {
                const int already = made;
                const double from = now();
                run(tool + L" use --watch \"" + folder + L"\" -- " + sample + L" quiet");
                printf("  the tool ended after %.0f ms, %d files made meanwhile\n", now() - from, made - already);
            });
        if (!part) printf("limit: exit code %lu\n", run(tool + L" limit -- " + sample + L" limits"));
    }
    return 0;
}

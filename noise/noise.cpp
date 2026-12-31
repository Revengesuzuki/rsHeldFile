// How long does Holder::stop() take while another thread keeps making files, and where does the time go?
#include "../src/holder.hpp"
#include <cstdio>
static std::atomic<bool> quit;
static std::vector<double> madeAt;
static double ms() { static LARGE_INTEGER f; LARGE_INTEGER n; if (!f.QuadPart) QueryPerformanceFrequency(&f); QueryPerformanceCounter(&n); return n.QuadPart * 1000.0 / f.QuadPart; }
int wmain(int, wchar_t** a) {
    for (int tell = 0; tell < 2; tell++) for (int gap : {5, 15, 0}) for (int round = 0; round < 6; round++) {
        std::wstring dir = std::wstring(a[1]) + L"\\n" + std::to_wstring(tell) + L"-" + std::to_wstring(gap) + L"-" + std::to_wstring(round);
        CreateDirectoryW(dir.c_str(), nullptr);
        quit = false; madeAt.clear();
        Holder h(false, 200, {}, tell != 0);
        std::string e;
        if (!h.start({dir}, e)) { puts(e.c_str()); return 1; }
        std::thread noise([&] {
            if (!gap) { for (int i = 0; i < 3; i++) CloseHandle(CreateFileW((dir + L"\\x" + std::to_wstring(i)).c_str(), GENERIC_WRITE, 1, nullptr, CREATE_ALWAYS, 0, nullptr)); return; }
            for (int i = 0; !quit && i < 3000; i++) {
                HANDLE f = CreateFileW((dir + L"\\noise" + std::to_wstring(i)).c_str(), GENERIC_WRITE, 1, nullptr, CREATE_ALWAYS, 0, nullptr);
                if (f == INVALID_HANDLE_VALUE) printf("error %lu\n", GetLastError());
                CloseHandle(f); madeAt.push_back(ms());
                if (gap == 5) { for (double t = ms() + 5; ms() < t;) {} } else Sleep(5);
            }
        });
        Sleep(150);
        const double from = ms();
        h.stop();
        const double took = ms() - from;
        quit = true; noise.join();
        double widest = 0, last = from; int during = 0;
        for (double t : madeAt) if (t > from && t < from + took) { widest = t - last > widest ? t - last : widest; last = t; during++; }
        printf("NOISE tell %d gap %2d: stop took %7.1f ms, %4d files made meanwhile, widest gap %6.1f ms, %4zu events, %d lost, %d unheard\n", tell, gap, took, during, widest, h.events.size(), h.lostEvents, h.unheard);
    }
}

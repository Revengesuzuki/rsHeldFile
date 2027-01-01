// A small test program in TAP format. Some of its tests handle a held file badly on purpose.
#include <windows.h>

#include <cstdio>
#include <string>
#include <utility>

using std::wstring;

static wstring temp;
static int number = 0, bad = 0;

static void put(const wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD n;
    WriteFile(h, "data", 4, &n, nullptr);
    CloseHandle(h);
    Sleep(20);   // leaves time to open the file, so the result does not depend on speed
}

static void pause(int ms) {   // Sleep can take 15 ms longer
    LARGE_INTEGER f, from, now;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&from);
    do QueryPerformanceCounter(&now);
    while ((now.QuadPart - from.QuadPart) * 1000 < ms * f.QuadPart);
}

static const char* message(DWORD e) { return e == 5 ? "EPERM: operation not permitted" : e == 32 ? "EBUSY: resource busy or locked" : "UNKNOWN: unknown error"; }

static void result(const char* name, DWORD error, const char* call, const wstring& a, const wstring& b, const char* place) {
    printf("%sok %d - %s\n", error ? "not " : "", ++number, name);
    if (!error) return;
    bad++;
    printf("  ---\n  error: \"%s, %s '%ls'", message(error), call, a.c_str());
    if (!b.empty()) printf(" -> '%ls'", b.c_str());
    printf("\"\n  stack: |-\n    %s\n  ...\n", place);
}

static DWORD move(const wstring& a, const wstring& b) { return MoveFileExW(a.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING) ? 0 : GetLastError(); }

int wmain(int argc, wchar_t** argv) {
    wstring mode = argc > 1 ? argv[1] : L"";
    wchar_t buf[MAX_PATH];
    GetTempPathW(MAX_PATH, buf);
    temp = buf;
    if (mode == L"quiet") {
        result("no files", 0, "", L"", L"", "");
        return 0;
    }
    if (mode == L"limits") {   // three programs that try again for some time, by the clock
        for (auto [name, ms] : {std::pair("no patience", 0), std::pair("tries for 120 ms", 120), std::pair("tries for a second", 1000), std::pair("tries for a minute", 60000)}) {
            const wstring to = temp + L"saved-" + std::to_wstring(ms), from = to + L"-part";
            put(from);
            Sleep(20);
            const ULONGLONG end = GetTickCount64() + ms;
            bool ok;
            while (!(ok = MoveFileExW(from.c_str(), to.c_str(), 0)) && GetTickCount64() < end) Sleep(5);
            result(name, ok ? 0 : 32, "", L"", L"", "");
        }
        result("no files", 0, "", L"", L"", "");
        return 0;
    }
    if (mode == L"broken") {
        result("always fails", 1, "", L"", L"", "");
        return 1;
    }
    if (mode == L"chatter") {   // leaves a program behind that got out of the job and never stops printing
        if (argc == 2) {
            STARTUPINFOW si{};
            si.cb = sizeof si;
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            si.hStdOutput = si.hStdError = GetStdHandle(STD_OUTPUT_HANDLE);
            PROCESS_INFORMATION pi{};
            wstring line = L"\"" + wstring(argv[0]) + L"\" chatter on";
            const BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
            printf(ok ? "left one behind\n" : "cannot leave the job, error %lu\n", GetLastError());
            return 0;
        }
        DWORD n;
        for (const ULONGLONG end = GetTickCount64() + 60000; GetTickCount64() < end && WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), "x\n", 2, &n, nullptr);) {}
        return 0;
    }
    if (mode == L"places") {   // files in the temp folder and in the project, by turns
        for (int i = 0; i < 6; i++) put((i % 2 ? L"" : temp) + L"place" + std::to_wstring(i) + L".txt"), Sleep(60);
        for (int i = 0; i < 6; i++) DeleteFileW(((i % 2 ? L"" : temp) + L"place" + std::to_wstring(i) + L".txt").c_str());
        result("places", 0, "", L"", L"", "");
        return 0;
    }
    if (mode == L"deep") {   // folders in folders, far beyond the usual length of a path
        wstring inner = L"\\\\?\\" + temp + L"deep";
        for (int i = 0; i < 3000 && CreateDirectoryW(inner.c_str(), nullptr); i++) inner += L"\\d";
        result("deep", 0, "", L"", L"", "");
        return 0;
    }
    if (mode == L"sleep") {
        Sleep(60000);
        return 0;
    }
    if (mode == L"link") {   // sample link <folder>: leaves a link to that folder in the temp folder
        CreateDirectoryW((temp + L"inner").c_str(), nullptr);
        put(temp + L"inner\\readonly.txt");
        SetFileAttributesW((temp + L"inner\\readonly.txt").c_str(), FILE_ATTRIBUTE_READONLY);
        _wsystem((L"mklink /J \"" + temp + L"inner\\link\" \"" + argv[2] + L"\" >nul").c_str());
        bool made = GetFileAttributesW((temp + L"inner\\link\\keep.txt").c_str()) != INVALID_FILE_ATTRIBUTES;
        result("link made", made ? 0 : 1, "", L"", L"", "");
        return !made;
    }
    if (mode == L"crash") {
        result("before", 0, "", L"", L"", "");
        put(temp + L"c.txt");
        if (DWORD e = move(temp + L"c.txt", temp + L"d.txt")) {
            printf("panic: %s, rename '%ls'\n", message(e), (temp + L"c.txt").c_str());
            fflush(stdout);
            ExitProcess(3);
        }
        result("after", 0, "", L"", L"", "");
        return 0;
    }
    if (mode == L"hidden") {   // the program keeps the error of the failed rename to itself
        CreateDirectoryW((temp + L"TestHidden7").c_str(), nullptr);
        put(temp + L"TestHidden7\\data.json");
        put(temp + L"TestHidden7\\data.json.tmp-" + std::to_wstring(GetCurrentProcessId()));
        bool failed = move(temp + L"TestHidden7\\data.json.tmp-" + std::to_wstring(GetCurrentProcessId()), temp + L"TestHidden7\\data.json") != 0;
        printf(failed ? "not ok 1 - TestHidden\n  got status 500, want 200\n" : "ok 1 - TestHidden\n");

        // a folder with a held file in it
        wstring next = temp + L"TestFolder8\\snap.tmp-" + std::to_wstring(GetCurrentProcessId());
        CreateDirectoryW((temp + L"TestFolder8").c_str(), nullptr);
        CreateDirectoryW(next.c_str(), nullptr);
        put(next + L"\\meta.json");
        bool stuck = move(next, temp + L"TestFolder8\\snap") != 0;
        printf(stuck ? "not ok 2 - TestFolder\n  no snapshot found\n" : "ok 2 - TestFolder\n");

        // fails for another reason, and its output has the name of the file that TestHidden renames
        CreateDirectoryW((temp + L"other").c_str(), nullptr);
        put(temp + L"other\\data.json");
        HANDLE h = CreateFileW((temp + L"other\\data.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        bool busy = h == INVALID_HANDLE_VALUE;
        CloseHandle(h);
        printf(busy ? "not ok 3 - TestOther\n  no lock on data.json\n" : "ok 3 - TestOther\n");
        return failed || stuck || busy;
    }
    if (mode == L"folders") {   // renames a file right after making the folder it is in
        int moved = 0;
        for (int i = 0; i < 50; i++) {
            wstring dir = temp + L"fresh" + std::to_wstring(i);
            CreateDirectoryW(dir.c_str(), nullptr);
            CreateDirectoryW((dir + L"\\inner").c_str(), nullptr);
            put(dir + L"\\inner\\one.tmp");
            moved += move(dir + L"\\inner\\one.tmp", dir + L"\\inner\\one.txt") == 0;
        }
        result("fresh folders", moved != 50, "", L"", L"", "");
        return moved != 50;
    }
    if (mode == L"swapped") {   // moves a folder away, deletes it, and goes on with new folders next to it
        CreateDirectoryW((temp + L"base").c_str(), nullptr);
        CreateDirectoryW((temp + L"base\\one").c_str(), nullptr);
        CreateDirectoryW((temp + L"base\\one\\data").c_str(), nullptr);
        move(temp + L"base\\one\\data", temp + L"base\\one\\data.old");
        RemoveDirectoryW((temp + L"base\\one\\data.old").c_str());
        int moved = 0;
        for (int i = 0; i < 20; i++) {
            wstring dir = temp + L"base\\next" + std::to_wstring(i);
            CreateDirectoryW(dir.c_str(), nullptr);
            put(dir + L"\\one.tmp");
            moved += move(dir + L"\\one.tmp", dir + L"\\one.txt") == 0;
            DeleteFileW((dir + L"\\one.txt").c_str());
            RemoveDirectoryW(dir.c_str());
        }
        result("folders after a swap", moved != 20, "", L"", L"", "");
        return moved != 20;
    }
    if (mode == L"elsewhere") {   // sample elsewhere <folder>
        wstring a = argv[2] + wstring(L"\\e.tmp"), b = argv[2] + wstring(L"\\e.txt");
        DeleteFileW(a.c_str());   // left over from an earlier run
        put(a);
        result("save elsewhere", move(a, b), "rename", a, b, "save (lib/save.js:10:3)");
        return bad;
    }
    if (mode == L"by-hand") {   // sample by-hand <folder>: what a program with a window might do when somebody saves
        const wstring dir = argv[2] + wstring(L"\\");
        put(dir + L"once.json.tmp");
        move(dir + L"once.json.tmp", dir + L"once.json");
        put(dir + L"patient.json.tmp");
        for (int i = 0; i < 100 && move(dir + L"patient.json.tmp", dir + L"patient.json"); i++) Sleep(30);
        put(dir + L"source.new");
        Sleep(600);
        put(dir + L"target.dat");
        move(dir + L"source.new", dir + L"target.dat");
        put(dir + L"scratch.bin");
        DeleteFileW((dir + L"scratch.bin").c_str());
        CreateDirectoryW((dir + L"pack").c_str(), nullptr);
        put(dir + L"pack\\inner.txt");
        move(dir + L"pack", dir + L"packed");
        put(dir + L"sorry.cfg");
        move(dir + L"sorry.cfg", dir + L"sorry.old");
        Sleep(600);
        DeleteFileW((dir + L"sorry.cfg").c_str());
        put(dir + L"alone.log");
        HANDLE h = CreateFileW((dir + L"alone.log").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        put(temp + L"mine.part");
        move(temp + L"mine.part", temp + L"mine.done");
        put(dir + L"fine.txt");
        puts("the program ran");
        return 7;
    }
    if (mode == L"writes") {   // sample writes <folder>: writes in small pieces, closes the file and renames it at once
        int stopped = 0;
        for (int i = 0; i < 200; i++) {
            const wstring dir = argv[2] + wstring(L"\\w") + std::to_wstring(i) + L"\\";
            CreateDirectoryW(dir.c_str(), nullptr);
            HANDLE h = CreateFileW((dir + L"a.tmp").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, 0, nullptr);
            DWORD n;
            for (const ULONGLONG end = GetTickCount64() + 32; GetTickCount64() < end;) WriteFile(h, "data", 4, &n, nullptr);
            CloseHandle(h);
            stopped += move(dir + L"a.tmp", dir + L"a.txt") != 0;
        }
        printf("stopped %d of 200\n", stopped);
        return 0;
    }
    if (mode == L"aside") {   // sample aside <folder>: tries until the file has its other name
        const wstring dir = argv[2] + wstring(L"\\");
        put(dir + L"doc.txt");
        int stopped = 0;
        while (stopped < 100 && move(dir + L"doc.txt", dir + L"doc.bak")) stopped++, Sleep(30);
        printf("stopped %d times\n", stopped);
        return 0;
    }
    if (mode == L"twice") {   // sample twice <folder>: saves two times in quick succession
        int stopped = 0;
        for (int i = 0; i < 50; i++) {
            const wstring dir = argv[2] + wstring(L"\\t") + std::to_wstring(i) + L"\\";
            CreateDirectoryW(dir.c_str(), nullptr);
            for (const wchar_t* name : {L"1.new", L"2.new"}) CloseHandle(CreateFileW((dir + name).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr));
            Sleep(20);
            move(dir + L"1.new", dir + L"doc.txt");
            pause(3);
            stopped += move(dir + L"2.new", dir + L"doc.txt") != 0;
        }
        printf("stopped %d of 50\n", stopped);
        return 0;
    }
    if (mode == L"append") {   // sample append <folder>: writes a file and wants it for itself right after that
        int stopped = 0;
        for (int i = 0; i < 50; i++) {
            const wstring dir = argv[2] + wstring(L"\\a") + std::to_wstring(i) + L"\\";
            CreateDirectoryW(dir.c_str(), nullptr);
            HANDLE h = CreateFileW((dir + L"all.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr);
            pause(3);
            DWORD n;
            WriteFile(h, "data", 4, &n, nullptr);
            CloseHandle(h);
            pause(1);
            h = CreateFileW((dir + L"all.log").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (h == INVALID_HANDLE_VALUE) stopped++;
            else CloseHandle(h);
        }
        printf("stopped %d of 50\n", stopped);
        return 0;
    }
    if (mode == L"goes-on") {   // sample goes-on <folder>: saves one file, does not mind Ctrl+C and ends after 12 seconds
        SetConsoleCtrlHandler([](DWORD) -> BOOL { return TRUE; }, TRUE);
        const wstring dir = argv[2] + wstring(L"\\");
        put(dir + L"going.json.tmp");
        put(temp + L"in-use.txt");
        put(dir + L"ready");
        Sleep(12000);
        put(dir + L"went on");
        return 0;
    }
    if (mode == L"junit") {   // sample junit <file>
        put(temp + L"j.txt");
        DWORD e = move(temp + L"j.txt", temp + L"k.txt");
        FILE* f = _wfopen(argv[2], L"wb");
        fprintf(f, "<testsuite><testcase classname=\"S\" name=\"save\">");
        if (e) fprintf(f, "<failure message=\"rename %ls: %s\"/>", (temp + L"j.txt").c_str(), message(e));
        fprintf(f, "</testcase></testsuite>\n");
        fclose(f);
        return e != 0;
    }

    wstring a = temp + L"a.txt", b = temp + L"b.txt";
    put(a);
    result("rename without retry", move(a, b), "rename", a, b, "save (lib/save.js:10:3)");

    CreateDirectoryW((temp + L"r").c_str(), nullptr);
    put(temp + L"r\\target.txt");
    put(temp + L"r\\next.tmp");
    result("replace without retry", move(temp + L"r\\next.tmp", temp + L"r\\target.txt"), "rename", temp + L"r\\next.tmp", temp + L"r\\target.txt", "replace (lib/save.js:20:3)");

    CreateDirectoryW((temp + L"w").c_str(), nullptr);
    put(temp + L"w\\target.txt");
    put(temp + L"w\\next.tmp");
    DWORD e = 1;
    for (int i = 0; i < 100 && e; i++) {
        e = move(temp + L"w\\next.tmp", temp + L"w\\target.txt");
        if (e) Sleep(50);
    }
    result("replace with retry", e, "rename", temp + L"w\\next.tmp", temp + L"w\\target.txt", "retry (lib/save.js:30:3)");

    // gives up on the old name and tries a new one, ten times
    CreateDirectoryW((temp + L"n").c_str(), nullptr);
    e = 1;
    for (int i = 0; i < 10 && e; i++) {
        wstring t = temp + L"n\\try" + wstring(1, wchar_t(L'a' + i)) + L".tmp";
        put(t);
        e = move(t, temp + L"n\\final.txt");
    }
    result("retry with new names", e, "rename", temp + L"n", L"", "again (lib/save.js:40:3)");

    CreateDirectoryW((temp + L"t").c_str(), nullptr);
    put(temp + L"t\\old.txt");
    e = DeleteFileW((temp + L"t\\old.txt").c_str()) ? 0 : GetLastError();
    result("cleanup in the test", e, "unlink", temp + L"t\\old.txt", L"", "clean (test/save.test.js:5:3)");

    result("no files", 0, "", L"", L"", "");
    printf("1..%d\n", number);
    return bad != 0;
}

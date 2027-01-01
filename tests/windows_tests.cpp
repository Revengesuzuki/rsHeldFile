// Runs the real program against the sample tests.
// windows_tests <rsheldfile.exe> <sample.exe>
#include "../src/windows_util.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <thread>
#include <tuple>
#include <vector>

#include "check.hpp"

namespace fs = std::filesystem;

static fs::path work;
static std::wstring tool, sample;

struct Answer {
    int code;
    std::string text;
    bool has(const char* s) const { return text.find(s) != std::string::npos; }
};

static const char* left = "You can delete them later: ";   // the end of the line has the temp folder that "use" did not delete

static Answer call(const std::wstring& options, const std::wstring& test) {
    fs::path out = work / L"out.txt";
    // Without cmd, which would cut the command off at the end of its first line.
    std::wstring line = L"\"" + tool + L"\" " + options + (test.empty() ? L"" : L" -- " + test);
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = si.hStdError = CreateFileW(out.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inherit, CREATE_ALWAYS, 0, nullptr);
    PROCESS_INFORMATION pi{};
    DWORD exit = 99;
    if (CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        GetExitCodeProcess(pi.hProcess, &exit);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(si.hStdOutput);
    const int code = (int)exit;
    std::ifstream in(out, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    std::string text;
    for (char c : s.str())
        if (c != '\r') text += c;
    printf("\n> rsheldfile %ls -- %ls (exit %d)\n%s", options.c_str(), test.c_str(), code, text.c_str());
    if (const size_t at = text.find(left); at != std::string::npos && options.starts_with(L"use")) {
        const std::string folder = text.substr(at + strlen(left), text.find('\n', at) - at - strlen(left));
        CHECK(fs::path(folder).filename().string().starts_with("rsheldfile-") && !fs::is_empty(fs::path(folder) / "1"));
        removeTree(fs::path(folder).wstring());
    }
    return {code, text};
}

// The part of the report under one heading
static std::string section(const std::string& text, const std::string& title) {
    size_t at = text.find("\n" + title);
    if (at == std::string::npos) return {};
    size_t end = at + 1;
    for (;;) {   // up to the next line that starts at the left edge
        end = text.find('\n', end);
        if (end == std::string::npos) return text.substr(at);
        end++;
        if (end < text.size() && text[end] != ' ' && text[end] != '\n') return text.substr(at, end - at);
    }
}

static int count(const std::string& in, const std::string& what) {
    int n = 0;
    for (size_t at = 0; (at = in.find(what, at)) != std::string::npos; at++) n++;
    return n;
}

static void write(const fs::path& p, const char* text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

// Is this file in this part of the report, with this call?
static bool listed(const std::string& part, const std::string& file, const char* what) {
    const size_t at = part.find("\\" + file + "\n");
    return at != std::string::npos && part.substr(at, part.find("\n\n", at) - at).find(what) != std::string::npos;
}

// A program is used by hand, and nothing runs without a holder.
static void byHand() {
    const char *lost = "STOPPED BY A HELD FILE AND NOT DONE LATER", *unclear = "Stopped by a held file, and not clear", *later = "Stopped at first, and done a moment later";
    auto fresh = [](const wchar_t* name) {
        fs::path p = work / name;
        fs::create_directories(p);
        return p.wstring();
    };
    std::wstring dir = fresh(L"app strict");
    Answer a = call(L"use --watch \"" + dir + L"\"", sample + L" by-hand \"" + dir + L"\"");
    CHECK(a.code == 1 && a.has("the program ran") && a.has(left));
    std::string part = section(a.text, lost);
    CHECK(count(part, "a call to") == 6);
    CHECK(listed(part, "once.json.tmp", "rename the file (or delete it)"));
    CHECK(listed(part, "target.dat", "onto it"));
    CHECK(listed(part, "scratch.bin", "delete the file"));
    CHECK(listed(part, "inner.txt", "its folder"));
    CHECK(listed(part, "alone.log", "for writing"));
    CHECK(count(part, "%TEMP%\\mine.part\n") == 1);
    part = section(a.text, unclear);
    CHECK(count(part, "a call to") == 1 && listed(part, "sorry.cfg", "deleted"));
    part = section(a.text, later);
    CHECK(count(part, "a call to") == 1 && listed(part, "patient.json.tmp", "renamed"));
    CHECK(count(a.text, "stopped a call to") >= 8 && !a.has("fine.txt") && !a.has("did not tell"));

    dir = fresh(L"app shared");
    a = call(L"use --holder shared --watch \"" + dir + L"\"", sample + L" by-hand \"" + dir + L"\"");
    CHECK(a.code == 1);
    part = section(a.text, lost);
    CHECK(count(part, "a call to") == 3 && listed(part, "target.dat", "onto it") && listed(part, "inner.txt", "its folder") && listed(part, "alone.log", "for writing"));
    CHECK(section(a.text, unclear).empty() && section(a.text, later).empty() && !a.has("did not tell"));

    // hardly a notice gets lost if the rename follows the last write at once
    dir = fresh(L"app writes");
    a = call(L"use --all --watch \"" + dir + L"\"", sample + L" writes \"" + dir + L"\"");
    auto counts = [&](int of) {   // how many calls failed, and how many of them the report calls not done
        const size_t n = a.text.find(" of " + std::to_string(of) + "\n");
        std::pair<int, int> r = {n == std::string::npos ? 0 : atoi(a.text.c_str() + a.text.rfind(' ', n - 1)), count(section(a.text, lost), "a call to")};
        printf("%d calls stopped, %d told\n", r.first, r.second);
        return r;
    };
    auto [stopped, told] = counts(200);
    CHECK(stopped >= 100 && told <= stopped && told >= stopped * 97 / 100);

    // what happened to the file just before the call is no answer to what came of the call
    dir = fresh(L"app twice");
    a = call(L"use --all --skip *.new --watch \"" + dir + L"\"", sample + L" twice \"" + dir + L"\"");
    std::tie(stopped, told) = counts(50);
    CHECK(stopped >= 40 && told == stopped);
    // a file that gets a name that --skip leaves alone did get a new name
    dir = fresh(L"app aside");
    a = call(L"use --skip *.bak --watch \"" + dir + L"\"", sample + L" aside \"" + dir + L"\"");
    CHECK(a.code == 0 && !a.has("stopped 0 times") && listed(section(a.text, later), "doc.txt", "renamed"));
    dir = fresh(L"app append");
    a = call(L"use --all --watch \"" + dir + L"\"", sample + L" append \"" + dir + L"\"");
    std::tie(stopped, told) = counts(50);
    CHECK(stopped >= 40 && told == stopped);

    // a program that is one argument with a blank in it, as in the README
    dir = fresh(L"app path");
    fs::copy_file(sample.substr(1, sample.size() - 2), fs::path(dir) / L"my editor.exe");
    a = call(L"use --watch \"" + dir + L"\"", L"\"" + dir + L"\\my editor.exe\"");
    CHECK(a.code == 1 && a.has("not ok 1 - rename without retry"));
    a = call(L"run --runs 1 --dir \"" + dir + L"\"", L"\".\\my editor.exe\"");
    CHECK(a.code == 1 && a.has("rename without retry"));
    write(fs::path(dir) / "do it.cmd", "@echo the script ran\r\n");
    CHECK(call(L"use --watch \"" + dir + L"\"", L"\"" + dir + L"\\do it.cmd\"").has("the script ran"));

    // The end does not wait for other programs that go on in the folder. The tool stops after 50 ms without a new
    // file, or after two seconds. On some machines a single file takes 50 to 500 ms to make, also when this tool does
    // not run at all. So an early end is right only if there was such a silence, and that is looked up here.
    dir = fresh(L"app noisy");
    {
        std::atomic<bool> stop = false;
        std::mutex m;
        std::vector<double> times;   // when each file was made
        auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        std::thread other([&] {
            const double end = now() + 25000;
            for (int i = 0; !stop && now() < end; i++) {
                CloseHandle(CreateFileW((dir + L"\\noise" + std::to_wstring(i)).c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, 0, nullptr));
                const double made = now();
                {
                    std::lock_guard g(m);
                    times.push_back(made);
                }
                while (now() < made + 5) {}   // Sleep can take 15 ms longer
            }
        });
        Sleep(500);
        bool whole = false;   // did the tool meet a new file every few milliseconds until it gave up?
        for (int i = 0; i < 6 && !whole; i++) {
            const double from = now();
            call(L"use --watch \"" + dir + L"\"", sample + L" quiet");
            const double to = now();
            Sleep(600);   // the file after the silence has to be there too
            std::lock_guard g(m);
            double silence = 0;
            int made = 0;
            for (size_t k = 1; k < times.size(); k++) {
                if (times[k] < from || times[k - 1] > to) continue;
                made += times[k] <= to;
                silence = std::max(silence, times[k] - times[k - 1]);
            }
            if (!times.empty() && times.back() < to) silence = std::max(silence, now() - times.back());
            printf("ended after %.0f ms, %d files made meanwhile, none for %.0f ms\n", to - from, made, silence);
            whole = made > 100 && to - from >= 2000;
            CHECK(to - from < 10000);
            CHECK(whole || silence >= 40);   // a wait may end a little early
        }
        if (!whole) puts("This machine makes files too slowly to show that the tool gives up after two seconds.");
        stop = true;
        other.join();
    }

    // a link to a folder of many programs is that folder
    const std::wstring link = (work / L"app link").wstring();
    _wsystem((L"mklink /J \"" + link + L"\" \"" + _wgetenv(L"APPDATA") + L"\" >nul").c_str());
    a = call(L"use --watch \"" + link + L"\"", sample + L" quiet");
    CHECK(a.code == 2 && a.has("many programs save in"));
    RemoveDirectoryW(link.c_str());

    dir = fresh(L"app quiet");
    a = call(L"use --watch \"" + dir + L"\"", sample + L" quiet");
    CHECK(a.code == 2 && a.has("NOT TESTED: no new file could be held in") && !a.has(left));
    CHECK(call(L"use", sample + L" quiet").code == 2);
    CHECK(call(L"use --runs 1 --watch \"" + dir + L"\"", sample + L" quiet").code == 2);
    CHECK(call(L"use --watch \"" + dir + L"\"", L"").code == 2);
    CHECK(call(L"use --watch \"" + dir + L"\"", L"no-such-program-here").code == 2);
    for (const wchar_t* name : {L"SystemDrive", L"SystemRoot", L"USERPROFILE", L"APPDATA", L"LOCALAPPDATA"}) {
        a = call(std::wstring(L"use --watch \"") + _wgetenv(name) + L"\"", sample + L" quiet");
        CHECK(a.code == 2 && (a.has("many programs save in") || !wcscmp(name, L"SystemDrive")));
    }
    a = call(L"use --watch C:\\", sample + L" quiet");
    CHECK(a.code == 2 && a.has("many programs save in"));
}

// The tool is stopped in the middle, with Ctrl+C or by force.
static void stoppedEarly() {
    auto start = [](std::wstring line, DWORD flags) {
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = si.hStdError = CreateFileW((work / L"stopped.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, CREATE_ALWAYS, 0, nullptr);
        PROCESS_INFORMATION pi{};
        CHECK(CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &si, &pi));
        CloseHandle(si.hStdOutput);
        if (pi.hThread) CloseHandle(pi.hThread);
        return pi;
    };
    auto comes = [](const fs::path& p) {
        for (int i = 0; i < 1000 && !fs::exists(p); i++) Sleep(10);
        return fs::exists(p);
    };
    auto printed = [] {
        std::stringstream s;
        s << std::ifstream(work / L"stopped.txt", std::ios::binary).rdbuf();
        return s.str();
    };

    // "use" gives its report, and the program goes on. Ctrl+Break, because Ctrl+C cannot be sent to one group only.
    // The tool handles both in the same place.
    fs::path dir = work / L"app stopped";
    fs::create_directories(dir);
    PROCESS_INFORMATION pi = start(L"\"" + tool + L"\" use --watch \"" + dir.wstring() + L"\" -- " + sample + L" goes-on \"" + dir.wstring() + L"\"", CREATE_NEW_PROCESS_GROUP);
    CHECK(comes(dir / L"ready"));
    CHECK(GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId));
    CHECK(WaitForSingleObject(pi.hProcess, 8000) == WAIT_OBJECT_0);
    DWORD code = 99;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    const std::string text = printed();
    printf("\nuse, stopped with Ctrl+Break (exit %lu)\n%s", code, text.c_str());
    const char* stays = "Its temp folder stays, and you can delete it later: ";
    CHECK(code == 0 && text.find("The program is still running.") != std::string::npos);
    CHECK(!fs::exists(dir / L"went on"));
    CHECK(comes(dir / L"went on") && fs::file_size(dir / L"going.json.tmp") == 4);
    Sleep(500);
    if (const size_t at = text.find(stays); at != std::string::npos) {
        const fs::path left = text.substr(at + strlen(stays), text.find_first_of("\r\n", at) - at - strlen(stays));
        CHECK(left.filename().string().starts_with("rsheldfile-") && fs::exists(left / "1" / "in-use.txt"));
        removeTree(left.wstring());
    }

    // "run" is ended by force. The tests end with it, the project stays as it was, and nothing holds its files.
    fs::path project = work / L"cut off";
    fs::create_directories(project);
    write(project / "mine.txt", "mine");
    pi = start(L"\"" + tool + L"\" run --runs 1 --dir \"" + project.wstring() + L"\" -- " + sample + L" goes-on \"" + project.wstring() + L"\"", 0);
    CHECK(comes(project / L"ready"));
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 5000);
    const fs::path folder = work.parent_path() / (L"rsheldfile-" + std::to_wstring(pi.dwProcessId));
    CloseHandle(pi.hProcess);
    Sleep(13000);
    CHECK(!fs::exists(project / L"went on"));
    std::stringstream mine;
    mine << std::ifstream(project / "mine.txt").rdbuf();
    CHECK(mine.str() == "mine");
    CHECK(MoveFileExW((project / L"going.json.tmp").c_str(), (project / L"going.json").c_str(), 0));
    CHECK(fs::exists(folder));   // nobody was left to delete it, and the README says so
    CHECK(removeTree(folder.wstring()));
    CHECK(call(L"run --runs 1 --dir \"" + project.wstring() + L"\"", sample).code == 1);
}

// Nested folders, too long for a path without "\\\\?\\" in front
static void nest(const fs::path& in) {
    fs::create_directories(in);
    std::wstring inner = L"\\\\?\\" + in.wstring();
    for (int i = 0; i < 12; i++) CreateDirectoryW((inner += L"\\" + std::wstring(40, L'd')).c_str(), nullptr);
}

static bool have(const wchar_t* program, const wchar_t* probe) {
    std::wstring line = std::wstring(program) + L" " + probe + L" >nul 2>&1";
    bool ok = _wsystem(line.c_str()) == 0;
    if (!ok) printf("\nskipped: %ls does not run here\n", program);
    return ok;
}

// The same three tests in every language: the project saves a file without a retry, the test
// deletes its own file, and one test touches nothing.
static void checkLanguage(const fs::path& dir, const std::wstring& command, const char* save, const char* clean, const char* plain, const char* savedAt) {
    Answer a = call(L"run --holder strict --dir \"" + dir.wstring() + L"\" ", command);
    CHECK(a.code == 1);
    std::string found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD"), own = section(a.text, "The test's own setup or cleanup failed");
    CHECK(count(found, save) == 1 && count(found, savedAt) > 0);
    CHECK(count(found, clean) == 0 && count(own, clean) == 1);
    CHECK(count(found, plain) == 0 && count(own, plain) == 0);
}

static void languages() {
    if (have(L"go", L"version")) {
        fs::path p = work / L"go";
        write(p / "go.mod", "module example.com/store\n\ngo 1.21\n");
        write(p / "store.go", "package store\n\nimport (\n\t\"os\"\n\t\"time\"\n)\n\nfunc Save(path string) error {\n\tif err := os.WriteFile(path+\".tmp\", []byte(\"x\"), 0o644); err != nil {\n\t\treturn err\n\t}\n\ttime.Sleep(20 * time.Millisecond)\n\treturn os.Rename(path+\".tmp\", path)\n}\n");
        write(p / "store_test.go",
              "package store\n\nimport (\n\t\"os\"\n\t\"path/filepath\"\n\t\"testing\"\n\t\"time\"\n)\n\n"
              "func TestSave(t *testing.T) {\n\tif err := Save(filepath.Join(t.TempDir(), \"data.db\")); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n\n"
              "func TestClean(t *testing.T) {\n\tp := filepath.Join(t.TempDir(), \"old.db\")\n\tos.WriteFile(p, nil, 0o644)\n\ttime.Sleep(20 * time.Millisecond)\n\tif err := os.Remove(p); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n\n"
              "func TestNothing(t *testing.T) {}\n");
        nest(p / "a");   // the tests' source stands behind it
        checkLanguage(p, L"go test -v ./...", "example.com/store TestSave\n", "example.com/store TestClean\n", "TestNothing", "store_test.go:12");
        checkLanguage(p, L"go test -json ./...", "example.com/store TestSave\n", "example.com/store TestClean\n", "TestNothing", "store_test.go:12");
        // the program hides that it could not delete its lock file, which has an ordinary name
        fs::path q = work / L"lock";
        write(q / "go.mod", "module example.com/lock\n\ngo 1.21\n");
        write(q / "lock.go", "package lock\n\nimport (\n\t\"os\"\n\t\"time\"\n)\n\nfunc Lock(path string) bool {\n\tf, err := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o644)\n\tif err != nil {\n\t\treturn false\n\t}\n\tf.Close()\n\ttime.Sleep(20 * time.Millisecond)\n\treturn true\n}\n\nfunc Unlock(path string) { os.Remove(path) }\n");
        write(q / "lock_test.go", "package lock\n\nimport (\n\t\"path/filepath\"\n\t\"testing\"\n)\n\nfunc TestLock(t *testing.T) {\n\tp := filepath.Join(t.TempDir(), \"run.lock\")\n\tfor i := 0; i < 2; i++ {\n\t\tif !Lock(p) {\n\t\t\tt.Fatal(\"already running\")\n\t\t}\n\t\tUnlock(p)\n\t}\n}\n");
        Answer a = call(L"run --holder strict --dir \"" + q.wstring() + L"\" ", L"go test -v ./...");
        std::string found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
        CHECK(a.code == 1 && count(found, "TestLock\n") == 1 && count(found, "a delete did not happen") == 1 && count(found, "run.lock") == 1);
        // the program hides a failed rename, and only the temp folder tells whose it was. Go leaves out ":" in its name.
        q = work / L"names";
        write(q / "go.mod", "module example.com/names\n\ngo 1.21\n");
        write(q / "names.go", "package names\n\nimport (\n\t\"os\"\n\t\"time\"\n)\n\nfunc Save(path string) {\n\tos.WriteFile(path+\".tmp\", nil, 0o644)\n\ttime.Sleep(20 * time.Millisecond)\n\tos.Rename(path+\".tmp\", path)\n}\n");
        write(q / "names_test.go", "package names\n\nimport (\n\t\"os\"\n\t\"path/filepath\"\n\t\"testing\"\n)\n\nfunc TestDial(t *testing.T) {\n\tfor _, name := range []string{\"::1\", \"a:b\"} {\n\t\tt.Run(name, func(t *testing.T) {\n\t\t\tp := filepath.Join(t.TempDir(), \"data.db\")\n\t\t\tSave(p)\n\t\t\tif _, err := os.Stat(p); err != nil {\n\t\t\t\tt.Fatal(\"not saved\")\n\t\t\t}\n\t\t})\n\t}\n}\n");
        a = call(L"run --holder strict --dir \"" + q.wstring() + L"\" ", L"go test -v ./...");
        found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
        CHECK(a.code == 1 && count(found, "TestDial/::1\n") == 1 && count(found, "TestDial/a:b\n") == 1 && count(found, "a rename did not happen") == 2 && count(found, "expected   %TEMP%\\TestDialab") == 1);
    }
    if (have(L"python", L"--version")) {
        fs::path p = work / L"unittest";
        write(p / "store.py", "import os\nimport time\n\n\ndef save(path):\n    with open(path + '.tmp', 'w') as f:\n        f.write('x')\n    time.sleep(0.02)\n    os.replace(path + '.tmp', path)\n");
        write(p / "tests" / "__init__.py", "");
        write(p / "tests" / "test_store.py",
              "import tempfile\nimport time\nimport unittest\n\nimport store\n\n\nclass Store(unittest.TestCase):\n    def setUp(self):\n        d = tempfile.TemporaryDirectory()\n        self.addCleanup(d.cleanup)\n        self.path = d.name + '/data.db'\n\n"
              "    def test_save(self):\n        \"\"\"test the way a file is saved\"\"\"\n        store.save(self.path)\n        time.sleep(0.3)\n\n"
              "    def test_clean(self):\n        with open(self.path, 'w') as f:\n            f.write('x')\n        time.sleep(0.02)\n\n    def test_nothing(self):\n        pass\n");
        checkLanguage(p, L"python -m unittest discover -s tests -t . -v", "tests.test_store.Store.test_save\n", "tests.test_store.Store.test_clean\n", "test_nothing", "store.py:9");
        // the test watches os.replace: the deepest frame is its own function, and the call is still the project's
        fs::path q = work / L"patched";
        write(q / "store.py", "import os\nimport time\n\n\ndef save(path):\n    with open(path + '.tmp', 'w') as f:\n        f.write('x')\n    time.sleep(0.02)\n    os.replace(path + '.tmp', path)\n");
        write(q / "tests" / "__init__.py", "");
        write(q / "tests" / "test_store.py",
              "import os\nimport tempfile\nimport time\nimport unittest\nfrom unittest import mock\n\nimport store\n\n\nclass Store(unittest.TestCase):\n    def setUp(self):\n        d = tempfile.TemporaryDirectory()\n        self.addCleanup(d.cleanup)\n        self.path = d.name + '/data.db'\n\n"
              "    def test_save(self):\n        real = os.replace\n\n        def watch(a, b):\n            real(a, b)\n\n        with mock.patch('os.replace', side_effect=watch):\n            store.save(self.path)\n        time.sleep(0.3)\n\n"
              "    def test_clean(self):\n        with open(self.path, 'w') as f:\n            f.write('x')\n        time.sleep(0.02)\n\n    def test_nothing(self):\n        pass\n");
        checkLanguage(q, L"python -m unittest discover -s tests -t . -v", "tests.test_store.Store.test_save\n", "tests.test_store.Store.test_clean\n", "test_nothing", "store.py:9");
    }
    if (have(L"python", L"-m pytest --version")) {
        fs::path p = work / L"python";
        write(p / "store.py", "import os\nimport time\n\n\ndef save(path):\n    with open(path + '.tmp', 'w') as f:\n        f.write('x')\n    time.sleep(0.02)\n    os.replace(path + '.tmp', path)\n");
        write(p / "conftest.py", "");
        write(p / "tests" / "test_store.py",
              "import os\nimport time\n\nimport store\n\n\ndef test_save(tmp_path):\n    store.save(str(tmp_path / 'data.db'))\n\n\n"
              "def test_clean(tmp_path):\n    p = tmp_path / 'old.db'\n    p.write_text('x')\n    time.sleep(0.02)\n    os.unlink(p)\n\n\ndef test_nothing():\n    pass\n");
        checkLanguage(p, L"python -m pytest -rA", "tests/test_store.py::test_save\n", "tests/test_store.py::test_clean\n", "test_nothing", "store.py:9");
        checkLanguage(p, L"python -m pytest -v", "tests/test_store.py::test_save\n", "tests/test_store.py::test_clean\n", "test_nothing", "store.py:9");
        // the same with a parameter that has "::" in it, and with a letter outside of ASCII
        fs::path q = work / L"pytest names";
        write(q / "store.py", "import os\nimport time\n\n\ndef save(path):\n    with open(path + '.tmp', 'w') as f:\n        f.write('x')\n    time.sleep(0.02)\n    try:\n        os.replace(path + '.tmp', path)\n    except OSError:\n        pass\n");
        write(q / "conftest.py", "");
        write(q / "tests" / "test_names.py", "import pytest\n\nimport store\n\n\n@pytest.mark.parametrize('address', ['::1'])\ndef test_save(tmp_path, address):\n    store.save(str(tmp_path / 'data.db'))\n    assert (tmp_path / 'data.db').exists(), 'not saved'\n\n\ndef test_l\xc3\xb6sen(tmp_path):\n    store.save(str(tmp_path / 'data.db'))\n    assert (tmp_path / 'data.db').exists(), 'not saved'\n");
        Answer a = call(L"run --holder strict --dir \"" + q.wstring() + L"\" ", L"python -m pytest -rA");
        const std::string found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
        CHECK(a.code == 1 && count(found, "::test_save[::1]\n") == 1 && count(found, "::test_l\xc3\xb6sen\n") == 1 && count(found, "a rename did not happen") == 2);
    }
    if (have(L"node", L"--version")) {
        fs::path p = work / L"node";
        write(p / "lib" / "store.mjs", "import fs from 'node:fs';\n\nexport async function save(path) {\n  fs.writeFileSync(path + '.tmp', 'x');\n  await new Promise((r) => setTimeout(r, 20));\n  fs.renameSync(path + '.tmp', path);\n}\n");
        write(p / "test" / "store.test.mjs",
              "import test from 'node:test';\nimport fs from 'node:fs';\nimport os from 'node:os';\nimport path from 'node:path';\nimport { save } from '../lib/store.mjs';\n\n"
              "const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'store-'));\n"
              "test('save', async () => { await save(path.join(dir, 'data.db')); });\n"
              "test('clean', async () => {\n  const p = path.join(dir, 'old.txt');\n  fs.writeFileSync(p, 'x');\n  await new Promise((r) => setTimeout(r, 20));\n  fs.unlinkSync(p);\n});\n"
              "test('nothing', () => {});\n");
        checkLanguage(p, L"node --test --test-reporter=tap test/store.test.mjs", "  save\n", "  clean\n", "  nothing\n", "lib/store.mjs:6");
    }
    if (have(L"cargo", L"--version")) {
        fs::path p = work / L"rust";
        write(p / "Cargo.toml", "[package]\nname = \"store\"\nversion = \"0.1.0\"\nedition = \"2021\"\n");
        // Rust's own error names no file, so the source line has to show whose call it was
        write(p / "src" / "lib.rs",
              "use std::{fs, io, path::Path, thread, time::Duration};\n"
              "\n"
              "pub fn save(path: &Path) -> io::Result<()> {\n"
              "    let tmp = path.with_extension(\"tmp\");\n"
              "    fs::write(&tmp, \"x\")?;\n"
              "    thread::sleep(Duration::from_millis(20));\n"
              "    fs::rename(&tmp, path)\n"
              "}\n"
              "\n"
              "#[cfg(test)]\n"
              "mod tests {\n"
              "    use super::*;\n"
              "\n"
              "    #[test]\n"
              "    fn saving() {\n"
              "        let dir = std::env::temp_dir();\n"
              "        save(&dir.join(\"data.db\")).unwrap();\n"
              "    }\n"
              "\n"
              "    #[test]\n"
              "    fn cleaning() {\n"
              "        let path = std::env::temp_dir().join(\"old.db\");\n"
              "        fs::write(&path, \"x\").unwrap();\n"
              "        thread::sleep(Duration::from_millis(20));\n"
              "        fs::remove_file(&path).unwrap();\n"
              "    }\n"
              "\n"
              "    #[test]\n"
              "    fn nothing() {}\n"
              "}\n");
        checkLanguage(p, L"cargo test", "tests::saving\n", "tests::cleaning\n", "tests::nothing", "lib.rs:17");

        // Error 5 without a file name: a rename onto a held file, and one with another cause
        write(p / "src" / "lib.rs",
              "use std::{ffi::OsStr, fs, io, os::windows::ffi::OsStrExt, path::Path, thread, time::Duration};\n"
              "\n"
              "extern \"system\" {\n"
              "    fn MoveFileExW(from: *const u16, to: *const u16, flags: u32) -> i32;\n"
              "}\n"
              "\n"
              "fn wide(s: &OsStr) -> Vec<u16> {\n"
              "    s.encode_wide().chain([0]).collect()\n"
              "}\n"
              "\n"
              "pub fn publish(path: &Path) -> io::Result<()> {\n"
              "    let tmp = path.with_extension(\"tmp\");\n"
              "    fs::write(&tmp, \"x\")?;\n"
              "    thread::sleep(Duration::from_millis(20));\n"
              "    match unsafe { MoveFileExW(wide(tmp.as_os_str()).as_ptr(), wide(path.as_os_str()).as_ptr(), 1) } {\n"
              "        0 => Err(io::Error::last_os_error()),\n"
              "        _ => Ok(()),\n"
              "    }\n"
              "}\n"
              "\n"
              "pub fn load(path: &Path) -> io::Result<fs::File> {\n"
              "    fs::File::open(path)\n"
              "}\n"
              "\n"
              "pub fn try_publish(path: &Path) -> Option<u64> {\n"
              "    publish(path).ok()?;\n"
              "    fs::metadata(path).ok().map(|m| m.len())\n"
              "}\n"
              "\n"
              "#[cfg(test)]\n"
              "mod tests {\n"
              "    use super::*;\n"
              "\n"
              "    #[test]\n"
              "    fn trying() {\n"
              "        assert_eq!(try_publish(&std::env::temp_dir().join(\"three.db\")), Some(1));\n"
              "    }\n"
              "\n"
              "    #[test]\n"
              "    fn publishing() {\n"
              "        publish(&std::env::temp_dir().join(\"one.db\")).unwrap();\n"
              "    }\n"
              "\n"
              "    #[test]\n"
              "    fn publishing_twice() {\n"
              "        let path = std::env::temp_dir().join(\"two.db\");\n"
              "        publish(&path).unwrap();\n"
              "        publish(&path).unwrap();\n"
              "    }\n"
              "\n"
              "    // Error 5 in the third and fourth run, for a reason that has nothing to do with held files\n"
              "    #[test]\n"
              "    fn denied() {\n"
              "        let old = fs::read_to_string(\"runs.txt\").unwrap_or_default();\n"
              "        fs::write(\"runs.txt\", old.clone() + \"x\").unwrap();\n"
              "        if old.len() == 2 || old.len() == 3 {\n"
              "            let folder = std::env::current_dir().unwrap();\n"
              "\n"
              "            load(&folder).unwrap();\n"
              "        }\n"
              "    }\n"
              "}\n");
        Answer a = call(L"run --holder shared --dir \"" + p.wstring() + L"\" ", L"cargo test -- publishing");
        CHECK(a.code == 1);
        std::string found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
        CHECK(count(found, "  tests::publishing_twice\n") == 1 && count(found, "rename failed with error 5") == 1 && count(found, "two.db") >= 1);
        CHECK(count(found, "  tests::publishing\n") == 0);
        fs::remove(p / "runs.txt");
        a = call(L"run --holder shared --dir \"" + p.wstring() + L"\" ", L"cargo test -- --exact tests::denied tests::publishing");
        CHECK(a.code == 0);
        std::string denied = section(a.text, "Changed, cause not shown");
        CHECK(count(denied, "  tests::denied\n") == 1 && count(denied, "code: 5") == 1);

        // The program hides the error, and nothing tells whose file it was until the test runs alone
        a = call(L"run --holder strict --dir \"" + p.wstring() + L"\" ", L"cargo test -- trying publishing");
        found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
        CHECK(a.code == 1 && count(found, "  tests::trying\n") == 1 && count(found, "three.tmp -> three.db") == 1 && count(found, "the test ran by itself") == 1);
    }
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    tool = fullPath(argv[1]);
    sample = L"\"" + fullPath(argv[2]) + L"\"";
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    work = fs::path(temp) / (L"rsheldfile-tests-" + std::to_wstring(GetCurrentProcessId()));
    fs::path project = work / L"project";
    fs::create_directories(project);
    std::wstring in = L"--dir \"" + project.wstring() + L"\" ";

    std::wstring first = work / L"new", second = first;   // a killed run may have left the first name behind
    CHECK(makeNewFolder(first) && makeNewFolder(second) && second == first + L"-2");

    // A network drive, here the share that Windows makes of each drive for administrators
    const std::wstring share = L"\\\\localhost\\" + work.wstring().substr(0, 1) + L"$" + work.wstring().substr(2);
    if (fs::exists(share)) {
        Answer shared = call(L"check --dir \"" + share + L"\"", L"");
        CHECK(shared.code == 0 && shared.text.find("Holding files works on") != std::string::npos);
    } else puts("no share of this drive, so no network drive was tried");
    Answer a = call(L"check " + in, L"");
    CHECK(a.code == 0);
    CHECK(a.has("Holding files works on"));

    a = call(L"run " + in, sample);
    CHECK(a.code == 1);
    std::string found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
    CHECK(count(found, "  rename without retry") == 1);                       // strict only
    CHECK(count(found, "  replace without retry") == 2);                      // both holders
    CHECK(count(found, "error 5, shared holder") == 1);
    CHECK(count(found, "error 32, strict holder") + count(found, "error 5, strict holder") == 2);
    CHECK(count(found, "retry with new names") == 0 && count(found, "replace with retry") == 0 && count(found, "no files") == 0);
    CHECK(count(found, "cleanup in the test") == 0);
    CHECK(count(section(a.text, "The test's own setup or cleanup failed"), "  cleanup in the test") == 1);
    CHECK(count(a.text, "Did not finish") == 0);

    // only the test's own cleanup fails: no finding
    a = call(L"run --holder shared " + in, sample);
    CHECK(a.code == 1);
    CHECK(!a.has("strict"));

    a = call(L"run " + in, sample + L" quiet");
    CHECK(a.code == 2);
    CHECK(a.has("NOT TESTED with the shared holder: no file was held."));
    CHECK(a.has("NOT TESTED with the strict holder: no file was held."));

    a = call(L"run " + in, sample + L" broken");
    CHECK(a.code == 2);
    CHECK(a.has("NOT TESTED: no test passed in every plain run."));

    a = call(L"run --holder strict " + in, sample + L" crash");
    CHECK(a.code == 1);
    CHECK(a.has("(the test process crashed)"));
    CHECK(count(section(a.text, "Did not finish"), "  after") == 1);

    a = call(L"run --holder strict --junit out.xml --keep \"" + (work / L"xml").wstring() + L"\" " + in, sample + L" junit out.xml");
    CHECK(fs::exists(work / L"xml" / L"1-plain-results.xml") && fs::exists(work / L"xml" / L"3-strict-results.xml"));
    CHECK(a.code == 1);
    CHECK(count(section(a.text, "FAILS ONLY WHILE A FILE IS HELD"), "  S.save") == 1);

    // The report is in a folder, behind one that is too deep to be read.
    nest(project / "reports" / "a");
    a = call(L"run --holder strict --junit reports " + in, sample + L" junit reports\\out.xml");
    CHECK(a.code == 1 && a.has("  S.save"));

    // a report from an earlier run must not be read again
    a = call(L"run --holder strict --junit out.xml " + in, sample);
    CHECK(a.code == 2);

    a = call(L"run " + in, sample + L" hidden");
    CHECK(a.code == 1);
    found = section(a.text, "FAILS ONLY WHILE A FILE IS HELD");
    CHECK(count(found, "  TestHidden\n") == 2 && count(found, "a rename did not happen, shared holder") == 2 && count(found, "a rename did not happen, strict holder") == 2);
    CHECK(count(found, "  TestFolder\n") == 2 && count(found, "meta.json") == 2);   // not under Wine, which can rename the folder
    std::string unclear = section(a.text, "Changed, cause not shown");
    CHECK(count(found, "  TestOther\n") == 0 && count(unclear, "  TestOther\n") == 2 && count(unclear, "a rename did not happen") == 0);

    a = call(L"run --holder strict --skip A.t?t --skip r " + in, sample);
    CHECK(a.code == 0);
    CHECK(!a.has("rename without retry") && !a.has("replace without retry") && a.has("cleanup in the test"));
    CHECK(a.has("--skip A.t?t left out 1 file in every held run.\n"));
    CHECK(a.has("--skip r left out 2 files in every held run.\n"));
    a = call(L"run --holder strict --skip nowhere " + in, sample);
    CHECK(a.code == 1 && a.has("--skip nowhere matched no new file.\n"));
    a = call(L"run --skip a\\b " + in, sample);
    CHECK(a.code == 2);

    fs::path other = work / L"other";
    fs::create_directories(other);
    std::wstring elsewhere = sample + L" elsewhere \"" + other.wstring() + L"\"";
    a = call(L"run --holder strict " + in, elsewhere);
    CHECK(a.code == 2 && a.has("no file was held"));
    a = call(L"run --holder strict --watch \"" + other.wstring() + L"\" " + in, elsewhere);
    CHECK(a.code == 1 && a.has("save elsewhere"));
    a = call(L"run --watch \"" + (work / L"missing").wstring() + L"\" " + in, sample);
    CHECK(a.code == 2 && a.has("no such folder"));

    a = call(L"run --timeout 1 " + in, sample + L" sleep");
    CHECK(a.code == 2);
    CHECK(a.has("timed out"));

    a = call(L"run --format command --holder strict " + in, sample);
    CHECK(a.code == 1);
    CHECK(a.has("(whole command)"));

    a = call(L"run " + in, L"no-such-program-here");
    CHECK(a.code == 2);
    CHECK(a.has("no-such-program-here"));   // the shell says what is wrong, and we pass it on
    a = call(L"run " + in, L"");
    CHECK(a.code == 2);
    a = call(L"run --hold zero " + in, sample);
    CHECK(a.code == 2);

    // the run leaves a link to a folder outside; only the link may be removed
    fs::path outside = work / L"outside";
    fs::create_directories(outside);
    std::ofstream(outside / L"keep.txt") << "keep";
    a = call(L"run --runs 1 --keep \"" + (work / L"logs").wstring() + L"\" " + in, sample + L" link \"" + outside.wstring() + L"\"");
    CHECK(count(a.text, "  plain 1             1       0") == 1);   // the link was really there
    CHECK(fs::exists(outside / L"keep.txt"));
    CHECK(fs::exists(work / L"logs" / L"1-plain-output.txt"));

    // An earlier file in the --keep folder may be a link to one of the user's. That one stays as it is.
    write(outside / "report.txt", "mine");
    fs::create_directories(work / L"logs-linked" / L"1-plain-events.txt" / L"full");   // and this one cannot be written
    CHECK(CreateHardLinkW((work / L"logs-linked" / L"1-plain-output.txt").c_str(), (outside / L"report.txt").c_str(), nullptr));
    a = call(L"run --runs 1 --holder shared --keep \"" + (work / L"logs-linked").wstring() + L"\" " + in, sample + L" quiet");
    CHECK(fs::file_size(outside / L"report.txt") == 4 && fs::file_size(work / L"logs-linked" / L"1-plain-output.txt") > 4);
    CHECK(a.code == 2 && count(a.text, "Could not save ") == 1 && a.has("1-plain-events.txt"));
    a = call(L"run --runs 1 --keep \"" + (outside / L"keep.txt").wstring() + L"\" " + in, sample);
    CHECK(a.code == 2 && a.has("cannot create") && fs::file_size(outside / L"keep.txt") == 4);

    // A program in the project with the name of a real one must not run in its place.
    fs::path fake = work / L"fake";
    fs::create_directories(fake);
    fs::copy_file(sample.substr(1, sample.size() - 2), fake / L"hostname.exe");   // without the quotes
    write(fake / "onlyhere.cmd", "@echo ran it\r\n");
    fs::path before = fs::current_path();
    fs::current_path(fake);
    for (const wchar_t* line : {L"hostname", L"\"hostname && cd .\""}) {
        a = call(L"run --runs 1 --dir \"" + fake.wstring() + L"\"", line);
        CHECK(a.has("Results read as: command"));   // the sample prints TAP
    }
    // nor in that of a word that cmd handles itself
    fs::copy_file(fake / L"hostname.exe", fake / L"echo.exe");
    for (const wchar_t* line : {L"echo hello", L"echo", L"\"echo hello\""}) {
        a = call(L"run --runs 1", line);
        CHECK(a.has("Results read as: command"));
    }
    a = call(L"run --runs 1", L"onlyhere");
    CHECK(a.code == 2 && a.has("not in PATH"));
    a = call(L"run --runs 1 --keep \"" + (work / L"logs-here").wstring() + L"\"", L".\\onlyhere.cmd");
    std::stringstream ran;
    ran << std::ifstream(work / L"logs-here" / L"1-plain-output.txt").rdbuf();
    CHECK(ran.str().find("ran it") != std::string::npos);
    // The tests leave a hard link to a read-only file of the user. That file stays as it is.
    write(outside / "mine.txt", "mine");
    write(fake / "link.cmd", ("@mklink /H \"%TEMP%\\linked.txt\" \"" + (outside / "mine.txt").string() + "\"\r\n").c_str());
    SetFileAttributesW((outside / L"mine.txt").c_str(), FILE_ATTRIBUTE_READONLY);
    a = call(L"run --runs 1", L".\\link.cmd");
    CHECK(count(a.text, "  plain 1             1       0") == 1 && !a.has("Could not remove"));
    CHECK(GetFileAttributesW((outside / L"mine.txt").c_str()) & FILE_ATTRIBUTE_READONLY);
    SetFileAttributesW((outside / L"mine.txt").c_str(), FILE_ATTRIBUTE_NORMAL);
    // A folder with a name of 21 letters, as Vitest makes them, and a file in it that is not Vitest's
    write(fake / "short.cmd", "@mkdir \"%TEMP%\\abcdefghijklmnopqrstu\\client\"\r\n@echo x>\"%TEMP%\\abcdefghijklmnopqrstu\\client\\.tmp-12\"\r\n@ping -n 2 127.0.0.1 >nul\r\n");
    a = call(L"run --runs 1 --holder shared", L".\\short.cmd");
    CHECK(a.code == 0 && a.has("No failure was tied to a held file"));
    // Blanks and quotes around the name, or an "&" right behind it, do not change that.
    for (const wchar_t* line : {L"\" hostname\"", L"\"hostname\n\"", L"\"\\\"hostname\\\" && cd .\"", L"\"hostname&&cd .\""}) {
        a = call(L"run --runs 1 --dir \"" + fake.wstring() + L"\"", line);
        CHECK(a.has("Results read as: command"));
    }
    // An entry of PATH that means the current folder of a drive does not count either.
    std::vector<wchar_t> path(32768);
    GetEnvironmentVariableW(L"PATH", path.data(), (DWORD)path.size());
    SetEnvironmentVariableW(L"PATH", (fake.wstring().substr(0, 2) + L".;" + path.data()).c_str());
    a = call(L"run --runs 1", L"hostname");
    SetEnvironmentVariableW(L"PATH", path.data());
    CHECK(a.has("Results read as: command"));
    fs::copy_file(fake / L"hostname.exe", fake / L"my tool.exe");
    a = call(L"run --runs 1", L"\"my tool\" quiet");
    CHECK(a.code == 2 && a.has("not in PATH"));
    // cmd would run the first line only
    a = call(L"run --runs 1", L"\"cd .\ncd ..\"");
    CHECK(a.code == 2 && a.has("more than one line"));
    // A path is one below the project folder, also if the tool is started elsewhere.
    fs::create_directories(fake / L"sub");
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    fs::copy_file(fs::path(system) / L"hostname.exe", fake / L"sub" / L"hostname.exe");
    a = call(L"run --runs 1 --dir sub", L".\\hostname.exe");
    CHECK(a.has("Results read as: command"));
    // One line in another encoding leaves the names in the other lines alone.
    write(fake / "mixed.txt", "old \xfc\r\nnew \xc3\xbc\r\n");
    a = call(L"run --runs 1 --keep \"" + (work / L"logs-mixed").wstring() + L"\"", L"\"type mixed.txt\"");
    std::stringstream mixed;
    mixed << std::ifstream(work / L"logs-mixed" / L"1-plain-output.txt", std::ios::binary).rdbuf();
    CHECK(mixed.str().find("new \xc3\xbc") != std::string::npos);
    fs::current_path(before);

    // A program that got out of the job and goes on printing must not keep the tool waiting.
    ULONGLONG begin = GetTickCount64();
    a = call(L"run --runs 1 --holder shared --keep \"" + (work / L"logs-chatter").wstring() + L"\" " + in, sample + L" chatter");
    printf("came back after %llu ms\n", GetTickCount64() - begin);
    CHECK(GetTickCount64() - begin < 40000);
    a = call(L"run --runs 1 --holder shared " + in, sample + L" deep");
    CHECK(a.code == 2 && a.has("no file was held") && !a.has("Could not remove"));
    // Every file is noticed once, also if one watched folder is in another, and in the order of time.
    for (const std::wstring& more : {std::wstring(), L"--watch \"" + work.wstring() + L"\" "}) {
        fs::path logs = work / (more.empty() ? L"logs-places" : L"logs-places-twice");
        call(L"run --runs 1 --holder shared --keep \"" + logs.wstring() + L"\" " + more + in, sample + L" places");
        std::ifstream events(logs / L"1-plain-events.txt", std::ios::binary);
        long long before = 0, ms = 0;
        int made = 0;
        bool sorted = true;
        for (std::string line; std::getline(events, line); before = ms) {
            ms = atoll(line.c_str());
            sorted = sorted && ms >= before;
            made += count(line, "added") == 1 && count(line, "place") == 1;
        }
        printf("%d files added\n", made);
        CHECK(sorted && made == 6);
    }
    // a folder of the project that leads back to the project
    fs::path loop = work / L"loop";
    fs::create_directories(loop);
    write(loop / "a_test.go", "package a\n");
    _wsystem((L"mklink /J \"" + (loop / L"again").wstring() + L"\" \"" + loop.wstring() + L"\" >nul").c_str());
    a = call(L"run --runs 1 --dir \"" + loop.wstring() + L"\"", sample);
    CHECK(a.code == 1);

    // thousands of nested folders, far beyond the usual length of a path
    std::wstring deep = L"\\\\?\\" + (work / L"deep").wstring();
    CreateDirectoryW(deep.c_str(), nullptr);
    std::wstring inner = deep;
    for (int i = 0; i < 4000 && CreateDirectoryW((inner + L"\\d").c_str(), nullptr); i++) inner += L"\\d";
    printf("nested path of %zu characters\n", inner.size());
    CHECK(removeTree((work / L"deep").wstring()) && !fs::exists(work / L"deep"));

    // files in folders that are a moment old are seen in the plain runs too
    auto notices = [&](const std::wstring& mode, int expected) {
        fs::path logs = work / (L"logs-" + mode);
        call(L"run --runs 1 --holder shared --keep \"" + logs.wstring() + L"\" " + in, sample + L" " + mode);
        std::ifstream events(logs / L"1-plain-events.txt", std::ios::binary);
        std::stringstream all;
        all << events.rdbuf();
        int made = count(all.str(), "\tadded\t"), moved = count(all.str(), "\trenamed\t");
        printf("%ls: %d files added, %d renamed\n", mode.c_str(), made, moved);
        CHECK(made == expected && moved == expected);
    };
    notices(L"folders", 50);
    notices(L"swapped", 20);   // not under Wine, which loses new folders once a renamed one is deleted

    // How long may a file be held? The tests of the sample try again by the clock.
    a = call(L"limit " + in, sample + L" limits");
    CHECK(a.code == 1 && a.has("2 of 5 tests never failed"));
    found = section(a.text, "GIVES UP BEFORE 200 ms");
    CHECK(count(found, "  no patience\n") == 1 && count(found, "  tries for 120 ms\n    always worked  up to 1") == 1 && count(found, "always worked") == 2);
    found = section(a.text, "Gets through 200 ms");
    CHECK(count(found, "  tries for a second\n    always worked  up to 9") == 1 && count(found, "always worked") == 1 && !a.has("not sure"));
    a = call(L"limit --hold 100 --most 500 --runs 1 " + in, sample + L" limits");
    CHECK(a.code == 1 && count(section(a.text, "GIVES UP BEFORE 100 ms"), "always worked") == 1 && !a.has("tries for a second"));
    CHECK(call(L"limit " + in, sample + L" quiet").code == 2 && call(L"limit --most 100 " + in, sample + L" limits").code == 2);

    byHand();
    stoppedEarly();
    languages();

    // nothing of ours stays behind
    for (auto& e : fs::directory_iterator(temp)) {
        std::wstring name = e.path().filename().wstring();
        bool ours = name.starts_with(L"rsheldfile-") && !name.starts_with(L"rsheldfile-tests-");
        if (ours) printf("left behind: %ls\n", name.c_str());
        CHECK(!ours);
    }
    removeTree(work.wstring());
    puts(failures ? "\nwindows tests FAILED" : "\nwindows tests passed");
    return failures != 0;
}

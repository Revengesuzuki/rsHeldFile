#include <cstdio>

#ifndef RSHELDFILE_VERSION
#define RSHELDFILE_VERSION "dev"
#endif

#ifndef _WIN32

#ifdef __linux__
#include "linux_watch.hpp"
#endif

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

int main(int argc, char** argv) {
#ifdef __linux__
    const char* usage =
        "Runs your tests on Linux and lists files that are deleted or renamed while a program still has them open.\n"
        "Windows would refuse that.\n"
        "\n"
        "  rsheldfile open [--all] -- <test command>\n"
        "\n"
        "  --all   list everything instead of the first 20 per group\n"
        "\n"
        "The other commands, run, use, limit and check, work on Windows only.\n"
        "Exit codes: 0 nothing found, 1 at least one such file, 2 no full answer\n";
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) return fputs(usage, stdout), 0;
    if (argc > 1 && !strcmp(argv[1], "--version")) return puts("rsheldfile " RSHELDFILE_VERSION), 0;
    if (argc > 1 && !strcmp(argv[1], "open")) {
        Watched w;
        int i = 2;
        for (; i < argc && strcmp(argv[i], "--"); i++) {
            if (strcmp(argv[i], "--all")) return fprintf(stderr, "rsheldfile: unknown option %s\n\n%s", argv[i], usage), 2;
            w.showAll = true;
        }
        const std::vector<std::string> command(argv + (i < argc ? i + 1 : argc), argv + argc);
        if (command.empty()) return fprintf(stderr, "rsheldfile: no test command given (it goes after --)\n\n%s", usage), 2;
        if (const std::string problem = watchCommand(command, w); !problem.empty()) return fprintf(stderr, "NOT TESTED: %s\n", problem.c_str()), 2;
        std::error_code ec;
        w.shares = sharesDeletes(std::filesystem::current_path(ec).string());
        fputs(openedReport(RSHELDFILE_VERSION, w).c_str(), stdout);
        return w.code();
    }
    if (argc > 1 && strcmp(argv[1], "run") && strcmp(argv[1], "use") && strcmp(argv[1], "limit") && strcmp(argv[1], "check")) return fprintf(stderr, "rsheldfile: unknown command %s\n\n%s", argv[1], usage), 2;
    if (argc < 2) return fputs(usage, stderr), 2;
#else
    (void)argc, (void)argv;
#endif
    fputs("rsheldfile " RSHELDFILE_VERSION ": this command works on Windows only. Nothing was tested.\n", stderr);
    return 2;
}

#else

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include "compare.hpp"
#include "holder.hpp"
#include "limit.hpp"
#include "process.hpp"
#include "report.hpp"
#include "selfcheck.hpp"
#include "text.hpp"
#include "windows_util.hpp"

namespace fs = std::filesystem;
using std::string;
using std::wstring;

namespace {

const char* usage =
    "Runs your tests, then runs them again while every new file is held open for a moment.\n"
    "Or starts a program, and holds its new files while you use it.\n"
    "\n"
    "  rsheldfile run [options] -- <test command>\n"
    "  rsheldfile use --watch <folder> [options] -- <program>\n"
    "  rsheldfile limit [options] -- <test command>    how long may a file be held before a test fails?\n"
    "  rsheldfile check [--dir <folder>]     only test whether holding works on this drive\n"
    "\n"
    "Options\n"
    "  --holder shared|strict|both   shared lets others rename and delete the held file,\n"
    "                                strict does not (default: both)\n"
    "  --hold <ms>                   how long each file is held (default: 200)\n"
    "  --runs <n>                    plain runs, and held runs per holder (default: 2)\n"
    "  --dir <folder>                project folder, where the command runs (default: here)\n"
    "  --skip <name>                 never hold files or folders with this name, * and ? allowed\n"
    "  --watch <folder>              hold new files in this folder as well\n"
    "  --format auto|go|pytest|unittest|tap|cargo|command\n"
    "                                how to read the output (default: auto)\n"
    "  --junit <path>                read results from this JUnit XML file, or from every\n"
    "                                .xml file in this folder, instead of the output\n"
    "  --timeout <s>                 limit for one run (default: 1800)\n"
    "  --keep <folder>               save the output, the JUnit XML and the held files of every run there\n"
    "  --all                         list every test instead of the first 20 per group\n"
    "\n"
    "\"limit\" takes the options of run. --hold is the time that a program should get through (default: 200),\n"
    "--holder is shared or strict (default: strict), and --runs is how often each end is seen (default: 3).\n"
    "  --most <ms>                   no file is held longer (default: 3200)\n"
    "  --tries <n>                   runs with files held, at most (default: 40)\n"
    "\n"
    "\"use\" takes --watch (the folder where the program saves), --holder shared or strict (default: strict),\n"
    "--hold, --skip, --dir and --all. It ends when the program does, or with Ctrl+C.\n"
    "\n"
    "Exit codes: 0 no failure was tied to a held file, 1 at least one was, 2 no full answer\n";

struct Options {
    string command;   // "run", "use" or "check"
    std::vector<bool> holders;   // allow delete?
    int holdMs = 200, runs = 2, timeout = 1800, most = 3200, tries = 40;
    wstring dir = L".", junit, keep;
    string format = "auto";
    bool showAll = false;
    std::vector<wstring> skip, watch, test;
};

const char* holderName(bool allowDelete) { return allowDelete ? "shared" : "strict"; }

int number(const wstring& s, int min, int max) {
    wchar_t* end;
    long n = wcstol(s.c_str(), &end, 10);
    return s.empty() || *end || n < min || n > max ? -1 : (int)n;
}

// Returns a message when the arguments make no sense.
string parse(int argc, wchar_t** argv, Options& o) {
    if (argc < 2) return "no command given";
    o.command = utf8(argv[1]);
    if (o.command != "run" && o.command != "use" && o.command != "limit" && o.command != "check") return "unknown command " + o.command;
    const bool use = o.command == "use";
    const bool limit = o.command == "limit";
    if (use || limit) o.holders = {false};
    else o.holders = {true, false};
    if (limit) o.runs = 3;
    for (int i = 2; i < argc; i++) {
        wstring a = argv[i];
        if (a == L"--") {
            o.test.assign(argv + i + 1, argv + argc);
            break;
        }
        if (a == L"--all") { o.showAll = true; continue; }
        if (i + 1 >= argc) return a.starts_with(L"--") ? "missing value after " + utf8(a) : "unexpected argument " + utf8(a) + " (the test command goes after --)";
        wstring v = argv[++i];
        if (use && (a == L"--runs" || a == L"--timeout" || a == L"--junit" || a == L"--format" || a == L"--keep")) return utf8(a) + " is for tests, it does nothing with use";
        if (a == L"--holder") {
            if (v == L"shared") o.holders = {true};
            else if (v == L"strict") o.holders = {false};
            else if (use || limit) return "--holder is shared or strict";
            else if (v != L"both") return "--holder is shared, strict or both";
        } else if (a == L"--hold") {
            if ((o.holdMs = number(v, 1, 60000)) < 0) return "--hold is a number of milliseconds from 1 to 60000";
        } else if (limit && a == L"--most") {
            if ((o.most = number(v, 100, 60000)) < 0) return "--most is a number of milliseconds from 100 to 60000";
        } else if (limit && a == L"--tries") {
            if ((o.tries = number(v, 2, 1000)) < 0) return "--tries is a number from 2 to 1000";
        } else if (a == L"--runs") {
            if ((o.runs = number(v, 1, 20)) < 0) return "--runs is a number from 1 to 20";
        } else if (a == L"--timeout") {
            if ((o.timeout = number(v, 1, 86400)) < 0) return "--timeout is a number of seconds from 1 to 86400";
        } else if (a == L"--skip") {
            if (v.empty() || v.find_first_of(L"\\/") != wstring::npos) return "--skip is one file or folder name, * and ? allowed";
            o.skip.push_back(v);
        } else if (a == L"--watch") o.watch.push_back(v);
        else if (a == L"--dir") o.dir = v;
        else if (a == L"--junit") o.junit = v;
        else if (a == L"--keep") o.keep = v;
        else if (a == L"--format") {
            o.format = utf8(v);
            const char* known[] = {"auto", "go", "pytest", "unittest", "tap", "cargo", "command"};
            if (std::find(std::begin(known), std::end(known), o.format) == std::end(known)) return "unknown format " + o.format;
        } else return "unknown option " + utf8(a);
    }
    if (limit && o.holdMs >= o.most) return "--most has to be longer than --hold";
    if ((o.command == "run" || limit) && o.test.empty()) return "no test command given (it goes after --)";
    if (use && o.test.empty()) return "no program given (it goes after --)";
    if (use && o.watch.empty()) return "use needs --watch and the folder where the program saves its files";
    return {};
}

ULONGLONG writeTime(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return (ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
}

// Only files written during this run count. An old report must not pass for a new one.
string junitText(const wstring& path, ULONGLONG since, bool& tooLong) {
    std::vector<fs::path> files;
    std::error_code ec;
    if (fs::is_directory(path, ec)) {
        walk(path, [](const fs::path&) { return false; }, [&](const fs::path& f) { if (f.extension() == L".xml") files.push_back(f); });
        std::sort(files.begin(), files.end());
    } else {
        files.push_back(path);
    }
    string all;
    for (auto& f : files) {
        if (writeTime(f) < since) continue;
        if (const auto size = fs::file_size(f, ec); ec || size + all.size() > maxOutput) {
            if (!ec) tooLong = true;
            continue;
        }
        std::ifstream in(f, std::ios::binary);
        std::stringstream s;
        s << in.rdbuf();
        all += s.str();
    }
    return all;
}

// Does Windows itself or more than one program keep files here, or in a folder in it? Takes the path from finalPath().
bool ofManyPrograms(const wstring& folder) {
    std::vector<wchar_t> buf(32768);
    auto variable = [&](const wchar_t* name) {
        const DWORD n = GetEnvironmentVariableW(name, buf.data(), (DWORD)buf.size());
        return n && n < buf.size() ? finalPath(wstring(buf.data(), n)) : wstring();
    };
    if (folder.size() <= 3 || fs::path(folder) == fs::path(folder).root_path()) return true;
    const UINT n = GetSystemWindowsDirectoryW(buf.data(), (UINT)buf.size());
    if (within(folder, finalPath(wstring(buf.data(), n)))) return true;
    for (const wchar_t* name : {L"USERPROFILE", L"PUBLIC", L"APPDATA", L"LOCALAPPDATA", L"ProgramData", L"ProgramFiles", L"ProgramFiles(x86)", L"SystemRoot", L"TEMP", L"TMP"})
        if (const wstring known = variable(name); !known.empty() && within(known, folder)) return true;
    return false;
}

HANDLE interrupted = nullptr;   // set by Ctrl+C
BOOL WINAPI onControl(DWORD what) {
    if (what != CTRL_C_EVENT && what != CTRL_BREAK_EVENT) return FALSE;
    SetEvent(interrupted);
    return TRUE;
}

class Session {
public:
    explicit Session(const Options& o) : o(o), project(fullPath(o.dir)) {
        std::vector<wchar_t> temp(32768);
        GetTempPathW((DWORD)temp.size(), temp.data());
        if (temp[0]) work = fullPath(temp.data()) + L"\\rsheldfile-" + std::to_wstring(GetCurrentProcessId());
        if (!o.junit.empty()) junit = (fs::path(project) / o.junit).wstring();
        if (!o.keep.empty()) keep = fullPath(o.keep);
    }
    ~Session() {
        if (made && !removeTree(work)) fprintf(stderr, "Could not remove %s\n", utf8(work).c_str());
    }

    int go();

private:
    string prepare();
    int use();
    int limit();
    bool covered(const wstring& folder) const {
        return std::any_of(watched.begin(), watched.end(), [&](const wstring& w) { return within(folder, w); });
    }
    bool run(int holder, Run& out, string& error, const std::vector<wstring>& command);   // holder: -1 plain, else index into o.holders
    bool runAlone(Verdict& v, const Run& after, double limit, Sources& sources, string& error);
    void save(const Run& r) const;

    const Options& o;
    int holdMs = o.holdMs;   // of the next run
    wstring project, work, junit, keep;
    std::vector<wstring> watched;   // without the temp folder, which is new in every run
    bool made = false, alone = false;   // alone: only one test runs
    int count = 0;
};

string Session::prepare() {
    if (!fs::is_directory(project)) return "no such folder: " + utf8(project);
    if (work.empty()) return "Windows gives no temp folder";
    if (!makeNewFolder(work)) return "cannot create " + utf8(work) + ": " + systemText(GetLastError());
    made = true;
    if (!keep.empty()) {
        std::error_code ec;
        fs::create_directories(keep, ec);
        if (ec) return "cannot create " + utf8(keep);
    }
    if (o.command != "use") watched = {project};   // a program that is used by hand may run in any folder
    for (const wstring& w : o.watch) {
        wstring p = fullPath(w);
        if (!fs::is_directory(p)) return "no such folder: " + utf8(p);
        if (o.command == "use" && ofManyPrograms(finalPath(p))) return "many programs save in " + utf8(p) + ", and all of them would meet held files. Name the folder of the one program";
        if (!covered(p)) watched.push_back(p);
    }
    std::vector<wstring> places = {work};
    for (const wstring& w : watched)
        if (std::none_of(places.begin(), places.end(), [&](const wstring& p) { return sameDrive(p, w); })) places.push_back(w);
    for (const wstring& p : places)
        for (bool allowDelete : o.holders)
            if (string problem = selfCheck(p, allowDelete, o.command == "use"); !problem.empty())
                return string("holding files does not work on ") + driveInfo(p) + " (" + holderName(allowDelete) + " holder): " + problem;
    return {};
}

bool Session::run(int holderIndex, Run& r, string& error, const std::vector<wstring>& command) {
    wstring temp = work + L"\\" + std::to_wstring(++count);
    CreateDirectoryW(temp.c_str(), nullptr);
    // Go's t.TempDir prefers GOTMPDIR, so that has to point at the watched folder too
    std::vector<std::pair<wstring, wstring>> vars = {{L"TEMP", temp}, {L"TMP", temp}, {L"TMPDIR", temp}, {L"GOTMPDIR", temp}};
    std::vector<wchar_t> buffer(32768);
    const wstring flags(buffer.data(), GetEnvironmentVariableW(L"GOFLAGS", buffer.data(), (DWORD)buffer.size()));
    if (flags.find(L"-count") == wstring::npos) vars.push_back({L"GOFLAGS", flags + (flags.empty() ? L"" : L" ") + L"-count=1"});   // no cached results

    // The plain runs are watched too, to know which renames work there.
    Holder holder(holderIndex >= 0 && o.holders[holderIndex], holderIndex >= 0 ? holdMs : 0, o.skip);
    if (holderIndex >= 0) r.holder = holderName(o.holders[holderIndex]);
    std::vector<wstring> folders = watched;
    if (!covered(temp)) folders.push_back(temp);
    std::vector<wstring> outer;   // a folder in another one would give every notice twice
    for (const wstring& f : folders)
        if (std::none_of(folders.begin(), folders.end(), [&](const wstring& o) { return &o != &f && within(f, o); })) outer.push_back(f);
    if (!holder.start(outer, error)) return false;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    ULONGLONG since = (ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime;
    ProcessResult p = runCommand(command, project, vars, o.timeout);
    holder.stop();
    if (!p.started) {
        error = p.error;
        return false;
    }
    r.output = std::move(p.output);
    r.exitCode = p.exitCode;
    r.timedOut = p.timedOut;
    r.seconds = p.seconds;
    if (!junit.empty()) r.xml = junitText(junit, since, p.tooLong);
    if (p.tooLong) {
        error = "the tests printed or reported more than " + std::to_string(maxOutput >> 20) + " MB";
        return false;
    }
    r.results = junit.empty() ? readOutput(o.format, r.output, r.exitCode) : readJunit(r.xml);
    if (r.results.format == "command" && r.timedOut) r.results.tests[0].status = Status::Started;

    std::vector<double> delays;
    for (const HeldFile& f : holder.files) {
        r.heldPaths.push_back(f.path);
        r.record.holds.push_back({f.path, f.from, f.from + holdMs});
        if (!f.renamed && f.delayMs >= 0 && f.delayMs < 10000) delays.push_back(f.delayMs);   // a copy may keep the old time
    }
    std::sort(delays.begin(), delays.end());
    if (!delays.empty()) {
        r.delayMedian = delays[(delays.size() - 1) / 2];
        r.delayHigh = delays[(delays.size() - 1) * 95 / 100];
    }
    r.record.events = std::move(holder.events);
    r.record.temp = utf8(temp);
    r.record.allowDelete = holderIndex >= 0 && o.holders[holderIndex];
    followRenames(r.record);
    for (size_t i = holder.files.size(); i < r.record.holds.size(); i++) r.heldPaths.push_back(r.record.holds[i].path);
    for (const wstring& f : folders) r.roots.push_back(utf8(f));
    spellNames(r);
    r.held = (int)holder.files.size();
    r.missed = holder.missed;
    r.letThrough = holder.letThrough;
    r.lostEvents = holder.lostEvents;
    for (auto& files : holder.skipped) r.skipped.push_back((int)files.size());
    save(r);
    removeTree(temp);
    return true;
}

void Session::save(const Run& r) const {
    if (keep.empty()) return;
    const wstring base = (fs::path(keep) / (std::to_wstring(count) + L"-" + wide((r.holder.empty() ? "plain" : r.holder) + (alone ? "-alone" : "")))).wstring();
    auto write = [&](const wchar_t* end, const string& text) {
        const fs::path file = base + end;
        std::error_code ec;
        fs::remove(file, ec);   // it may be a link to a file elsewhere, which stays as it is
        std::ofstream out(file, std::ios::binary);
        if (!(out << text) || !out.flush()) fprintf(stderr, "Could not save %s\n", printableLine(utf8(file.wstring())).c_str());
    };
    write(L"-output.txt", r.output);
    if (!r.xml.empty()) write(L"-results.xml", r.xml);
    static const char* kinds[] = {"added", "removed", "renamed"};
    string events, held;
    for (const FileEvent& e : r.record.events) events += std::to_string(e.ms) + '\t' + (e.folder ? "folder " : "") + kinds[e.kind] + '\t' + e.path + (e.to.empty() ? "" : "\t" + e.to) + '\n';
    write(L"-events.txt", events);
    if (r.holder.empty()) return;
    for (const Hold& h : r.record.holds) held += std::to_string(h.from) + '\t' + h.path + '\n';
    write(L"-held.txt", held);
}

// Some runners do not say which folder a test uses. If only one test runs, every file is its own.
bool Session::runAlone(Verdict& v, const Run& after, double limit, Sources& sources, string& error) {
    std::vector<string> usual;
    for (const wstring& a : o.test) usual.push_back(utf8(a));
    alone = true;
    std::map<string, Run> plain;   // by test, which may be listed for both holders
    std::vector<Change> rest, own;
    std::set<string> skipped;
    double seconds = 0;
    const size_t unclear = v.unclear.size();
    std::vector<Change> tests = v.unclear;
    tests.insert(tests.end(), v.testOwn.begin(), v.testOwn.end());
    for (size_t i = 0; i < tests.size(); i++) {
        Change& c = tests[i];
        std::vector<Change>& same = i < unclear ? rest : own;
        std::vector<wstring> command;
        const TestResult* known = after.results.find(c.test);
        for (const string& a : aloneCommand(usual, c.test, known ? known->own : string())) command.push_back(wide(a));
        const bool enough = plain.size() >= 5 && (seconds > limit || plain.size() >= 30);
        const bool worth = !command.empty() && worthAlone(v, c, sources);
        if (worth && enough && !plain.contains(c.test)) skipped.insert(c.test);
        if (!worth || (enough && !plain.contains(c.test))) {
            same.push_back(c);
            continue;
        }
        if (plain.empty()) puts("Runs of single tests whose cause is not shown..."), fflush(stdout);
        auto [it, fresh] = plain.try_emplace(c.test);
        Run held;
        if (fresh && !run(-1, it->second, error, command)) return false;
        const int holder = int(std::find_if(o.holders.begin(), o.holders.end(), [&](bool h) { return holderName(h) == c.holder; }) - o.holders.begin());
        if (!run(holder, held, error, command)) return false;
        seconds += held.seconds + (fresh ? it->second.seconds : 0);
        (explainAlone(c, after, it->second, held, sources) ? v.findings : same).push_back(c);
    }
    v.unclear = rest;
    v.testOwn = own;
    v.alone = (int)plain.size();
    v.notAlone = (int)skipped.size();
    if (v.unclear.empty() && v.unsteady.empty()) v.blocked.clear(), v.stayed.clear();   // nothing left that they could explain
    return true;
}

string timeOfDay(long long msAgo) {
    FILETIME f, local;
    GetSystemTimeAsFileTime(&f);
    ULARGE_INTEGER t{{f.dwLowDateTime, f.dwHighDateTime}};
    t.QuadPart -= msAgo * 10000;
    f = {t.LowPart, t.HighPart};
    SYSTEMTIME s{};
    if (!FileTimeToLocalFileTime(&f, &local) || !FileTimeToSystemTime(&local, &s)) return "?";
    char out[16];
    snprintf(out, sizeof out, "%02d:%02d:%02d", s.wHour, s.wMinute, s.wSecond);
    return out;
}

int Session::use() {
    const wstring temp = work + L"\\1";
    CreateDirectoryW(temp.c_str(), nullptr);
    std::vector<wstring> outer;
    for (const wstring& f : watched)
        if (std::none_of(watched.begin(), watched.end(), [&](const wstring& o) { return &o != &f && within(f, o); })) outer.push_back(f);
    Use u;
    u.holder = holderName(o.holders[0]);
    for (const wstring& f : outer) u.folders.push_back(utf8(f));
    if (!covered(temp)) outer.push_back(temp);

    Holder holder(o.holders[0], o.holdMs, o.skip, true);
    string error;
    UserProgram program;
    interrupted = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(onControl, TRUE);
    const bool started = holder.start(outer, error);
    if (started) {
        puts("New files are held in");
        for (const string& f : u.folders) printf("  %s\n", printableLine(f).c_str());
        puts("and in the temp folder of the program. Use it: save, change settings, close it. Ctrl+C here ends this earlier.");
        error = program.start(o.test, project, {{L"TEMP", temp}, {L"TMP", temp}, {L"TMPDIR", temp}});
    }
    if (!error.empty()) {
        fprintf(stderr, "NOT TESTED: %s\n", printableLine(error).c_str());
        return 2;
    }
    made = false;   // if this ends early, the program may still use its temp folder
    const ULONGLONG begin = GetTickCount64();
    std::vector<StoppedCall> calls;
    std::map<string, long long> told;
    auto hear = [&] {
        for (const StoppedCall& c : holder.newCalls()) {
            calls.push_back(c);
            // The shared holder lets some of these calls through, which only shows later.
            if (o.holders[0] && c.kind == StoppedCall::Replace) continue;
            long long& last = told[c.path];
            if (!last || c.ms - last > 2000) printf("%s  stopped a call to %s: %s\n", timeOfDay((long long)GetTickCount64() - c.ms).c_str(), callName(c.kind), printableLine(c.path).c_str());
            last = c.ms;
        }
        fflush(stdout);
    };
    while (program.running() && WaitForSingleObject(interrupted, 100) == WAIT_TIMEOUT) hear();
    u.running = program.running();
    u.seconds = (GetTickCount64() - begin) / 1000.0;
    holder.stop();
    hear();
    const long long now = (long long)GetTickCount64();
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    const ULONGLONG clock = (ULONGLONG)f.dwHighDateTime << 32 | f.dwLowDateTime;
    u.files = stoppedFiles(calls, holder.events, [&](const string& path, const StoppedCall& c) {
        const ULONGLONG at = writeTime(wide(path));
        return at && at != c.written ? now - ((long long)clock - (long long)at) / 10000 : -1;
    }, holder.lostEvents > 0);
    for (const StoppedFile& file : u.files) u.times.push_back(timeOfDay(now - file.ms));
    u.held = (int)holder.files.size();
    u.missed = holder.missed;
    u.letThrough = holder.letThrough;
    u.lostEvents = holder.lostEvents;
    u.unheard = holder.unheard;
    // A program that left the job may still run, and nothing shows it. So nobody's files are deleted here.
    u.left = !u.running && !RemoveDirectoryW(temp.c_str()) && GetFileAttributesW(temp.c_str()) != INVALID_FILE_ATTRIBUTES;
    for (auto& [e, n] : holder.refused) u.why += (u.why.empty() ? "" : ", ") + std::to_string(e);
    for (auto& files : holder.skipped) u.skipped.push_back((int)files.size());
    Setup setup{RSHELDFILE_VERSION, windowsVersion(), {}, {}, o.holdMs, 1, o.showAll, utf8(work), {}, {}};
    for (const wstring& s : o.skip) setup.skip.push_back(utf8(s));
    fputs(useReport(setup, u).c_str(), stdout);
    made = !u.running && !u.left;
    return u.exitCode();
}

// The same tests again and again, with files held for longer or shorter times.
int Session::limit() {
    string error;
    auto broken = [&] {
        fprintf(stderr, "NOT TESTED: %s\n", printableLine(error).c_str());
        return 2;
    };
    auto step = [&](int holder, Run& into, const string& what) {
        printf("%s...\n", what.c_str());
        fflush(stdout);
        return run(holder, into, error, o.test);
    };
    std::vector<Run> plain(2);
    for (Run& r : plain)
        if (!step(-1, r, "Plain run")) return broken();
    std::vector<string> steady;
    for (const TestResult& t : plain[0].results.tests)
        if (const TestResult* again = plain[1].results.find(t.name); t.status == Status::Pass && again && again->status == Status::Pass) steady.push_back(t.name);
    Limits l;
    l.options = {o.holdMs, o.most, o.runs, o.tries};
    l.stable = (int)steady.size();
    LimitSearch search(steady, l.options);
    std::map<int, Run> first;   // hold time, one run with it, to see which file it was
    while ((holdMs = search.next()) > 0) {
        Run r;
        if (!step(0, r, "Files held for " + std::to_string(holdMs) + " ms")) return broken();
        l.held = l.held || r.held > 0;
        l.letThrough += r.letThrough, l.lost += r.lostEvents;
        if (!r.held) {   // nothing to find out
            l.tries = 1, l.times = {holdMs};
            break;
        }
        search.add(holdMs, r.results);
        first.try_emplace(holdMs, std::move(r));
    }
    if (l.held) l.tries = search.tries(), l.times = search.times(), l.over = search.tries() >= o.tries;
    Sources sources(utf8(project));
    std::map<int, Verdict> verdicts;
    const Setup setup{RSHELDFILE_VERSION, {}, {}, {}, 0, 0, false, utf8(work), utf8(project), {}};
    std::vector<string> failed;
    for (const string& test : steady)
        if (search.ends(test).sometimes) failed.push_back(test);
    l.patient = int(steady.size() - failed.size());
    for (const string& test : failed) {
        const Ends e = search.ends(test);
        if (aroundAnother(test, failed)) continue;
        const int hold = e.failed ? e.failed : e.sometimes;
        auto [it, fresh] = verdicts.try_emplace(hold);
        if (auto r = first.find(hold); fresh && r != first.end()) it->second = compare(plain, {r->second}, sources);
        Limit found{test, e, {}};
        bool own = false;
        for (const auto* list : {&it->second.findings, &it->second.unclear, &it->second.testOwn})
            for (const Change& c : *list)
                if (c.test == test) found.why = c, own = list == &it->second.testOwn;
        for (string* text : {&found.why.hint, &found.why.evidence.line}) *text = shortPaths(*text, setup);
        (own ? l.own : l.found).push_back(found);
    }
    fputs(limitReport(RSHELDFILE_VERSION, windowsVersion(), l, o.showAll).c_str(), stdout);
    return l.exitCode();
}

int Session::go() {
    if (string problem = prepare(); !problem.empty()) {
        fprintf(stderr, "NOT TESTED: %s\n", printableLine(problem).c_str());
        return 2;
    }
    if (o.command == "check") {
        printf("Holding files works on %s.\n", driveInfo(project).c_str());
        return 0;
    }
    if (o.command == "use") return use();
    if (o.command == "limit") return limit();
    Setup setup{RSHELDFILE_VERSION, windowsVersion(), driveInfo(project), driveInfo(work), o.holdMs, o.runs, o.showAll, utf8(work), utf8(project), {}};
    for (const wstring& s : o.skip) setup.skip.push_back(utf8(s));
    std::vector<Run> plain, held;
    Sources sources(utf8(project));
    string error;
    auto step = [&](int holder, std::vector<Run>& into, const char* what) {
        printf("%s...\n", what);
        fflush(stdout);
        into.emplace_back();
        return run(holder, into.back(), error, o.test);
    };
    auto broken = [&] {
        fprintf(stderr, "NOT TESTED: %s\n", printableLine(error).c_str());
        return 2;
    };

    for (int i = 0; i < o.runs; i++)
        if (!step(-1, plain, "Plain run")) return broken();
    Verdict v = compare(plain, {}, sources);
    if (v.stable > 0) {
        for (int i = 0; i < o.runs; i++)
            for (size_t h = 0; h < o.holders.size(); h++)
                if (!step((int)h, held, o.holders[h] ? "Run with the shared holder" : "Run with the strict holder")) return broken();
        v = compare(plain, held, sources);
        if (!v.findings.empty() || !v.unclear.empty() || std::any_of(v.testOwn.begin(), v.testOwn.end(), [](const Change& c) { return c.itself; })) {
            std::vector<Run> after;
            if (!step(-1, after, "Last plain run, to rule out leftovers")) return broken();
            confirm(v, after[0]);
            plain.push_back(std::move(after[0]));
            double limit = 0;   // seconds; as much as all runs so far took, or a minute
            for (const std::vector<Run>* runs : {&plain, &held})
                for (const Run& r : *runs) limit += r.seconds;
            if (!runAlone(v, plain.back(), std::max(limit, 60.0), sources, error)) return broken();
        }
    }
    std::vector<Run> all = std::move(plain);
    std::move(held.begin(), held.end(), std::back_inserter(all));
    fputs(report(setup, all, v).c_str(), stdout);
    return v.exitCode();
}

}   // namespace

int wmain(int argc, wchar_t** argv) {
    UINT before = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    int code = 2;
    string first = argc > 1 ? utf8(argv[1]) : "";
    if (first == "--version") {
        puts("rsheldfile " RSHELDFILE_VERSION);
        code = 0;
    } else if (first == "--help" || first == "-h" || first == "help") {
        fputs(usage, stdout);
        code = 0;
    } else {
        Options o;
        if (string problem = parse(argc, argv, o); !problem.empty()) {
            fprintf(stderr, "rsheldfile: %s\n\n%s", printableLine(problem).c_str(), usage);
        } else {
            for (DWORD e : {ERROR_ACCESS_DENIED, ERROR_SHARING_VIOLATION, ERROR_LOCK_VIOLATION, ERROR_DIR_NOT_EMPTY}) addErrorText(std::to_string(e), systemText(e));
            try {
                code = Session(o).go();
            } catch (const std::exception& e) {   // out of memory, or a folder that vanished
                fprintf(stderr, "NOT TESTED: %s\n", printableLine(e.what()).c_str());
            }
        }
    }
    fflush(stdout);
    SetConsoleOutputCP(before);
    return code;
}

#endif

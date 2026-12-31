#include "process.hpp"

#include <map>
#include <thread>

#include "windows_util.hpp"

using std::wstring;

namespace {

// The quoting that CommandLineToArgvW and the C runtime undo.
wstring quote(const wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"&|<>()^%!,;=") == wstring::npos) return a;   // the last ones mean something to cmd
    wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { slashes++; continue; }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

wstring environment(const std::vector<std::pair<wstring, wstring>>& extra) {
    struct Less {
        bool operator()(const wstring& a, const wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; }
    };
    std::map<wstring, wstring, Less> vars;
    wchar_t* all = GetEnvironmentStringsW();
    for (wchar_t* p = all; *p; p += wcslen(p) + 1) {
        wstring line = p;
        size_t eq = line.find(L'=', 1);   // "=C:=C:\dir" is a valid entry
        if (eq != wstring::npos) vars[line.substr(0, eq)] = line.substr(eq + 1);
    }
    FreeEnvironmentStringsW(all);
    for (auto& [k, v] : extra) vars[k] = v;
    wstring block;
    for (auto& [k, v] : vars) block += k + L"=" + v + wstring(1, 0);
    return block + wstring(1, 0);
}

wstring variable(const wchar_t* name) {
    std::vector<wchar_t> buf(32768);
    DWORD n = GetEnvironmentVariableW(name, buf.data(), (DWORD)buf.size());
    return n < buf.size() ? wstring(buf.data(), n) : wstring();
}

std::vector<wstring> split(const wstring& s) {   // at semicolons, without quotes
    std::vector<wstring> out(1);
    for (wchar_t c : s)
        if (c == L';') out.emplace_back();
        else if (c != L'"') out.back() += c;
    return out;
}

bool isFile(const wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// The program with this name in a folder, with the endings that cmd tries too
wstring programIn(const wstring& folder, const wstring& name) {
    const wstring base = folder + (folder.ends_with(L"\\") ? L"" : L"\\") + name;
    if (name.find(L'.') != wstring::npos && isFile(base)) return base;
    wstring endings = variable(L"PATHEXT");
    for (const wstring& e : split(endings.empty() ? L".COM;.EXE;.BAT;.CMD" : endings))
        if (!e.empty() && isFile(base + e)) return base + e;
    return {};
}

wstring onPath(const wstring& name) {
    for (const wstring& folder : split(variable(L"PATH"))) {
        const bool whole = folder.size() > 2 && (folder[1] == L':' || folder.starts_with(L"\\\\"));
        if (!whole) continue;   // "." and the like mean the current folder
        if (wstring found = programIn(folder, name); !found.empty()) return found;
    }
    return {};
}

bool endsWith(const wstring& s, const wchar_t* end) {
    size_t n = wcslen(end);
    return s.size() >= n && _wcsicmp(s.c_str() + s.size() - n, end) == 0;
}

// A name without a folder. Words that cmd handles itself are not programs.
bool bareName(const wstring& s) {
    if (s.empty()) return false;
    for (wchar_t c : s)
        if (!iswalnum(c) && !wcschr(L"_-+.", c)) return false;
    for (const wchar_t* own : {L"assoc", L"call", L"cd", L"chdir", L"cls", L"copy", L"date", L"del", L"dir", L"echo", L"endlocal", L"erase", L"exit", L"for", L"ftype", L"goto", L"if", L"md", L"mkdir",
                               L"mklink", L"move", L"path", L"pause", L"popd", L"prompt", L"pushd", L"rd", L"rem", L"ren", L"rename", L"rmdir", L"set", L"setlocal", L"shift", L"start", L"time", L"title", L"type", L"ver", L"verify", L"vol"})
        if (_wcsicmp(s.c_str(), own) == 0) return false;
    return true;
}

wstring shell() {
    wstring cmd = variable(L"ComSpec");
    if (cmd.size() > 2 && cmd[1] == L':' && isFile(cmd)) return cmd;
    std::vector<wchar_t> buf(32768);
    return wstring(buf.data(), GetSystemDirectoryW(buf.data(), (UINT)buf.size())) + L"\\cmd.exe";
}

// Output in the old console code page would break the path comparison later.
std::string toUtf8(const std::string& s) {
    if (s.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0)) return s;
    int n = MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, 0);
    MultiByteToWideChar(CP_ACP, 0, s.data(), (int)s.size(), w.data(), n);
    return utf8(w);
}

}   // namespace

ProcessResult runCommand(const std::vector<wstring>& command, const wstring& folder, const std::vector<std::pair<wstring, wstring>>& variables, int timeoutSeconds) {
    ProcessResult r;
    // "go test && x" is one argument and needs cmd. So do npm, npx and friends, which are .cmd files.
    const bool whole = command.size() == 1 && command[0].find_first_of(L" \t") != wstring::npos;
    const wstring first = command.empty() ? L"" : whole ? command[0].substr(0, command[0].find_first_of(L" \t")) : command[0];
    wstring program;
    if (bareName(first)) {
        program = onPath(first);
        if (program.empty())
            for (const wstring& place : {folder, fullPath(L".")})
                if (!programIn(place, first).empty()) {
                    r.error = utf8(first) + " is not in PATH. To run the one in the project folder, write .\\" + utf8(first);
                    return r;
                }
    } else if (!whole && !command.empty()) {
        std::vector<wchar_t> found(32768);
        DWORD n = SearchPathW(nullptr, first.c_str(), L".exe", (DWORD)found.size(), found.data(), nullptr);
        if (n && n < found.size()) program.assign(found.data(), n);
    }
    wstring line, rest;
    for (size_t i = 1; i < command.size(); i++) rest += L" " + quote(command[i]);
    const bool direct = !whole && (endsWith(program, L".exe") || endsWith(program, L".com"));
    if (direct) line = quote(first) + rest;
    else {
        const wstring start = program.empty() || !bareName(first) ? (whole || command.size() == 1 ? first : quote(first)) : L"\"" + program + L"\"";
        program = shell();
        line = quote(program) + L" /d /s /c \"" + start + (whole ? command[0].substr(first.size()) : rest) + L"\"";
    }

    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE read, write;
    CreatePipe(&read, &write, &inherit, 1 << 20);
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE null = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof limits);

    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = null;
    si.hStdOutput = si.hStdError = write;
    PROCESS_INFORMATION pi{};
    wstring env = environment(variables);
    ULONGLONG begin = GetTickCount64();
    BOOL ok = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env.data(), folder.c_str(), &si, &pi);
    DWORD error = GetLastError();
    CloseHandle(write);
    CloseHandle(null);
    if (!ok) {
        r.error = "cannot start " + utf8(line) + ": " + systemText(error);
        CloseHandle(read);
        CloseHandle(job);
        return r;
    }
    r.started = true;
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);

    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread reader([&] {
        char buf[65536];
        DWORD n;
        while (ReadFile(read, buf, sizeof buf, &n, nullptr) && n)
            if (r.output.size() + n <= maxOutput) r.output.append(buf, n);
            else r.tooLong = true;   // read on, or the program would wait for us
        SetEvent(done);
    });
    if (WaitForSingleObject(pi.hProcess, timeoutSeconds * 1000) == WAIT_TIMEOUT) r.timedOut = true;
    r.seconds = (GetTickCount64() - begin) / 1000.0;
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exitCode = r.timedOut ? 1 : code;
    TerminateJobObject(job, 1);   // ends leftovers, which also closes the pipe
    WaitForSingleObject(pi.hProcess, 5000);
    if (WaitForSingleObject(done, 5000) == WAIT_TIMEOUT) CancelIoEx(read, nullptr);   // something left the job and kept the pipe
    reader.join();
    CloseHandle(done);
    CloseHandle(read);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(job);
    r.output = toUtf8(r.output);
    return r;
}

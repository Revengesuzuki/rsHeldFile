#include "process.hpp"

#include <map>
#include <thread>

#include "windows_util.hpp"

using std::wstring;

namespace {

// The quoting that CommandLineToArgvW and the C runtime undo.
wstring quote(const wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == wstring::npos) return a;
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
    wstring line;
    for (const wstring& a : command) line += (line.empty() ? L"" : L" ") + quote(a);

    // npm, npx and friends are .cmd files, and "a && b" is one argument: both need cmd.
    std::vector<wchar_t> found(32768);
    bool program = command.size() > 0 && SearchPathW(nullptr, command[0].c_str(), L".exe", (DWORD)found.size(), found.data(), nullptr);
    wstring name = found.data();
    if (program && (name.size() < 4 || _wcsicmp(name.c_str() + name.size() - 4, L".exe") != 0)) program = false;
    if (!program) {
        wchar_t cmd[MAX_PATH] = L"cmd.exe";
        GetEnvironmentVariableW(L"ComSpec", cmd, MAX_PATH);
        line = quote(cmd) + L" /d /s /c \"" + (command.size() == 1 ? command[0] : line) + L"\"";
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
    BOOL ok = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env.data(), folder.c_str(), &si, &pi);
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
        while (ReadFile(read, buf, sizeof buf, &n, nullptr) && n) r.output.append(buf, n);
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

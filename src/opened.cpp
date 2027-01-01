#include "opened.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

#include "blocked.hpp"
#include "report.hpp"
#include "text.hpp"

using std::string;
namespace fs = std::filesystem;

static const char* sources[] = {".go", ".rs", ".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".py", ".rb", ".cs", ".java"};

string programKind(const string& program, bool goBuild, bool rustBuild) {
    string name = lower(baseName(program));
    if (const size_t end = name.find(" (deleted)"); end != string::npos) name.resize(end);
    auto is = [&](std::initializer_list<const char*> names) {
        return std::any_of(names.begin(), names.end(), [&](const string n) { return name.starts_with(n) && name.find_first_not_of("0123456789.", n.size()) == string::npos; });
    };
    if (is({"python", "pypy"})) return "python";
    if (is({"ruby"})) return "ruby";
    if (is({"node", "nodejs"})) return "node";
    if (is({"java"})) return "java";
    if (is({"php", "perl", "deno", "bun", "dotnet", "mono", "lua", "luajit", "qemu-x86_64", "qemu-aarch64"})) return "other";
    return goBuild ? "go" : rustBuild ? "rust" : "c";
}

Judged onWindows(const OpenedFile& f, bool project) {
    const bool rust = f.openerKind == "rust", shares = rust || f.openerKind == "node";   // lets others delete and rename
    const bool unknown = f.openerKind == "java" || f.openerKind == "other";              // Java has ways of both kinds
    if (f.use == OpenedFile::Current) return {OnWindows::Fails, f.call == OpenedFile::Folder ? 5 : 32};
    if (f.use == OpenedFile::Runs) return f.call == OpenedFile::Delete || f.call == OpenedFile::Replace ? Judged{OnWindows::Fails, 5} : Judged{OnWindows::Works, 0};
    if (f.use == OpenedFile::Mapped) return f.call == OpenedFile::Delete ? Judged{OnWindows::Unknown, 5} : Judged{OnWindows::Works, 0};   // fails on Server 2022, not on 2025
    // Locks like flock() do not exist on Windows, so the program has other code for this file there. It may share it.
    if (f.use == OpenedFile::Locked && f.call != OpenedFile::Folder) return {OnWindows::Unknown, f.call == OpenedFile::Replace ? 5 : 32};
    switch (f.call) {
    case OpenedFile::Folder: return {OnWindows::Fails, 5};   // however the file was opened
    case OpenedFile::Replace:
        // Only a rename with POSIX semantics can replace an open file, and only one that shares it.
        if (f.callerKind == "rust" && (shares || unknown)) return {shares ? OnWindows::Works : OnWindows::Unknown, shares ? 0 : 5};
        return {OnWindows::Fails, 5};
    default:
        if (shares) return {OnWindows::Works, 0};
        return {unknown || project ? OnWindows::Unknown : OnWindows::Fails, 32};
    }
}

bool sharesDeletes(const string& folder) {
    std::error_code ec;
    fs::path root = folder;
    for (fs::path at = root;; at = at.parent_path()) {
        if (fs::exists(at / ".git", ec)) root = at;
        if (fs::exists(at / ".git", ec) || at == at.parent_path()) break;
    }
    // The libraries in "vendor" only name it: x/sys has every constant of Windows.
    auto skip = [](const fs::path& p) { const string n = p.filename().string(); return n == ".git" || n == "node_modules" || n == "vendor" || n == "third_party"; };
    bool found = false;
    walk(root, skip, [&](const fs::path& p) {
        const string end = lower(p.extension().string());
        if (found || std::none_of(std::begin(sources), std::end(sources), [&](const char* s) { return end == s; }) || !fs::is_regular_file(p, ec) || fs::file_size(p, ec) > 16u << 20 || ec) return;
        std::ifstream in(p, std::ios::binary);
        for (string line; !found && std::getline(in, line);) found = contains(line, "FILE_SHARE_DELETE");
    });
    return found;
}

bool leaveOut(const string& path) {
    if (path.starts_with("/dev/") || path.starts_with("/proc/") || path.starts_with("/sys/") || path.starts_with("/memfd:")) return true;
    if (path.ends_with("-shm")) return true;   // SQLite deletes it open here, and closes it first on Windows
    string p = path;
    std::replace(p.begin(), p.end(), '/', '\\');
    return runnerFile(std::wstring(p.begin(), p.end()));   // looks for plain letters only
}

string testIn(const string& path) {
    string before;
    for (size_t from = 0, to; from < path.size(); from = to + 1) {
        to = std::min(path.find('/', from), path.size());
        const string part = path.substr(from, to - from);
        const size_t end = part.find_last_not_of("0123456789") + 1;
        const size_t digits = part.size() - end;
        const bool pytest = before.starts_with("pytest-") || before.starts_with("popen-gw");
        if (digits > 0 && to < path.size() && (pytest ? part.starts_with("test") : part.starts_with("Test") && end > 4 && path.compare(to, 3, "/00") == 0)) {
            // The name of the test may end in digits too. pytest counts from 0 and cuts the name after 30 letters.
            const string name = part.substr(0, end);
            if (pytest) return digits == 1 || end >= 30 ? name : part.substr(0, part.size() - 1) + " or " + name;
            // Go takes a number of 32 bits
            if (digits <= 10) return name;
            const string number = part.substr(part.size() - 10);
            return part.substr(0, part.size() - (number[0] != '0' && number <= "4294967295" ? 10 : 9));
        }
        before = part;
    }
    return {};
}

int Watched::code() const {
    if (std::any_of(files.begin(), files.end(), [&](const OpenedFile& f) { return onWindows(f, shares).result == OnWindows::Fails; })) return 1;
    return calls == 0 || exitCode != 0 ? 2 : 0;
}

string openedReport(const string& version, const Watched& w) {
    static const char* calls[] = {"deleted", "renamed", "replaced by another file", "in a folder that was renamed"};
    static const char* uses[] = {"while it was open", "while it was closed but mapped into memory", "while it ran or was loaded", "while it was the current folder of a program", "while it was open and locked"};
    static const char* by[] = {"open in    ", "mapped in  ", "used by    ", "folder of  ", "locked by  "};
    struct Group { const OpenedFile* first; int count = 0; int error = 0; };
    string out = "\nrsheldfile " + version + ", Linux\n" + std::to_string(w.calls) + (w.calls == 1 ? " delete or rename seen\n" : " deletes and renames seen\n");
    auto part = [&](OnWindows result, const string& title, const string& note) {
        std::map<string, size_t> known;   // the same place in the program makes one name after the other
        std::vector<Group> groups;
        for (const OpenedFile& f : w.files) {
            const Judged j = onWindows(f, w.shares);
            if (j.result != result) continue;
            string shape = f.path;
            std::replace(shape.begin(), shape.end(), '/', '\\');
            auto [it, fresh] = known.try_emplace(std::to_string(f.call) + std::to_string(f.use) + nameShape(shape) + '|' + f.openerKind + '|' + testIn(f.path), groups.size());
            if (fresh) groups.push_back({&f, 0, j.error});
            groups[it->second].count++;
        }
        if (groups.empty()) return;
        out += "\n" + title + " (" + std::to_string(groups.size()) + ")\n" + (note.empty() ? "" : "  " + note + "\n");
        size_t shown = 0;
        for (const Group& g : groups) {
            if (!w.showAll && shown == 20) break;
            shown++;
            out += "\n  " + printableLine(g.first->path) + "\n    " + calls[g.first->call] + " " + uses[g.first->use] + (result == OnWindows::Works ? "" : ", error " + std::to_string(g.error) + " on Windows") + "\n";
            if (!g.first->target.empty()) out += "    to         " + printableLine(g.first->target) + "\n";
            if (const string test = testIn(g.first->path); !test.empty()) out += "    test       " + printableLine(test) + ", by the name of the folder\n";
            out += string("    ") + by[g.first->use] + printableLine(g.first->opener) + " (" + g.first->openerKind + ")\n";
            out += "    call by    " + (g.first->own ? string("the same process") : printableLine(g.first->caller) + " (" + g.first->callerKind + ")") + "\n";
            if (g.count > 1) out += "    " + std::to_string(g.count - 1) + " more with a similar name\n";
        }
        if (shown < groups.size()) out += "\n  and " + std::to_string(groups.size() - shown) + " more, shown with --all\n";
    };
    part(OnWindows::Fails, "WINDOWS WOULD REFUSE THIS, IT IS STILL IN USE", "Close the file first, or leave the folder.");
    part(OnWindows::Unknown, "Still in use, and it depends on how the program opens files on Windows or on the version of Windows", w.shares ? "Not counted. The project has code for Windows with FILE_SHARE_DELETE, which lets others delete and rename a file\n  that is open. Look whether these files are opened like that." : "Not counted.");
    out += "\n";
    if (w.exitCode) out += "The command itself failed with exit code " + std::to_string(w.exitCode) + ", so there may be more.\n";
    if (w.calls == 0) out += "NOT TESTED: the command deleted and renamed nothing.\n";
    else if (w.code() == 0) out += "Nothing in use was deleted or renamed in a way that Windows refuses.\n";
    return out;
}

#include "opened.hpp"

#include <algorithm>
#include <map>

#include "blocked.hpp"
#include "report.hpp"
#include "text.hpp"

using std::string;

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

Judged onWindows(const OpenedFile& f) {
    const bool rust = f.openerKind == "rust", shares = rust || f.openerKind == "node";   // lets others delete and rename
    const bool unknown = f.openerKind == "java" || f.openerKind == "other";              // Java has ways of both kinds
    switch (f.call) {
    case OpenedFile::Folder: return {OnWindows::Fails, 5};   // however the file was opened
    case OpenedFile::Replace:
        // Only a rename with POSIX semantics can replace an open file, and only one that shares it.
        if (f.callerKind == "rust" && (shares || unknown)) return {shares ? OnWindows::Works : OnWindows::Unknown, shares ? 0 : 5};
        return {OnWindows::Fails, 5};
    default:
        if (shares) return {OnWindows::Works, 0};
        return {unknown ? OnWindows::Unknown : OnWindows::Fails, 32};
    }
}

bool leaveOut(const string& path) {
    if (path.starts_with("/dev/") || path.starts_with("/proc/") || path.starts_with("/sys/") || path.starts_with("/memfd:")) return true;
    if (path.ends_with("-shm")) return true;   // SQLite deletes it open here, and closes it first on Windows
    string p = path;
    std::replace(p.begin(), p.end(), '/', '\\');
    return runnerFile(std::wstring(p.begin(), p.end()));   // looks for plain letters only
}

int Watched::code() const {
    if (std::any_of(files.begin(), files.end(), [](const OpenedFile& f) { return onWindows(f).result == OnWindows::Fails; })) return 1;
    return calls == 0 || exitCode != 0 ? 2 : 0;
}

string openedReport(const string& version, const Watched& w) {
    static const char* calls[] = {"deleted", "renamed", "replaced by another file", "in a folder that was renamed"};
    struct Group { const OpenedFile* first; int count = 0; int error = 0; };
    string out = "\nrsheldfile " + version + ", Linux\n" + std::to_string(w.calls) + (w.calls == 1 ? " delete or rename seen\n" : " deletes and renames seen\n");
    auto part = [&](OnWindows result, const string& title, const string& note) {
        std::map<string, size_t> known;   // the same place in the program makes one name after the other
        std::vector<Group> groups;
        for (const OpenedFile& f : w.files) {
            const Judged j = onWindows(f);
            if (j.result != result) continue;
            string shape = f.path;
            std::replace(shape.begin(), shape.end(), '/', '\\');
            auto [it, fresh] = known.try_emplace(std::to_string(f.call) + nameShape(shape) + '|' + f.openerKind, groups.size());
            if (fresh) groups.push_back({&f, 0, j.error});
            groups[it->second].count++;
        }
        if (groups.empty()) return;
        out += "\n" + title + " (" + std::to_string(groups.size()) + ")\n" + (note.empty() ? "" : "  " + note + "\n");
        size_t shown = 0;
        for (const Group& g : groups) {
            if (!w.showAll && shown == 20) break;
            shown++;
            out += "\n  " + printableLine(g.first->path) + "\n    " + calls[g.first->call] + " while it was open" + (result == OnWindows::Works ? "" : ", error " + std::to_string(g.error) + " on Windows") + "\n";
            if (!g.first->target.empty()) out += "    to         " + printableLine(g.first->target) + "\n";
            out += "    open in    " + printableLine(g.first->opener) + " (" + g.first->openerKind + ")\n";
            out += "    call by    " + (g.first->own ? string("the same process") : printableLine(g.first->caller) + " (" + g.first->callerKind + ")") + "\n";
            if (g.count > 1) out += "    " + std::to_string(g.count - 1) + " more with a similar name\n";
        }
        if (shown < groups.size()) out += "\n  and " + std::to_string(groups.size() - shown) + " more, shown with --all\n";
    };
    part(OnWindows::Fails, "WINDOWS WOULD REFUSE THIS, THE FILE IS STILL OPEN", "Close the file first.");
    part(OnWindows::Unknown, "Still open, and it depends on how the program opens files on Windows", "Not counted.");
    out += "\n";
    if (w.exitCode) out += "The command itself failed with exit code " + std::to_string(w.exitCode) + ", so there may be more.\n";
    if (w.calls == 0) out += "NOT TESTED: the command deleted and renamed nothing.\n";
    else if (w.code() == 0) out += "No open file was deleted or renamed in a way that Windows refuses.\n";
    return out;
}

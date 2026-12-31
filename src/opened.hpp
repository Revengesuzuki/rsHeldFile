// While tests run on Linux: which files are deleted or renamed although a program still has them open? Windows would
// refuse that, unless they were opened in a way that shares it. The rules are those of a measurement on Windows,
// see PLAN.md. This part knows nothing of Linux, so that it can be tested anywhere.
#pragma once
#include <string>
#include <vector>

struct OpenedFile {
    enum Call { Delete, Rename, Replace, Folder };   // it, it, another file onto it, a folder that it is in
    Call call;
    std::string path;       // of the file that is open
    std::string target;     // of a rename
    std::string opener;     // the program that has it open
    std::string openerKind; // from programKind()
    std::string caller, callerKind;
    bool own = false;       // the same process
};

// "go", "rust", "python", "ruby", "node", "java", "c" or, if nobody measured it, "other"
std::string programKind(const std::string& program, bool goBuild, bool rustBuild);

enum class OnWindows { Works, Fails, Unknown };
struct Judged {
    OnWindows result;
    int error = 0;   // that Windows would give
};
Judged onWindows(const OpenedFile& f);

// Files that a library treats in another way on Windows, and the caches and temp files of test runners
bool leaveOut(const std::string& path);

struct Watched {
    std::vector<OpenedFile> files;
    int calls = 0;         // deletes and renames that were seen
    int exitCode = 0;      // of the command
    bool showAll = false;

    int code() const;
};
std::string openedReport(const std::string& version, const Watched& w);

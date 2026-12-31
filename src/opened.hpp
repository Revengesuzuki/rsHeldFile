// While tests run on Linux: which files are deleted or renamed although a program still has them open? Windows would
// refuse that, unless they were opened in a way that shares it. The rules are those of a measurement on Windows,
// see PLAN.md. This part knows nothing of Linux, so that it can be tested anywhere.
#pragma once
#include <string>
#include <vector>

struct OpenedFile {
    enum Call { Delete, Rename, Replace, Folder };   // it, it, another file onto it, a folder that it is in
    Call call;
    std::string path;       // of the file or folder that is in use
    std::string target;     // of a rename
    std::string opener;     // the program that has it open
    std::string openerKind; // from programKind()
    std::string caller, callerKind;
    bool own = false;       // the same process
    enum Use { Open, Mapped, Runs, Current, Locked };   // mapped into memory but closed, a program or library, the current folder, open and locked
    Use use = Open;
};

// "go", "rust", "python", "ruby", "node", "java", "c" or, if nobody measured it, "other"
std::string programKind(const std::string& program, bool goBuild, bool rustBuild);

enum class OnWindows { Works, Fails, Unknown };
struct Judged {
    OnWindows result;
    int error = 0;   // that Windows would give
};
// "shares": from sharesDeletes()
Judged onWindows(const OpenedFile& f, bool shares = false);

// Does the project itself have code that opens files on Windows in a way that lets others delete them? Then nothing
// that is seen here tells which files are opened like that. Looks through the repository around this folder.
bool sharesDeletes(const std::string& folder);

// Files that a library treats in another way on Windows, and the caches and temp files of test runners
bool leaveOut(const std::string& path);

// Go and pytest name the temp folder of a test after the test. Its name, or nothing if there is no such folder.
std::string testIn(const std::string& path);

struct Watched {
    std::vector<OpenedFile> files;
    int calls = 0;         // deletes and renames that were seen
    int exitCode = 0;      // of the command
    bool showAll = false;
    bool shares = false;   // from sharesDeletes()

    int code() const;
};
std::string openedReport(const std::string& version, const Watched& w);

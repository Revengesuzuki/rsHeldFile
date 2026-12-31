// Finds the line that shows why a test failed: a Windows file error that names a file we held.
#pragma once
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

enum class Origin {
    Project,   // the failing call is in the project (or a library it uses)
    Test,      // the test's own setup or cleanup made the call
    Unknown
};

struct Evidence {
    std::string operation;   // "rename", "delete", "open" or "file access"
    std::string code;        // "5", "32", "33", "145", or "EACCES" when the runner hides the number
    std::string line;        // the output line, trimmed
    std::string heldPath;    // empty for a Rust error that names no file
    Origin origin = Origin::Unknown;
    std::string where;       // "file:line" the origin was read from

    explicit operator bool() const { return !code.empty(); }
    // A failed delete of unknown origin is most often cleanup, so it proves nothing.
    bool countsAsFinding() const {
        if (heldPath.empty() && code == "5") return false;   // see compare()
        return *this && (origin == Origin::Project || (origin == Origin::Unknown && operation != "delete" && !heldPath.empty()));
    }
};

// Read-only view of the project's files, used to look at the line a test failed on.
class Sources {
public:
    explicit Sources(std::string root);

    // Does this file belong to the tests, by its name or by the folders of the project that it is in?
    bool isTest(std::string_view path) const;

    // Is this file in the project or its repository? A path from the project folder on is.
    bool isOwn(std::string_view path) const;

    // Does it belong to Python itself? Its library is in a folder "Lib", but a project may have one too.
    bool isPython(std::string_view path) const;

    // The source line (1-based) and the two above it, from every project file that matches the
    // path from the output. In Rust the whole statement that ends there, if that is longer.
    // The lines of every project file that this path may mean.
    std::vector<std::vector<std::string>> files(std::string_view path);
    std::vector<std::vector<std::string>> around(std::string_view path, int line);

    // Does a helper in this Rust file's tests rename or delete files and pass the error on, or does a
    // test open a file that nobody else may have open? Then an error that names no file may be theirs.
    bool hasFileHelper(std::string_view path, bool renamesOnly = false);

    // Could a helper in the Go tests next to this file have caused the error? It renames or deletes
    // files itself, and "before", the message up to the operating system's part, fits what it says.
    // Only functions that "test", the one that failed, calls or may call are helpers.
    Origin goHelper(std::string_view path, const std::string& operation, std::string_view before, const std::string& test);

    // Does a function in the Go tests that "test" uses open files, and does it start its message like this one?
    bool goHelperOpens(std::string_view path, std::string_view message, const std::string& test);

    // Is there a Rust test with this name (lower case) that leaves renames and deletes to the project?
    bool leavesFilesAlone(const std::string& name);

    // Does the test function with this name (lower case) rename files itself, or delete them?
    bool testRenames(const std::string& name) { return testCalls(name, false); }
    bool testDeletes(const std::string& name) { return testCalls(name, true); }

    // Does this test rename files, or could a helper next to it in Rust?
    bool testOrHelperRenames(const std::string& name);

    // Is there a Go test with this name (lower case), and does neither it nor a function in the tests
    // that it uses delete files?
    bool goTestLeavesDeletes(const std::string& test);

    // The same for a pytest function. Its fixtures, those that every test gets, and what they call count too.
    bool pyTestLeavesDeletes(const std::string& test);

    // Does no Go test in the folder of this test file delete files, and no helper package for tests either?
    bool goTestsDeleteNothing(std::string_view path);

    // Are there Node tests here, and does none of their files delete anything? With the full name of a
    // test, its own file and the helpers are enough, if the name tells the file.
    bool nodeTestsDeleteNothing(const std::string& test = {});

    // Does the program's code in this line of a Node project remove a whole folder?
    bool removesFolder(std::string_view path, int line);

    // Is this line of a Node test in a hook such as afterEach, or in a "finally" block?
    bool afterNodeTest(std::string_view path, int line);

    // Does a file with this Node test rename files? If no file has the title as it is, any may be meant.
    // Jest puts the titles of the suites in front, so the end of "title" is enough.
    bool nodeTestRenames(const std::string& title);

    // Is there a Node test with this title, and do only its hooks and other tests in the file delete files?
    bool nodeTestLeavesDeletes(const std::string& title);

    // The same for a Rust test with its full name. A TempDir of the test may delete itself at the end.
    bool rustTestLeavesDeletes(const std::string& test);

private:
    void index();
    std::vector<std::string> nodeTests;               // JavaScript and TypeScript files with tests
    std::map<std::string, bool> nodeDeletes;          // which of them delete files, once asked
    std::string root;
    std::string inFront;                              // normalPath of the folders that are not of the project
    std::string own;                                  // normalPath of the project or its repository
    bool indexed = false;
    std::multimap<std::string, std::string> byName;   // lowered base name, full path
    std::multimap<std::string, std::string> nodeCode;   // the same for the JavaScript and TypeScript of the program
    bool testCalls(const std::string& name, bool deleting);
    std::map<std::string, bool> calls;                // answers of testCalls
    // What stands at the left edge of the Go tests in a folder: functions, and variables that may hold some
    struct GoPart {
        std::string name;                 // in lower case
        std::vector<std::string> lines;
        bool inTest = false;              // a test, or code that one of them uses
        bool always = false;              // pytest: a fixture that every test gets
    };
    std::map<std::string, std::vector<GoPart>> goFolders;
    std::map<std::string, std::vector<GoPart>> pyFiles;   // functions, with those inside them
    static void addRustParts(std::vector<GoPart>& parts, const std::string& path, bool all);
    std::vector<GoPart>& pyParts(const std::string& path);
    std::vector<GoPart>& goParts(const std::string& folder);
    std::optional<std::set<std::string>> goHelpers, nodeHelperNames;
    const std::set<std::string>& goHelperPackages();
    const std::set<std::string>& nodeHelpers();
    bool markGoTest(std::vector<GoPart>& parts, const std::string& test);   // sets "inTest" for this test
};

// Texts for 5, 32, 33 and 145 in the language Windows runs in, next to the English ones.
void addErrorText(const std::string& code, const std::string& text);

std::string errorCode(std::string_view line);   // empty when the line shows no such error
std::string bestHint(std::string_view detail);        // a line worth showing when there is no evidence

// Does the text name one of these paths or a folder above it, below the roots? Returns the path.
std::string namedIn(std::string_view text, const std::vector<std::string>& paths, const std::vector<std::string>& roots);

// Does the text name this file? Loose when it gives only the name, without a folder: another
// file may be meant. A longer path has to fit.
enum class Naming { No, Loose, Exact };
Naming namesFile(std::string_view text, const std::string& path);

std::string nodeTitle(const std::string& test);   // "store > saves" of Vitest without the suites

// "test" is the name of the test function, in lower case, and "full" the name in the runner's output.
Evidence findEvidence(std::string_view detail, const std::vector<std::string>& heldPaths, Sources& sources, const std::string& test = {}, const std::string& full = {});

// The line a crashed test process left behind, if a held file caused the crash.
// Node: does the output show a failed delete that a hook or the test itself may have made?
bool cleanupFailed(std::string_view detail, Sources& sources);

// Did the test fail for another reason too, besides an error of a file? Python prints such failures
// one after the other, each with a traceback of its own.
bool alsoFailsItself(std::string_view detail);

Evidence findCrash(std::string_view output, const std::vector<std::string>& heldPaths, Sources& sources);

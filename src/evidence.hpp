// Finds the line that shows why a test failed: a Windows file error that names a file we held.
#pragma once
#include <map>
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
    explicit Sources(std::string root) : root(std::move(root)) {}
    // Lines first..last (1-based) of every project file that matches the path from the output.
    std::vector<std::vector<std::string>> around(std::string_view path, int first, int last);

private:
    void index();
    std::string root;
    bool indexed = false;
    std::multimap<std::string, std::string> byName;   // lowered base name, full path
};

// Texts for 5, 32, 33 and 145 in the language Windows runs in, next to the English ones.
void addErrorText(const std::string& code, const std::string& text);

std::string errorCode(std::string_view line);   // empty when the line shows no such error
std::string bestHint(std::string_view detail);        // a line worth showing when there is no evidence

// Does the text name one of these paths or a folder above it, below the roots? Returns the path.
std::string namedIn(std::string_view text, const std::vector<std::string>& paths, const std::vector<std::string>& roots);

Evidence findEvidence(std::string_view detail, const std::vector<std::string>& heldPaths, Sources& sources);

// The line a crashed test process left behind, if a held file caused the crash.
Evidence findCrash(std::string_view output, const std::vector<std::string>& heldPaths, Sources& sources);

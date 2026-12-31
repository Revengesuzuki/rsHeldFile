#pragma once
#include <string>
#include <utility>
#include <vector>

struct ProcessResult {
    bool started = false;
    std::string error;
    unsigned exitCode = 0;
    bool timedOut = false;
    std::string output;   // stdout and stderr together
    bool tooLong = false; // it printed more than we keep
    double seconds = 0;
};

const size_t maxOutput = 256u << 20;   // bytes that we keep of the output, or read of a JUnit report

// Runs the command with these variables set on top of our own environment. Whatever it leaves
// running is ended with it, so nothing carries over into the next run.
// A program given by its name alone is looked up in PATH only. Windows would look in the current
// folder first, and that is the project under test.
ProcessResult runCommand(const std::vector<std::wstring>& command, const std::wstring& folder,
                         const std::vector<std::pair<std::wstring, std::wstring>>& variables, int timeoutSeconds);

// A program that somebody uses by hand, in our console if it wants one. It is never ended by us.
class UserProgram {
public:
    ~UserProgram();
    // Returns a message if it cannot be started. The command is looked up as above.
    std::string start(const std::vector<std::wstring>& command, const std::wstring& folder, const std::vector<std::pair<std::wstring, std::wstring>>& variables);
    bool running() const;   // it, or a program that it started

private:
    void* process = nullptr;
    void* job = nullptr;
    bool inJob = false;
};

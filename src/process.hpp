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
    double seconds = 0;
};

// Runs the command with these variables set on top of our own environment. Whatever it leaves
// running is ended with it, so nothing carries over into the next run.
ProcessResult runCommand(const std::vector<std::wstring>& command, const std::wstring& folder,
                         const std::vector<std::pair<std::wstring, std::wstring>>& variables, int timeoutSeconds);

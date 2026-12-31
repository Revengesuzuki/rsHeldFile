// While somebody uses a program by hand there is no run without a holder to compare with. Windows tells the
// holder of a file about each call that its handle stops. This part finds out what became of those files.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "blocked.hpp"

struct StoppedCall {
    enum Kind {
        Delete,    // opened to delete it and nothing else
        Rename,    // opened to rename it, or to delete it
        Replace,   // another file was to take its name, or its folder a new one
        Write,     // opened for writing
        Read       // opened in another way that the holder does not share
    };
    Kind kind;
    long long ms;       // same clock as FileEvent
    long long from, until;   // when the file was held
    std::string path;   // the name under which it was held first
    unsigned long long order = 0, held = 0;   // see FileEvent: when it was stopped, and when the file was held
    unsigned long long written = 0;           // the time of the last write before the call, as Windows gives it
};

struct StoppedFile {
    enum Outcome { Never, Later, Unclear };
    StoppedCall::Kind kind;
    Outcome outcome;
    long long ms;       // the first time
    std::string path, how;   // how: what happened to the file later
    long long after = 0;     // and how long after the call
};

// A program that tries again does so soon. What happens later than this after the holder let go may be the next save.
const long long soon = 5000;

// "changed" tells when a file was last written, on the clock of the events, or -1 if that was before the call or
// the file is not there.
// "lost": Windows dropped notices, so "not done later" cannot be told.
// Calls that went through although the file was held are left out. A file comes once for each kind of call.
std::vector<StoppedFile> stoppedFiles(const std::vector<StoppedCall>& calls, const std::vector<FileEvent>& events, const std::function<long long(const std::string&, const StoppedCall&)>& changed, bool lost = false);

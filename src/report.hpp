#pragma once
#include <string>
#include <vector>

#include "compare.hpp"
#include "stopped.hpp"

struct Setup {
    std::string version, windows, projectDrive, tempDrive;   // drives as "D: NTFS"
    int holdMs = 0, runs = 0;
    bool showAll = false;
    std::string workFolder, projectFolder;   // shortened in the lists
    std::vector<std::string> skip;           // the names given with --skip
};

std::string runTable(const std::vector<Run>& runs);
std::string report(const Setup& setup, const std::vector<Run>& runs, const Verdict& v);

// What came out of "rsheldfile use"
struct Use {
    std::string holder;
    std::vector<std::string> folders;
    int held = 0, missed = 0, letThrough = 0, lostEvents = 0, unheard = 0;
    double seconds = 0;
    std::string why;                 // the errors behind "unheard"
    bool running = false;            // the program still runs
    bool left = false;               // it has ended, and its temp folder is not empty
    std::vector<int> skipped;        // files left out, for each name in Setup::skip
    std::vector<StoppedFile> files;
    std::vector<std::string> times;  // of day, for each file

    int exitCode() const;
};
std::string useReport(const Setup& setup, const Use& u);
const char* callName(StoppedCall::Kind kind);

// Names and messages may come from the tests. The text as one line that can neither move the cursor nor
// give GitHub Actions a command. The report has been through the same.
std::string shortPaths(const std::string& s, const Setup& setup);   // "%TEMP%" for the temp folder of any run
std::string printableLine(std::string s);

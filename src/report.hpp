#pragma once
#include <string>
#include <vector>

#include "compare.hpp"

struct Setup {
    std::string version, windows, projectDrive, tempDrive;   // drives as "D: NTFS"
    int holdMs = 0, runs = 0;
    bool showAll = false;
    std::string workFolder, projectFolder;   // shortened in the lists
    std::vector<std::string> skip;           // the names given with --skip
};

std::string runTable(const std::vector<Run>& runs);
std::string report(const Setup& setup, const std::vector<Run>& runs, const Verdict& v);

// Names and messages may come from the tests. The text as one line that can neither move the cursor nor
// give GitHub Actions a command. The report has been through the same.
std::string printableLine(std::string s);

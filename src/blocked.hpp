// Finds renames that work in the plain runs and did not happen while a file was held. The change
// notices of the folders show this even when the program hides the error.
#pragma once
#include <set>
#include <string>
#include <string_view>
#include <vector>

struct FileEvent {
    enum Kind { Added, Removed, Renamed };
    Kind kind;
    long long ms;         // same clock as Hold
    std::string path;
    std::string to;       // only for Renamed; always in the same folder as path
    bool folder = false;
    unsigned long long order = 0;   // counts events and stopped calls together, because ms stands still for up to 16
};

struct Hold {
    std::string path;
    long long from, to;   // milliseconds
};

struct BlockedRename {
    std::string path;      // the file or folder that kept its old name
    std::string blocker;   // the held file: path itself, a file in it, or the one it should have replaced
    bool onto = false;     // the blocker is the file that should have been replaced
    bool sure = false;     // in the plain runs every such file was renamed
    std::string kind;      // the shape of its name
    int idle = 0;          // how many files of this kind kept their name in a plain run, at most
    std::vector<std::string> targets;   // names it got in the plain runs
    std::string example;                // a name that a file like it got there
    std::set<std::string> usual = {};   // all names that files like it got there
    int turn = -1;                      // when it was renamed in the first plain run, compared with the others
};

struct Record {
    std::vector<FileEvent> events;
    std::vector<Hold> holds;
    bool allowDelete = false;
    std::string temp = {};   // the temp folder of this run
};

// A file that is held under its first name stays held when it gets another one. Adds those holds.
void followRenames(Record& r);

std::vector<BlockedRename> blockedRenames(const std::vector<const Record*>& plain, const Record& held);

// Shapes of files that every plain run made and that were always deleted or renamed again.
// The same for folders in other folders, except for those that differ in nothing but a number.
std::set<std::string> shortLived(const std::vector<const Record*>& plain, bool folders = false);

// The same name for files that differ only in a number or a random part, as temp files do.
// A path is compared folder by folder.
std::string nameShape(std::string_view name);

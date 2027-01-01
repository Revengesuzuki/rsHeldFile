// Compares plain runs with held runs and sorts every changed test into one list.
#pragma once
#include <set>
#include <string>
#include <vector>

#include "blocked.hpp"
#include "evidence.hpp"
#include "results.hpp"

struct Run {
    std::string holder;   // empty for a plain run
    Results results;
    std::string output;
    std::string xml;   // the JUnit XML, if there is any
    std::vector<std::string> heldPaths;
    Record record;
    std::vector<std::string> roots;   // the watched folders; a line that names only them says nothing
    unsigned exitCode = 0;
    bool timedOut = false;
    double seconds = 0;
    int held = 0, missed = 0, letThrough = 0, lostEvents = 0;
    std::vector<int> skipped;   // files left out by each --skip
    double delayMedian = 0, delayHigh = 0;   // milliseconds from file creation to our open
};

struct Change {
    std::string test, holder;
    Evidence evidence;
    std::string hint;    // an output line, when no held file is named
    std::string moved;   // "a -> b", a rename that the plain runs did and this one did not
    std::string clue;    // a held file that the output names without an error
    std::string shape;   // of the file in "moved", when the output gives only its name
    bool left = false;        // "clue" is a file that the plain runs delete and this one did not
    std::string times = {};   // "1 of 2" for a test that failed in some held runs only
    bool alone = false;       // found when the test ran by itself
    bool itself = false;      // the cleanup of the test failed, but so did the test
};

struct Verdict {
    int stable = 0;                       // tests that passed in every plain run
    std::vector<Change> findings;         // failed in every held run, with a held file named in the error
    std::vector<Change> testOwn;          // the test's own setup or cleanup hit the held file
    std::vector<Change> unclear;          // failed in every held run, cause not shown
    std::vector<Change> unsteady;         // failed in some held runs only
    std::vector<Change> unfinished;       // passed before, gave no result while files were held
    std::set<std::string> skipped;        // passed before, and skipped themselves in every run with a holder
    std::vector<Change> stillFailing;     // also fails afterwards without a holder
    int renamed = 0;                      // tests whose name the last plain run does not know either
    int unchecked = 0;                    // changed tests that the last plain run gave no result for
    int alone = 0;                        // tests that ran again by themselves
    int notAlone = 0;                     // and tests that did not, because that takes too long
    std::vector<std::string> blocked;     // renames that did not happen and belong to no listed test
    std::set<std::string> unexplained;    // holders with renames that did not happen and belong to no listed test, sure or not
    std::vector<std::string> stayed;      // held temp files that were not deleted and belong to no listed test
    std::vector<std::string> notTested;   // holders that held nothing
    std::vector<std::string> gaveNothing; // holders with a run that gave no test results at all
    std::vector<std::string> behind;      // then: files in the project that the plain runs delete and a held run left there

    // 0 nothing found, 1 findings, 2 no full answer
    int exitCode() const;
};

// Puts names with letters that Python escaped back into the results, if a held file has them.
void spellNames(Run& run);

Verdict compare(const std::vector<Run>& plain, const std::vector<Run>& held, Sources& sources);

// The command that runs only this test, or nothing if this runner has no way to do so that we know.
// "own" is the name without the class or file, as in TestResult. For Jest and Vitest the command may
// match more tests, which explainAlone() finds out.
std::vector<std::string> aloneCommand(const std::vector<std::string>& command, const std::string& test, const std::string& own = {});

// Could a run of this test alone tell more? Only if a rename is missing that no listed test explains,
// or if a Node test leaves deletes to the project, which may have hidden that one failed.
bool worthAlone(const Verdict& v, const Change& c, Sources& sources);

// The test ran by itself, without a holder and with one, so all files in both runs are its own. Did a
// rename not happen with the holder? Then "c", whose cause the output does not show, is a finding.
// "usual" is a plain run of all tests. If one that passes there ran as well, the answer is no.
bool explainAlone(Change& c, const Run& usual, const Run& plain, const Run& held, Sources& sources);

// A last plain run tells a held file apart from a mess that an earlier run left behind.
void confirm(Verdict& v, const Run& after);

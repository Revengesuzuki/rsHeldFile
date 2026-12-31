// How long may a file be held before a test fails? Looks for both ends with as few runs as it can: the longest time
// that a test always got through, and the time from which it always failed. Between the two chance decides, because
// programs wait for random times and Windows wakes them up late. This part runs nothing itself.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "compare.hpp"

struct LimitOptions {
    int wanted = 200;    // so many milliseconds a program should get through
    int most = 3200;     // no file is held longer
    int runs = 3;        // before an end is told
    int tries = 40;      // held runs at most
};

struct Ends {
    int worked = 0;        // it passed in every run with this hold time and with all shorter ones, 0 if there is none
    int failed = 0;        // it failed in every run with this one and with all longer ones, 0 if there is none
    int sometimes = 0;     // the shortest time with a failure, 0 if it never failed
    bool sure = false;     // both ends were seen in enough runs, and lie close to each other but for what chance decides
};

class LimitSearch {
public:
    static constexpr int shortest = 20;   // less than that is no more than the clock of Windows can tell

    LimitSearch(std::vector<std::string> tests, const LimitOptions& options);
    int next() const;    // the hold time of the next run, 0 if there is nothing more to find out
    void add(int hold, const Results& r);
    Ends ends(const std::string& test) const;
    int tries() const { return done; }
    std::vector<int> times() const;

private:
    struct Count { int passed = 0, failed = 0; };
    int wish(const std::string& test, bool& refine) const;   // which hold time would tell more about this test?

    int between(int a, int b) const;

    LimitOptions o;
    std::vector<std::string> tests;
    std::vector<int> ladder;   // the times that may be tried
    std::map<int, std::map<std::string, Count>> seen;   // hold time, test
    std::map<int, int> runs;                            // hold time
    int done = 0;
};

struct Limit {
    std::string test;
    Ends ends;
    Change why;   // from compare(), for the shortest time at which it always failed
};

struct Limits {
    LimitOptions options;
    std::vector<Limit> found;       // tests that some hold time made fail
    std::vector<Limit> own;         // the test's own setup or cleanup met the held file
    int stable = 0, patient = 0;    // tests that pass without a holder, and those that never failed
    int tries = 0, letThrough = 0, lost = 0;
    std::vector<int> times;
    bool held = false, over = false;   // was any file held, and did the runs end before all was clear?

    int exitCode() const;
};
bool aroundAnother(const std::string& test, const std::vector<std::string>& failed);
std::string limitReport(const std::string& version, const std::string& windows, const Limits& l, bool showAll);

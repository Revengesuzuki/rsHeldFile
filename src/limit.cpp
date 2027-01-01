#include "limit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>

#include "report.hpp"

using std::string;

void LimitSearch::add(int hold, const Results& r) {
    done++;
    runs[hold]++;
    auto& here = seen[hold];
    for (const string& test : tests) {
        const TestResult* t = r.find(test);
        if (!t || (t->status != Status::Pass && t->status != Status::Fail)) gaps.insert(test);
        if (t) {
            if (t->status == Status::Pass) here[test].passed++;
            if (t->status == Status::Fail) here[test].failed++;
        }
    }
}

std::vector<int> LimitSearch::times() const {
    std::vector<int> out;
    for (auto& [hold, n] : runs) out.push_back(hold);
    return out;
}

// All tests share one ladder of times, each about a fifth longer than the one before. With times of its own for every
// test there would be many more runs, and nobody chooses another number of tries because of less than that.
LimitSearch::LimitSearch(std::vector<string> names, const LimitOptions& options) : o(options), tests(std::move(names)) {
    std::set<int> all = {o.wanted, o.most};
    for (double at = shortest; at < o.most; at = std::max(at + 10, at * 1.2)) {
        const int step = (int)std::lround(at / 10) * 10;
        if (std::abs(step - o.wanted) > o.wanted / 10 && o.most - step > o.most / 10) all.insert(step);
    }
    ladder.assign(all.begin(), all.end());
}

// The step in the middle of two, 0 if they are next to each other. 0 is below the first one.
int LimitSearch::between(int a, int b) const {
    const auto from = std::upper_bound(ladder.begin(), ladder.end(), a), to = std::lower_bound(ladder.begin(), ladder.end(), b);
    return from < to ? *(from + (to - from) / 2) : 0;
}

Ends LimitSearch::ends(const string& test) const {
    Ends e;
    int below = 0, runsBelow = 0, runsAbove = 0;   // below: the longest time that it passed with
    for (auto& [hold, all] : seen) {
        auto it = all.find(test);
        if (it == all.end()) continue;
        if (it->second.failed && !e.sometimes) e.sometimes = hold;
        if (!e.sometimes) e.worked = hold, runsBelow = it->second.passed;
        if (it->second.passed) e.failed = 0, below = hold;
        else if (!e.failed) e.failed = hold, runsAbove = it->second.failed;
    }
    e.atOnce = e.sometimes && e.sometimes == ladder.front();
    if (e.atOnce) {
        auto it = runs.find(e.sometimes);
        e.sure = it != runs.end() && it->second >= o.runs;
        return e;
    }
    const bool low = e.sometimes && !between(e.worked, e.sometimes) && (!e.worked || runsBelow >= o.runs);
    const bool high = e.failed ? runsAbove >= o.runs && !between(below, e.failed) : e.sometimes > 0;
    e.sure = low && high;
    return e;
}

int LimitSearch::wish(const string& test, bool& refine) const {
    std::vector<std::pair<int, Count>> all;
    for (auto& [hold, counts] : seen)
        if (auto it = counts.find(test); it != counts.end()) all.emplace_back(hold, it->second);
    if (all.empty() || std::none_of(all.begin(), all.end(), [](auto& x) { return x.second.failed > 0; })) return 0;
    const Ends e = ends(test);
    refine = true;
    // the lower end first: that is the number that somebody with a loop needs
    if (const int step = between(e.worked, e.sometimes)) return step;
    if (e.atOnce) {   // a pass with a longer time says that the tool opened the file too late
        refine = false;
        return e.sure ? 0 : e.sometimes;
    }
    int below = 0;
    for (auto& [hold, count] : all)
        if (count.passed) below = hold;
    if (const int step = e.failed ? between(below, e.failed) : 0) return step;
    refine = false;
    for (int end : {e.worked, e.failed})
        for (auto& [hold, count] : all)
            if (hold == end && count.passed + count.failed < o.runs) return hold;
    return 0;
}

int LimitSearch::next() const {
    if (done >= o.tries || tests.empty()) return 0;
    for (int first : {o.wanted, o.most})
        if (!runs.contains(first)) return first;
    std::map<int, int> votes, checks;
    for (const string& test : tests) {
        bool refine = false;
        const int hold = wish(test, refine);
        // A test that a run says nothing about, say because the process ended, must not ask for the same run forever.
        if (!hold) continue;
        auto it = runs.find(hold);
        if (refine ? it != runs.end() && it->second >= o.runs : it != runs.end() && it->second >= 2 * o.runs) continue;
        (refine ? votes : checks)[hold]++;
    }
    for (const auto* list : {&votes, &checks})
        if (!list->empty()) return std::max_element(list->begin(), list->end(), [](auto& a, auto& b) { return a.second < b.second; })->first;
    return 0;
}

int Limits::exitCode() const {
    if (std::any_of(found.begin(), found.end(), [&](const Limit& l) { return l.ends.worked < options.wanted; })) return 1;
    return stable == 0 || !held || silent ? 2 : 0;
}

// Not in the middle of a letter
static string cut(const string& s, size_t max) {
    if (s.size() <= max) return s;
    while (max > 0 && ((unsigned char)s[max] & 0xC0) == 0x80) max--;
    return s.substr(0, max) + "...";
}

// A test around others fails because one of them does.
bool aroundAnother(const string& test, const std::vector<string>& failed) {
    return std::any_of(failed.begin(), failed.end(), [&](const string& t) { return t.size() > test.size() && t.starts_with(test) && (t[test.size()] == '/' || t.compare(test.size(), 3, " > ") == 0); });
}

void tellWhy(Limits& l, const LimitSearch& search, const std::vector<string>& steady, const std::vector<Run>& plain, const std::map<int, std::vector<Run>>& held, Sources& sources, const Setup& setup) {
    std::vector<string> failed;
    for (const string& test : steady)
        if (search.ends(test).sometimes) failed.push_back(test);
    l.silent = (int)std::count_if(steady.begin(), steady.end(), [&](const string& test) { return search.silent(test) && !search.ends(test).sometimes; });
    l.patient = int(steady.size() - failed.size()) - l.silent;
    std::map<int, Verdict> verdicts;
    for (const string& test : failed) {
        if (aroundAnother(test, failed)) continue;
        const Ends e = search.ends(test);
        const int hold = e.failed ? e.failed : e.sometimes;
        auto [it, fresh] = verdicts.try_emplace(hold);
        if (auto runs = held.find(hold); fresh && runs != held.end()) it->second = compare(plain, runs->second, sources);
        const Verdict& v = it->second;
        Limit found{test, e, {}};
        bool own = false;
        for (const auto* list : {&v.findings, &v.unclear, &v.testOwn, &v.unsteady, &v.unfinished})
            for (const Change& c : *list)
                if (c.test == test) found.why = c, own = list == &v.testOwn || (c.evidence && c.evidence.origin == Origin::Test);
        for (string* text : {&found.why.hint, &found.why.evidence.line}) *text = shortPaths(*text, setup);
        (own ? l.own : l.found).push_back(found);
    }
}

string limitReport(const string& version, const string& windows, const Limits& l, bool showAll) {
    auto ms = [](int n) { return std::to_string(n) + " ms"; };
    string out = "\nrsheldfile " + version + ", " + windows + "\n" + std::to_string(l.tries) + " runs with files held, for";
    for (size_t i = 0; i < l.times.size(); i++) out += (i ? ", " : " ") + std::to_string(l.times[i]);
    out += " ms\n";
    auto part = [&](const std::vector<Limit>& all, const string& title, const string& note, auto&& fits) {
        std::vector<const Limit*> items;
        for (const Limit& x : all)
            if (fits(x)) items.push_back(&x);
        if (items.empty()) return;
        std::stable_sort(items.begin(), items.end(), [](const Limit* a, const Limit* b) { return a->ends.worked < b->ends.worked; });
        out += "\n" + title + " (" + std::to_string(items.size()) + ")\n" + (note.empty() ? "" : "  " + note + "\n");
        const size_t max = showAll ? items.size() : std::min<size_t>(items.size(), 20);
        for (size_t i = 0; i < max; i++) {
            const Limit& x = *items[i];
            const Ends& e = x.ends;
            out += "\n  " + printableLine(x.test) + "\n";
            out += "    always worked  " + (e.worked ? "up to " + ms(e.worked) : "never, " + ms(e.sometimes) + " was the shortest that was tried and failed") + "\n";
            if (e.atOnce && e.sometimes != e.failed) out += "    passed too     at times, also with longer ones: it hardly waits, and passes if the tool opens the file too late\n";
            else if (e.sometimes != e.failed) out += "    failed at times from " + ms(e.sometimes) + "\n";
            if (!e.atOnce || e.sometimes == e.failed) out += "    always failed  " + (e.failed ? "from " + ms(e.failed) : "never, up to " + ms(l.options.most)) + "\n";
            if (!e.sure) out += "    not sure       the runs ended before both ends were seen often enough\n";
            const string& file = x.why.evidence.heldPath.empty() ? x.why.clue : x.why.evidence.heldPath;
            if (!file.empty()) out += "    held file      " + printableLine(file.substr(file.rfind('\\') + 1)) + "\n";
            if (const string& line = x.why.evidence.line.empty() ? x.why.hint : x.why.evidence.line; !line.empty()) out += "    output         " + printableLine(cut(line, 200)) + "\n";
        }
        if (max < items.size()) out += "\n  and " + std::to_string(items.size() - max) + " more, shown with --all\n";
    };
    const int wanted = l.options.wanted;
    part(l.found, "GIVES UP BEFORE " + ms(wanted), "Try again for longer, or try again at all.", [&](const Limit& x) { return x.ends.worked < wanted; });
    part(l.found, "Gets through " + ms(wanted) + ", but not through any time", "", [&](const Limit& x) { return x.ends.worked >= wanted; });
    part(l.own, "The test's own setup or cleanup failed", "Not counted. This says nothing about the project's code.", [](const Limit&) { return true; });
    out += "\n";
    if (l.stable == 0) out += "NOT TESTED: no test passed in every plain run.\n";
    else if (!l.held) out += "NOT TESTED: no file was held.\n";
    else if (l.patient) out += std::to_string(l.patient) + " of " + std::to_string(l.stable) + " tests never failed. They make no such file, or try again for longer than " + ms(l.options.most) + ".\n";
    if (l.silent) out += std::to_string(l.silent) + (l.silent == 1 ? " test" : " tests") + " gave no result in some of these runs, so " + (l.silent == 1 ? "its limit is" : "their limits are") + " not known. rsheldfile run shows more.\n";
    if (l.letThrough) out += std::to_string(l.letThrough) + " files were let through, because several with a similar name came at once. A test that makes such files may have a shorter limit than shown.\n";
    if (l.missed) out += std::to_string(l.missed) + " files were gone before they could be held. A test that makes such files can pass because of that, and its limit may be shorter than shown.\n";
    if (l.lost) out += "Windows dropped file notices, so some files were not held.\n";
    if (l.over) out += "The runs ended before all was clear. --tries allows more.\n";
    return out;
}

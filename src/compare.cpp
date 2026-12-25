#include "compare.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

#include "text.hpp"

using std::string;

namespace {

std::unordered_map<string, const TestResult*> byName(const Results& r) {
    std::unordered_map<string, const TestResult*> m;
    for (const TestResult& t : r.tests) m.emplace(t.name, &t);
    return m;
}

// A parent fails because its subtest failed. Only the subtest is worth reporting.
bool hasFailingChild(const string& name, const Results& r) {
    for (const TestResult& t : r.tests)
        if (t.status == Status::Fail && t.name.size() > name.size() && t.name.starts_with(name) &&
            (t.name[name.size()] == '/' || t.name.compare(name.size(), 3, " > ") == 0))
            return true;
    return false;
}

string shortName(const string& test) {   // "pkg TestSave/sub" and "a.py::TestC::test_save[x]" keep the function
    string s = test.substr(0, test.find_first_of("[/", test.rfind("::") == string::npos ? test.rfind(' ') + 1 : test.rfind("::")));
    size_t cut = s.find_last_of(": ");
    return lower(cut == string::npos ? s : s.substr(cut + 1));
}

// Go and pytest name a test's temp folder after the test: "TestSave123", "test_save0".
bool inFolderOf(const string& path, const string& test) {
    string name = shortName(test);
    if (test.find("::") != string::npos) name = name.substr(0, 30);   // pytest cuts it there
    if (name.size() < 5 || !name.starts_with("test")) return false;
    string p = normalPath(path);
    for (size_t at = p.find("\\" + name); at != string::npos; at = p.find("\\" + name, at + 1)) {
        size_t end = at + 1 + name.size();
        while (end < p.size() && isdigit((unsigned char)p[end])) end++;
        if (end < p.size() && p[end] == '\\') return true;
    }
    return false;
}

string movedText(const BlockedRename& b) {
    string to = b.onto ? b.blocker.substr(b.blocker.rfind('\\') + 1) : b.targets.empty() ? b.example : b.targets[0];
    return b.path + " -> " + to;
}

// The output shows no error, so look for a rename that did not happen and belongs to this test:
// it lies in the test's own temp folder, or the output names the file under its old or new name.
const BlockedRename* renameOf(const string& test, const string& detail, const std::vector<BlockedRename>& blocked, const Run& run) {
    const BlockedRename* found = nullptr;
    for (const BlockedRename& b : blocked) {
        bool own = inFolderOf(b.path, test);
        if (!own) {
            string folder = b.path.substr(0, b.path.rfind('\\') + 1);
            std::vector<string> names = {b.path, b.blocker};
            for (const string& t : b.targets) names.push_back(folder + t);
            own = !namedIn(detail, names, run.roots).empty();
        }
        if (own && (!found || (b.sure && !found->sure))) found = &b;
    }
    return found;
}

}   // namespace

int Verdict::exitCode() const {
    if (!findings.empty()) return 1;
    return stable == 0 || !notTested.empty() || !unfinished.empty() ? 2 : 0;
}

Verdict compare(const std::vector<Run>& plain, const std::vector<Run>& held, Sources& sources) {
    Verdict v;
    if (plain.empty()) return v;
    std::vector<string> stable;
    for (const TestResult& t : plain[0].results.tests) {
        bool ok = true;
        for (const Run& r : plain) {
            const TestResult* same = r.results.find(t.name);
            ok = ok && same && same->status == Status::Pass;
        }
        if (ok) stable.push_back(t.name);
    }
    v.stable = (int)stable.size();

    std::vector<string> holders;
    std::map<string, std::vector<const Run*>> groups;
    for (const Run& r : held) {
        if (!groups.contains(r.holder)) holders.push_back(r.holder);
        groups[r.holder].push_back(&r);
    }

    for (const string& holder : holders) {
        const auto& runs = groups[holder];
        if (std::any_of(runs.begin(), runs.end(), [](const Run* r) { return r->held == 0; })) {
            v.notTested.push_back(holder);
            continue;
        }
        std::vector<std::unordered_map<string, const TestResult*>> maps;
        std::vector<std::vector<BlockedRename>> blocked;
        std::vector<const Record*> before;
        for (const Run& r : plain) before.push_back(&r.record);
        for (const Run* r : runs) {
            maps.push_back(byName(r->results));
            blocked.push_back(blockedRenames(before, r->record));
        }
        std::vector<Change> fives;   // Rust's error 5, which names no file
        std::set<string> tied;

        size_t unfinishedBefore = v.unfinished.size();
        for (const string& name : stable) {
            size_t failed = 0, silent = 0;
            const TestResult* sample = nullptr;
            const Run* sampleRun = nullptr;
            Evidence best;
            for (size_t i = 0; i < runs.size(); i++) {
                auto it = maps[i].find(name);
                if (it == maps[i].end() || it->second->status == Status::Started) { silent++; continue; }
                if (it->second->status != Status::Fail) continue;
                failed++;
                sample = it->second;
                sampleRun = runs[i];
                if (best.countsAsFinding()) continue;
                Evidence e = findEvidence(sample->detail, sampleRun->heldPaths, sources);
                if (e && (!best || e.countsAsFinding())) best = e;
            }
            Change c{name, holder, best, {}, {}, {}};
            if (failed == runs.size()) {
                if (hasFailingChild(name, sampleRun->results)) continue;
                if (!best) {
                    c.hint = bestHint(sample->detail);
                    bool all = true, sure = true;
                    for (size_t i = 0; i < runs.size() && all; i++) {
                        const TestResult* t = maps[i].find(name)->second;
                        const BlockedRename* b = renameOf(name, t->detail, blocked[i], *runs[i]);
                        all = b != nullptr;
                        if (!b) break;
                        sure = sure && b->sure;
                        c.moved = movedText(*b);
                        c.clue = b->blocker;
                        tied.insert(b->path);
                    }
                    if (!all) {
                        c.moved.clear();
                        std::vector<string> own;
                        for (const string& p : sampleRun->heldPaths)
                            if (inFolderOf(p, name)) own.push_back(p);
                        c.clue = namedIn(sample->detail, own, sampleRun->roots);
                        if (c.clue.empty()) c.clue = namedIn(sample->detail, sampleRun->heldPaths, sampleRun->roots);
                    } else if (sure) {
                        v.findings.push_back(c);
                        continue;
                    }
                }
                if (best && best.code == "5" && best.heldPath.empty()) {
                    fives.push_back(c);
                    continue;
                }
                if (best.countsAsFinding()) v.findings.push_back(c);
                else if (best && best.origin == Origin::Test) v.testOwn.push_back(c);
                else v.unclear.push_back(c);
            } else if (silent) {
                v.unfinished.push_back(c);
            } else if (failed) {
                if (!hasFailingChild(name, sampleRun->results)) v.unsteady.push_back(c);
            }
        }

        // Rust's error 5 has many causes. It counts when every run has at least one blocked rename
        // for each test that shows it. With fewer, there is no telling which test was hit.
        std::vector<const BlockedRename*> shown;
        for (auto& list : blocked) {
            size_t n = 0;
            for (const BlockedRename& b : list)
                if (b.sure && !tied.contains(b.path)) {
                    if (n++ == 0) shown.push_back(&b);
                }
            if (n < fives.size()) shown.clear();
            if (shown.empty()) break;
        }
        for (Change& c : fives) {
            if (shown.size() == runs.size()) {
                c.evidence.operation = "rename";
                if (fives.size() == 1) c.evidence.heldPath = shown.back()->blocker;
                v.findings.push_back(c);
            } else {
                c.hint = c.evidence.line;
                c.evidence = {};
                v.unclear.push_back(c);
            }
        }
        if (fives.empty())
            for (const BlockedRename& b : blocked.back())
                if (b.sure && !tied.contains(b.path) && v.unclear.size() + v.unsteady.size() > 0) v.blocked.push_back(movedText(b) + ", " + holder + " holder");

        // When the process dies, another test may be running each time, so look at the crash itself.
        if (v.unfinished.size() > unfinishedBefore) {
            Evidence crash;
            size_t crashed = 0;
            for (const Run* r : runs)
                if (Evidence e = findCrash(r->output, r->heldPaths, sources)) {
                    crashed++;
                    if (!crash || e.countsAsFinding()) crash = e;
                }
            if (crashed == runs.size()) {
                Change c{"(the test process crashed)", holder, crash, {}, {}, {}};
                (crash.countsAsFinding() ? v.findings : v.testOwn).push_back(c);
            }
        }
    }
    return v;
}

void confirm(Verdict& v, const Run& after) {
    for (auto* list : {&v.findings, &v.unclear}) {
        auto bad = std::stable_partition(list->begin(), list->end(), [&](const Change& c) {
            const TestResult* t = after.results.find(c.test);
            return !t ? c.test.starts_with("(the test process") : t->status == Status::Pass;
        });
        v.stillFailing.insert(v.stillFailing.end(), bad, list->end());
        list->erase(bad, list->end());
    }
}

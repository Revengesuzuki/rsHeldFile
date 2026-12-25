#include "compare.hpp"

#include <algorithm>
#include <map>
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
        for (const Run* r : runs) maps.push_back(byName(r->results));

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
            Change c{name, holder, best, {}};
            if (failed == runs.size()) {
                if (hasFailingChild(name, sampleRun->results)) continue;
                if (!best) c.hint = bestHint(sample->detail);
                if (best.countsAsFinding()) v.findings.push_back(c);
                else if (best && best.origin == Origin::Test) v.testOwn.push_back(c);
                else v.unclear.push_back(c);
            } else if (silent) {
                v.unfinished.push_back(c);
            } else if (failed) {
                if (!hasFailingChild(name, sampleRun->results)) v.unsteady.push_back(c);
            }
        }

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
                Change c{"(the test process crashed)", holder, crash, {}};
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

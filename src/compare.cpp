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

// Did Windows drop notices about files in one of these runs? Then it is not known what happened to every file.
bool lostNotices(const std::vector<Run>& runs) {
    return std::any_of(runs.begin(), runs.end(), [](const Run& r) { return r.lostEvents > 0; });
}

// A parent fails because its subtest failed. Only the subtest is worth reporting.
bool hasFailingChild(const string& name, const Results& r) {
    for (const TestResult& t : r.tests)
        if (t.status == Status::Fail && t.name.size() > name.size() && t.name.starts_with(name) &&
            (t.name[name.size()] == '/' || t.name.compare(name.size(), 3, " > ") == 0))
            return true;
    return false;
}

// unittest runs no test of a class whose setUpClass failed, so that result stands for them all.
void addClassFailures(std::unordered_map<string, const TestResult*>& results, const std::vector<string>& tests) {
    for (const string& test : tests) {
        size_t cut = test.rfind('.');
        if (cut == string::npos || results.contains(test)) continue;
        auto it = results.find(test.substr(0, cut) + ".setUpClass");
        if (it == results.end() && (cut = test.rfind('.', cut - 1)) != string::npos) it = results.find(test.substr(0, cut) + ".setUpModule");
        if (it != results.end() && it->second->status == Status::Fail) results[test] = it->second;
    }
}

// Mocha runs no more tests of a suite after one of its hooks failed. It names the hook in their
// place: 'suite "after each" hook for "saves"'.
void addHookFailures(std::unordered_map<string, const TestResult*>& results, const std::vector<string>& tests) {
    std::vector<std::pair<string, const TestResult*>> hooks;   // suite, result
    for (const auto& [name, result] : results)
        for (const char* title : {"\"before all\" hook", "\"before each\" hook", "\"after each\" hook", "\"after all\" hook"})
            if (size_t at = name.find(title); at != string::npos && result->status == Status::Fail) hooks.emplace_back(name.substr(0, at), result);
    for (const string& test : tests) {
        if (results.contains(test)) continue;
        const TestResult* nearest = nullptr;
        size_t length = 0;
        for (const auto& [suite, result] : hooks)
            if (test.starts_with(suite) && (!nearest || suite.size() > length)) nearest = result, length = suite.size();
        if (nearest) results[test] = nearest;
    }
}

// Vitest and pytest give a file that they cannot load one result with the file's name, and none to
// its tests.
void addFileFailures(std::unordered_map<string, const TestResult*>& results, const std::vector<string>& tests) {
    std::vector<std::pair<string, const TestResult*>> files;   // "a.test.ts", result
    for (const auto& [name, result] : results)
        if (result->status == Status::Fail && (result->own.empty() ? name.ends_with(".py") : name == result->own && contains(baseName(name), "."))) files.emplace_back(name, result);
    for (const string& test : tests)
        if (!results.contains(test))
            for (const auto& [file, result] : files)
                if (test.starts_with(file + ".") || test.starts_with(file + "::")) results[test] = result;
}

// Is this a subtest of Go, "pkg TestDial/::1"? There may be anything behind the slash.
bool goSubtest(const string& test) {
    const size_t from = test.find(' ') + 1, slash = test.find('/', from);
    if (slash == string::npos || contains(test, ".py::")) return false;
    const std::string_view function = std::string_view(test).substr(from, slash - from);
    return !contains(function, ":") && (function.starts_with("Test") || function.starts_with("Fuzz") || function.starts_with("Example") || function.starts_with("Benchmark"));
}

// Where do the last "::" stand in front of the function? pytest and Cargo put them there.
size_t colonsIn(const string& test) { return goSubtest(test) ? string::npos : std::string_view(test).substr(0, parametersAt(test)).rfind("::"); }

// The test's function: "testsave" for "pkg TestSave/sub", "test_save" for "a.py::TestC::test_save[x]"
string shortName(const string& test) {
    const size_t colons = colonsIn(test);
    string s = test.substr(0, test.find_first_of("[/", colons != string::npos ? colons : goSubtest(test) ? test.find(' ') + 1 : test.substr(0, parametersAt(test)).rfind(' ') + 1));
    size_t cut = s.find_last_of(": ");
    return lower(cut == string::npos ? s : s.substr(cut + 1));
}

string movedText(const BlockedRename& b, const string& target = {}) {
    string to = !target.empty() ? target : b.onto ? b.blocker.substr(b.blocker.rfind('\\') + 1) : b.targets.empty() ? b.example : b.targets[0];
    return b.path + " -> " + to;
}

// Which test does a folder belong to?
class Folders {
public:
    explicit Folders(const Run& r) : run(r) {
        for (const TestResult& t : run.results.tests) {
            texts.emplace_back(t.name, normalPath(t.detail));
            const string whole = lower(t.own.empty() ? t.name : t.own), function = whole.substr(goSubtest(t.own.empty() ? t.name : t.own) ? whole.find(' ') + 1 : 0);
            for (const string& name : folderNames(t)) {
                users[name].insert(family(t));
                if (!function.starts_with(name + '/')) owners[name].push_back(t.name);   // not the folder of the test around a subtest
            }
        }
    }

    bool ownedBy(const string& file, const string& test) {
        const TestResult* t = run.results.find(test);
        const string path = normalPath(file);
        if ((t && named(path, *t) != string::npos) || mentioned(path.substr(0, path.rfind('\\')), test)) return true;
        // pytest cuts the names of its folders, so several tests may share one. The output may tell which is meant.
        const string own = t ? tail(path, *t) : "";
        const string numbered = own.substr(0, own.find('\\') + 1);
        return !own.empty() && mentioned(path.substr(0, path.find("\\" + numbered) + numbered.size()), test);
    }

    // The path below the test's own numbered temp folder, or nothing if it is not in there.
    string below(const string& file, const string& test) {
        const TestResult* t = run.results.find(test);
        string p = normalPath(file);
        return t ? p.substr(std::min(p.size(), named(p, *t))) : "";
    }

    // pytest: the path from the test's own numbered folder on. Tests with the same cut name have the
    // same numbers in every run, so this tells their files apart.
    static string tail(const string& file, const TestResult& t) {
        const string p = normalPath(file);
        for (const string& name : folderNames(t))
            for (size_t at = 0; (at = p.find("\\" + name, at)) != string::npos; at++) {
                size_t digits = at + 1 + name.size(), end = digits;
                while (end < p.size() && isdigit((unsigned char)p[end])) end++;
                if (end > digits && end < p.size() && p[end] == '\\') return p.substr(at + 1, end - at) + nameShape(p.substr(end + 1));
            }
        return {};
    }

    // Is it in a folder that has the name of another test?
    bool ofAnother(const string& file, const string& test) {
        const TestResult* t = run.results.find(test);
        string p = normalPath(file);
        for (size_t from = 0, to; (to = p.find('\\', from)) != string::npos; from = to + 1)
            for (size_t end = to; end > from && isdigit((unsigned char)p[end - 1]);)
                if (auto it = users.find(p.substr(from, --end - from)); it != users.end()) {
                    if (t && !it->second.contains(family(*t))) return true;
                    return t && namesOther(normalPath(t->detail), "\\" + it->first, p.substr(end, to - end));
                }
        return false;
    }

    // Is this the name of a test and a number?
    bool ofTest(string name) {
        while (!name.empty() && isdigit((unsigned char)name.back()))
            if (name.pop_back(); users.contains(name)) return true;
        return false;
    }

    // Did this run make a file with this path?
    bool made(const string& file) {
        if (paths.empty())
            for (const FileEvent& e : run.record.events)
                if (e.kind != FileEvent::Removed) paths.insert(normalPath(e.kind == FileEvent::Renamed ? e.to : e.path));
        return paths.contains(normalPath(file));
    }

    // Is there another file with this name in the run, which no blocked rename has to do with?
    bool elsewhere(const string& name, const std::vector<BlockedRename>& blocked) {
        auto [it, fresh] = others.try_emplace(name);
        if (!fresh) return it->second;
        std::set<string> all;
        for (const FileEvent& e : run.record.events) {
            string p = normalPath(e.kind == FileEvent::Renamed ? e.to : e.path);
            if (e.kind != FileEvent::Removed && !e.folder && baseName(p) == name) all.insert(p.substr(0, p.rfind('\\')));
        }
        for (const BlockedRename& b : blocked) all.erase(normalPath(b.path.substr(0, b.path.rfind('\\'))));
        return it->second = !all.empty();
    }

private:
    // Tests that share a cut name differ in the number. Does the text have this name with other numbers only?
    static bool namesOther(const string& text, const string& name, const string& number) {
        bool other = false;
        for (size_t at = 0; (at = text.find(name, at)) != string::npos;) {
            size_t end = at += name.size();
            while (end < text.size() && isdigit((unsigned char)text[end])) end++;
            if (end == at) continue;
            if (text.substr(at, end - at) == number) return false;
            other = true;
        }
        return other;
    }

    // Go and pytest name a test's temp folder after the test and add a number: "TestSave123",
    // "TestSaveweb7" for "TestSave/web", and "test_save_a_0" for "test_save[a]". Letters outside of ASCII stay.
    static std::vector<string> folderNames(const TestResult& t) {
        const size_t colons = colonsIn(t.own.empty() ? t.name : t.own);
        bool pytest = colons != string::npos || !t.own.empty(), go = colons == string::npos;   // JUnit XML may come from either
        string name = lower(!t.own.empty() ? t.own : t.name.substr(pytest ? colons + 2 : t.name.rfind(' ') + 1)), word, joined;
        if (!name.starts_with("test") || name.size() < 5) return {};
        size_t letters = 0;
        for (char c : name) {
            const unsigned char u = c;
            if ((u & 0xC0) != 0x80 && ++letters > 30) break;   // pytest cuts it there
            word += isalnum(u) || u > 127 ? c : '_';
        }
        auto kept = [](std::string_view s) {   // what Go leaves of it
            string out;
            for (char c : s)
                if (isalnum((unsigned char)c) || (unsigned char)c > 127 || contains("!#$%&()+,-.=@^_{}~ ", std::string_view(&c, 1))) out += c;
            return out;
        };
        joined = kept(name);
        std::vector<string> out;
        if (pytest) out.push_back(word);
        if (go) out.insert(out.end(), {joined, name.substr(0, name.find('/'))});
        if (size_t end = 64; go && name.size() > end) {   // newer versions cut it there, and drop the rest of a letter
            while ((name[end] & 0xC0) == 0x80) end--;
            out.push_back(kept(std::string_view(name).substr(0, end)));
        }
        return out;
    }
    static string family(const TestResult& t) {   // a Go test and its subtests, or one pytest test
        size_t from = !t.own.empty() ? t.name.size() - std::min(t.name.size(), t.own.size()) : t.name.rfind(' ') + 1;
        return t.name.substr(0, contains(t.name, "::") && !goSubtest(t.own.empty() ? t.name : t.own) ? string::npos : t.name.find('/', from));
    }

    // Is it in a folder with this test's name, which no other test has? Returns where the rest of the path begins.
    size_t named(const string& path, const TestResult& test) {
        for (const string& name : folderNames(test))
            for (size_t at = 0; users[name].size() == 1 && (at = path.find("\\" + name, at)) != string::npos; at++) {
                size_t digits = at + 1 + name.size(), end = digits;
                while (end < path.size() && isdigit((unsigned char)path[end])) end++;
                if (end > digits && end < path.size() && path[end] == '\\' && !fitsAnother(path, at + 1, digits, end, test)) return end + 1;
            }
        return string::npos;
    }

    // "TestSave21907" may belong to TestSave or to TestSave2, and "TestSave/2" has such a folder too. Nobody can tell
    // then. A test around this one is no other.
    bool fitsAnother(const string& path, size_t from, size_t digits, size_t end, const TestResult& test) {
        size_t first = digits;   // where the digits begin, those in the name of the test too
        while (first > from + 1 && isdigit((unsigned char)path[first - 1])) first--;
        for (size_t to = first; to < end; to++)
            if (auto it = owners.find(path.substr(from, to - from)); to != digits && it != owners.end())
                for (const string& other : it->second)
                    if (other != test.name && !test.name.starts_with(other + '/') && mayBeNumber(path, to, end, test)) return true;
        return false;
    }

    // Can the runner have put this number behind a name? Go takes one of 32 bits by chance, older versions one of nine
    // digits. pytest counts from 0, so there has to be a folder with the number before it.
    bool mayBeNumber(const string& path, size_t from, size_t end, const TestResult& test) {
        const string number = path.substr(from, end - from);
        size_t after = end + 1;
        while (after < path.size() && isdigit((unsigned char)path[after])) after++;
        const bool go = test.own.empty() ? colonsIn(test.name) == string::npos : after >= end + 4 && (after == path.size() || path[after] == '\\');   // Go has "001" in it
        if (number.size() > 1 && number[0] == '0') return go && number.size() == 9;
        if (go) return number.size() < 10 || (number.size() == 10 && number <= "4294967295");
        if (number == "0" || number.size() > 9 || run.lostEvents) return true;
        const string before = path.substr(0, from) + std::to_string(std::stoi(number) - 1);
        made(before);   // reads the paths of this run
        const auto it = paths.lower_bound(before), in = paths.lower_bound(before + '\\');
        return (it != paths.end() && *it == before) || (in != paths.end() && in->starts_with(before + '\\'));
    }

    // Is it a generated folder that this test's output names, and no other output?
    bool mentioned(const string& folder, const string& test) {
        auto [it, fresh] = mentions.try_emplace(folder);
        if (fresh && generated(folder))
            for (auto& [name, text] : texts)
                if (names(text, folder)) it->second.insert(name);
        auto familyOf = [&](const string& name) { return family(*run.results.find(name)); };
        return it->second.contains(test) && std::all_of(it->second.begin(), it->second.end(), [&](const string& t) { return familyOf(t) == familyOf(test); });
    }
    bool generated(const string& folder) const {   // has a number or a random part below the watched folder
        string below;
        for (const string& root : run.roots)
            if (string r = normalPath(root) + '\\'; folder.starts_with(r) && (below.empty() || folder.size() - r.size() < below.size())) below = folder.substr(r.size());
        return below != nameShape(below);
    }
    static bool names(const string& text, const string& folder) {
        for (size_t at = 0; (at = text.find(folder, at)) != string::npos; at++) {
            char after = at + folder.size() < text.size() ? text[at + folder.size()] : ' ';
            if (!isalnum((unsigned char)after) && after != '_' && after != '-' && after != '.') return true;
        }
        return false;
    }

    const Run& run;
    std::vector<std::pair<string, string>> texts;       // test, output
    std::map<string, std::set<string>> users, mentions;   // folder name or folder, tests
    std::map<string, std::vector<string>> owners;         // folder name, tests that it is the whole name of
    std::set<string> paths;                               // answers of made
    std::map<string, bool> others;                        // file name, answer of elsewhere
};

// The output shows no error, so look for a rename that did not happen and belongs to this test:
// it lies in the test's own temp folder, or the output names the file under its old or new name.
struct Tie {
    const BlockedRename* rename = nullptr;
    bool loose = false;   // the output gives a name without a folder, which another test may use too
    string target = {};   // the output names the file that it would have become, which this run never made
    bool named = false;   // an error message gives the path of one of its files
};

Tie renameOf(const string& test, const string& detail, const std::vector<BlockedRename>& blocked, const Run& run, Folders& folders) {
    Tie found;
    // A held file with a random name in the output shows which folder the test is in. If the output
    // gives its whole path, the test stopped there, and a rename of other files says nothing.
    std::set<string> homes, stopped;
    const string text = lower(detail);
    string errors;   // pytest also prints the arguments of the test, which may be paths
    for (const string& line : splitLines(detail))
        if (contains(line, "rror") || contains(line, "xception") || contains(line, "annot") || contains(line, "ailed")) errors += line + '\n';
    for (const Hold& h : run.record.holds) {
        string path = normalPath(h.path), name = baseName(path);
        if (!contains(text, name) || !contains(nameShape(name), "*")) continue;
        homes.insert(path.substr(0, path.rfind('\\')));
        if (namesFile(detail, h.path) == Naming::Exact) stopped.insert(path);
    }
    for (const BlockedRename& b : blocked) {
        std::vector<string> names = {b.path, b.blocker};
        for (const string& t : b.targets) names.push_back(b.path.substr(0, b.path.rfind('\\') + 1) + t);
        const bool about = stopped.empty() || std::any_of(names.begin(), names.end(), [&](const string& n) { return stopped.contains(normalPath(n)); });
        Naming naming = about && folders.ownedBy(b.path, test) ? Naming::Exact : Naming::No;
        for (size_t i = 0; i < names.size() && naming != Naming::Exact; i++) {
            Naming n = namesFile(detail, names[i]);
            if (n != Naming::Loose || (!folders.ofAnother(b.path, test) && !folders.elsewhere(baseName(normalPath(names[i])), blocked))) naming = std::max(naming, n);
        }
        string target;
        // A lost notice may be the one about that name.
        for (auto it = b.usual.begin(); about && !run.lostEvents && target.empty() && it != b.usual.end(); ++it)
            if (string path = b.path.substr(0, b.path.rfind('\\') + 1) + *it; namesFile(detail, path) == Naming::Exact && !folders.made(path)) target = *it;
        if (!target.empty()) naming = Naming::Exact;
        if (naming == Naming::No || (!about && naming == Naming::Loose)) continue;
        if (naming == Naming::Loose && !homes.empty() && !homes.contains(normalPath(b.path.substr(0, b.path.rfind('\\'))))) continue;
        Tie t{&b, naming == Naming::Loose, target};
        if (!target.empty()) names.push_back(b.path.substr(0, b.path.rfind('\\') + 1) + target);
        t.named = std::any_of(names.begin(), names.end(), [&](const string& n) { return namesFile(errors, n) == Naming::Exact; });
        auto worth = [](const Tie& x) { return (x.rename->sure || !x.target.empty()) + !x.loose * 2; };
        // Two renames of this test did not happen. If the output names neither, the first one to fail stopped the program.
        const bool sooner = found.rename && !t.loose && worth(t) == worth(found) && (t.named != found.named ? t.named : !t.named && b.turn >= 0 && b.turn < found.rename->turn);
        if (!found.rename || worth(t) > worth(found) || sooner) found = t;
    }
    return found;
}

// Does the output of a failed test show this rename with an error?
bool shownByTest(const BlockedRename& b, const Results& results) {
    return std::any_of(results.tests.begin(), results.tests.end(), [&](const TestResult& t) {
        if (t.status != Status::Fail || !contains(t.detail, baseName(b.path))) return false;
        std::vector<string> lines = splitLines(t.detail);
        return std::any_of(lines.begin(), lines.end(), [&](const string& l) { return !errorCode(l).empty() && namesFile(l, b.path) == Naming::Exact; });
    });
}

// The output names a held file that the plain runs always delete or rename. Only a unique name
// counts, one with a number or a random part.
// A folder that could not go because a held file was in it counts too, if its name has a random
// part and it is not the test's own temp folder: that one goes after every test.
// A name without its folder does not count if the plain runs have a file of that name too.
string leftover(const string& detail, const Run& run, const std::set<string>& shortLived, const std::set<string>& shortLivedFolders, const std::set<string>& usual, Folders& folders) {
    auto random = [](const string& name) {   // a letter follows a digit
        return std::adjacent_find(name.begin(), name.end(), [](unsigned char a, unsigned char b) { return isdigit(a) && isalpha(b); }) != name.end();
    };
    auto inside = [&](const string& path) {   // not a watched folder, nor right in one
        return std::any_of(run.roots.begin(), run.roots.end(), [&](const string& r) { return path.starts_with(r + '\\') && path.find('\\', r.size() + 1) != string::npos; });
    };
    for (const Hold& h : run.record.holds) {
        for (string path = h.path.substr(0, h.path.rfind('\\')); inside(path); path.resize(path.rfind('\\'))) {
            string name = baseName(normalPath(path));
            if (random(name) && shortLivedFolders.contains(nameShape(name)) && !folders.ofTest(name) && namesFile(detail, path) == Naming::Exact) return h.path;
        }
        string name = baseName(normalPath(h.path)), shape = nameShape(name);
        if (shape == name || !shortLived.contains(shape)) continue;
        Naming naming = namesFile(detail, h.path);
        if (naming == Naming::Exact || (naming == Naming::Loose && !usual.contains(name))) return h.path;
    }
    return {};
}

// Held temp files that nobody deleted or renamed while they were held, though the plain runs always do.
// None if Windows dropped notices: one of them may have been about the delete.
std::vector<string> stayedFiles(const Run& run, const std::set<string>& shortLived, const std::set<string>& usual) {
    std::vector<string> out;
    if (run.lostEvents) return out;
    std::map<string, long long> gone;   // path, when
    std::set<string> renamed;
    for (const FileEvent& e : run.record.events) {
        if (e.kind == FileEvent::Renamed) renamed.insert(normalPath(e.path));
        if (e.kind == FileEvent::Removed) gone[normalPath(e.path)] = e.ms;
    }
    // Deleted later, but together with its folder: that was the test's cleanup, not the program's second try.
    auto cleanedUp = [&](const string& path, long long ms) {
        auto folder = gone.find(path.substr(0, path.rfind('\\')));
        return folder != gone.end() && folder->second >= ms && folder->second <= ms + 50;
    };
    std::set<string> seen;
    for (const Hold& h : run.record.holds) {
        string path = normalPath(h.path), name = baseName(path), shape = nameShape(name);
        if (shape == name || usual.contains(name) || !shortLived.contains(shape) || !seen.insert(path).second) continue;
        if (renamed.contains(path)) continue;
        if (auto it = gone.find(path); it == gone.end() || (it->second >= h.to && cleanedUp(path, it->second))) out.push_back(h.path);
    }
    return out;
}

// A file with an ordinary name that the program could not delete. If nothing in a Go test's own folder
// is renamed in the plain runs, a held file there can only be in the way of a delete. Was it the
// program's delete or the cleanup after the test? In the plain runs the test goes on and makes another
// file, or the output of the failed test names the file or its folder.
string undeleted(const string& test, const string& detail, std::vector<Folders>& before, const std::vector<Run>& plain, const Run& run, Folders& folders) {
    if (lostNotices(plain) || run.lostEvents) return {};
    std::map<string, size_t> gone;   // file below the test's folder, in how many plain runs it was deleted
    std::set<string> early;          // deleted before the last file was made
    for (size_t i = 0; i < plain.size(); i++) {
        std::map<string, bool> now;
        for (const FileEvent& e : plain[i].record.events) {
            string path = nameShape(before[i].below(e.path, test));
            if (path.empty()) continue;
            if (e.kind == FileEvent::Renamed) return {};
            if (e.folder) continue;
            if (e.kind == FileEvent::Removed) now.try_emplace(path, false);
            else for (auto& [file, is] : now) is = true;
        }
        for (auto& [file, is] : now)
            if (gone[file]++; is) early.insert(file);
    }
    std::map<string, long long> removed;
    for (const FileEvent& e : run.record.events)
        if (e.kind == FileEvent::Removed) removed[normalPath(e.path)] = e.ms;
    std::set<string> all;
    for (const Hold& h : run.record.holds)
        if (!folders.below(normalPath(h.path), test).empty()) all.insert(normalPath(h.path));
    for (const Hold& h : run.record.holds) {
        string path = normalPath(h.path), own = folders.below(path, test), folder = path.substr(0, path.rfind('\\')), shape = nameShape(own);
        if (own.empty() || !gone.contains(shape) || gone[shape] != plain.size()) continue;
        if (auto it = removed.find(path); it != removed.end() && it->second < h.to) continue;
        bool inFolder = std::count(own.begin(), own.end(), '\\') > 1;   // below "001"
        // If it is the only one, its name without the folder is enough.
        if (early.contains(shape) || namesFile(detail, path) == Naming::Exact || (all.size() == 1 && namesFile(detail, path) != Naming::No) || (inFolder && namesFile(detail, folder) == Naming::Exact)) return h.path;
    }
    return {};
}

}   // namespace

// The same for pytest, which keeps the folder of a test. So a file that goes alone in the plain runs,
// without its folder, was not deleted by a cleanup, and here it was held and stayed.
string undeletedByPytest(const TestResult& test, const std::vector<Run>& plain, const Run& run, Folders& folders) {
    if (lostNotices(plain) || run.lostEvents) return {};
    auto removedIn = [](const Run& r) {
        std::map<string, long long> out;
        for (const FileEvent& e : r.record.events)
            if (e.kind == FileEvent::Removed) out[normalPath(e.path)] = e.ms;
        return out;
    };
    auto withFolder = [](const std::map<string, long long>& gone, const string& path, long long ms) {
        auto folder = gone.find(path.substr(0, path.rfind('\\')));
        return folder != gone.end() && folder->second >= ms && folder->second <= ms + 50;
    };
    std::map<string, size_t> alone;   // in how many plain runs
    for (const Run& r : plain) {
        const std::map<string, long long> gone = removedIn(r);
        std::set<string> now;
        for (const FileEvent& e : r.record.events) {
            const string tail = Folders::tail(e.path, test);
            if (tail.empty()) continue;
            const string own = tail.substr(0, tail.find('\\'));
            if (e.kind == FileEvent::Renamed) alone[own] = plain.size() + 1;   // something is renamed there
            else if (e.kind == FileEvent::Removed && !e.folder && !withFolder(gone, normalPath(e.path), e.ms)) now.insert(tail);
        }
        for (const string& tail : now) alone[tail]++;
    }
    const std::map<string, long long> gone = removedIn(run);
    string found;
    for (const Hold& h : run.record.holds) {
        const string path = normalPath(h.path), tail = Folders::tail(path, test);
        if (tail.empty() || alone.contains(tail.substr(0, tail.find('\\'))) || !alone.contains(tail) || alone[tail] != plain.size() || !folders.ownedBy(path, test.name)) continue;
        if (auto it = gone.find(path); it != gone.end() && (it->second < h.to || !withFolder(gone, path, it->second))) continue;
        if (namesFile(test.detail, path) != Naming::No) return h.path;
        if (found.empty()) found = h.path;
    }
    return found;
}

void spellNames(Run& run) {
    std::map<string, string> names;   // escaped, as they are
    for (const string& path : run.heldPaths)
        for (size_t from = 0, to; from < path.size(); from = to + 1) {
            to = std::min(path.find('\\', from), path.size());
            string name = path.substr(from, to - from), escaped = pythonEscaped(name);
            if (escaped != name) names[escaped] = name;
        }
    for (TestResult& t : run.results.tests)
        for (const auto& [escaped, name] : names)
            for (size_t at = 0; (at = t.detail.find(escaped, at)) != string::npos; at += name.size()) t.detail.replace(at, escaped.size(), name);
}

// The runner stopped before it ran a test, or its report is missing.
static bool noResults(const Run& r) {
    return std::none_of(r.results.tests.begin(), r.results.tests.end(), [](const TestResult& t) { return t.status == Status::Pass || t.status == Status::Fail; });
}

int Verdict::exitCode() const {
    if (!findings.empty()) return 1;
    return stable == 0 || !notTested.empty() || !gaveNothing.empty() || !unfinished.empty() ? 2 : 0;
}

// A folder was not renamed because of a file in it. If the output shows a failed delete, the program could not even
// remove the old folder with that name, and that is the reason. If the test deletes something itself, it may have been that.
enum class OldFolder { No, Program, Unclear };
static OldFolder keepsOldFolder(Change& c, const string& folder, const string& detail, Sources& sources, const string& test) {
    if (!normalPath(c.clue).starts_with(normalPath(folder) + '\\')) return OldFolder::No;
    for (const string& line : splitLines(detail)) {
        const string code = errorCode(line);
        if (code != "145" && code != "32") continue;
        if (sources.testDeletes(test)) return OldFolder::Unclear;
        c.evidence.operation = "delete", c.evidence.code = code, c.evidence.line = string(trim(line)), c.evidence.heldPath = c.clue;
        c.evidence.origin = Origin::Project;
        c.moved.clear(), c.clue.clear(), c.hint.clear();
        return OldFolder::Program;
    }
    return OldFolder::No;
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

    std::set<string> usual;   // names of files in the plain runs
    for (const Run& r : plain)
        for (const FileEvent& e : r.record.events)
            for (const string& path : {e.path, e.to}) usual.insert(baseName(normalPath(path)));

    // A held run can leave files in the project that stop the runner itself in the next one.
    if (auto stop = std::find_if(held.begin(), held.end(), [](const Run& r) { return noResults(r); }); stop != held.end() && !plain[0].lostEvents) {
        auto inProject = [](const Run& r) {   // path, is it still there after the run?
            std::map<string, bool> out;
            const string temp = normalPath(r.record.temp) + '\\';
            for (const FileEvent& e : r.record.events) {
                if (e.folder) continue;
                if (temp.size() < 2 || !normalPath(e.path).starts_with(temp)) out[e.path] = e.kind == FileEvent::Added;
                if (e.kind == FileEvent::Renamed && (temp.size() < 2 || !normalPath(e.to).starts_with(temp))) out[e.to] = true;
            }
            return out;
        };
        std::map<string, bool> usually = inProject(plain[0]);
        std::set<string> behind;
        for (auto r = held.begin(); r != stop; ++r)
            for (auto& [path, there] : r->lostEvents ? std::map<string, bool>() : inProject(*r)) {
                if (auto it = usually.find(path); there && it != usually.end() && !it->second) behind.insert(path);
                if (!there) behind.erase(path);
            }
        v.behind.assign(behind.begin(), behind.end());
    }

    std::vector<string> holders;
    std::map<string, std::vector<const Run*>> groups;
    for (const Run& r : held) {
        if (!groups.contains(r.holder)) holders.push_back(r.holder);
        groups[r.holder].push_back(&r);
    }

    for (const string& holder : holders) {
        const auto& runs = groups[holder];
        if (std::any_of(runs.begin(), runs.end(), [](const Run* r) { return r->held == 0; })) {
            const bool nothing = std::any_of(runs.begin(), runs.end(), [](const Run* r) { return r->held == 0 && noResults(*r); });
            (nothing ? v.gaveNothing : v.notTested).push_back(holder);
            continue;
        }
        std::vector<std::unordered_map<string, const TestResult*>> maps;
        std::vector<std::vector<BlockedRename>> blocked;
        std::vector<Folders> folders, plainFolders(plain.begin(), plain.end());
        std::vector<const Record*> before;
        for (const Run& r : plain) before.push_back(&r.record);
        const std::set<string> brief = lostNotices(plain) ? std::set<string>() : shortLived(before), briefFolders = lostNotices(plain) ? std::set<string>() : shortLived(before, true);
        for (const Run* r : runs) {
            maps.push_back(byName(r->results));
            if (r->results.format == "unittest") addClassFailures(maps.back(), stable);
            if (r->results.format == "tap") addHookFailures(maps.back(), stable);
            if (r->results.format == "junit" || r->results.format == "pytest") addFileFailures(maps.back(), stable);
            folders.emplace_back(*r);
            blocked.push_back(blockedRenames(before, r->record));
            // A lost notice may be the missing rename.
            if (r->lostEvents || lostNotices(plain))
                for (BlockedRename& b : blocked.back()) b.sure = false, b.idle = 1 << 20;
        }
        std::vector<Change> fives;   // Rust's error 5, which names no file
        std::vector<Change> loose;   // the output gives only the name of the file
        struct Doubtful {
            Change change;
            Evidence cleanup;
            string kind;
            size_t spare;
            std::vector<string> files;
        };
        std::vector<Doubtful> doubtful;   // files of this kind stay in the plain runs too, but fewer
        std::set<string> tied;

        size_t unfinishedBefore = v.unfinished.size();
        for (const string& name : stable) {
            size_t failed = 0, silent = 0, skipped = 0;
            const TestResult* sample = nullptr;
            const Run* sampleRun = nullptr;
            Evidence best;
            size_t bestRun = 0;
            for (size_t i = 0; i < runs.size(); i++) {
                auto it = maps[i].find(name);
                if (it == maps[i].end() || it->second->status == Status::Started) { silent++; continue; }
                skipped += it->second->status == Status::Skip;
                if (it->second->status != Status::Fail) continue;
                failed++;
                sample = it->second;
                sampleRun = runs[i];
                if (best.countsAsFinding()) continue;
                // The output may give only the name of a file. Then the one in the test's own folder is meant.
                std::vector<string> near = sampleRun->heldPaths;
                std::stable_partition(near.begin(), near.end(), [&](const string& p) { return !folders[i].below(p, name).empty(); });
                string detail = sample->detail;
                Evidence e;
                while (e = findEvidence(detail, near, sources, shortName(sample->own.empty() ? name : sample->own), name), e.countsAsFinding() && e.where.empty() && !e.heldPath.empty() && folders[i].below(e.heldPath, name).empty() && folders[i].ofAnother(e.heldPath, name)) {
                    // A line without a place may be from the log of another test that runs at the same time.
                    string rest;
                    for (const string& line : splitLines(detail))
                        if (trim(line) != e.line) rest += line + '\n';
                    if (rest.size() >= detail.size()) break;
                    detail = rest;
                }
                if (e && (!best || e.countsAsFinding())) best = e, bestRun = i;
            }
            Change c{name, holder, best, {}, {}, {}, {}};
            if (failed == runs.size()) {
                if (hasFailingChild(name, sampleRun->results)) continue;
                // The test's cleanup may trip over a file that is only there because the program's
                // rename failed before. Or the program printed the error, and does not say what it called.
                // The place of a cleanup is not known if it used Node's promises.
                if (best && (best.origin == Origin::Test || (best.origin == Origin::Unknown && best.operation == "delete")) && (best.operation == "delete" || best.operation == "file access") && !sources.testRenames(shortName(sample->own.empty() ? name : sample->own))) {
                    bool all = true;
                    size_t spare = string::npos;   // so many more of these files stay than in the plain runs, if some always do
                    string kind;
                    std::vector<string> files;
                    for (size_t i = 0; i < runs.size() && all; i++) {
                        const string& detail = maps[i].find(name)->second->detail;
                        // Some files of this kind may stay in the plain runs too. Then there must be more
                        // of them now, and the test must have failed by itself as well.
                        const bool itself = alsoFailsItself(detail);
                        auto more = [&](const BlockedRename& x) { return std::count_if(blocked[i].begin(), blocked[i].end(), [&](const BlockedRename& y) { return y.kind == x.kind; }) - x.idle; };
                        const BlockedRename* b = nullptr;
                        for (const BlockedRename& x : blocked[i])
                            if (x.sure && namesFile(detail, x.path) == Naming::Exact) { b = &x; break; }
                        // The cleanup deletes the files in any order, so it may trip over another one of the test's.
                        if (!b && itself)
                            for (const BlockedRename& x : blocked[i])
                                if (x.sure && folders[i].ownedBy(x.path, name) && (!b || (x.turn >= 0 && x.turn < b->turn))) b = &x;
                        if (!b && itself)
                            for (const BlockedRename& x : blocked[i])
                                if (more(x) > 0 && namesFile(detail, x.path) == Naming::Exact) { b = &x; break; }
                        all = b != nullptr;
                        if (!all) break;
                        if (!b->sure) spare = std::min(spare, (size_t)more(*b)), kind = b->kind;
                        c.moved = movedText(*b);
                        c.clue = b->blocker;
                        files.push_back(b->path);
                    }
                    if (all) {
                        Evidence last = findEvidence(sample->detail, sampleRun->heldPaths, sources, shortName(sample->own.empty() ? name : sample->own));
                        c.hint = last ? last.line : best.line;   // from the same run as the rename
                        c.evidence = {};
                        if (kind.empty()) v.findings.push_back(c);
                        else doubtful.push_back({c, best, kind, spare, files});
                        if (kind.empty()) tied.insert(files.begin(), files.end());
                        continue;
                    }
                    c.moved = c.clue = {};
                }
                if (!best) {
                    c.hint = bestHint(sample->detail);
                    bool all = true, sure = true;
                    std::vector<string> files;
                    for (size_t i = 0; i < runs.size() && all; i++) {
                        const TestResult* t = maps[i].find(name)->second;
                        Tie tie = renameOf(name, t->detail, blocked[i], *runs[i], folders[i]);
                        const BlockedRename* b = tie.rename;
                        all = b != nullptr;
                        if (!b) break;
                        // An error in the output that names no file is as good as "always renamed"
                        // if the file is surely the test's.
                        std::vector<string> lines = splitLines(t->detail);
                        bool said = !tie.loose && std::any_of(lines.begin(), lines.end(), [](const string& l) { string e = errorCode(l); return e == "5" || e == "32"; });
                        sure = sure && (b->sure || said || !tie.target.empty());
                        c.moved = movedText(*b, tie.target);
                        c.clue = b->blocker;
                        if (tie.loose) c.shape = nameShape(baseName(b->path));
                        else files.push_back(b->path);
                    }
                    sure = sure && !(all && sources.testRenames(shortName(sample->own.empty() ? name : sample->own)));
                    // No rename explains it. A temp file that the program could not delete may.
                    bool tap = sampleRun->results.format == "tap", lets = sampleRun->record.allowDelete;
                    string rest = tap || lets || (all && sure) ? "" : leftover(sample->detail, *sampleRun, brief, briefFolders, usual, folders[runs.size() - 1]);
                    // Not in the output either, but still in the test's own temp folder?
                    if (rest.empty() && !tap && !lets && !(all && sure))
                        for (size_t i = 0; i < runs.size(); i++) {
                            std::vector<string> left = stayedFiles(*runs[i], brief, usual);
                            auto own = std::find_if(left.begin(), left.end(), [&](const string& p) { return folders[i].ownedBy(p, name); });
                            rest = own == left.end() ? "" : *own;
                            if (rest.empty()) break;
                        }
                    else for (size_t i = 0; i < runs.size() && !rest.empty(); i++)
                        if (leftover(maps[i].find(name)->second->detail, *runs[i], brief, briefFolders, usual, folders[i]).empty()) rest.clear();
                    if (!rest.empty() && !sources.testDeletes(shortName(sample->own.empty() ? name : sample->own))) {
                        c.moved.clear();
                        c.shape.clear();
                        c.clue = rest;
                        c.left = true;
                        v.findings.push_back(c);
                        continue;
                    }
                    if (!all && !lets && sources.goTestLeavesDeletes(shortName(sample->own.empty() ? name : sample->own))) {
                        for (size_t i = 0; i < runs.size(); i++)
                            if ((rest = undeleted(name, maps[i].find(name)->second->detail, plainFolders, plain, *runs[i], folders[i])).empty()) break;
                        if (!rest.empty()) {
                            c.moved.clear();
                            c.shape.clear();
                            c.clue = rest;
                            c.left = true;
                            v.findings.push_back(c);
                            continue;
                        }
                    }
                    if (!all && !lets && (sampleRun->results.format == "pytest" || sampleRun->results.format == "junit") && sources.pyTestLeavesDeletes(shortName(sample->own.empty() ? name : sample->own))) {
                        for (size_t i = 0; i < runs.size(); i++)
                            if ((rest = undeletedByPytest(*maps[i].find(name)->second, plain, *runs[i], folders[i])).empty()) break;
                        if (!rest.empty()) {
                            c.moved.clear();
                            c.shape.clear();
                            c.clue = rest;
                            c.left = true;
                            v.findings.push_back(c);
                            continue;
                        }
                    }
                    if (!all || (!sure && !c.shape.empty())) {
                        c.moved.clear();
                        std::vector<string> own;
                        for (const string& p : sampleRun->heldPaths)
                            if (folders.back().ownedBy(p, name)) own.push_back(p);
                        c.clue = namedIn(sample->detail, own, sampleRun->roots);
                        if (c.clue.empty()) c.clue = namedIn(sample->detail, sampleRun->heldPaths, sampleRun->roots);
                    } else if (sure) {
                        OldFolder old = OldFolder::No;
                        for (const string& f : files)
                            if (old = keepsOldFolder(c, f, sample->detail, sources, shortName(sample->own.empty() ? name : sample->own)); old != OldFolder::No) break;
                        if (old == OldFolder::Unclear) {
                            c.moved.clear();
                            v.unclear.push_back(c);
                            continue;
                        }
                        tied.insert(files.begin(), files.end());
                        (c.shape.empty() ? v.findings : loose).push_back(c);
                        continue;
                    }
                }
                if (best && best.code == "5" && best.heldPath.empty()) {
                    fives.push_back(c);
                    continue;
                }
                if (best.countsAsFinding() && best.heldPath.empty())   // the rename that did not happen may show the file
                    if (Tie tie = renameOf(name, maps[bestRun].find(name)->second->detail, blocked[bestRun], *runs[bestRun], folders[bestRun]); tie.rename && !tie.loose)
                        c.evidence.operation = "rename", c.evidence.heldPath = tie.rename->blocker;
                if (best.countsAsFinding()) v.findings.push_back(c);
                else if (best && best.origin == Origin::Test) {
                    c.itself = sampleRun->results.format == "unittest" && std::all_of(maps.begin(), maps.end(), [&](auto& m) { return alsoFailsItself(m.find(name)->second->detail); });
                    v.testOwn.push_back(c);
                }
                else v.unclear.push_back(c);
            } else if (silent) {
                v.unfinished.push_back(c);
            } else if (skipped == runs.size()) {
                v.skipped.insert(name);
            } else if (failed) {
                if (!best) c.hint = bestHint(sample->detail);
                c.times = std::to_string(failed) + " of " + std::to_string(runs.size());
                if (!hasFailingChild(name, sampleRun->results)) v.unsteady.push_back(c);
            }
        }

        // If more tests could have a missing rename than there are such renames, nobody knows which tests do.
        for (const Doubtful& d : doubtful) {
            Change c = d.change;
            if ((size_t)std::count_if(doubtful.begin(), doubtful.end(), [&](const Doubtful& o) { return o.kind == d.kind; }) <= d.spare) {
                v.findings.push_back(c);
                tied.insert(d.files.begin(), d.files.end());
                continue;
            }
            c.evidence = d.cleanup;
            c.moved = c.clue = c.hint = {};
            c.itself = runs[0]->results.format == "unittest";
            (c.evidence.origin == Origin::Test ? v.testOwn : v.unclear).push_back(c);
        }

        // A name without a folder counts when every run has as many blocked renames of such a file
        // as there are tests that name one.
        for (Change& c : loose) {
            size_t tests = std::count_if(loose.begin(), loose.end(), [&](const Change& o) { return o.shape == c.shape; });
            bool enough = std::all_of(blocked.begin(), blocked.end(), [&](auto& list) {
                return tests <= (size_t)std::count_if(list.begin(), list.end(), [&](const BlockedRename& b) {
                    return b.sure && !tied.contains(b.path) && nameShape(baseName(b.path)) == c.shape;
                });
            });
            if (!enough) c.moved = c.clue = {};   // most likely another test's file
            (enough ? v.findings : v.unclear).push_back(c);
        }
        for (const auto& list : blocked)
            for (const BlockedRename& b : list)
                if (std::any_of(loose.begin(), loose.end(), [&](const Change& c) { return nameShape(baseName(b.path)) == c.shape; })) tied.insert(b.path);

        // Rust's error 5 has many causes. It counts when every run has at least one blocked rename
        // for each test that shows it. With fewer, there is no telling which test was hit. Files
        // that keep their name in the plain runs as well are taken off.
        std::vector<const BlockedRename*> shown;
        for (auto& list : blocked) {
            std::map<string, int> left;
            const BlockedRename* one = nullptr;
            int n = 0;
            for (const BlockedRename& b : list)
                if (!tied.contains(b.path) && ((b.sure && ++n) || left.try_emplace(b.kind, -b.idle).first->second++ >= 0)) one = &b;
            for (auto& [kind, more] : left) n += std::max(more, 0);
            if (!one || n < (int)fives.size()) {
                shown.clear();
                break;
            }
            shown.push_back(one);
        }
        const auto untied = std::count_if(blocked.back().begin(), blocked.back().end(), [&](const BlockedRename& b) { return !tied.contains(b.path); });
        for (Change& c : fives) {
            if (shown.size() == runs.size()) {
                c.evidence.operation = "rename";
                if (fives.size() == 1 && untied == 1) c.evidence.heldPath = shown.back()->blocker;
                v.findings.push_back(c);
            } else {
                c.hint = c.evidence.line;
                c.evidence = {};
                v.unclear.push_back(c);
            }
        }
        if (fives.empty())
            for (const BlockedRename& b : blocked.back())
                if (b.sure && !tied.contains(b.path) && v.unclear.size() + v.unsteady.size() > 0 && !shownByTest(b, runs.back()->results)) v.blocked.push_back(movedText(b) + ", " + holder + " holder");

        for (const auto& list : blocked)
            for (const BlockedRename& b : list)
                if (!tied.contains(b.path) && !shownByTest(b, runs.back()->results)) v.unexplained.insert(holder);

        // Go and pytest name the temp folder after the test, so there leftover() has the answer.
        const string& reader = runs.back()->results.format;
        if (!runs.back()->record.allowDelete && reader != "go" && reader != "pytest" && v.unclear.size() + v.unsteady.size() > 0) {
            std::set<string> known = tied;   // files that a listed test or a blocked rename already shows
            for (const BlockedRename& b : blocked.back()) known.insert(b.path);
            for (auto* list : {&v.findings, &v.testOwn, &v.unclear, &v.unsteady})
                for (const Change& c : *list) known.insert({c.clue, c.evidence.heldPath});
            auto shown = [&](const string& name) {   // a failed test already names it
                return std::any_of(runs.back()->results.tests.begin(), runs.back()->results.tests.end(), [&](const TestResult& t) { return t.status == Status::Fail && contains(t.detail, name); });
            };
            for (const string& path : stayedFiles(*runs.back(), brief, usual))
                if (!known.contains(path) && !shown(path.substr(path.rfind('\\') + 1))) v.stayed.push_back(path + ", " + holder + " holder");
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
                Change c{"(the test process crashed)", holder, crash, {}, {}, {}, {}};
                (crash.countsAsFinding() ? v.findings : v.testOwn).push_back(c);
            }
        }
    }
    return v;
}

std::vector<string> aloneCommand(const std::vector<string>& command, const string& test, const string& own) {
    if (command.size() < 2) return {};
    if (std::any_of(command.begin(), command.end(), [](const string& a) { string n = baseName(normalPath(a)); n.resize(std::min(n.size(), n.find('.'))); return n == "jest" || n == "vitest"; })) {
        // Vitest writes "suite > test" into its JUnit XML and matches "suite test"
        string pattern;
        bool any = false;
        for (size_t i = 0; i < own.size(); i++) {
            const bool plain = isalnum((unsigned char)own[i]) || own[i] == '_' || (own[i] == ' ' && own.compare(i, 3, " > ") != 0);
            any = any || (plain && own[i] != ' ');
            if (plain) pattern += own[i];
            else if (!pattern.ends_with(".+")) pattern += ".+";
            if (own.compare(i, 3, " > ") == 0) i += 2;
        }
        if (!any) return {};
        std::vector<string> out = command;
        out.insert(out.end(), {"-t", "^" + pattern + "$"});
        return out;
    }
    string program = baseName(normalPath(command[0])), name = test;
    program.resize(std::min(program.size(), program.find('.')));
    for (string tail : {" - should panic", " - compile fail", " - compile"})
        if (name.ends_with(tail)) name.resize(name.size() - tail.size());
    // A test in a comment, a name that several programs have, or something that cmd could misread
    if (std::any_of(name.begin(), name.end(), [](unsigned char c) { return !isalnum(c) && c != '_' && c != ':' && c != '.'; })) return {};
    std::vector<string> out = command;
    if (program == "cargo" && std::find(out.begin(), out.end(), "test") != out.end()) {
        if (std::find(out.begin(), out.end(), "--") == out.end()) out.push_back("--");
        out.insert(out.end(), {"--exact", name});
        return out;
    }
    if (auto m = std::find(out.begin(), out.end(), "-m"); (program.starts_with("python") || program == "py") && out.end() - m > 1 && (m[1] == "unittest" || m[1] == "xmlrunner")) {
        out.insert(out.end(), {"-k", "*" + name});
        return out;
    }
    return {};
}

// Is it clear that neither this test nor its helpers delete files before it is over?
static bool leavesDeletes(const string& test, Sources& sources) {
    if (sources.nodeTestLeavesDeletes(nodeTitle(test)) || sources.rustTestLeavesDeletes(test)) return true;
    const size_t cut = test.rfind('.');   // unittest: "tests.test_a.TestA.test_save"
    return cut != string::npos && !contains(test, " ") && !contains(test, "::") && sources.pyTestLeavesDeletes(lower(test.substr(cut + 1)));
}

bool worthAlone(const Verdict& v, const Change& c, Sources& sources) {
    if (c.itself) return c.holder == "strict" && leavesDeletes(c.test, sources);
    return c.evidence.heldPath.empty() && (v.unexplained.contains(c.holder) || (c.holder == "strict" && leavesDeletes(c.test, sources)));
}

// tempfile.gettempdir() makes a file with eight random characters there and deletes it.
static bool triesTempFolder(const Run& r, const string& path) {
    const string p = normalPath(path), temp = normalPath(r.record.temp) + '\\';
    return p.size() == temp.size() + 8 && p.starts_with(temp) && std::all_of(p.begin() + temp.size(), p.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

// Only one test ran, and it failed with a holder that lets nobody delete. Without a holder one of the
// files goes away, and here it was held and stayed. Nothing else can be in its way. If there are more
// of them, only one may have gone before the test made its last file, or be named in the output.
static string undeletedAlone(const Run& plain, const Run& held, const string& detail) {
    auto below = [](const Run& r, const string& path) {
        const string p = normalPath(path), temp = normalPath(r.record.temp) + '\\';
        if (temp.size() < 2 || !p.starts_with(temp)) return nameShape(p);
        // mkdtemp ends the name of a folder with six random characters, and Python's with eight
        const size_t end = p.find('\\', temp.size()), random = r.results.format == "unittest" ? 8 : 6;
        return end == string::npos || end < temp.size() + random ? nameShape(p.substr(temp.size())) : nameShape(p.substr(temp.size(), end - temp.size() - random)) + '*' + nameShape(p.substr(end));
    };
    std::map<string, bool> gone;   // deleted before the last file was made?
    for (const FileEvent& e : plain.record.events) {
        if (e.folder) continue;
        if (e.kind == FileEvent::Removed) gone.try_emplace(below(plain, e.path), false);
        else for (auto& [file, early] : gone) early = true;
    }
    std::map<string, long long> removed;
    for (const FileEvent& e : held.record.events)
        if (e.kind == FileEvent::Removed) removed[normalPath(e.path)] = e.ms;
    std::set<string> all, early, named;
    string said;   // without the errors of a cleanup
    for (const string& line : splitLines(detail))
        if (errorCode(line).empty()) said += line + '\n';
    for (const Hold& h : held.record.holds) {
        auto it = gone.find(below(held, h.path));
        auto went = removed.find(normalPath(h.path));
        if (it == gone.end() || (went != removed.end() && went->second < h.to) || (held.results.format == "unittest" && triesTempFolder(held, h.path))) continue;
        all.insert(h.path);
        if (it->second) early.insert(h.path);
        if (namesFile(said, h.path) == Naming::Exact) named.insert(h.path);
    }
    // Which files are there in the end? More than one that the plain run does not leave: any of them may be the reason.
    auto last = [&](const Run& r) {
        std::set<string> files;
        for (const FileEvent& e : r.record.events) {
            if (e.folder || (r.results.format == "unittest" && triesTempFolder(r, e.path))) continue;
            if (e.kind != FileEvent::Added) files.erase(normalPath(e.path));
            if (e.kind != FileEvent::Removed) files.insert(normalPath(e.kind == FileEvent::Renamed ? e.to : e.path));
        }
        return files;
    };
    std::set<string> usual;
    for (const string& p : last(plain)) usual.insert(below(plain, p));
    const std::set<string> end = last(held);
    if (std::count_if(end.begin(), end.end(), [&](const string& p) { return !usual.contains(below(held, p)); }) > 1) all.clear();
    for (const std::set<string>& some : {all, named, early})
        if (some.size() == 1) return *some.begin();
    return {};
}

bool explainAlone(Change& c, const Run& usual, const Run& plain, const Run& held, Sources& sources) {
    // A file that never loads has a failure here too, and so has a class whose cleanup met the held file.
    auto noTest = [&](const TestResult& t) {
        const TestResult* before = usual.results.find(t.name);
        return t.status == Status::Skip || (t.status == Status::Fail && !(before && before->status == Status::Pass));
    };
    auto only = [&](const Run& r) -> const TestResult* {   // the result, if no other test ran
        const TestResult* one = r.results.find(c.test);
        return std::all_of(r.results.tests.begin(), r.results.tests.end(), [&](const TestResult& t) { return &t == one || noTest(t); }) ? one : nullptr;
    };
    const TestResult *before = only(plain), *after = only(held);
    if (!before || !after || before->status != Status::Pass || after->status != Status::Fail || plain.lostEvents || held.lostEvents) return false;
    if (c.itself && !alsoFailsItself(after->detail)) return false;
    const std::vector<string> shown = splitLines(after->detail);
    const bool hidden = held.results.format != "cargo" || std::all_of(shown.begin(), shown.end(), [](const string& l) { return errorCode(l).empty(); });
    const string own = after->own.empty() ? c.test : after->own;
    const string title = nodeTitle(own);
    const bool testRenames = sources.testOrHelperRenames(shortName(own)) || sources.nodeTestRenames(title);
    std::set<string> renamed;
    for (const FileEvent& e : held.record.events)
        if (e.kind == FileEvent::Renamed) renamed.insert((e.folder ? "folder " : "") + nameShape(baseName(normalPath(e.path))));
    const std::vector<BlockedRename> blocked = blockedRenames({&plain.record}, held.record);
    if (testRenames && !blocked.empty()) return false;
    for (const BlockedRename& b : blocked) {
        if (!b.sure && renamed.contains(b.kind)) continue;   // it may be one that keeps its name in the plain run too
        Change now = c;
        now.evidence = {};
        now.hint = bestHint(after->detail);
        now.moved = movedText(b);
        now.clue = b.blocker;
        now.alone = true;
        if (keepsOldFolder(now, b.path, after->detail, sources, shortName(own)) == OldFolder::Unclear) return false;
        c = now;
        return true;
    }
    if (!blocked.empty() || held.record.allowDelete || !(sources.nodeTestLeavesDeletes(title) || leavesDeletes(c.test, sources))) return false;
    if (cleanupFailed(after->detail, sources)) return false;   // a hook hides that it could not delete the file, and then fails on the folder
    if (!hidden) return false;   // the output shows an error, which may be of another kind
    const string stayed = undeletedAlone(plain, held, after->detail);
    if (stayed.empty()) return false;
    c.evidence = {};
    c.hint = bestHint(after->detail);
    c.moved.clear();
    c.clue = stayed;
    c.left = c.alone = true;
    return true;
}

void confirm(Verdict& v, const Run& after) {
    const auto results = byName(after.results);
    auto find = [&](const string& name) { auto it = results.find(name); return it == results.end() ? nullptr : it->second; };
    // A name that this run does not have either was made up at random. A run that stopped early proves nothing.
    std::set<string> renamed;   // the same test may be listed for both holders
    if (after.results.tests.size() >= (size_t)v.stable)
        std::erase_if(v.unfinished, [&](const Change& c) {
            if (find(c.test)) return false;
            renamed.insert(c.test);
            return true;
        });
    v.renamed = (int)renamed.size();
    std::set<string> missing;
    for (auto* list : {&v.findings, &v.unclear}) {
        auto bad = std::stable_partition(list->begin(), list->end(), [&](const Change& c) {
            const TestResult* t = find(c.test);
            if (t && t->status != Status::Started) return t->status == Status::Pass;
            if (!c.test.starts_with("(the test process")) missing.insert(c.test);   // that run stopped early
            return true;
        });
        v.stillFailing.insert(v.stillFailing.end(), bad, list->end());
        list->erase(bad, list->end());
    }
    v.unchecked = (int)missing.size();
}

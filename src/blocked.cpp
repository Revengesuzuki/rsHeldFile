#include "blocked.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

#include "text.hpp"

using std::string;
using std::string_view;

namespace {

string folderOf(const string& normal) { return normal.substr(0, normal.rfind('\\')); }

// What happened in one run to the files of one shape
struct Fate {
    bool renamed = false, always = true;          // some of them, all of them
    int idle = 0;                                 // how many were not
    std::map<string, std::set<string>> targets;   // old name, new names
    std::set<string> targetShapes;
};

// Is the file that event i added renamed later? Notices about one folder come in order.
bool renamedLater(const std::vector<FileEvent>& events, const std::map<string, size_t>& lastRename, size_t i, const string& path) {
    auto it = lastRename.find(path);
    return it != lastRename.end() && it->second > i && events[i].kind == FileEvent::Added;
}

std::map<string, size_t> lastRenames(const Record& r) {
    std::map<string, size_t> last;
    for (size_t i = 0; i < r.events.size(); i++)
        if (r.events[i].kind == FileEvent::Renamed) last[normalPath(r.events[i].path)] = i;
    return last;
}

// By name, and by name and folder. "log" may be renamed in one folder and never in another.
std::map<string, Fate> fates(const Record& r) {
    std::map<string, Fate> out;
    std::map<string, size_t> last = lastRenames(r);
    for (size_t i = 0; i < r.events.size(); i++) {
        const FileEvent& e = r.events[i];
        if (e.kind == FileEvent::Removed) continue;
        string p = normalPath(e.path), name = baseName(p);
        for (const string& key : {nameShape(name), nameShape(p)}) {
            Fate& f = out[(e.folder ? "folder " : "") + key];
            if (e.kind == FileEvent::Added) {
                bool moved = renamedLater(r.events, last, i, p);
                f.always = f.always && moved;
                f.idle += !moved;
            } else {
                f.renamed = true;
                f.targets[name].insert(baseName(e.to));
                f.targetShapes.insert(nameShape(baseName(e.to)));
            }
        }
    }
    return out;
}

// The path without the temp folder, which every run has under another name
string inRun(const Record& r, const string& path) {
    string p = normalPath(path), temp = normalPath(r.temp);
    return !temp.empty() && p.starts_with(temp + '\\') ? p.substr(temp.size()) : p;
}

// Files and folders that this run made and never renamed
std::set<string> keptNames(const Record& r) {
    std::set<string> kept;
    for (const FileEvent& e : r.events)
        if (e.kind == FileEvent::Added) kept.insert(inRun(r, e.path));
    for (const FileEvent& e : r.events)
        if (e.kind == FileEvent::Renamed) kept.erase(inRun(r, e.path));
    return kept;
}

// Where are the eight random characters in ".report.html.uk_okjnt.tmp"? Python makes such names, also with
// ".part", with the ending of the file it writes (".a.svg.uk_okjnt.svg") or with none.
size_t pythonRandom(const string& s) {
    if (s.empty() || s[0] != '.') return string::npos;
    size_t end = s.size();
    bool plain = false;   // no ending, so it could be a word
    if (s.ends_with(".tmp") || s.ends_with(".part")) end = s.rfind('.');
    else if (size_t dot = s.rfind('.'); dot > 9 && dot != string::npos && string_view(s).substr(0, dot - 9).ends_with(s.substr(dot))) end = dot;
    else plain = true;
    if (end < 11 || (s[end - 9] != '.' && s[end - 9] != '-')) return string::npos;
    const string_view word = string_view(s).substr(end - 8, 8);
    if (!std::all_of(word.begin(), word.end(), [](unsigned char c) { return isalnum(c) || c == '_'; })) return string::npos;
    if (plain && (!contains(word, "_") || std::none_of(word.begin(), word.end(), [](unsigned char c) { return isdigit(c); }))) return string::npos;
    return end - 8;
}

}   // namespace

string nameShape(string_view name) {
    if (contains(name, "\\")) {   // each folder by itself, without recursion: there may be thousands
        string path;
        for (size_t from = 0, to; from <= name.size(); from = to + 1) {
            to = std::min(name.find('\\', from), name.size());
            if (from) path += '\\';
            path += nameShape(name.substr(from, to - from));
        }
        return path;
    }
    string s = lower(name), out;
    const size_t random = pythonRandom(s);
    for (size_t i = 0; i < s.size();) {
        if (i == random) { out += '*'; i += 8; continue; }
        if (!isalnum((unsigned char)s[i])) { out += s[i++]; continue; }
        size_t end = i;
        while (end < s.size() && isalnum((unsigned char)s[end])) end++;
        string_view word = string_view(s).substr(i, end - i);
        bool digits = std::any_of(word.begin(), word.end(), [](unsigned char c) { return isdigit(c); });
        bool letters = std::any_of(word.begin(), word.end(), [](unsigned char c) { return isalpha(c); });
        bool hex = std::all_of(word.begin(), word.end(), [](unsigned char c) { return isxdigit(c); });
        // ".tmpAb3dEf" (Rust) and "tmpab_c3d9x" (Python) may have no digit at all
        bool rust = word.starts_with("tmp") && word.size() == 9 && i == 1 && s[0] == '.';
        bool python = i == 0 && s.starts_with("tmp") && s.find_first_of(".-") >= 11 && s.size() >= 11 && (s.size() == 11 || s[11] == '.');
        if (python) { out += "tmp*"; i = 11; continue; }
        // ".data.txt.xUjkfK.tmp" (Rust again) can have six letters and no digit
        bool hidden = s[0] == '.' && word.size() == 6 && i > 1 && string_view(s).substr(end) == ".tmp";
        if (rust) out += "tmp*";
        else if (hidden) out += '*';
        else if (digits && (!letters || word.size() >= (hex ? 3 : 6))) out += '*';   // a hexadecimal number may have no letter
        else
            for (size_t k = 0; k < word.size(); k++) {
                if (!isdigit((unsigned char)word[k])) out += word[k];
                else if (k == 0 || !isdigit((unsigned char)word[k - 1])) out += '#';
            }
        i = end;
    }
    return out;
}

std::set<string> shortLived(const std::vector<const Record*>& plain, bool folders) {
    std::set<string> out;
    for (size_t n = 0; n < plain.size(); n++) {
        std::map<string, bool> there;   // path, still there
        for (const FileEvent& e : plain[n]->events) {
            if (e.folder != folders) continue;
            there[normalPath(e.path)] = e.kind == FileEvent::Added;
            if (e.kind == FileEvent::Renamed) there[normalPath(e.to)] = true;
        }
        std::map<string, bool> gone;    // shape
        for (auto& [path, stays] : there) {
            bool& g = gone.try_emplace(nameShape(baseName(path)), true).first->second;
            g = g && !stays;
        }
        std::set<string> now;
        for (auto& [shape, all] : gone)
            if (all && (n == 0 || out.contains(shape))) now.insert(shape);
        out = now;
    }
    return out;
}

void followRenames(Record& r) {
    std::unordered_map<string, std::vector<size_t>> byPath;
    for (size_t i = 0; i < r.holds.size(); i++) byPath[normalPath(r.holds[i].path)].push_back(i);
    for (const FileEvent& e : r.events) {
        if (e.kind != FileEvent::Renamed) continue;
        // The held file goes to the new name and leaves the old one. A log that is rotated often would
        // otherwise add more and more holds.
        std::vector<size_t> there = std::move(byPath[normalPath(e.path)]), stay;
        std::vector<size_t>& onto = byPath[normalPath(e.to)];
        std::erase_if(onto, [&](size_t i) { return r.holds[i].from <= e.ms; });   // replaced
        for (size_t i : there) {
            if (r.holds[i].from > e.ms) {   // of a later file with this name
                stay.push_back(i);
            } else if (e.ms <= r.holds[i].to) {
                r.holds.push_back({e.to, e.ms, r.holds[i].to});
                onto.push_back(r.holds.size() - 1);
                r.holds[i].to = e.ms;
            }
        }
        std::vector<size_t>& old = byPath[normalPath(e.path)];   // the same as "onto" if only the case changed
        old.insert(old.end(), stay.begin(), stay.end());
    }
}

std::vector<BlockedRename> blockedRenames(const std::vector<const Record*>& plain, const Record& held) {
    std::vector<BlockedRename> out;
    if (plain.empty()) return out;
    std::vector<std::map<string, Fate>> before;
    std::vector<std::set<string>> kept;
    for (const Record* r : plain) {
        before.push_back(fates(*r));
        kept.push_back(keptNames(*r));
    }
    std::map<string, size_t> last = lastRenames(held), lastInFolder;
    for (auto& [path, i] : last) {
        size_t& at = lastInFolder[folderOf(path) + '\\' + nameShape(baseName(path))];
        at = std::max(at, i);
    }

    std::map<string, int> turns;   // first rename of each path, by shape
    for (const FileEvent& e : plain[0]->events)
        if (e.kind == FileEvent::Renamed) turns.try_emplace((e.folder ? "folder " : "") + nameShape(normalPath(e.path)), (int)turns.size());

    // The holds by path and by folder, so that thousands of them are not all compared with every file
    std::vector<std::pair<string, size_t>> holds;
    std::unordered_map<string, std::vector<size_t>> holdsIn;
    for (size_t i = 0; i < held.holds.size(); i++) {
        holds.emplace_back(normalPath(held.holds[i].path), i);
        holdsIn[folderOf(holds.back().first)].push_back(i);
    }
    std::vector<std::pair<string, size_t>> sorted = holds;
    std::sort(sorted.begin(), sorted.end());

    std::set<string> seen;
    for (size_t i = 0; i < held.events.size(); i++) {
        const FileEvent& e = held.events[i];
        if (e.kind != FileEvent::Added) continue;
        string path = normalPath(e.path), name = baseName(path), shape = nameShape(name);
        // Renamed after all, or the program tried again with a new name and that worked.
        auto later = lastInFolder.find(folderOf(path) + '\\' + shape);
        if (renamedLater(held.events, last, i, path) || (later != lastInFolder.end() && later->second > i)) continue;
        if (!seen.insert(path).second) continue;
        // Tests that differ in a number share a shape, but not every one of them renames its file.
        if (string own = inRun(held, e.path); std::all_of(kept.begin(), kept.end(), [&](auto& run) { return run.contains(own); })) continue;

        std::set<string> shapes, names;
        BlockedRename b{e.path, {}, false, true, {}, 0, {}, {}};
        bool usual = true;
        string place = (e.folder ? "folder " : "") + nameShape(path);
        const string key = std::all_of(before.begin(), before.end(), [&](auto& run) { return run.contains(place); }) ? place : (e.folder ? "folder " : "") + shape;
        b.kind = (e.folder ? "folder " : "") + shape;
        for (auto& run : before) {
            auto it = run.find(key);
            if (it == run.end() || !it->second.renamed) { usual = false; break; }
            const Fate& f = it->second;
            b.sure = b.sure && f.always;
            b.idle = std::max(b.idle, run[b.kind].idle);
            shapes.insert(f.targetShapes.begin(), f.targetShapes.end());
            b.example = *f.targets.begin()->second.begin();
            for (auto& [old, now] : f.targets) b.usual.insert(now.begin(), now.end());
            if (auto t = f.targets.find(name); t != f.targets.end()) names.insert(t->second.begin(), t->second.end());
        }
        if (!usual) continue;
        b.targets.assign(names.begin(), names.end());
        if (auto it = turns.find(place); it != turns.end()) b.turn = it->second;

        // Which held file was in the way?
        std::vector<size_t> near;
        if (auto it = holdsIn.find(folderOf(path)); it != holdsIn.end()) near = it->second;
        if (e.folder) {
            for (auto it = std::lower_bound(sorted.begin(), sorted.end(), std::pair(path + '\\', size_t(0))); it != sorted.end() && it->first.starts_with(path + '\\'); ++it) near.push_back(it->second);
            std::sort(near.begin(), near.end());
        }
        for (size_t n : near) {
            const Hold& h = held.holds[n];
            const string& p = holds[n].first;
            bool itself = p == path && !held.allowDelete;
            bool inside = e.folder && p.size() > path.size() + 1 && p.starts_with(path) && p[path.size()] == '\\';
            bool target = p != path && folderOf(p) == folderOf(path) && h.to >= e.ms && shapes.contains(nameShape(baseName(p)));
            if (!itself && !inside && !target) continue;
            if (b.blocker.empty() || (b.onto && !target)) {
                b.blocker = h.path;
                b.onto = target;
            }
        }
        if (!b.blocker.empty()) out.push_back(b);
    }
    return out;
}

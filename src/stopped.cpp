#include "stopped.hpp"

#include <algorithm>
#include <map>
#include <unordered_map>

#include "text.hpp"

using std::string;

namespace {

string folderOf(const string& normal) { return normal.substr(0, normal.rfind('\\')); }

struct Event {
    FileEvent::Kind kind;
    long long ms;
    string path, to;   // normalPath
    bool folder;
    unsigned long long order;
};

struct Moment {
    long long ms;
    unsigned long long order;
    bool after(const Event& e) const { return e.ms != ms ? e.ms < ms : e.order < order; }
};

class Later {
public:
    explicit Later(const std::vector<FileEvent>& all) {
        for (const FileEvent& e : all) events.push_back({e.kind, e.ms, normalPath(e.path), normalPath(e.to), e.folder, e.order});
        for (size_t i = 0; i < events.size(); i++) {
            const Event& e = events[i];
            from[e.path].push_back(i);
            if (e.folder && e.kind != FileEvent::Added) gone.push_back(i);
            if (e.kind != FileEvent::Renamed) continue;
            onto[e.to].push_back(i);
            if (e.folder) folders.push_back(i);
            else kinds[folderOf(e.path) + '\\' + nameShape(baseName(e.path))].push_back(i);
        }
    }

    // The name that a file had at that time, if this was its name when it was made
    string nameAt(string path, Moment made, Moment call) const {
        for (size_t at = 0;;) {
            const std::vector<size_t>* list = find(from, path);
            size_t next = events.size();
            if (list)
                for (size_t i : *list)
                    if (i >= at && events[i].kind == FileEvent::Renamed && !made.after(events[i]) && call.after(events[i])) { next = i; break; }
            if (next == events.size()) return path;
            path = events[next].to;
            at = next + 1;
        }
    }

    const Event* first(const string& path, FileEvent::Kind kind, Moment call) const { return pick(find(from, path), call, [&](const Event& e) { return e.kind == kind; }); }
    const Event* taken(const string& path, Moment call) const { return pick(find(onto, path), call, [](const Event&) { return true; }); }
    const Event* folderOfIt(const string& path, Moment call) const { return pick(&folders, call, [&](const Event& e) { return path.starts_with(e.path + '\\'); }); }
    // a folder around it that is not there any more
    const Event* leftWith(const string& path, Moment call) const { return pick(&gone, call, [&](const Event& e) { return path.starts_with(e.path + '\\'); }); }
    // a file of the same kind in the same folder, under another name
    const Event* another(const string& path, Moment call) const { return pick(find(kinds, folderOf(path) + '\\' + nameShape(baseName(path))), call, [&](const Event& e) { return e.path != path; }); }

private:
    using Index = std::unordered_map<string, std::vector<size_t>>;
    static const std::vector<size_t>* find(const Index& in, const string& key) {
        auto it = in.find(key);
        return it == in.end() ? nullptr : &it->second;
    }
    template <class F>
    const Event* pick(const std::vector<size_t>* list, Moment call, F&& fits) const {
        if (!list) return nullptr;
        for (auto it = std::partition_point(list->begin(), list->end(), [&](size_t i) { return call.after(events[i]); }); it != list->end(); ++it)
            if (fits(events[*it])) return &events[*it];
        return nullptr;
    }

    std::vector<Event> events;   // in the order of time
    Index from, onto, kinds;
    std::vector<size_t> folders, gone;
};

}   // namespace

std::vector<StoppedFile> stoppedFiles(const std::vector<StoppedCall>& calls, const std::vector<FileEvent>& events, const std::function<long long(const string&, const StoppedCall&)>& changed, bool lost) {
    const Later later(events);
    std::vector<StoppedFile> out;
    std::map<std::pair<string, int>, size_t> seen;   // a program that tries again stops at the same file many times
    for (const StoppedCall& c : calls) {
        const Moment call{c.ms, c.order};
        const string path = later.nameAt(normalPath(c.path), {c.from, c.held}, call);
        StoppedFile f{c.kind, StoppedFile::Never, c.ms, c.path, {}};
        const Event* renamed = later.first(path, FileEvent::Renamed, call);
        const Event* removed = later.first(path, FileEvent::Removed, call);
        const Event* taken = later.taken(path, call);
        const Event* folder = later.folderOfIt(path, call);
        const Event* other = later.another(path, call);
        auto then = [&](const Event* e, const char* how, bool sure) {
            if (!e) return false;
            f.how = how;
            f.after = e->ms - c.ms;
            f.outcome = sure && e->ms <= c.until + soon ? StoppedFile::Later : StoppedFile::Unclear;
            return true;
        };
        const Event* done = nullptr;   // what may have been this very call
        switch (c.kind) {
        case StoppedCall::Delete:
            done = then(removed, "deleted", true) ? removed : then(renamed, "renamed", true) ? renamed : nullptr;
            break;
        case StoppedCall::Rename:
            done = then(renamed, "renamed", true) ? renamed : nullptr;
            if (!done && !then(other, "a file with a similar name was renamed", false) && then(removed, "deleted", false)) done = removed;
            break;
        case StoppedCall::Replace:
            done = then(taken, "replaced", true) ? taken : then(folder, "its folder was renamed", true) ? folder : then(removed, "deleted", false) ? removed : then(renamed, "renamed", false) ? renamed : nullptr;
            break;
        case StoppedCall::Write:
        case StoppedCall::Read:
            if (then(removed, "deleted", false) || then(renamed, "renamed", false)) break;
            if (c.kind == StoppedCall::Read) f.outcome = StoppedFile::Unclear;   // nothing would show that it worked later
            else if (const long long ms = changed(path, c); ms >= 0) f.how = "written", f.after = std::max(ms - c.ms, 0LL), f.outcome = ms <= c.until + soon ? StoppedFile::Later : StoppedFile::Unclear;
            break;
        }
        if (done && done->ms < c.until) continue;   // it went through while the file was held, so nothing was stopped
        if (f.outcome == StoppedFile::Never) {
            then(later.leftWith(path, call), "its folder was moved or deleted", false);
            if (lost) f.outcome = StoppedFile::Unclear;
        }
        auto [it, fresh] = seen.try_emplace({path, c.kind}, out.size());
        if (fresh) {
            out.push_back(f);
            continue;
        }
        StoppedFile& known = out[it->second];
        auto worse = [](const StoppedFile& x) { return x.outcome == StoppedFile::Never ? 2 : x.outcome == StoppedFile::Unclear ? 1 : 0; };
        if (worse(f) > worse(known)) f.ms = known.ms, known = f;
    }
    return out;
}

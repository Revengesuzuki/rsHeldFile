#include "evidence.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>

#include "text.hpp"

namespace fs = std::filesystem;
using std::string;
using std::string_view;

namespace {

std::vector<std::pair<string, string>>& errorTexts() {
    static std::vector<std::pair<string, string>> texts = {
        {"being used by another process", "32"},
        {"another process has locked a portion of the file", "33"},
        {"access is denied", "5"},
        {"directory is not empty", "145"},
        {"enotempty", "145"},
        {"ebusy", "32"},      // libuv: 32 and 33
        {"eperm", "5"},       // libuv: 5
        {"sharing violation", "32"},
        {"permission denied", "EACCES"},   // the C runtime maps 5 and 32 to the same errno
        {"eacces", "EACCES"},
    };
    return texts;
}

bool isWord(char c) { return isalnum((unsigned char)c) || c == '_'; }

// "[WinError 32]", "(os error 32)", "winerror=32"
string numberAfter(string_view line, string_view mark) {
    size_t at = line.find(mark);
    if (at == string_view::npos) return {};
    size_t from = line.find_first_of("0123456789", at + mark.size());
    if (from == string_view::npos || from > at + mark.size() + 2) return {};
    size_t end = line.find_first_not_of("0123456789", from);
    string n(line.substr(from, end == string_view::npos ? end : end - from));
    return n == "5" || n == "32" || n == "33" || n == "145" ? n : string();
}

// Go's %#v, which testify uses: "&os.LinkError{Op:"rename", ..., Err:0x20}"
string goSyntaxCode(string_view line) {
    size_t at = line.find("err:0x");
    if (at == string_view::npos) return {};
    size_t end = line.find_first_not_of("0123456789abcdef", at += 6);
    string_view hex = line.substr(at, end == string_view::npos ? end : end - at);
    return hex == "5" ? "5" : hex == "20" ? "32" : hex == "21" ? "33" : hex == "91" ? "145" : "";
}

// True when "part" stands in the line as a whole path, not as a piece of a longer one.
bool namesPath(string_view line, string_view part) {
    for (size_t at = 0; (at = line.find(part, at)) != string_view::npos; at++) {
        char before = at ? line[at - 1] : ' ';
        char after = at + part.size() < line.size() ? line[at + part.size()] : ' ';
        bool startsClean = !isWord(before) && before != '.' && before != '-';
        bool endsClean = !isWord(after) && after != '-' && after != '~' && after != '\\';
        if (after == '.' && at + part.size() + 1 < line.size() && isWord(line[at + part.size() + 1])) endsClean = false;
        if (startsClean && endsClean) return true;
    }
    return false;
}

// Is "shown", a path in the output that ends in the file's name, that of another file? Every test may
// have such a file in a folder of its own. A folder with a short name, "RUNNER~1", may be any.
// "cut": the path may go on to the left, because a space stands there.
bool otherFile(string_view shown, string_view path, bool cut) {
    auto parts = [](string_view s) {
        std::vector<string_view> out;
        for (size_t from = 0, to; from <= s.size(); from = to + 1) {
            to = std::min(s.find('\\', from), s.size());
            out.push_back(s.substr(from, to - from));
        }
        return out;
    };
    std::vector<string_view> a = parts(shown), b = parts(path);
    auto same = [](string_view x, string_view y) { return x == y || contains(x, "~") || contains(y, "~"); };
    for (size_t n = 2; n <= a.size(); n++) {   // from the folder of the file upwards
        string_view x = a[a.size() - n];
        if (x.empty() || x == "." || x == ".." || x == "...") return false;
        if (n > b.size()) return true;
        string_view y = b[b.size() - n];
        if (same(x, y) || (cut && n == a.size() && y.ends_with(x))) continue;
        // The same folder may have two names, a link for instance. Then nothing above it is the same.
        return a[0].size() != 2 || a[0][1] != ':' || (a[0] == b[0] && a.size() > 2 && b.size() > 2 && a[1] == b[1]) || n == 2;
    }
    return false;
}

// Does the text have this name, alone or in a path that may be that of the file?
bool namesInFolder(const string& text, const string& name, string_view path) {
    for (size_t at = 0; (at = text.find(name, at)) != string::npos; at++) {
        if (!namesPath(string_view(text).substr(at ? at - 1 : 0, name.size() + 3), name)) continue;
        size_t from = at;
        while (from > 0 && !contains("/ \t'\"()[]<>|,;=", string_view(text).substr(from - 1, 1))) from--;
        if (!otherFile(string_view(text).substr(from, at + name.size() - from), path, from > 0 && text[from - 1] == ' ')) return true;
    }
    return false;
}

// What the failed call printed beside the error text: "remove a: <text>" and "rename a b: <text>" in Go,
// "<text>: 'a' -> 'b'" in Python, "<text>, rename 'a' -> 'b'" in Node. Paths further away belong to the messages
// around it. "text" is a normalPath. Empty if there is no whole path beside it.
string_view besideError(string_view text) {
    auto whole = [](string_view s) { return contains(s, ":\\") || contains(s, "%temp%"); };
    for (auto& [words, code] : errorTexts()) {
        const size_t at = text.rfind(words);
        if (at == string_view::npos) continue;
        string_view before = text.substr(0, at), after = text.substr(at + words.size());
        if (const size_t end = before.rfind(": "); end != string_view::npos && !contains(before.substr(end), "\\")) {   // "the process cannot access the file because it is "
            before = before.substr(0, end);
            if (const size_t from = before.rfind(": "); from != string_view::npos) before.remove_prefix(from + 2);
            for (string_view call : {"remove ", "unlinkat ", "rename ", "open "})
                if (before.starts_with(call) && whole(before)) return before;
        }
        if (after.starts_with(".")) after.remove_prefix(1);
        if (const size_t from = after.find(", "); after.starts_with(": ") && !after.starts_with(": '") && !after.starts_with(": \"") && from != string_view::npos && from < 60) after.remove_prefix(from);   // "ebusy: resource busy or locked, "
        if ((after.starts_with(": '") || after.starts_with(": \"") || after.starts_with(", ")) && whole(after)) return after;
    }
    return {};
}

// The held file itself, or a folder above it that the program tried to move. On a line that has
// no error text of its own only the full path counts: a file named LOG would match any sentence.
string heldPathIn(string_view line, const std::vector<string>& held, bool fullOnly) {
    string text = normalPath(line);
    const string beside(besideError(text));
    if (!beside.empty()) text = beside;
    // Both names of a rename may be held files. Error 32 is about the first, error 5 about the second.
    const size_t arrow = text.find(" -> ");
    const string code = errorCode(line);
    const string* any = nullptr;
    for (const string& path : held) {
        string p = normalPath(path);
        if (!namesPath(text, p)) continue;
        // Go has no arrow: "rename a b"
        const bool pair = arrow == string::npos && text.starts_with("rename ") && !beside.empty();
        const bool first = pair ? !text.ends_with(p) : arrow != string::npos && namesPath(string_view(text).substr(0, arrow), p);
        if (arrow == string::npos && !pair) return path;
        if ((code != "32" && code != "5") || first == (code == "32")) return path;
        if (!any) any = &path;
    }
    if (any) return *any;
    if (fullOnly) return {};
    auto named = [&](const string& p) {
        size_t cut = p.rfind('\\');
        string name = p.substr(cut + 1);
        if (((contains(name, ".") && name.size() >= 3 && namesPath(text, name)) || namesPath(text, "\\" + name)) && namesInFolder(text, name, p)) return true;
        if (contains(text, "'" + name + "'") || contains(text, "\"" + name + "\"")) return true;
        // a relative path, such as test/1
        for (size_t at = p.rfind('\\', cut - 1), n = 0; n < 8 && at != string::npos && at > 2; at = p.rfind('\\', at - 1), n++)
            if (namesInFolder(text, p.substr(at + 1), p)) return true;
        // parents, but not the drive or the first folders on it
        for (int i = 0; i < 6 && (cut = p.rfind('\\', cut)) != string::npos && std::count(p.begin(), p.begin() + cut, '\\') >= 3; i++, cut--)
            if (namesPath(text, string_view(p).substr(0, cut))) return true;
        return false;
    };
    // Several tests may have a file with this name. Take the one whose folders fit the line best.
    string best;
    size_t most = 0;
    for (const string& path : held) {
        string p = normalPath(path);
        if (!named(p)) continue;
        size_t fit = 1;
        for (size_t at = 0; p.size() > 3 && (at = text.find(p.substr(0, 3), at)) != string::npos; at++) {
            size_t n = 0;
            while (n < p.size() && at + n < text.size() && p[n] == text[at + n]) n++;
            fit = std::max(fit, n);
        }
        if (fit > most) {
            most = fit;
            best = path;
        }
    }
    return best;
}

// Paths often contain words like "test_remove_dir", so they are left out before looking for the verb.
string operationIn(string_view line) {
    string words = " ", text = lower(line);
    for (size_t i = 0; i < text.size();) {
        size_t end = text.find(' ', i);
        if (end == string::npos) end = text.size();
        string_view w = string_view(text).substr(i, end - i);
        if (!contains(w, "\\") && !contains(w, "/")) words.append(w) += ' ';
        i = end + 1;
    }
    if (contains(words, "-> ") || contains(words, "rename") || contains(words, "os.replace") || contains(words, "shutil.move") || contains(words, "file.replace") || contains(words, "movefile") || contains(words, "file.move") || contains(words, " move ") || contains(words, " replace "))
        return "rename";
    if (contains(words, "unlink") || contains(words, "remove") || contains(words, "delete") || contains(words, "rmdir") || contains(words, "rmtree") || contains(words, " rm "))
        return "delete";
    if (contains(words, "open")) return "open";
    return "file access";
}

bool isTestFile(string_view path) {
    string p = normalPath(path), name = baseName(p);
    if (contains(name, "_test.") || contains(name, ".test.") || contains(name, ".spec.") || name.starts_with("test_") || name.starts_with("conftest")) return true;
    if (name == "tests.rs" || name == "test.rs") return true;
    for (string_view dir : {"test\\", "tests\\", "__tests__\\", "spec\\"})
        if (p.starts_with(dir) || contains(p, "\\" + string(dir))) return true;
    // Files that only help the tests: "test-utils\\tmp.ts", "testing\\files.go", "test_helpers.rs"
    for (size_t at = 0, end; at < p.size(); at = end + 1) {
        end = std::min(p.find('\\', at), p.size());
        string part = p.substr(at, end - at);
        if (end == p.size()) part.resize(std::min(part.size(), part.find('.')));
        if (!part.starts_with("test")) continue;
        part.erase(0, part.starts_with("test-") || part.starts_with("test_") ? 5 : 4);
        for (string_view kind : {"ing", "util", "utils", "helper", "helpers", "support", "lib", "tools", "kit", "common"})
            if (part == kind) return true;
    }
    return false;
}

struct Place { string path; int line = 0; };

// Where does the path begin that goes on at "at"? At the blank in front of it, but a folder may have blanks in its
// name too, as in "C:\Program Files (x86)\Go", and so may one on a network drive, "\\server\my tools\Go".
size_t startOfPath(string_view line, size_t at) {
    const size_t stop = line.find_last_of(" \t('\"", at), from = stop == string_view::npos ? 0 : stop + 1;
    const string_view rest = line.substr(from, at - from);
    if (from == 0 || (line[stop] != ' ' && line[stop] != '(') || contains(rest, ":") || rest.find_first_of("\\/") == string_view::npos) return from;
    for (size_t drive = stop; drive-- > 0;) {
        if (contains("\t'\"<>|*?", line.substr(drive, 1))) break;
        if (contains("\\/", line.substr(drive, 1)) && line[drive + 1] == line[drive] && (drive == 0 || contains(" \t(", line.substr(drive - 1, 1)))) {
            size_t name = drive + 2;   // of the server, and a share has to follow
            while (name < stop && (isWord(line[name]) || line[name] == '-' || line[name] == '.')) name++;
            return name > drive + 2 && name < stop && line[name] == line[drive] ? drive : from;
        }
        if (line[drive] != ':') continue;
        const bool whole = drive > 0 && isalpha((unsigned char)line[drive - 1]) && (drive == 1 || !isWord(line[drive - 2])) && contains("\\/", line.substr(drive + 1, 1));
        return whole ? drive - 1 : from;
    }
    return from;
}

// Reads "path:12" where path ends in one of the extensions.
std::optional<Place> placeIn(string_view line, std::initializer_list<string_view> extensions) {
    for (string_view ext : extensions)
        for (size_t at = 0; (at = line.find(string(ext) + ":", at)) != string_view::npos; at++) {
            size_t digits = at + ext.size() + 1, end = digits;
            while (end < line.size() && isdigit((unsigned char)line[end])) end++;
            if (end == digits) continue;
            const size_t from = startOfPath(line, at);
            string path(line.substr(from, at + ext.size() - from));
            if (path.starts_with("file:///")) path.erase(0, 8);
            return Place{path, atoi(string(line.substr(digits, end - digits)).c_str())};
        }
    return {};
}

string placeText(const Place& p) { return p.path + ":" + std::to_string(p.line); }

const std::vector<string_view> renames = {"os.rename(", "os.replace(", "fs::rename(", "shutil.move("};
const std::vector<string_view> deletes = {"os.remove(", "os.removeall(", "fs::remove_file(", "fs::remove_dir", "fs::remove(", "fs::remove_all(", "os.unlink(", "shutil.rmtree("};
const std::vector<string_view> others = {"fs::", " file::", "openoptions", ".persist(", "os.open", "os.create", "os.writefile(", "os.readfile(", "createfile("};

bool containsAny(string_view s, const std::vector<string_view>& parts) {
    return std::any_of(parts.begin(), parts.end(), [&](string_view p) { return contains(s, p); });
}

// Rust: the error of this line ends here and is not passed on.
bool handlesError(string_view line) {
    return containsAny(lower(line), {"let _ =", ".ok()", ".unwrap()", ".expect("});
}

// Does the source line itself make this kind of file call? Any kind counts when the file is not known.
bool callsFiles(const std::vector<string>& code, const Evidence& e) {
    bool any = e.heldPath.empty();
    for (const string& line : code) {
        string l = lower(line);
        if (containsAny(l, {"dir.close()", "tmp.close()", "temp.close()"})) return true;   // Rust's TempDir deletes itself
        for (const auto* list : {&renames, &deletes, &others})
            if (any || (list != &others && (e.operation == "file access" || (list == &renames) == (e.operation == "rename"))))
                if (containsAny(l, *list)) return true;
    }
    return false;
}

void decide(Evidence& e, Origin o, const Place& p) {
    e.origin = o;
    e.where = placeText(p);
}

// Go and Rust only print the line that reported the error, so the source has to be read.
bool originFromReport(Evidence& e, string_view line, Sources& sources, std::initializer_list<string_view> extensions, const string& test) {
    auto place = placeIn(line, extensions);
    if (!place) return false;
    auto found = sources.around(place->path, place->line);
    if (found.empty()) return false;
    bool own = std::any_of(found.begin(), found.end(), [&](auto& code) { return callsFiles(code, e); });
    decide(e, own ? Origin::Test : Origin::Project, *place);
    if (!own && e.heldPath.empty() && sources.hasFileHelper(place->path)) e.origin = Origin::Unknown;
    if (!own && place->path.ends_with(".go") && (e.operation == "delete" || e.operation == "rename")) {
        string l = lower(line);
        size_t from = l.find(".go:"), verb = string::npos;
        for (string_view word : {"unlinkat ", "remove ", "removeall ", "rename "})
            for (size_t at = from; at != string::npos && (at = l.find(word, at)) != string::npos; at++)
                if (l.find_first_of("\\/", at) < l.find(' ', at + word.size())) { verb = std::min(verb, at); break; }
        if (verb != string::npos) e.origin = sources.goHelper(place->path, e.operation, line.substr(0, verb), test);
    } else if (!own && place->path.ends_with(".go") && sources.goHelperOpens(place->path, line.substr(std::min(line.size(), line.find(".go:"))), test))
        e.origin = Origin::Test;
    return true;
}

bool ofTest(const Place& p, const Sources& sources) {
    string path = normalPath(p.path);
    return path.starts_with("<") || contains(path, "\\_pytest\\") || contains(path, "\\pluggy\\") || sources.isTest(path);
}

// Whose call failed? Mostly that of the deepest frame outside the standard library. A test may put
// a function of its own in the place of os.replace, which calls the real one. That call belongs to
// the project if its line makes a file call and the line in the test makes none by name.
std::optional<Place> ownFrame(std::vector<Place> frames, Sources& sources) {
    std::erase_if(frames, [&](const Place& p) { return sources.isPython(p.path); });
    if (frames.empty()) return {};
    Place last = frames.back();
    if (frames.size() < 2 || !ofTest(last, sources)) return last;
    Place caller = frames[frames.size() - 2];
    auto calls = [&](const Place& p, const std::vector<string_view>& methods) {
        for (auto& lines : sources.files(p.path))
            if (p.line > 0 && p.line <= (int)lines.size())
                if (string l = lower(lines[p.line - 1]); containsAny(l, renames) || containsAny(l, deletes) || containsAny(l, methods)) return true;
        return false;
    };
    return !ofTest(caller, sources) && calls(caller, {".rename(", ".replace(", ".unlink(", ".rmdir("}) && !calls(last, {".rename(", ".unlink(", ".rmdir("}) ? caller : last;
}

// Does a function of the test raise the error itself, to see what the project makes of it?
bool madeUp(const std::vector<Place>& frames, Sources& sources) {
    auto last = std::find_if(frames.rbegin(), frames.rend(), [&](const Place& p) { return !sources.isPython(p.path); });
    if (last == frames.rend() || !ofTest(*last, sources)) return false;
    for (auto& lines : sources.files(last->path))
        if (last->line > 0 && last->line <= (int)lines.size() && trim(lines[last->line - 1]).starts_with("raise ")) return true;
    return false;
}

// pytest puts an "E" before each line of a message, also before a traceback in it.
string unquoted(const string& line) { return line.starts_with("E  ") ? " " + line.substr(1) : line; }

// The output without the margin that Python draws around the tracebacks of an ExceptionGroup:
// "  | Traceback (most recent call last):", with "  +-+---------------- 1 ----------------" between them
std::vector<string> outputLines(string_view detail) {
    std::vector<string> lines = splitLines(detail);
    if (!contains(detail, "+ Exception Group Traceback (")) return lines;
    for (string& line : lines) {
        size_t at = line.find_first_not_of(' ');
        if (at == string::npos) continue;
        if (line[at] == '|') line.erase(0, at + 2);
        else if (line.compare(at, 2, "+-") == 0) line.clear();
        else if (line.compare(at, 2, "+ ") == 0) line.erase(0, at + 2);
    }
    return lines;
}

// The lines of Python's own traceback that ends in this error: '  File "x.py", line 12, in f', the
// deepest frame last. "from" is the first of them.
std::vector<Place> tracebackAbove(const std::vector<string>& lines, size_t at, size_t& from) {
    std::vector<Place> frames;
    size_t indent = indentOf(unquoted(lines[at]));
    for (from = at; from > 0 && at - from < 200 && indentOf(unquoted(lines[from - 1])) > indent;) {
        string line = unquoted(lines[--from]);
        string_view text = trim(line);
        size_t end = text.find("\", line ");
        if (text.starts_with("File \"") && end != string::npos) frames.insert(frames.begin(), Place{string(text.substr(6, end - 6)), atoi(string(text.substr(end + 8)).c_str())});
    }
    if (from == 0 || !contains(lines[from - 1], "Traceback (most recent call last)")) frames.clear();
    return frames;
}

// The exception that was being handled when this one came up. Returns the line of its message.
std::optional<size_t> causeOf(const std::vector<string>& lines, size_t top) {
    if (top < 4 || !trim(lines[top - 1]).empty()) return {};
    if (!contains(lines[top - 2], "During handling of the above exception") && !contains(lines[top - 2], "was the direct cause of the following exception")) return {};
    size_t i = top - 3;
    while (i > 0 && trim(lines[i]).empty()) i--;
    return i;
}

string operationNear(const std::vector<string>& lines, size_t at);

// unittest's assertRaises cuts off the traceback of the exception it catches. The one before it in
// the chain still shows who was at work, but not where this error came up.
bool originFromChain(Evidence& e, const std::vector<string>& lines, size_t at, Sources& sources) {
    for (auto cause = causeOf(lines, at); cause;) {
        size_t from = 0;
        auto frames = tracebackAbove(lines, *cause, from);
        if (frames.empty()) return false;
        if (e.operation == "file access" && errorCode(lines[*cause]) == e.code && contains(normalPath(lines[*cause]), baseName(normalPath(e.heldPath)))) e.operation = operationNear(lines, *cause);
        while (madeUp(frames, sources)) frames.pop_back();
        if (auto own = ownFrame(frames, sources)) {
            e.origin = ofTest(*own, sources) ? Origin::Test : Origin::Project;
            return true;
        }
        cause = causeOf(lines, from - 1);
    }
    return false;
}

// pytest prints one "file.py:12: ..." line per frame, the deepest last.
bool originFromPython(Evidence& e, const std::vector<string>& lines, size_t at, Sources& sources) {
    // The message at the top of a JUnit failure is that of the last error with this text.
    if (!lines[at].starts_with("E "))
        for (size_t i = lines.size(); i-- > at + 1;)
            if (lines[i].starts_with("E ") && trim(string_view(lines[i]).substr(1)) == trim(lines[at])) {
                at = i;
                break;
            }
    size_t from = 0;
    auto frames = tracebackAbove(lines, at, from);
    auto whose = [&](const Place& p) {
        decide(e, ofTest(p, sources) ? Origin::Test : Origin::Project, p);
        return true;
    };
    size_t before = 0;   // "raise ... from error" in the project passes a made up error on
    auto cause = !frames.empty() && from > 1 ? causeOf(lines, from - 1) : std::nullopt;
    bool passedOn = cause && contains(lines[from - 3], "direct cause") && madeUp(tracebackAbove(lines, *cause, before), sources);
    if (passedOn || madeUp(frames, sources)) {
        e = {};
        return true;
    }
    if (auto own = ownFrame(frames, sources)) return whose(*own);
    if (frames.empty() && originFromChain(e, lines, at, sources)) return true;
    bool onlyLibrary = !frames.empty();

    std::vector<Place> deepest, earlier;   // of the traceback that this line is in, and of the first one
    bool earlierLibrary = false;
    for (size_t i = 0; i < lines.size(); i++) {
        if (lines[i].empty() || lines[i][0] == ' ' || lines[i][0] == '>' || lines[i].starts_with("E ")) continue;
        auto p = placeIn(lines[i], {".py"});
        if (!p) continue;
        if (!sources.isPython(p->path)) deepest.push_back(*p);
        else if (contains(lines[i], ".py:" + std::to_string(p->line) + ": in ")) onlyLibrary = true;
        if (contains(lines[i], "Error") || contains(lines[i], "Exception")) {   // end of this traceback
            if (deepest.empty()) continue;
            if (i >= at) break;
            if (earlier.empty()) earlier = deepest, earlierLibrary = onlyLibrary;
            deepest.clear();
            onlyLibrary = !frames.empty();
        }
    }
    if (deepest.empty()) deepest = earlier, onlyLibrary = onlyLibrary || earlierLibrary;
    if (madeUp(deepest, sources)) {
        e = {};
        return true;
    }
    if (auto own = ownFrame(deepest, sources)) return whose(*own);
    if (onlyLibrary) e.origin = Origin::Test;   // unittest runs the cleanups after the test
    return onlyLibrary;
}

// Node prints the deepest frame first.
bool originFromNode(Evidence& e, const std::vector<string>& lines, size_t from, Sources& sources) {
    if (contains(lines[from], "[Error: ")) return false;   // an assertion about an error that came from elsewhere
    // The difference that an assertion of Vitest or Jest prints shows an error that was caught. It is the
    // project's, unless the test makes such a call right there.
    std::optional<Place> library;
    const bool compared = trim(lines[from]).starts_with("+ ") || (from > 0 && trim(lines[from - 1]) == "+ Received:");
    for (size_t i = from; i < lines.size() && i < from + 30; i++) {
        if (i > from && (contains(lines[i], "Serialized Error:") || (contains(lines[i], "Error: ") && !containsAny(lines[i], {"EBUSY", "EPERM", "EACCES", "ENOTEMPTY"})))) break;   // the stack below is that of another error
        if (contains(lines[i], "node:") || contains(lines[i], "location:")) continue;
        auto p = placeIn(lines[i], {".js", ".mjs", ".cjs", ".jsx", ".ts", ".mts", ".cts", ".tsx"});
        if (!p) continue;
        // Who called the package? Test runners are packages too, but they stand behind the test.
        if (const string path = normalPath(p->path); contains("\\" + path, "\\node_modules\\")) {
            if (!library && !contains(path, "\\graceful-fs\\")) library = p;
            continue;
        }
        if (compared) {
            auto found = sources.around(p->path, p->line);
            if (found.empty()) return false;
            bool own = std::any_of(found.begin(), found.end(), [](auto& code) {
                return std::any_of(code.begin(), code.end(), [](const string& l) { return containsAny(lower(l), {"unlink", "rename", "rmdir", "rmsync(", ".rm(", " rm("}); });
            });
            decide(e, own ? Origin::Test : Origin::Project, *p);
            return true;
        }
        if (!sources.isTest(p->path) && e.operation == "delete" && sources.removesFolder(p->path, p->line)) {
            // A hook of the test may remove its own folder with a function of the program.
            for (size_t k = i + 1; k < lines.size() && k < from + 30; k++) {
                if (contains(lines[k], "Error: ")) break;
                auto caller = placeIn(lines[k], {".js", ".mjs", ".cjs", ".jsx", ".ts", ".mts", ".cts", ".tsx"});
                if (!caller || contains(lines[k], "node:")) continue;
                if (sources.isTest(caller->path) && sources.afterNodeTest(caller->path, caller->line)) p = caller;
                break;
            }
        }
        decide(e, sources.isTest(p->path) ? Origin::Test : Origin::Project, *p);
        return true;
    }
    if (!library || compared || e.operation == "delete") return false;   // a hook of the test may have called it
    decide(e, Origin::Project, *library);
    return true;
}

void findOrigin(Evidence& e, const std::vector<string>& lines, size_t at, Sources& sources, const string& test) {
    if (contains(lines[at], "TempDir RemoveAll cleanup")) {   // Go's own t.TempDir cleanup
        e.origin = Origin::Test;
        return;
    }
    if (originFromReport(e, lines[at], sources, {".go"}, test)) return;
    for (size_t i = at; i-- > 0 && i + 8 > at;)   // testify puts the place a few lines above the error
        if (contains(lines[i], "Error Trace:") && originFromReport(e, lines[i], sources, {".go"}, test)) return;
    if (originFromPython(e, lines, at, sources)) return;
    if (originFromNode(e, lines, at, sources)) return;
    if (std::any_of(lines.begin(), lines.end(), [](const string& l) { return trim(l) == "failureType: 'hookFailed'"; })) {   // node --test: afterEach and the like
        e.origin = Origin::Test;
        return;
    }
    // The promises of node:fs give no stack. A failed delete is the project's if no test file deletes anything.
    if (e.operation == "delete" && std::any_of(lines.begin(), lines.end(), [](const string& l) { return contains(l, ", unlink '") || contains(l, ", rmdir '") || contains(l, ", rm '"); }) && sources.nodeTestsDeleteNothing()) {
        e.origin = Origin::Project;
        return;
    }
    // A line that a Go program printed itself, say in its log, has no place either.
    if (e.operation == "delete" && e.where.empty())
        for (const string& line : lines)
            if (auto p = placeIn(line, {"_test.go"})) {
                if (sources.goTestsDeleteNothing(p->path) || (!test.empty() && sources.goTestLeavesDeletes(test))) e.origin = Origin::Project;
                return;
            }
    for (size_t i = at + 1; i-- > 0 && i + 4 > at;)
        if (contains(lines[i], "panicked at") && originFromReport(e, lines[i], sources, {".rs"}, test)) return;
}

// The error line may not say what was called, but pytest's "> code" line above it does.
string operationNear(const std::vector<string>& lines, size_t at) {
    string op = operationIn(besideError(normalPath(lines[at])));
    if (op == "file access") op = operationIn(lines[at]);
    for (size_t i = at; op == "file access" && i-- > 0 && i + 14 > at;)
        if (lines[i].starts_with(">")) return operationIn(string_view(lines[i]).substr(1));
    size_t from = at;
    if (op == "file access" && !tracebackAbove(lines, at, from).empty())   // the source line under the deepest frame that has one
        for (size_t i = at; op == "file access" && i-- > from;)
            if (!trim(lines[i]).starts_with("File ")) op = operationIn(lines[i]);
    for (size_t i = at > 6 ? at - 6 : 0; op == "file access" && i < lines.size() && i <= at + 6; i++)   // a printed Node error
        if (contains(lines[i], "syscall: '") || contains(lines[i], "\"syscall\": \"") || (contains(lines[i], "\"message\": \"") && errorCode(lines[i]) == errorCode(lines[at]))) op = operationIn(lines[i]);
    return op;
}

// Rust's own errors never name the file: "Os { code: 32, kind: ..." or "(os error 32)". Other
// languages do, so an error there about a file we did not hold is not ours.
bool unnamedInRust(string_view line, const string& code) {
    return !code.empty() && (contains(line, "Os { code: " + code) || contains(line, "(os error " + code + ")"));
}

// pytest shows the arguments of a function in a traceback: "exc = PermissionError(13, '...')"
bool argumentOf(string_view line) {
    size_t end = 0;
    while (end < line.size() && isWord(line[end])) end++;
    size_t value = line.find_first_not_of(' ', end);
    return end > 0 && value != string_view::npos && value > end && line.substr(value).starts_with("= ") && line.find("Error(") == line.find_first_of("(\"' ", line.find_first_not_of("= ", value)) - 5;
}

Evidence evidenceAt(const std::vector<string>& lines, size_t at, const std::vector<string>& held) {
    Evidence e;
    string code = errorCode(lines[at]);
    if (code.empty()) return e;
    string path = heldPathIn(lines[at], held, false);
    for (size_t d = 1; path.empty() && d <= 3 && besideError(normalPath(lines[at])).empty(); d++) {   // some runners put the path on a line nearby
        if (at >= d) path = heldPathIn(lines[at - d], held, true);
        if (path.empty() && at + d < lines.size()) path = heldPathIn(lines[at + d], held, true);
    }
    if (path.empty() && !unnamedInRust(lines[at], code)) return e;
    e.code = code;
    e.heldPath = path;
    e.operation = operationNear(lines, at);
    e.line = trim(lines[at]);
    return e;
}

}   // namespace

void addErrorText(const string& code, const string& text) {
    string t = lower(trim(text));
    while (!t.empty() && t.back() == '.') t.pop_back();
    if (t.size() > 5) errorTexts().emplace_back(t, code);
}

string bestHint(string_view detail) {
    std::vector<string> lines = outputLines(detail);
    for (const string& line : lines)
        if (!errorCode(line).empty()) return string(trim(line));
    string first;
    for (size_t i = 0; i < lines.size(); i++) {
        string text(trim(lines[i]));
        if (lines[i].starts_with("E  ")) return text;                       // pytest
        if (text.starts_with("Error:") && text.size() > 6) return text;     // testify
        if (text.starts_with("error: ") && contains(detail, "duration_ms:")) {   // Node, as YAML
            string value = text.substr(7);
            if (!value.starts_with("|") && !value.starts_with(">")) return value.size() > 1 && value[0] == '\'' && value.back() == '\'' ? value.substr(1, value.size() - 2) : value;
            value.clear();
            size_t indent = indentOf(lines[i]);
            for (size_t k = i + 1; k < lines.size() && value.size() < 200 && (trim(lines[k]).empty() || indentOf(lines[k]) > indent); k++)
                if (!trim(lines[k]).empty()) value += (value.empty() ? "" : " ") + string(trim(lines[k]));
            return value;
        }
        if (text == "Traceback (most recent call last):") {   // the error stands below the frames
            size_t k = i + 1;
            while (k < lines.size() && (trim(lines[k]).empty() || indentOf(lines[k]) > indentOf(lines[i]))) k++;
            if (k < lines.size()) return string(trim(lines[k]));
        }
        if (contains(text, "panicked at") && i + 1 < lines.size()) return string(trim(lines[i + 1]));   // Rust
        if (first.empty() && text.size() > 3 && !text.starts_with("---") && !text.starts_with("===")) first = text;
    }
    return first;
}

string errorCode(string_view line) {
    string l = lower(line);
    for (string_view mark : {"winerror", "os error", "win32 error"})
        if (string n = numberAfter(l, mark); !n.empty()) return n;
    for (size_t at = 0; (at = l.find("code:", at)) != string::npos; at++) {
        const string_view before = string_view(l).substr(at < 20 ? 0 : at - 20, std::min<size_t>(at, 20));
        const auto ends = [&](string_view word) { return before.ends_with(word) || (before.ends_with(" ") && before.substr(0, before.size() - 1).ends_with(word)); };
        if ((contains(before, "exit") && !before.ends_with("{ ")) || ends("return") || ends("returned") || ends("status")) continue;   // "exit code: 5", which a program chose itself
        if (contains(string_view(l).substr(at, 24), ", details:")) continue;   // an error of gRPC, which has codes of its own
        if (string n = numberAfter(string_view(l).substr(at), "code:"); !n.empty()) return n;
    }
    if (string n = goSyntaxCode(l); !n.empty()) return n;
    for (auto& [text, code] : errorTexts())
        for (size_t at = 0; (at = l.find(text, at)) != string::npos; at++)
            if ((at == 0 || !isWord(l[at - 1])) && !string_view(l).substr(0, at).ends_with("errno.")) return code;
    return {};
}

// A folder in front of the project may be called "test", and so may the project. That says nothing about its files.
// But if there is a repository around the project, its folders do: the project may be the folder with the tests.
Sources::Sources(string folder) : root(std::move(folder)) {
    const fs::path project(std::u8string(root.begin(), root.end()));
    fs::path above = project.parent_path();
    std::error_code ec;
    for (fs::path at = project; !at.empty(); at = at.parent_path()) {
        if (fs::exists(at / ".git", ec)) {
            above = at;
            break;
        }
        if (at == at.parent_path()) break;
    }
    const std::u8string text = above.u8string();
    inFront = normalPath(string(text.begin(), text.end()));
    if (!inFront.empty() && !inFront.ends_with("\\")) inFront += '\\';
    own = above == project.parent_path() ? normalPath(root) : inFront;
    if (!own.ends_with("\\")) own += '\\';
}

bool Sources::isOwn(string_view path) const {
    const string p = normalPath(path);
    const bool whole = p.starts_with("\\") || (p.size() > 1 && p[1] == ':');
    return whole ? p.starts_with(own) : !p.starts_with("..\\") && !p.starts_with("<");
}

bool Sources::isPython(string_view path) const {
    const string p = normalPath(path);
    if (p.starts_with("<frozen ")) return true;
    if (!contains(p, "\\lib\\") || contains(p, "site-packages")) return false;
    if (!isOwn(path)) return true;
    // Python may be installed in the project folder. Its library has this file.
    std::error_code ec;
    for (fs::path at = fs::path(std::u8string(root.begin(), root.end())) / std::u8string(path.begin(), path.end()); at.has_relative_path(); at = at.parent_path()) {
        const std::u8string name = at.filename().u8string();
        if (lower(string(name.begin(), name.end())) == "lib" && fs::exists(at / "os.py", ec)) return true;
    }
    return false;
}

bool Sources::isTest(string_view path) const {
    const string whole = normalPath(path);
    return isTestFile(whole.starts_with(inFront) ? string_view(whole).substr(inFront.size()) : whole);
}

void Sources::index() {
    indexed = true;
    auto text = [](const fs::path& p) {
        const std::u8string s = p.u8string();
        return string(s.begin(), s.end());
    };
    auto skip = [&](const fs::path& folder) { const string name = lower(text(folder.filename())); return name == ".git" || name == "node_modules"; };
    walk(fs::path(std::u8string(root.begin(), root.end())), skip, [&](const fs::path& found) {
        const string name = lower(text(found.filename())), path = text(found);
        if (name.ends_with(".go") || name.ends_with(".rs") || name.ends_with(".py")) {
            byName.emplace(name, path);
        }
        for (string_view ext : {".js", ".mjs", ".cjs", ".jsx", ".ts", ".mts", ".cts", ".tsx"}) {
            if (name.ends_with(ext) && (contains(name, "setup") || isTest(path))) nodeTests.push_back(path), byName.emplace(name, path);
            else if (name.ends_with(ext)) nodeCode.emplace(name, path);
        }
    });
}

// Nobody writes a source file of more than 16 MB. A file whose size cannot be read may be a device.
std::vector<string> readLines(const string& path) {
    const fs::path file(std::u8string(path.begin(), path.end()));
    std::error_code ec;
    if (fs::file_size(file, ec) > 16u << 20 || ec) return {};
    std::ifstream in(file);
    std::vector<string> lines;
    for (string line; std::getline(in, line);) lines.push_back(line);
    return lines;
}

std::vector<std::vector<string>> Sources::files(string_view path) {
    if (!indexed) index();
    std::vector<std::vector<string>> out;
    string wanted = normalPath(path);
    auto [a, b] = byName.equal_range(baseName(wanted));
    for (; a != b; ++a)
        if (normalPath(a->second).ends_with(wanted)) out.push_back(readLines(a->second));
    return out;
}

// Where does the statement start that ends in this line? Brackets that close must open again.
size_t statementStart(const std::vector<string>& lines, size_t last) {
    int open = 0;
    for (size_t i = last;; i--) {
        for (char c : lines[i]) open += contains(")]}", string_view(&c, 1)) - contains("([{", string_view(&c, 1));
        if (i == 0 || last - i > 60) return i;
        string_view above = trim(lines[i - 1]);
        if (open <= 0 && !above.empty() && contains(";{}", above.substr(above.size() - 1))) return i;
    }
}

std::vector<std::vector<string>> Sources::around(string_view path, int line) {
    auto out = files(path);
    for (auto& lines : out) {
        lines.resize(std::min(lines.size(), (size_t)std::max(line, 0)));
        if (lines.empty()) continue;
        size_t top = lines.size() - std::min<size_t>(lines.size(), 3), from = top;
        if (path.ends_with(".rs")) {
            from = statementStart(lines, lines.size() - 1);
            while (from > top) {   // the statements above, unless they deal with their own error
                size_t start = statementStart(lines, from - 1);
                if (std::any_of(lines.begin() + start, lines.begin() + from, [](const string& l) { return handlesError(l); })) lines.erase(lines.begin() + start, lines.begin() + from);
                from = start;
            }
        }
        lines.erase(lines.begin(), lines.begin() + from);
    }
    return out;
}

bool Sources::removesFolder(string_view path, int line) {
    if (!indexed) index();
    const string wanted = normalPath(path);
    for (auto [a, b] = nodeCode.equal_range(baseName(wanted)); a != b; ++a) {
        if (!normalPath(a->second).ends_with(wanted)) continue;
        const std::vector<string> code = readLines(a->second);
        for (size_t i = std::max(line, 1) - 1; i < code.size() && i < (size_t)std::max(line, 1) + 3; i++)
            if (containsAny(code[i], {"recursive: true", "rimraf", "emptyDir"})) return true;
    }
    return false;
}

bool Sources::afterNodeTest(string_view path, int line) {
    for (const std::vector<string>& code : files(path)) {
        if (line < 1 || (size_t)line > code.size()) continue;
        size_t inside = string::npos;   // indent of the block that we are in
        for (size_t i = line; i-- > 0;) {
            const size_t indent = code[i].find_first_not_of(" \t");
            if (indent == string::npos || indent >= inside) continue;
            const string_view l = string_view(code[i]).substr(indent);
            if (l.starts_with("after") || (inside != string::npos && contains(l, "finally"))) return true;
            if (l.starts_with("it(") || l.starts_with("it.") || l.starts_with("test(") || l.starts_with("test.")) break;
            inside = indent;
        }
    }
    return false;
}

// Rust: is the item after "#[cfg(test)]" only there in tests? After "#[cfg(any(windows, test))]" the program has it too.
bool onlyInTests(string_view cfg) {
    if (!contains(cfg, "test") || contains(cfg, "not(test")) return false;
    const size_t any = cfg.find("any(");
    if (any == string_view::npos) return true;
    for (size_t from = any + 4, to = 0; to != string_view::npos; from = to + 1) {
        to = cfg.find(',', from);
        if (!contains(cfg.substr(from, to - from), "test")) return false;
    }
    return true;
}

bool Sources::hasFileHelper(string_view path, bool renamesOnly) {
    for (const auto& lines : files(path)) {
        bool tests = isTest(path), marked = false, helper = true;
        bool onlyNext = false, onlyThis = false;   // #[cfg(test)] stood before the next item, or before this function
        for (const string& line : lines) {
            string l = lower(trim(line));
            if (l.empty() || l.starts_with("//")) continue;
            if (l.starts_with("#[cfg(") && onlyInTests(l)) {
                onlyNext = true;
            } else if (l.starts_with("#[")) {
                marked = marked || contains(l, "test");
            } else if (contains(" " + l, " fn ")) {
                helper = !marked;
                marked = false;
                onlyThis = onlyNext;
                onlyNext = false;
            } else if (onlyNext) {   // a module or an impl; a single statement says nothing
                tests = tests || (l.ends_with("{") && (contains(" " + l, " mod ") || contains(" " + l, " impl")));
                onlyNext = false;
            }
            if ((!tests && !onlyThis) || handlesError(l)) continue;
            if (!renamesOnly && contains(l, "share_mode(0)")) return true;   // fails on a held file wherever the test calls it
            if (!helper) continue;
            if (containsAny(l, renames) || (!renamesOnly && containsAny(l, deletes)) || contains(l, ".persist(")) return true;
        }
    }
    return false;
}

bool Sources::testOrHelperRenames(const string& name) {
    if (testRenames(name)) return true;
    for (auto& [file, path] : byName) {
        if (!file.ends_with(".rs")) continue;
        std::vector<string> lines = readLines(path);
        if (std::any_of(lines.begin(), lines.end(), [&](const string& l) { return contains(" " + lower(l), " fn " + name + "("); }) && hasFileHelper(path, true)) return true;
    }
    return false;
}

std::vector<Sources::GoPart>& Sources::goParts(const string& folder) {
    auto [it, fresh] = goFolders.try_emplace(folder);
    if (!fresh) return it->second;
    for (auto& [name, file] : byName) {
        if (!name.ends_with("_test.go") || normalPath(file) != folder + name) continue;
        for (string& line : readLines(file)) {
            bool starts = line.starts_with("func ") || line.starts_with("var ");
            if (starts || it->second.empty()) {
                size_t at = line.starts_with("func (") ? line.find(')') + 1 : line.find(' ') + 1;   // after the receiver
                while (at < line.size() && line[at] == ' ') at++;
                size_t end = at;
                while (end < line.size() && isWord(line[end])) end++;
                it->second.push_back({starts ? lower(line.substr(at, end - at)) : "", {}, false, false});   // no name for "var ("
            }
            it->second.back().lines.push_back(std::move(line));
        }
    }
    return it->second;
}

bool Sources::markGoTest(std::vector<GoPart>& parts, const string& test) {
    std::vector<GoPart*> next;
    std::multimap<string, GoPart*> named;
    bool known = false;
    for (GoPart& p : parts) {
        bool is = p.name == test;
        known = known || is;
        p.inTest = is || p.name == "testmain" || p.name == "init" || p.name.empty();
        if (p.inTest) next.push_back(&p);
        named.emplace(p.name, &p);
    }
    while (!next.empty()) {
        GoPart* p = next.back();
        next.pop_back();
        for (const string& line : p->lines)
            for (size_t at = 0, end; at < line.size(); at = end) {
                end = at + 1;
                if (!isWord(line[at])) continue;
                while (end < line.size() && isWord(line[end])) end++;
                auto [a, b] = named.equal_range(lower(line.substr(at, end - at)));
                for (; a != b; ++a)
                    if (!a->second->inTest) a->second->inTest = true, next.push_back(a->second);
            }
    }
    return known;
}

// Packages that only help the tests, such as "testutil", and delete files. In lower case.
const std::set<string>& Sources::goHelperPackages() {
    if (goHelpers) return *goHelpers;
    goHelpers.emplace();
    for (auto& [name, file] : byName) {
        if (!name.ends_with(".go") || name.ends_with("_test.go")) continue;
        const string full = normalPath(file), folder = full.substr(0, full.rfind('\\') + 1);
        if (!contains(folder.substr(std::min(folder.size(), root.size())), "test")) continue;
        string package;
        bool removes = false;
        for (const string& line : readLines(file)) {
            if (package.empty() && line.starts_with("package ")) package = lower(trim(string_view(line).substr(8)));
            removes = removes || contains(line, "os.Remove");
        }
        if (removes) goHelpers->insert(package.substr(0, package.find(' ')));
    }
    return *goHelpers;
}

bool Sources::goTestLeavesDeletes(const string& test) {
    if (!indexed) index();
    auto usesHelper = [&](const string& line) {
        for (const string& package : goHelperPackages())
            for (size_t at = 0; (at = line.find(package + ".", at)) != string::npos; at++)
                if (at == 0 || !isWord(line[at - 1])) return true;
        return false;
    };
    std::set<string> folders;
    for (auto& [name, file] : byName)
        if (string full = normalPath(file); name.ends_with("_test.go")) folders.insert(full.substr(0, full.rfind('\\') + 1));
    bool known = false;
    for (const string& folder : folders) {
        std::vector<GoPart>& parts = goParts(folder);
        if (!markGoTest(parts, test)) continue;
        known = true;
        for (const GoPart& p : parts)
            if (p.inTest && std::any_of(p.lines.begin(), p.lines.end(), [&](const string& l) { return containsAny(lower(l), deletes) || usesHelper(lower(l)); })) return false;
    }
    return known;
}

// Does "defer", "finally:" or the end of "with" in this line run before the test is over? It does in a function that the test
// calls on the spot, in a loop, and if more of the test follows a "finally:".
bool runsEarly(const std::vector<string>& lines, size_t at) {
    size_t inner = lines[at].find_first_not_of(" \t"), function = 0;
    const string_view text = string_view(lines[at]).substr(inner);
    const bool with = text.starts_with("with ") || text.starts_with("async with ");   // a folder that goes with the block
    const bool python = with || text.starts_with("finally:");
    if (!python && !text.starts_with("defer ")) return false;
    const size_t own = inner;
    int functions = 0;
    for (size_t i = at; i-- > 0 && inner > 0;) {
        const size_t indent = lines[i].find_first_not_of(" \t");
        if (indent == string::npos || indent >= inner) continue;
        inner = indent;
        const string_view l = string_view(lines[i]).substr(indent);
        if (!python) {
            if (contains(l, "func(") && !contains(l, ".Run(")) return true;
            continue;
        }
        if (functions == 0 && (l.starts_with("for ") || l.starts_with("async for ") || l.starts_with("while "))) return true;
        if ((l.starts_with("def ") || l.starts_with("async def ")) && functions++ == 0) function = indent;
    }
    if (!python) return false;
    if (functions > 1) return true;
    for (size_t i = at + 1; i < lines.size(); i++) {
        const size_t indent = lines[i].find_first_not_of(" \t");
        if (indent == string::npos || indent > own) continue;
        return indent > function;
    }
    return false;
}

std::vector<Sources::GoPart>& Sources::pyParts(const string& path) {
    auto [it, fresh] = pyFiles.try_emplace(path);
    if (!fresh) return it->second;
    size_t inside = string::npos;   // indent of the function that we are in
    string above;                   // decorators, or "pytestmark = ...", in one line
    for (const string& line : readLines(path)) {
        const size_t indent = line.find_first_not_of(" \t");
        if (indent == string::npos) continue;
        const string l = lower(trim(line));
        if (inside != string::npos && indent <= inside && l[0] != ')' && l[0] != '#') inside = string::npos;   // ")" ends a long list of parameters
        if (inside == string::npos) {
            const size_t at = l.starts_with("def ") ? 4 : l.starts_with("async def ") ? 10 : 0;
            const bool uses = contains(above, "usefixtures");
            if ((at || l.starts_with("class ")) && uses && (!at || contains(above, "pytestmark"))) it->second.push_back({"", {above}, false, true});   // for all tests of the class or the file
            if (at) {
                const string name = l.substr(at, l.find('(') - at);
                if (const size_t other = above.find("name="); other != string::npos && contains(above, "fixture(") && other + 6 < above.size())   // tests know it by this name
                    it->second.push_back({above.substr(other + 6, above.find(above[other + 5], other + 6) - other - 6), {name}, false, false});
                it->second.push_back({name, uses ? std::vector<string>{above} : std::vector<string>{}, false, contains(above, "autouse") || name.starts_with("setup")});   // a fixture that every test gets
                inside = indent;
            }
            if (at || l.starts_with("class ")) above.clear();
            else if (l[0] == '@' || l.starts_with("pytestmark") || !above.empty()) above += l + ' ';
        }
        if (inside != string::npos) it->second.back().lines.push_back(string(indent, ' ') + l);
    }
    return it->second;
}

bool Sources::pyTestLeavesDeletes(const string& test) {
    if (!indexed) index();
    auto runsByItself = [](const string& name) { return name.starts_with("test_") || name.ends_with("_test.py"); };
    bool known = false;
    for (auto& [name, path] : byName) {
        if (!name.ends_with(".py") || !isTest(path)) continue;
        std::vector<GoPart> parts = pyParts(path);
        if (std::none_of(parts.begin(), parts.end(), [&](const GoPart& p) { return p.name == test; })) continue;
        known = true;
        const std::vector<string> source = readLines(path);
        auto imports = [&](const string& file) {   // "from .test_base import wipe"
            return file != name && std::any_of(source.begin(), source.end(), [&](const string& l) { return contains(l, "import ") && contains(lower(l), file.substr(0, file.size() - 3)); });
        };
        for (auto& [other, helper] : byName)
            if (other.ends_with(".py") && isTest(helper) && (!runsByItself(other) || imports(other))) {
                const std::vector<GoPart>& more = pyParts(helper);
                parts.insert(parts.end(), more.begin(), more.end());
            }
        std::vector<GoPart*> next;
        std::multimap<string, GoPart*> named;
        for (GoPart& p : parts) {
            p.inTest = p.name == test || p.always;
            if (p.inTest) next.push_back(&p);
            named.emplace(p.name, &p);
        }
        while (!next.empty()) {
            GoPart* p = next.back();
            next.pop_back();
            for (size_t i = 0; i < p->lines.size(); i++) {
                const string& line = p->lines[i];
                if (containsAny(line, {"os.remove", ".remove(", "unlink", "rmtree", "rmdir", "namedtemporaryfile", ".cleanup()"}) || (contains(line, "temporarydirectory") && ((p->name != test && contains(line, "with ")) || runsEarly(p->lines, i)))) return false;
                for (size_t at = 0, end; at < line.size(); at = end) {
                    end = at + 1;
                    if (!isWord(line[at])) continue;
                    while (end < line.size() && isWord(line[end])) end++;
                    auto [a, b] = named.equal_range(line.substr(at, end - at));
                    for (; a != b; ++a)
                        if (!a->second->inTest) a->second->inTest = true, next.push_back(a->second);
                }
            }
        }
    }
    return known;
}

// The functions of a Rust file. Without "all" only those below "#[cfg(test)]".
void Sources::addRustParts(std::vector<GoPart>& parts, const string& path, bool all) {
    size_t inside = string::npos;   // indent of the function that we are in
    for (const string& line : readLines(path)) {
        const size_t indent = line.find_first_not_of(" \t");
        if (indent == string::npos) continue;
        const string l = lower(trim(line));
        all = all || (l.starts_with("#[cfg(") && onlyInTests(l));
        if (!all || l.starts_with("//")) continue;
        if (const size_t at = (" " + l).find(" fn "); inside == string::npos && at != string::npos) {
            size_t end = at + 3;
            while (end < l.size() && isWord(l[end])) end++;
            parts.push_back({l.substr(at + 3, end - at - 3), {}, false, false});
            inside = indent;
        }
        if (inside == string::npos) continue;
        parts.back().lines.push_back(line);
        if (indent == inside && (l[0] == '}' || l.ends_with("}"))) inside = string::npos;
    }
}

bool Sources::rustTestLeavesDeletes(const string& test) {
    if (!indexed) index();
    string name = lower(test);
    if (const size_t as = name.find(" - should panic"); as != string::npos) name.resize(as);
    if (const size_t as = name.find("::case_"); as != string::npos) name.resize(as);   // rstest
    if (const size_t cut = name.rfind("::"); cut != string::npos) name.erase(0, cut + 2);
    if (name.empty() || !std::all_of(name.begin(), name.end(), isWord)) return false;
    bool known = false;
    for (auto& [file, path] : byName) {
        if (!file.ends_with(".rs")) continue;
        const std::vector<string> source = readLines(path);
        if (std::none_of(source.begin(), source.end(), [&](const string& l) { return contains(" " + lower(l), " fn " + name + "("); })) continue;
        std::vector<GoPart> parts;
        addRustParts(parts, path, isTest(path));
        if (std::none_of(parts.begin(), parts.end(), [&](const GoPart& p) { return p.name == name; })) continue;
        known = true;
        for (auto& [other, helper] : byName)
            if (other.ends_with(".rs") && helper != path && isTest(helper)) addRustParts(parts, helper, true);
        markGoTest(parts, name);
        for (const GoPart& p : parts) {
            if (!p.inTest) continue;
            std::vector<string> own;   // variables with a temp file or folder, which go with it
            const size_t first = p.lines.size() > 1 ? p.lines[1].find_first_not_of(" \t") : 0;
            for (const string& line : p.lines) {
                const string l = lower(line);
                if (containsAny(l, deletes) || containsAny(l, {"remove_file(", "remove_dir", "namedtempfile", "into_temp_path", "tempfile_in", ".close()"})) return false;
                if (std::any_of(own.begin(), own.end(), [&](const string& v) { return contains(l, "drop(" + v); })) return false;
                const size_t let = l.find("let ");
                if (let == string::npos || !contains(l, "temp")) continue;
                if (p.name == name && l.find_first_not_of(" \t") > first) return false;   // in a block of its own
                size_t from = let + 4;
                if (l.compare(from, 4, "mut ") == 0) from += 4;
                size_t end = from;
                while (end < l.size() && isWord(l[end])) end++;
                own.push_back(l.substr(from, end - from) + ")");
            }
        }
    }
    return known;
}

Origin Sources::goHelper(string_view path, const string& operation, string_view before, const string& test) {
    if (!indexed) index();
    string wanted = normalPath(path);
    bool wraps = string_view(trim(before)).ends_with(":") && before.rfind(": ") != before.find(": ");   // more than "file.go:8: "
    Origin found = Origin::Project;
    auto [a, b] = byName.equal_range(baseName(wanted));
    for (; a != b; ++a) {
        string full = normalPath(a->second);
        if (!full.ends_with(wanted)) continue;
        std::vector<GoPart>& parts = goParts(full.substr(0, full.rfind('\\') + 1));
        const bool known = !test.empty() && markGoTest(parts, test);
        for (const GoPart& p : parts) {
            if (known ? !p.inTest : !test.empty() && p.name.starts_with("test")) continue;
            const std::vector<string>& lines = p.lines;
            for (size_t i = 0; i < lines.size(); i++) {
                string l = lower(trim(lines[i]));
                if (!containsAny(l, operation == "rename" ? renames : deletes) || !(contains(l, "err") || l.starts_with("return "))) continue;   // the error is dropped
                string text;
                for (size_t k = i; k < lines.size() && k < i + 3 && text.empty(); k++)
                    if (size_t open = lines[k].find('"'), end = lines[k].find('%'); open < end && end != string::npos) text = lines[k].substr(open + 1, end - open - 1);
                if (!text.empty() && before.ends_with(text)) return Origin::Test;
                if (text.empty() && !wraps) found = Origin::Unknown;
            }
        }
    }
    return found;
}

bool Sources::goHelperOpens(string_view path, string_view message, const string& test) {
    if (test.empty()) return false;
    if (const size_t at = message.find(": "); at != string::npos) message = trim(message.substr(at + 2));   // after "file.go:8"
    const string wanted = normalPath(path);
    auto [a, b] = byName.equal_range(baseName(wanted));
    for (; a != b; ++a) {
        const string full = normalPath(a->second);
        if (!full.ends_with(wanted)) continue;
        std::vector<GoPart>& parts = goParts(full.substr(0, full.rfind('\\') + 1));
        if (!markGoTest(parts, test)) continue;
        for (const GoPart& p : parts) {
            if (!p.inTest || std::none_of(p.lines.begin(), p.lines.end(), [](const string& l) { return containsAny(lower(l), others); })) continue;
            for (const string& line : p.lines)
                if (const size_t open = line.find('"'), end = line.find('%'); (contains(line, ".Fatal") || contains(line, ".Error")) && open != string::npos && end != string::npos && end > open + 4 && message.starts_with(string_view(line).substr(open + 1, end - open - 1))) return true;
        }
    }
    return false;
}

bool Sources::goTestsDeleteNothing(string_view path) {
    if (!indexed) index();
    string wanted = normalPath(path);
    std::set<string> folders;
    auto [a, b] = byName.equal_range(baseName(wanted));
    for (; a != b; ++a)
        if (string full = normalPath(a->second); full.ends_with(wanted)) folders.insert(full.substr(0, full.rfind('\\') + 1));
    for (auto& [name, file] : byName) {
        if (!name.ends_with(".go")) continue;
        string full = normalPath(file), folder = full.substr(0, full.rfind('\\') + 1), below = folder.substr(std::min(folder.size(), root.size()));
        if (name.ends_with("_test.go") ? !folders.contains(folder) : !contains(below, "test")) continue;
        for (const string& line : readLines(file))
            if (contains(line, "os.Remove")) return false;
    }
    return !folders.empty();
}

string nodeTitle(const string& test) { return test.substr(test.rfind(" > ") == string::npos ? 0 : test.rfind(" > ") + 3); }

// Does a string in this line of a Node test end the full title? Jest puts the titles of the suites in front.
bool hasTitle(const string& line, string_view title) {
    for (char quote : {'\'', '"', '`'})
        for (size_t from = 0, to; (from = line.find(quote, from)) != string::npos && (to = line.find(quote, from + 1)) != string::npos; from = to)
            if (to - from > 3 && title.ends_with(string_view(line).substr(from + 1, to - from - 1))) return true;
    return false;
}

// Does this line load a package for temp files, such as "tmp-promise"? Those delete them after the test.
bool loadsTempFiles(const string& line) {
    if (!contains(line, "require(") && !contains(line, "import") && !contains(line, "from ")) return false;
    for (char quote : {'\'', '"'}) {
        const size_t from = line.find(quote), to = line.find(quote, from + 1);
        if (from == string::npos || to == string::npos || line[from + 1] == '.') continue;
        const string name = line.substr(from + 1, to - from - 1);
        if (containsAny(name, {"tmp", "temp", "fixture", "sandbox"}) && !contains(name, "template")) return true;
    }
    return false;
}

bool Sources::nodeTestsDeleteNothing(const string& test) {
    if (!indexed) index();
    if (nodeTests.empty()) return false;
    if (nodeDeletes.empty())
        for (const string& path : nodeTests) {
            bool& found = nodeDeletes[path];
            for (string line : readLines(path)) {
                std::replace(line.begin(), line.end(), '\t', ' ');
                found = found || containsAny(" " + lower(line), {"fs.unlink", "fs.rm", "promises.unlink", "promises.rm", "unlinksync", "rmsync", "rmdirsync", "removesync", "emptydir", "rimraf", " unlink", " rm(", " rm,", " rm ", " rmdir", " del(", ".unlink(", ".rm(", ".remove(", "cleanup", "await using"}) || loadsTempFiles(lower(line));
            }
        }
    std::set<string> own;
    const string full = normalPath(test);
    for (const string& path : nodeTests)   // Vitest: "src/up.test.ts.uploads > stores it"
        if (string p = normalPath(path); !full.empty() && full.starts_with(p.substr(std::min(p.size(), root.size() + 1)))) own.insert(path);
    if (own.empty() && !test.empty())
        for (const string& path : nodeTests) {
            const std::vector<string> lines = readLines(path);
            if (std::any_of(lines.begin(), lines.end(), [&](const string& l) { return hasTitle(l, test); })) own.insert(path);
        }
    for (const string& path : nodeTests) {
        const string name = lower(baseName(normalPath(path)));
        const bool helper = !contains(name, ".test.") && !contains(name, ".spec.");
        if ((own.empty() || own.contains(path) || helper) && nodeDeletes[path]) return false;
    }
    return true;
}

bool Sources::nodeTestRenames(const string& title) {
    if (!indexed) index();
    bool named = false, renames = false, others = false;
    for (const string& path : nodeTests) {
        bool here = false, moves = false;
        for (const string& line : readLines(path)) {
            const string l = lower(line);   // not SQL's RENAME TABLE, or a title with the word
            moves = moves || contains(l, "renamesync") || contains(l, "rename(") || contains(l, ".rename") || (contains(l, "rename") && (contains(l, "fs/promises") || contains(l, "fs-extra") || contains(l, "'fs'") || contains(l, "\"fs\"") || contains(l, "node:fs")));
            here = here || hasTitle(line, title);
        }
        named = named || here;
        renames = renames || (here && moves);
        others = others || moves;
    }
    return named ? renames : others;
}

// "rm" in "await fs.rm(dir, { force: true });". What stands in front of a bracket, if it is a name.
std::vector<string> calledIn(const string& line) {
    std::vector<string> out;
    for (size_t at = 0; (at = line.find('(', at)) != string::npos; at++) {
        size_t from = at;
        while (from > 0 && isWord(line[from - 1])) from--;
        const string name = line.substr(from, at - from);
        if (!name.empty() && name != "if" && name != "for" && name != "while" && name != "catch" && name != "switch" && name != "function" && name != "async" && name != "return") out.push_back(name);
    }
    return out;
}

const std::vector<string_view> nodeDeleteCalls = {"unlink", "unlinksync", "rm", "rmsync", "rmdir", "rmdirsync", "remove", "removesync", "emptydir", "emptydirsync", "rimraf", "rimrafsync", "del", "removecallback"};

// Functions in the tests' helpers that delete files, and functions there that call those. In lower case.
const std::set<string>& Sources::nodeHelpers() {
    if (nodeHelperNames) return *nodeHelperNames;
    std::set<string>& names = nodeHelperNames.emplace();
    std::vector<std::vector<string>> helpers;
    for (const string& path : nodeTests)
        if (const string name = lower(baseName(normalPath(path))); !contains(name, ".test.") && !contains(name, ".spec.")) helpers.push_back(readLines(path));
    for (size_t before = 1; before != names.size();) {
        before = names.size();
        for (const auto& lines : helpers)
            for (size_t i = 0; i < lines.size(); i++) {
                const std::vector<string> called = calledIn(lower(lines[i]));
                if (std::none_of(called.begin(), called.end(), [&](const string& c) { return names.contains(c) || std::find(nodeDeleteCalls.begin(), nodeDeleteCalls.end(), c) != nodeDeleteCalls.end(); })) continue;
                size_t inner = lines[i].find_first_not_of(" \t");
                for (size_t k = i + 1; k-- > 0;) {   // the functions around it, from the inside out
                    const size_t indent = lines[k].find_first_not_of(" \t");
                    if (indent == string::npos || (k < i && indent >= inner)) continue;
                    inner = indent;
                    const string l = lower(lines[k]);
                    if (const size_t is = l.find(" = "); is != string::npos && (contains(l, "=>") || contains(l, "function"))) {
                        size_t from = is;
                        while (from > 0 && isWord(l[from - 1])) from--;
                        names.insert(l.substr(from, is - from));
                    } else if (const size_t end = l.find(": "); contains(l, "=>") && end != string::npos && std::all_of(l.begin() + indent, l.begin() + end, isWord)) {
                        names.insert(l.substr(indent, end - indent));   // "wipe: async (dir) => {"
                    } else if (!contains(l, "=>") && (l.ends_with("{") || contains(l, "function "))) {
                        if (const auto defined = calledIn(l); !defined.empty()) names.insert(defined.front());
                    }
                    if (indent == 0) break;
                }
            }
    }
    names.erase("");
    for (const char* common : {"it", "test", "describe", "beforeeach", "aftereach", "beforeall", "afterall", "before", "after"}) names.erase(common);
    return names;
}

bool Sources::nodeTestLeavesDeletes(const string& title) {
    if (!indexed) index();
    auto calls = [](const string& line, std::initializer_list<string_view> names) {   // "rm(" but not "confirm("
        for (string_view name : names)
            for (size_t at = 0; (at = line.find(name, at)) != string::npos; at++)
                if (at == 0 || !isWord(line[at - 1])) return true;
        return false;
    };
    bool known = false;
    for (const string& path : nodeTests) {
        bool here = false, clean = true;
        size_t apart = string::npos;   // indent of the hook or other test that we are in
        for (const string& line : readLines(path)) {
            const size_t indent = line.find_first_not_of(" \t");
            if (indent == string::npos) continue;
            const string l = lower(line.substr(indent));
            if (apart != string::npos && indent <= apart) {
                apart = string::npos;
                if (l[0] == '}' || l[0] == ')') continue;
            }
            if (apart != string::npos) continue;
            const bool hook = l.starts_with("before") || l.starts_with("after"), test = calls(l, {"it(", "it.", "test(", "test."}) && (l[0] == 'i' || l[0] == 't');
            const bool wanted = test && hasTitle(line, title);
            here = here || wanted;
            if (hook || (test && !wanted)) apart = indent;
            else {
                const std::vector<string> called = calledIn(l);
                clean = clean && std::none_of(called.begin(), called.end(), [&](const string& c) { return nodeHelpers().contains(c) || std::find(nodeDeleteCalls.begin(), nodeDeleteCalls.end(), c) != nodeDeleteCalls.end(); });
            }
        }
        known = known || here;
        if (here && !clean) return false;
    }
    return known;
}

// Lines of a Go or Python test without those that run when it is over: "defer os.RemoveAll(dir)", a
// function given to t.Cleanup, and "finally:". Their failure cannot be the reason why the test failed.
std::vector<string> untilTheEnd(const std::vector<string>& lines) {
    std::vector<string> out;
    size_t later = string::npos;   // indent of the statement that we are in
    for (size_t i = 0; i < lines.size(); i++) {
        const string& line = lines[i];
        const size_t indent = line.find_first_not_of(" \t");
        if (indent == string::npos) continue;
        const string_view l = string_view(line).substr(indent);
        if (later != string::npos) {
            if (indent > later) continue;
            later = string::npos;
            if (l[0] == '}' || l[0] == ')') continue;
        }
        const bool block = l.ends_with("{") || l.ends_with("(");
        if (contains(l, ".Cleanup(func()") || ((l.starts_with("defer ") || l.starts_with("finally:")) && !runsEarly(lines, i))) {
            if (block || l.ends_with(":")) later = indent;
            continue;
        }
        out.push_back(line);
    }
    return out;
}

bool Sources::testCalls(const string& name, bool deleting) {
    if (!indexed) index();
    auto [known, fresh] = calls.try_emplace((deleting ? "delete " : "rename ") + name);
    if (!fresh) return known->second;
    bool& found = known->second;
    for (auto& [file, path] : byName) {
        if (!file.ends_with(".rs") && !isTest(path)) continue;
        size_t inside = string::npos;   // indent of the function, while we are in it
        const std::vector<string> all = readLines(path);
        for (const string& line : deleting && !file.ends_with(".rs") ? untilTheEnd(all) : all) {
            string l = lower(line);
            size_t indent = l.find_first_not_of(" \t");
            if (indent == string::npos) continue;
            for (string_view word : {"func ", "def ", "fn "}) {
                size_t at = l.find(word);
                if (at == string::npos || (at > 0 && isWord(l[at - 1])) || l.find('(', at) == string::npos) continue;
                if (l.substr(at + word.size()).starts_with(name + "(")) inside = indent;
                else if (inside != string::npos && indent <= inside) inside = string::npos;
                break;
            }
            if (inside == string::npos) continue;
            if (deleting ? containsAny(l, deletes) || contains(l, ".unlink(") || contains(l, ".remove(") || (file.ends_with(".rs") && contains(l, ".close()")) : containsAny(l, renames) || contains(l, ".rename(") || contains(l, ".persist(")) return found = true;
        }
    }
    return false;
}

string namedIn(string_view text, const std::vector<string>& paths, const std::vector<string>& roots) {
    int left = 300;   // a long log is no better than its start
    for (const string& line : splitLines(text)) {
        if (left-- == 0) break;
        string l = normalPath(line);
        for (const string& root : roots)
            for (size_t at = 0; (at = l.find(normalPath(root), at)) != string::npos; at++)
                if (size_t end = at + normalPath(root).size(); end >= l.size() || (l[end] != '\\' && !isWord(l[end]))) l.erase(at, end - at);
        if (string p = heldPathIn(l, paths, false); !p.empty()) return p;
    }
    return {};
}

Naming namesFile(string_view text, const string& path) {
    string p = normalPath(path), name = baseName(p);
    if (name.size() < 3) return Naming::No;
    Naming best = Naming::No;
    int left = 300;
    for (const string& line : splitLines(text)) {
        if (left-- == 0) break;
        string l = normalPath(line);
        for (size_t at = 0; (at = l.find(name, at)) != string::npos; at++) {
            size_t end = at + name.size();
            if (!namesPath(l.substr(at ? at - 1 : 0, end + 2 - (at ? at - 1 : 0)), name)) continue;
            size_t from = at;   // back to the start of the path
            while (from > 0 && !contains(" \t'\"()[]{}<>|,;=", string_view(l).substr(from - 1, 1)) && (l[from - 1] != ':' || l[from] == '\\')) from--;
            string whole = l.substr(from, end - from);
            while (whole.starts_with(".\\")) whole.erase(0, 2);
            if (whole == name) {
                if (best == Naming::No && contains(name, ".")) best = Naming::Loose;
            } else if (p.ends_with(whole) && (p.size() == whole.size() || whole[0] == '\\' || contains("\\ ", string_view(p).substr(p.size() - whole.size() - 1, 1)))) {
                return Naming::Exact;
            }
        }
    }
    return best;
}

bool Sources::leavesFilesAlone(const string& name) {
    if (name.empty() || testRenames(name) || testDeletes(name)) return false;
    bool found = false;
    for (auto& [file, path] : byName) {
        if (!file.ends_with(".rs")) continue;
        std::vector<string> lines = readLines(path);
        if (std::none_of(lines.begin(), lines.end(), [&](const string& l) { return contains(" " + lower(l), " fn " + name + "("); })) continue;
        if (hasFileHelper(path)) return false;
        found = true;
    }
    return found;
}

// Does pytest show this line only because the program printed it? Then the traceback leads to the
// test's assertion and not to the call: a line of a compared text, or of the captured output.
bool printedText(const std::vector<string>& lines, size_t at) {
    size_t from = 0;
    if (!tracebackAbove(lines, at, from).empty()) return false;
    for (size_t i = 0; i < at; i++)
        if (lines[i].starts_with("---") && (contains(lines[i], " Captured std") || contains(lines[i], " Captured log "))) return true;
    const bool marked = lines[at].starts_with("E ");
    size_t head = at;
    while (head > 0 && !trim(lines[head - 1]).empty() && lines[head - 1].starts_with("E ") == marked) head--;
    if (!marked && head > 0) return false;   // without the mark it is the message at the top of a JUnit failure
    string_view text = trim(string_view(lines[head]).substr(marked));
    return text.starts_with("AssertionError") || text.starts_with("assert ");
}

// JUnit XML from unittest starts with the message of the error, and its traceback comes later.
bool messageOfTraceback(const std::vector<string>& lines, size_t at) {
    size_t from = 0;
    string_view text = trim(lines[at]);
    if (!tracebackAbove(lines, at, from).empty()) return false;
    for (size_t i = at + 1; i < lines.size(); i++)
        if (lines[i].size() >= text.size() && trim(lines[i]).ends_with(text) && !tracebackAbove(lines, i, from).empty()) return true;
    return false;
}

Evidence findEvidence(string_view detail, const std::vector<string>& held, Sources& sources, const string& test, const string& full) {
    std::vector<string> lines = outputLines(detail);
    Evidence best, object;
    size_t frame = string::npos;   // indent of the last 'File "x.py", line 12', which source lines follow
    for (size_t i = 0; i < lines.size(); i++) {
        string line = unquoted(lines[i]);
        if (frame != string::npos && indentOf(line) > frame) continue;
        frame = trim(line).starts_with("File \"") && contains(line, "\", line ") ? indentOf(line) : string::npos;
        Evidence e = evidenceAt(lines, i, held);
        if (!e) continue;
        if (messageOfTraceback(lines, i)) continue;
        findOrigin(e, lines, i, sources, test);
        if (!e) continue;
        if ((contains(e.where, ".py:") || (e.where.empty() && e.origin == Origin::Unknown)) && printedText(lines, i)) {
            bool own = !test.empty() && (sources.testRenames(test) || sources.testDeletes(test));
            e.origin = own ? Origin::Test : Origin::Unknown;
            if (!e.where.empty()) e.operation = operationIn(lines[i]);   // it was read from the assertion
            if (!own) e.where.clear();
        }
        if (size_t at = e.line.find("Error("); at != string::npos && isdigit((unsigned char)e.line.c_str()[at + 6])) {
            // Python's "PermissionError(13, '...')" is an object that an assertion shows, not the call that failed
            bool own = !test.empty() && (sources.testRenames(test) || sources.testDeletes(test));
            e.origin = own ? Origin::Test : Origin::Unknown;
            if (!own) e.where.clear();
            if (argumentOf(e.line)) {   // the error it shows may stand further up or down
                if (!object) object = e;
                continue;
            }
        }
        if (e.origin == Origin::Unknown && e.heldPath.empty() && e.where.empty() && e.line.starts_with("Error: ") && sources.leavesFilesAlone(test)) e.origin = Origin::Project;
        // Node's promises give no place, and neither does an error that the program returned and the test compares.
        if (!full.empty() && e.origin == Origin::Unknown && e.operation == "delete" && !e.heldPath.empty() && e.where.empty() && (contains(e.line, "EBUSY") || contains(e.line, "EPERM")))
            if (e.line.starts_with("+") ? sources.nodeTestLeavesDeletes(nodeTitle(full)) : sources.nodeTestsDeleteNothing(full)) e.origin = Origin::Project;
        // "code: 'EBUSY'" under the line that says what was called
        if (best && best.operation != "file access" && e.operation == "file access" && e.where.empty() && e.heldPath == best.heldPath && e.code == best.code) continue;
        // 32 and 33 always mean that someone else has the file. 5 can mean many things, so it
        // is kept only for a project call, and compare() looks for the blocked rename.
        if (e.heldPath.empty() && e.code != "32" && e.code != "33" && (e.code != "5" || e.origin != Origin::Project)) continue;
        if (e.countsAsFinding() && e.operation != "file access") {   // a better line than one that does not say what was called
            if (!best.countsAsFinding() || (best.heldPath == e.heldPath && best.code == e.code)) return e;
        }
        if (best.countsAsFinding()) continue;
        if (e.countsAsFinding()) {
            best = e;
            continue;
        }
        bool named = !e.heldPath.empty() && best.heldPath.empty();
        if (!best || named || (best.origin == Origin::Unknown && e.origin == Origin::Test)) best = e;
    }
    return best ? best : object;
}

bool cleanupFailed(string_view detail, Sources& sources) {
    const std::vector<string> lines = splitLines(detail);
    for (size_t i = 0; i < lines.size(); i++) {
        if (!containsAny(lines[i], {"ENOTEMPTY", "EBUSY", "EPERM"}) || !containsAny(lines[i], {", rmdir '", ", rm '", ", unlink '"})) continue;
        Evidence e;
        e.operation = "delete";
        if (!originFromNode(e, lines, i, sources) || e.origin != Origin::Project) return true;
    }
    return false;
}

bool alsoFailsItself(string_view detail) {
    std::vector<string> lines = outputLines(detail);
    for (size_t i = 0; i < lines.size(); i++) {
        if (!lines[i].starts_with("Traceback (most recent call last)")) continue;
        size_t end = i + 1;
        while (end < lines.size() && (lines[end].empty() || lines[end][0] == ' ')) end++;
        if (end == lines.size() || !errorCode(lines[end]).empty()) continue;
        // "During handling of the above exception" joins it to the next one
        size_t next = end + 1;
        while (next < lines.size() && !lines[next].starts_with("Traceback ") && !contains(lines[next], "above exception")) next++;
        if (next == lines.size() || lines[next].starts_with("Traceback ")) return true;
    }
    return false;
}

// Jest: a program that calls process.exit() ends all tests, and no report is written. Jest prints where the
// call was made. If a message with a file error stands above it and that source file printed something since,
// that error is the reason.
static Evidence exitAfterError(const std::vector<string>& lines, size_t at, const std::vector<string>& held, Sources& sources) {
    auto frames = [&](size_t from, size_t to) {
        std::vector<Place> out;
        for (size_t i = from; i < std::min(to, lines.size()); i++)
            if (trim(lines[i]).starts_with("at "))
                if (auto p = placeIn(lines[i], {".js", ".mjs", ".cjs", ".jsx", ".ts", ".mts", ".cts", ".tsx"}); p && !contains(normalPath(p->path), "node_modules\\")) out.push_back(*p);
        return out;
    };
    const std::vector<Place> exit = frames(at, at + 40);
    if (exit.empty() || sources.isTest(exit[0].path)) return {};
    for (size_t i = at; i-- > 0 && i + 200 > at;) {
        Evidence e = evidenceAt(lines, i, held);
        if (!e || e.heldPath.empty()) continue;
        const std::vector<Place> shown = frames(i, at);
        if (std::none_of(shown.begin(), shown.end(), [&](const Place& p) { return normalPath(p.path) == normalPath(exit[0].path); }) || !originFromNode(e, lines, i, sources)) return {};
        e.where = placeText(exit[0]);
        return e;
    }
    return {};
}

Evidence findCrash(string_view output, const std::vector<string>& held, Sources& sources) {
    std::vector<string> lines = splitLines(output);
    for (size_t i = 0; i < lines.size(); i++) {
        if (contains(lines[i], "process.exit called with \""))
            if (Evidence e = exitAfterError(lines, i, held, sources)) return e;
        // Node prints an error that nobody caught, then its version, and ends the process.
        if (lines[i].starts_with("Node.js v"))
            for (size_t j = i; j-- > 0 && j + 80 > i;)
                if (Evidence e = evidenceAt(lines, j, held); e && !e.heldPath.empty() && originFromNode(e, lines, j, sources)) return e;
        if (!lines[i].starts_with("panic:") && !contains(lines[i], "terminate called") && !contains(lines[i], "what():") && !contains(lines[i], "Unhandled")) continue;
        Evidence e = evidenceAt(lines, i, held);
        if (!e) continue;
        for (size_t j = i + 1; j < lines.size(); j++) {   // first Go frame outside the runtime
            auto p = placeIn(lines[j], {".go"});
            if (!p || lines[j][0] != '\t') continue;
            string path = normalPath(p->path);
            if (!sources.isOwn(path) && (contains(path, "\\src\\runtime\\") || contains(path, "\\src\\testing\\"))) continue;
            if (path.starts_with("runtime\\") || path.starts_with("testing\\")) continue;   // with -trimpath
            // A test may panic with an error that the project returned, so its source decides.
            if (!path.ends_with("_test.go")) decide(e, Origin::Project, *p);
            else if (!originFromReport(e, lines[j], sources, {".go"}, {})) decide(e, Origin::Test, *p);
            break;
        }
        return e;
    }
    return {};
}

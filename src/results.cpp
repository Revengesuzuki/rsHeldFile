#include "results.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

#include "text.hpp"

using std::string;
using std::string_view;

const TestResult* Results::find(string_view name) const {
    if (known != tests.size()) {
        places.clear();
        for (size_t i = 0; i < tests.size(); i++) places.emplace(tests[i].name, i);
        known = tests.size();
    }
    auto it = places.find(string(name));
    if (it != places.end() && tests[it->second].name == name) return &tests[it->second];
    if (tests.size() < 64)   // cheap, and right even if somebody changed a name
        for (const TestResult& t : tests)
            if (t.name == name) return &t;
    return nullptr;
}

size_t parametersAt(string_view test) {
    const size_t file = test.find(".py::"), at = test.find('[', file == string_view::npos ? 0 : file);
    if (at == string_view::npos || at == 0) return test.size();
    const unsigned char before = test[at - 1];   // a name may have letters outside of ASCII
    return isalnum(before) || before == '_' || before > 127 ? at : test.size();
}

namespace {

int rank(Status s) { return s == Status::Fail ? 3 : s == Status::Pass ? 2 : s == Status::Skip ? 1 : 0; }

// Collects tests in the order they first appear.
class Builder {
public:
    TestResult& at(const string& name) {
        auto [it, fresh] = index.emplace(name, out.tests.size());
        if (fresh) {
            if (out.tests.size() == 1'000'000) throw std::runtime_error("more than a million tests in one run");
            out.tests.push_back({name, Status::Started, {}});
        }
        return out.tests[it->second];
    }
    void set(const string& name, Status s) {
        TestResult& t = at(name);
        if (rank(s) > rank(t.status)) t.status = s;   // a failed teardown beats an earlier pass
    }
    // For formats where two tests may share a name.
    string unique(string name) {
        int n = ++uses[name];
        return n == 1 ? name : name + " #" + std::to_string(n);
    }
    Results out;

private:
    std::unordered_map<string, size_t> index;
    std::unordered_map<string, int> uses;
};

void addLine(string& detail, string_view line) {
    detail += line;
    detail += '\n';
}

// "--- FAIL: TestName (0.00s)", possibly after other text on the same line
bool goResult(string_view line, Status& s, string& name) {
    static const std::pair<string_view, Status> marks[] = {
        {"--- PASS: ", Status::Pass}, {"--- FAIL: ", Status::Fail}, {"--- SKIP: ", Status::Skip}};
    for (auto [mark, status] : marks) {
        size_t at = line.find(mark);
        if (at == string_view::npos) continue;
        string_view rest = line.substr(at + mark.size());
        size_t end = rest.find(" (");
        if (end == string_view::npos || !rest.ends_with("s)")) continue;
        s = status;
        name = rest.substr(0, end);
        return true;
    }
    return false;
}

bool goStart(string_view line, string& name) {
    for (string_view mark : {"=== RUN ", "=== CONT ", "=== NAME ", "=== PAUSE "})
        if (line.starts_with(mark)) {
            name = trim(line.substr(mark.size()));
            return true;
        }
    return false;
}

// "ok  \tpkg\t0.01s" or "FAIL\tpkg\t0.01s"
bool goPackage(string_view line, string& pkg) {
    if (!line.starts_with("ok  \t") && !line.starts_with("FAIL\t")) return false;
    string_view rest = line.substr(line.find('\t') + 1);
    pkg = rest.substr(0, rest.find_first_of("\t "));
    return !pkg.empty();
}

void addUtf8(string& out, unsigned c) {
    const int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out += (char)(more == 0 ? c : (more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | c >> 6 * more);
    for (int i = more; i-- > 0;) out += (char)(0x80 | (c >> 6 * i & 63));
}

string jsonField(string_view line, string_view key) {
    string mark = "\"" + string(key) + "\":\"";
    size_t at = line.find(mark);
    if (at == string_view::npos) return {};
    string out;
    for (size_t i = at + mark.size(); i < line.size() && line[i] != '"'; i++) {
        if (line[i] != '\\') { out += line[i]; continue; }
        if (++i >= line.size()) break;
        switch (line[i]) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'u': {
            unsigned c = i + 4 < line.size() ? (unsigned)strtoul(string(line.substr(i + 1, 4)).c_str(), nullptr, 16) : 0;
            addUtf8(out, c);
            i += 4;
            break;
        }
        default: out += line[i];
        }
    }
    return out;
}

}   // namespace

Results readGo(string_view output) {
    // Package names come after the tests they belong to, so tests wait in "block" until then.
    Builder all, block;
    string current;
    auto flush = [&](const string& pkg) {
        for (TestResult& t : block.out.tests) {
            TestResult& to = all.at(all.unique(pkg.empty() ? t.name : pkg + " " + t.name));
            to.status = t.status;
            to.detail = std::move(t.detail);
        }
        block = Builder();
        current.clear();
    };
    for (const string& line : splitLines(output)) {
        Status s;
        string name;
        if (goStart(line, name)) {
            current = name;
            block.at(name);
        } else if (goResult(line, s, name)) {
            if (!current.empty()) addLine(block.at(current).detail, line);
            current = name;
            block.set(name, s);
        } else if (goPackage(line, name)) {
            if (contains(line, "(cached)")) all.out.cached = true;
            flush(name);
        } else if (!current.empty()) {
            addLine(block.at(current).detail, line);
        }
    }
    flush("");
    all.out.format = "go";
    return all.out;
}

Results readGoJson(string_view output) {
    Builder b;
    for (const string& line : splitLines(output)) {
        if (!line.starts_with("{") || !contains(line, "\"Action\":\"")) continue;
        string test = jsonField(line, "Test"), action = jsonField(line, "Action"), text = jsonField(line, "Output");
        if (contains(text, "\t(cached)")) b.out.cached = true;
        if (test.empty()) continue;
        string name = jsonField(line, "Package") + " " + test;
        if (action == "output") b.at(name).detail += text;
        else if (action == "pass") b.set(name, Status::Pass);
        else if (action == "fail") b.set(name, Status::Fail);
        else if (action == "skip") b.set(name, Status::Skip);
        else b.at(name);
    }
    b.out.format = "go";
    return b.out;
}

Results readPytest(string_view output) {
    static const std::pair<string_view, Status> words[] = {
        {"PASSED", Status::Pass}, {"FAILED", Status::Fail}, {"ERROR", Status::Fail}, {"SKIPPED", Status::Skip}, {"XFAIL", Status::Skip}, {"XPASS", Status::Pass}};
    Builder b;
    std::vector<std::pair<string, string>> sections;   // heading and text of each failure
    std::vector<size_t> collecting;                    // those of files that could not be imported
    std::vector<string> subtests;                      // lines of the summary about failed ones
    bool inSection = false;
    for (const string& line : splitLines(output)) {
        // "____ TestX.test_y ____", with a single underscore on each side when the name is long
        if (size_t from = line.find_first_not_of("_ "); from != string::npos && line.starts_with("_") && line.ends_with("_") && line[from - 1] == ' ') {
            string head = line.substr(from, line.find_last_of(' ') - from);
            for (string_view p : {"ERROR at setup of ", "ERROR at teardown of ", "ERROR at call of "})
                if (head.starts_with(p)) head.erase(0, p.size());
            if (head.starts_with("ERROR collecting ")) collecting.push_back(sections.size());
            sections.emplace_back(head, "");
            inSection = true;
            continue;
        }
        if (line.starts_with("====") && line.ends_with("====")) inSection = false;
        if (inSection) {
            addLine(sections.back().second, line);
            continue;
        }
        // "ERROR tests/a.py - ...": a file that could not be imported stands for its tests
        if (line.starts_with("ERROR ") && !contains(line, "::"))
            for (size_t n : collecting)
                if (const string file = sections[n].first.substr(17); line.compare(6, file.size(), file) == 0) {
                    TestResult& t = b.at(file);
                    t.status = Status::Fail;
                    t.detail = sections[n].second;
                }
        // "path::name SUBFAILED[text] (i=1) [ 10%]", and "path::name [text] (i=1) SUBFAIL [ 10%]" from the plugin.
        // In the summary the text stands in front of the name.
        if (const size_t at = line.starts_with("SUBFAILED") ? 0 : line.find(" SUBFAIL"); at != string::npos) {
            if (at == 0 || line.find("::", at) != string::npos) subtests.push_back(line);
            if (at == 0) continue;
            string id = line.substr(0, at);
            if (line.compare(at, 10, " SUBFAILED") != 0) id.resize(std::min(id.size(), std::min(id.find(" [", id.find("::")), id.find(" (", id.find("::")))));
            if (contains(id, "::") && id.find_first_of("[(") != 0) b.set(id, Status::Fail);
            continue;
        }
        for (auto [word, status] : words) {
            string id;
            if (line.starts_with(string(word) + " ")) {   // summary: "FAILED path::name - message"
                id = line.substr(word.size() + 1);
                size_t cut = id.find(" - ");
                if (id.find('[') < cut) {   // a parameter may contain " - " itself
                    size_t end = id.find("] - ");
                    if (end != string::npos) cut = end + 1;
                    else if (id.ends_with("]")) cut = string::npos;
                }
                if (cut != string::npos) id.resize(cut);
            } else if (size_t at = line.find(" " + string(word)); at != string::npos && line.find("::") < at) {   // -v: "path::name PASSED [ 10%]"
                id = line.substr(0, at);
            }
            if (!contains(id, "::")) continue;
            b.set(string(trim(id)), status);
            break;
        }
    }
    for (const string& line : subtests)   // the text may have anything in it, so look for a name that is known
        for (size_t at = line.find(' '); at < 2000; at = line.find(' ', at + 1)) {   // not on and on in a line of megabytes
            const string rest = line.substr(at + 1, 4000);
            size_t end = rest.find(" - ");
            while (end != string::npos && !b.out.find(rest.substr(0, end))) end = rest.find(" - ", end + 1);
            if (const TestResult* t = b.out.find(rest.substr(0, end))) { b.set(string(t->name), Status::Fail); break; }
        }
    std::unordered_map<string, std::vector<size_t>> byHead;
    for (size_t n = 0; n < sections.size(); n++) {
        const string& head = sections[n].first;
        byHead[head].push_back(n);
        for (size_t at = head.find(' '); at < 2000; at = head.find(' ', at + 1))   // "test_x [text] (i=1)", a subtest
            if (at + 1 < head.size() && (head[at + 1] == '[' || head[at + 1] == '(')) byHead[head.substr(0, at)].push_back(n);
    }
    for (TestResult& t : b.out.tests) {
        size_t cut = t.name.find("::");
        if (cut == string::npos) continue;
        string file = baseName(t.name.substr(0, cut)), key = t.name.substr(cut + 2);
        for (size_t p; (p = key.find("::")) < parametersAt(key);) key.replace(p, 2, ".");   // the heading has the parameters as they are
        if (auto it = byHead.find(key); it != byHead.end())
            for (size_t n : it->second)
                if (contains(sections[n].second, file)) t.detail += sections[n].second;
    }
    b.out.format = "pytest";
    return b.out;
}

Results readTap(string_view output) {
    Builder b;
    std::vector<string> path;   // enclosing subtests, one per four spaces of indent
    string current, before;     // "before" has what Mocha tests print, which comes ahead of their result
    size_t indent = 0;          // of the last result
    for (const string& line : splitLines(output)) {
        size_t depth = indentOf(line) / 4;
        string_view rest = trim(line);
        if (rest.starts_with("# Subtest: ")) {
            if (path.size() > depth) path.resize(depth);
            path.resize(depth + 1);
            path[depth] = rest.substr(11);
            current.clear();
            continue;
        }
        bool bad = rest.starts_with("not ok ");
        if ((bad || rest.starts_with("ok ")) && indentOf(line) % 4 == 0) {
            rest.remove_prefix(bad ? 7 : 3);
            size_t digits = rest.find_first_not_of("0123456789");
            if (digits == 0 || digits == string_view::npos) continue;
            rest = trim(rest.substr(digits));
            if (rest.starts_with("- ")) rest.remove_prefix(2);
            Status s = bad ? Status::Fail : Status::Pass;
            if (size_t at = rest.rfind(" # "); at != string_view::npos) {
                string word = lower(rest.substr(at + 3, 4));
                if (word == "skip" || word == "todo") s = Status::Skip;
                if (s == Status::Skip || word == "time" || word == "dura") rest = rest.substr(0, at);
            }
            string name;
            for (size_t i = 0; i < depth && i < path.size(); i++) name += path[i] + " > ";
            current = b.unique(name + string(trim(rest)));
            b.set(current, s);
            b.at(current).detail += before;
            before.clear();
            indent = indentOf(line);
        } else if (!current.empty() && indentOf(line) > indent) {
            addLine(b.at(current).detail, line);
        } else if (!rest.starts_with("#")) {
            // Node prints output as comments. They may belong to the test before or after them.
            addLine(before, line);
        }
    }
    b.out.format = "tap";
    return b.out;
}

// Several test programs run one after the other, and a test may start another one. The names in a
// block belong to the program that prints it.
Results readCargo(string_view output) {
    auto starts = [](string_view s) {   // "running 3 tests"
        if (!s.starts_with("running ")) return false;
        size_t end = s.find_first_not_of("0123456789", 8);
        return end != string_view::npos && end > 8 && (s.substr(end) == " test" || s.substr(end) == " tests");
    };
    struct Program {
        std::map<string, string> names;   // as printed, and in the results
        std::set<string> failed;
        bool list = false;                // inside the last "failures:"
        string block;                     // the test whose output is being read
        size_t outer = string::npos;      // the nearest program around this one that has a block
    };
    Builder b;
    if (auto lines = splitLines(output); std::none_of(lines.begin(), lines.end(), [&](const string& l) { return starts(trim(l)) || starts(string_view(l).substr(l.rfind(" ... ") == string::npos ? 0 : l.rfind(" ... ") + 5)); })) return b.out;
    std::vector<Program> open(1);
    for (const string& line : splitLines(output)) {
        string_view text = trim(line), rest = line;
        size_t at = line.rfind(" ... ");
        if (line.starts_with("test ") && !line.starts_with("test result:") && at != string::npos) {
            rest = rest.substr(at + 5);
            Status s = rest.starts_with("ok") ? Status::Pass : rest.starts_with("FAILED") ? Status::Fail : rest.starts_with("ignored") ? Status::Skip : Status::Started;
            string name = line.substr(5, at - 5), listed = name;
            for (string_view tail : {" - should panic", " - compile", " - compile fail"})   // left out in the lists
                if (listed.ends_with(tail)) listed.resize(listed.size() - tail.size());
            b.set(open.back().names[listed] = b.unique(name), s);
        }
        if ((line.starts_with("     Running ") && line.ends_with(")")) || line.starts_with("   Doc-tests ")) {
            open.assign(1, {});
        } else if (starts(rest)) {
            const size_t outer = open.back().block.empty() ? open.back().outer : open.size() - 1;
            open.emplace_back().outer = outer;
        } else if (line.starts_with("---- ") && line.ends_with(" ----")) {
            string name = line.substr(5, line.size() - 10);
            for (string_view tail : {" stdout", " stderr"})
                if (name.ends_with(tail)) name.resize(name.size() - tail.size());
            open.back().block = open.back().names[name];
        } else if (line == "failures:") {
            open.back().list = true;
            open.back().block.clear();
        } else if (line.starts_with("test result:")) {
            // What a test prints can stand between its name and its result
            for (auto& [name, own] : open.back().names)
                if (!own.empty() && b.at(own).status == Status::Started) b.set(own, open.back().failed.contains(name) ? Status::Fail : Status::Pass);
            open.pop_back();
            if (open.empty()) open.emplace_back();
        } else if (const size_t reader = open.back().block.empty() ? open.back().outer : open.size() - 1; reader != string::npos) {
            addLine(b.at(open[reader].block).detail, line);
        } else if (open.back().list) {
            open.back().failed.emplace(text);
        }
    }
    b.out.format = "cargo";
    return b.out;
}

namespace {

// "test_save (pkg.mod.Case.test_save)", or "(pkg.mod.Case)" before Python 3.11. A subtest adds
// "[message] (i=1)", and " ... " ends it.
bool unittestName(string_view text, string& name, string& own) {
    size_t open = text.find(" ("), close = text.find(')');
    if (open == string_view::npos || close == string_view::npos || open == 0 || close < open) return false;
    string_view word = text.substr(0, open), id = text.substr(open + 2, close - open - 2);
    if (contains(word, " ") || id.empty() || (!contains(id, ".") && !word.ends_with("Module")) || id.find_first_of(" /\\'\"(") != string_view::npos) return false;
    bool whole = id.size() > word.size() && id.ends_with(word) && id[id.size() - word.size() - 1] == '.';
    if (!whole && !word.starts_with("test") && word != "setUpClass" && word != "tearDownClass" && word != "setUpModule" && word != "tearDownModule" && word != "runTest") return false;
    name = whole ? string(id) : string(id) + "." + string(word);
    own = word;
    return true;
}

}   // namespace

// python -m unittest -v
Results readUnittest(string_view output) {
    Builder b;
    std::set<string> failed;
    string current, section;   // the test that runs, the test whose failure is being read
    bool list = false, heading = false, over = false;
    auto result = [&](string_view word) {
        Status s = word == "ok" ? Status::Pass : word == "ERROR" || word == "FAIL" || word == "unexpected success" ? Status::Fail : word == "expected failure" || word.starts_with("skipped ") ? Status::Skip : Status::Started;
        if (s != Status::Started) b.set(current, s);
        return s != Status::Started;
    };
    for (const string& line : splitLines(output)) {
        string_view text = trim(line);
        string name, own;
        if (line.starts_with("==========")) {
            list = heading = true;
            section.clear();
        } else if (heading) {
            heading = false;
            size_t colon = text.find(": ");
            if (colon == string_view::npos || !unittestName(text.substr(colon + 2), name, own)) continue;
            b.set(section = name, Status::Fail);
            b.at(name).own = own;
            failed.insert(name);
        } else if (line.starts_with("Ran ") && contains(line, " test") && contains(line, " in ")) {
            over = true;
            section.clear();
        } else if (over) {
            continue;
        } else if (list) {
            if (!section.empty() && !line.starts_with("----------")) addLine(b.at(section).detail, line);
        } else if (unittestName(text, name, own)) {
            b.at(current = name).own = own;
            size_t at = text.find(" ... ", text.find(')'));
            if (at != string_view::npos && result(text.substr(at + 5))) current.clear();
        } else if (!current.empty()) {
            size_t at = text.rfind(" ... ");   // after the first line of the test's description
            if (result(at == string_view::npos ? text : text.substr(at + 5))) current.clear();
            else addLine(b.at(current).detail, line);
        }
    }
    // Every failure is listed at the end, so what else a test printed does not matter then.
    if (over)
        for (TestResult& t : b.out.tests)
            if (!failed.contains(t.name) && t.status != Status::Skip) t.status = Status::Pass;
    b.out.format = "unittest";
    return b.out;
}

namespace {

string xmlText(string_view s) {
    static const std::pair<string_view, char> names[] = {{"lt;", '<'}, {"gt;", '>'}, {"amp;", '&'}, {"quot;", '"'}, {"apos;", '\''}};
    string out;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '&') {
            bool found = false;
            for (auto [name, c] : names)
                if (s.substr(i + 1).starts_with(name)) {
                    out += c;
                    i += name.size();
                    found = true;
                    break;
                }
            if (found) continue;
            // "&#xA;" and "&#34;", a character by its number
            const string_view number = s.substr(i + 1, 10);
            const size_t end = number.find(';');
            const bool hex = number.starts_with("#x");
            const string_view digits = end == string_view::npos || !number.starts_with("#") ? string_view() : number.substr(hex ? 2 : 1, end - (hex ? 2 : 1));
            if (!digits.empty() && digits.find_first_not_of(hex ? "0123456789abcdefABCDEF" : "0123456789") == string_view::npos)
                if (const unsigned long c = strtoul(string(digits).c_str(), nullptr, hex ? 16 : 10); c > 0 && c < 0x110000) {
                    addUtf8(out, (unsigned)c);
                    i += end + 1;
                    continue;
                }
        }
        out += s[i];
    }
    return out;
}

// The value of an attribute. The text of another one, such as a test's title, may have " name=" in it.
string xmlAttribute(string_view tag, string_view name) {
    const char* blank = " \t\r\n";
    for (size_t at = tag.find_first_of(blank); at != string_view::npos && (at = tag.find_first_not_of(blank, at)) != string_view::npos;) {
        const size_t eq = tag.find('=', at), quote = eq == string_view::npos ? eq : tag.find_first_of("\"'", eq), end = quote == string_view::npos ? quote : tag.find(tag[quote], quote + 1);
        if (end == string_view::npos) return {};
        if (trim(tag.substr(at, eq - at)) == name) return xmlText(tag.substr(quote + 1, end - quote - 1));
        at = end + 1;
    }
    return {};
}

}   // namespace

static Results readXml(string_view xml) {
    Builder b;
    string current, printed;   // the test, and what stands in its <system-out> and <system-err>
    bool inPrinted = false, explained = false;   // explained: there was text in <failure>
    auto text = [&](const string& s) {
        if (current.empty()) return;
        (inPrinted ? printed : b.at(current).detail) += s;
        explained = explained || (!inPrinted && !trim(s).empty());
    };
    // The printed text goes last, wherever the file has it. The line above it is the one pytest
    // prints there. It is left out if the runner says nothing else about the failure.
    auto finish = [&] {
        if (!current.empty() && !trim(printed).empty()) {
            string& detail = b.at(current).detail;
            if (!detail.empty() && detail.back() != '\n') detail += '\n';
            if (explained) addLine(detail, "---- Captured stdout and stderr ----");
            detail += printed;
        }
        current.clear();
        printed.clear();
        inPrinted = explained = false;
    };
    size_t i = 0;
    while (i < xml.size()) {
        size_t open = xml.find('<', i);
        if (open != i) text(xmlText(xml.substr(i, open == string_view::npos ? open : open - i)));
        if (open == string_view::npos) break;
        if (xml.substr(open).starts_with("<![CDATA[")) {
            size_t end = xml.find("]]>", open);
            if (end == string_view::npos) break;
            text(string(xml.substr(open + 9, end - open - 9)));
            i = end + 3;
            continue;
        }
        if (xml.substr(open).starts_with("<!--")) {
            size_t end = xml.find("-->", open);
            if (end == string_view::npos) break;
            i = end + 3;
            continue;
        }
        // '>' may stand inside a quoted attribute
        size_t end = open + 1;
        for (char quote = 0; end < xml.size() && (quote || xml[end] != '>'); end++) {
            if (quote) { if (xml[end] == quote) quote = 0; }
            else if (xml[end] == '"' || xml[end] == '\'') quote = xml[end];
        }
        if (end >= xml.size()) break;
        string_view tag = xml.substr(open + 1, end - open - 1);
        bool closed = tag.ends_with("/");
        string_view word = tag.substr(0, tag.find_first_of(" \t\r\n/", 1));
        if (word == "testcase") {
            finish();
            string cls = xmlAttribute(tag, "classname"), name(trim(xmlAttribute(tag, "name")));
            current = b.unique(cls.empty() || trim(cls) == name ? name : cls + "." + name);
            b.at(current).own = name;
            b.set(current, xmlAttribute(tag, "status") == "notrun" ? Status::Skip : Status::Pass);
            if (closed) current.clear();
        } else if (word == "/testcase") {
            finish();
        } else if (word == "system-out" || word == "system-err") {
            inPrinted = !closed;
        } else if (word == "/system-out" || word == "/system-err") {
            inPrinted = false;
            if (!printed.empty() && printed.back() != '\n') printed += '\n';
        } else if (!current.empty() && (word == "failure" || word == "error" || word == "skipped")) {
            TestResult& t = b.at(current);
            t.status = word == "skipped" ? Status::Skip : Status::Fail;
            addLine(t.detail, xmlAttribute(tag, "message"));
        }
        i = end + 1;
    }
    finish();
    b.out.format = "junit";
    return b.out;
}

// The error stands near the start or the end of what a test printed. Without a limit, a test that
// prints megabytes would keep the comparison busy for hours.
static Results shortened(Results r) {
    const size_t half = 128 << 10;
    for (TestResult& t : r.tests) {
        if (t.detail.size() <= 2 * half + 100) continue;
        size_t from = half, to = t.detail.size() - half;
        while (from > half - 4 && ((unsigned char)t.detail[from] & 0xC0) == 0x80) from--;   // keep UTF-8 whole
        while (to < t.detail.size() - half + 4 && ((unsigned char)t.detail[to] & 0xC0) == 0x80) to++;
        t.detail.replace(from, to - from, "\n(cut)\n");
    }
    return r;
}

static Results readAll(string_view format, string_view output, unsigned exitCode) {
    using Reader = Results (*)(string_view);
    static const std::pair<string_view, Reader> readers[] = {
        {"go", readGoJson}, {"go", readGo}, {"cargo", readCargo}, {"pytest", readPytest}, {"unittest", readUnittest}, {"tap", readTap}};
    for (auto [name, read] : readers)
        if (format == "auto" || format == name)
            if (Results r = read(output); !r.tests.empty()) {
                if (format == "auto" && r.format == "pytest")   // one may have started the other
                    if (Results other = readUnittest(output); other.tests.size() > r.tests.size()) return other;
                return r;
            }
    Results r;
    if (format != "auto" && format != "command") {
        r.format = format;
        return r;
    }
    r.format = "command";
    r.tests.push_back({"(whole command)", exitCode ? Status::Fail : Status::Pass, string(output)});
    return r;
}

Results readOutput(string_view format, string_view output, unsigned exitCode) { return shortened(readAll(format, output, exitCode)); }

Results readJunit(string_view xml) { return shortened(readXml(xml)); }

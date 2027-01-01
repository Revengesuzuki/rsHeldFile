#include "report.hpp"

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <set>

#include "text.hpp"

using std::string;

namespace {

string format(const char* f, ...) {
    char buf[1024];
    va_list args;
    va_start(args, f);
    vsnprintf(buf, sizeof buf, f, args);
    va_end(args);
    return buf;
}

string cut(const string& s, size_t max) {
    if (s.size() <= max) return s;
    size_t end = max;
    while (end > 0 && ((unsigned char)s[end] & 0xC0) == 0x80) end--;   // keep UTF-8 whole
    return s.substr(0, end) + "...";
}

string plural(size_t n, const char* word) { return std::to_string(n) + " " + word + (n == 1 ? "" : "s"); }

void replaceAll(string& s, const string& from, const string& to, bool skipNumber) {
    for (size_t at = 0; !from.empty() && (at = s.find(from, at)) != string::npos; at += to.size()) {
        size_t end = at + from.size();
        while (skipNumber && end < s.size() && isdigit((unsigned char)s[end])) end++;
        s.replace(at, end - at, to);
    }
}

// Each run has its own numbered temp folder, long gone by the time anyone reads this.
string shorten(string s, const Setup& setup) {
    for (bool doubled : {true, false}) {   // Python and JSON print backslashes twice
        string slash = doubled ? "\\\\" : "\\", work = setup.workFolder, project = setup.projectFolder;
        if (doubled) {
            for (string* p : {&work, &project})
                for (size_t at = 0; (at = p->find('\\', at)) != string::npos; at += 2) p->insert(at, 1, '\\');
        }
        if (!work.empty()) replaceAll(s, work + slash, "%TEMP%", true);
        if (!project.empty()) replaceAll(s, project + slash, "." + slash, false);
    }
    string forward = setup.projectFolder;   // file:///C:/... in Node stacks
    for (char& c : forward)
        if (c == '\\') c = '/';
    if (!forward.empty()) replaceAll(s, forward + "/", "./", false);
    return s;
}

// The runner ran tests and did not say which. What would it have to be told?
string moreNames(const Run& run) {
    if (run.results.format != "command" && std::any_of(run.results.tests.begin(), run.results.tests.end(), [](const TestResult& t) { return t.status == Status::Pass; })) return {};
    for (const string& line : splitLines(run.output)) {
        const string l(trim(line));
        const size_t seconds = l.find(" in ");
        if (contains(l, " passed") && seconds != string::npos && l.find('s', seconds) != string::npos && l.find_first_not_of("= ") != string::npos && isdigit((unsigned char)l[l.find_first_not_of("= ")]))
            return "pytest did not name the tests that passed. Run it with -rA. (-v is not enough if the project's settings have -q.)\n";
        if (l.starts_with("ok  \t")) return "go test did not name the tests. Run it with -v or -json.\n";
        if (l.starts_with("Ran ") && contains(l, " test") && seconds != string::npos) return "unittest did not name the tests. Run it with -v.\n";
        if (l.starts_with("Tests:") && contains(l, " total")) return "Jest did not write JUnit XML. Run it with --reporters=jest-junit, and give the tool --junit junit.xml.\n";
        if (l.starts_with("Test Files ") && contains(l, "(")) return "Vitest did not write JUnit XML. Run it with --reporter=junit --outputFile=results.xml, and give the tool --junit results.xml.\n";
    }
    return {};
}

void list(string& out, const Setup& s, const std::vector<Change>& items, const string& title, const string& note) {
    if (items.empty()) return;
    out += "\n" + title + " (" + std::to_string(items.size()) + ")\n";
    if (!note.empty()) out += "  " + note + "\n";
    size_t max = s.showAll ? items.size() : std::min<size_t>(items.size(), 20);
    for (size_t i = 0; i < max; i++) {
        const Change& c = items[i];
        string name = c.test;
        std::replace(name.begin(), name.end(), '\n', ' ');
        out += "\n  " + name + "\n";
        if (!c.times.empty()) out += "    failed in  " + c.times + " runs\n";
        if (!c.evidence) {
            if (!c.moved.empty()) {
                out += "    a rename did not happen, " + c.holder + " holder\n";
                out += "    held file  " + shorten(c.clue, s) + "\n";
                out += "    expected   " + shorten(c.moved, s) + "\n";
                if (c.alone) out += "    seen when  the test ran by itself\n";
            } else if (c.left) {
                out += "    a delete did not happen, " + c.holder + " holder\n";
                out += "    held file  " + shorten(c.clue, s) + "\n";
                if (c.alone) out += "    seen when  the test ran by itself\n";
            } else {
                out += "    holder     " + c.holder + "\n";
                if (!c.clue.empty()) out += "    look at    " + shorten(c.clue, s) + ", which was held; the output names it or its folder\n";
            }
            if (!c.hint.empty()) out += "    output     " + cut(shorten(c.hint, s), 300) + "\n";
            else if (title != "Did not finish") out += "    output     none for this test\n";
            continue;
        }
        out += "    " + c.evidence.operation + " failed with error " + c.evidence.code + ", " + c.holder + " holder\n";
        out += "    held file  " + (c.evidence.heldPath.empty() ? "not named in the output" : shorten(c.evidence.heldPath, s)) + "\n";
        if (c.alone) out += "    seen when  the test ran by itself\n";
        out += "    output     " + cut(shorten(c.evidence.line, s), 300) + "\n";
        if (!c.evidence.where.empty()) out += "    seen at    " + shorten(c.evidence.where, s) + "\n";
    }
    if (max < items.size()) out += "\n  and " + std::to_string(items.size() - max) + " more, shown with --all\n";
}

string lastLines(const Run& r, const string& name) {
    std::vector<string> lines = splitLines(r.output);
    while (!lines.empty() && trim(lines.back()).empty()) lines.pop_back();
    if (lines.empty()) return name + " (exit code " + std::to_string(r.exitCode) + ") printed nothing.\n";
    string out = name + " (exit code " + std::to_string(r.exitCode) + ") ended with:\n";
    for (size_t i = lines.size() > 12 ? lines.size() - 12 : 0; i < lines.size(); i++) out += "    " + cut(lines[i], 200) + "\n";
    return out;
}

}   // namespace

string runTable(const std::vector<Run>& runs) {
    string out = "  run            passed  failed    held  missed  let through  catch delay (median, 95%)     time\n";
    int plain = 0;
    std::vector<std::pair<string, int>> seen;
    for (const Run& r : runs) {
        int pass = 0, fail = 0;
        for (const TestResult& t : r.results.tests) {
            pass += t.status == Status::Pass;
            fail += t.status == Status::Fail;
        }
        string name;
        if (r.holder.empty()) {
            name = "plain " + std::to_string(++plain);
        } else {
            auto it = std::find_if(seen.begin(), seen.end(), [&](auto& p) { return p.first == r.holder; });
            if (it == seen.end()) it = seen.insert(seen.end(), {r.holder, 0});
            name = r.holder + " " + std::to_string(++it->second);
        }
        out += format("  %-13s %7d %7d ", name.c_str(), pass, fail);
        if (r.holder.empty()) out += format("%7s %7s %12s  %25s", "-", "-", "-", "-");
        else out += format("%7d %7d %12d  %11.1f ms, %7.1f ms", r.held, r.missed, r.letThrough, r.delayMedian, r.delayHigh);
        out += format("  %6.1f s%s\n", r.seconds, r.timedOut ? "  timed out" : "");
    }
    return out;
}

// Names and output come from the tests. Control characters could move the cursor or hide lines, and
// GitHub Actions carries out lines that start with "::" after blanks, or that have "##[" in them.
static string printable(string s) {
    for (size_t i = 0; i < s.size(); i++) {
        const unsigned char c = s[i];
        if ((c < 32 && c != '\n' && c != '\t') || c == 127) s[i] = '?';
        else if (c == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] < 0xA0) s[i] = s[i + 1] = '?';
    }
    string out;
    bool start = true;   // only blanks so far, and letters outside of ASCII, some of which are blanks too
    for (size_t i = 0; i < s.size(); i++) {
        out += s[i];
        if ((start && s.compare(i, 2, "::") == 0) || (i > 0 && s.compare(i - 1, 3, "##[") == 0)) out += ' ';
        start = s[i] == '\n' || (start && (s[i] == ' ' || s[i] == '\t' || (unsigned char)s[i] > 127));
    }
    return out;
}

string printableLine(string s) {
    s = trim(s);
    std::erase(s, '\r');
    std::replace(s.begin(), s.end(), '\n', ' ');
    return printable(s);
}

string report(const Setup& s, const std::vector<Run>& runs, const Verdict& v) {
    string out = "\nrsheldfile " + s.version + ", " + s.windows + "\n";
    out += "project on " + s.projectDrive + ", temp folder on " + s.tempDrive + ", files held for " + std::to_string(s.holdMs) + " ms\n\n";
    out += runTable(runs);

    int lost = 0;
    bool cached = false;
    for (const Run& r : runs) {
        lost += r.lostEvents;
        cached = cached || r.results.cached;
    }
    if (!runs.empty()) out += "\nResults read as: " + runs[0].results.format + "\n";
    for (size_t i = 0; i < s.skip.size(); i++) {
        int least = -1, most = -1;
        for (const Run& r : runs) {
            if (r.holder.empty() || i >= r.skipped.size()) continue;
            least = least < 0 ? r.skipped[i] : std::min(least, r.skipped[i]);
            most = std::max(most, r.skipped[i]);
        }
        if (most < 0) continue;   // there was no held run
        out += "--skip " + s.skip[i];
        if (most == 0) out += " matched no new file.\n";
        else if (least == most) out += " left out " + plural(most, "file") + " in every held run.\n";
        else out += " left out " + std::to_string(least) + " to " + plural(most, "file") + " per held run.\n";
    }
    if (lost) out += "Windows dropped file notices " + plural(lost, "time") + ", so some files were not held.\n";
    if (cached) out += "go test answered from its cache in at least one run. Add -count=1 to the command.\n";

    list(out, s, v.findings, "FAILS ONLY WHILE A FILE IS HELD", "");
    list(out, s, v.testOwn, "The test's own setup or cleanup failed", "Not counted. The project's code was not shown to fail here.");
    list(out, s, v.unclear, "Changed, cause not shown", "Failed in every held run and in no plain run, but the output does not name a held file or whose code failed.");
    if (!v.blocked.empty()) {
        out += "\nRenames that did not happen while a file was held (" + std::to_string(v.blocked.size()) + ")\n  They work in the plain runs. The output does not show which test they belong to.\n";
        const string& reader = runs[0].results.format;
        if (reader == "tap" || reader == "cargo" || reader == "unittest" || reader == "junit")
            out += string("  ") + (reader == "tap" ? "TAP" : reader == "cargo" ? "Cargo" : reader == "unittest" ? "unittest" : "JUnit XML") + " does not say which folder a test uses. If the error message of a test contains the path of\n  its temp folder, the next report can tie the rename to it.\n";
        out += "\n";
        for (size_t i = 0; i < v.blocked.size() && (s.showAll || i < 10); i++) out += "  " + shorten(v.blocked[i], s) + "\n";
    }
    if (!v.stayed.empty()) {
        out += "\nTemp files that stayed while they were held (" + std::to_string(v.stayed.size()) + ")\n  The plain runs always delete or rename files of this kind. The output does not show which test they belong to.\n\n";
        for (size_t i = 0; i < v.stayed.size() && (s.showAll || i < 10); i++) out += "  " + shorten(v.stayed[i], s) + "\n";
    }
    list(out, s, v.unsteady, "Failed in some held runs only",
         "Passed in the others with the same holder, so they are not counted. Where a held file and an error are shown,\n  that file made it fail, and timing decides how often it happens.");
    list(out, s, v.unfinished, "Did not finish", "Passed without a holder and gave no result with one. Not tested.");
    if (!v.unfinished.empty())
        for (const Run& r : runs)
            if (r.holder == v.unfinished[0].holder) {
                out += "\n" + lastLines(r, "The first run with the " + r.holder + " holder");
                break;
            }
    list(out, s, v.stillFailing, "Still fails without a holder", "Something an earlier run left behind may be the cause. Not counted.");

    std::set<string> now;   // the same test may be listed for both holders, or be a finding with one of them
    for (const Change& c : v.unsteady) now.insert(c.test);
    for (const Change& c : v.findings) now.erase(c.test);
    auto sometimes = [&](const char* more) {
        if (!now.empty()) out += std::to_string(now.size()) + " " + more + "failed in some held runs and passed in others.\n";
    };

    out += "\n";
    for (const string& h : v.notTested) out += "NOT TESTED with the " + h + " holder: no file was held.\n";
    for (const string& h : v.gaveNothing) out += "NOT TESTED with the " + h + " holder: a run gave no test results.\n";
    if (!v.gaveNothing.empty()) {
        if (!v.behind.empty()) out += "The plain runs delete these files in the project, and a run with a holder left them there. They may have stopped the runner.\nDelete them before the next run:\n";
        for (size_t i = 0; i < v.behind.size() && (s.showAll || i < 10); i++) out += "    " + shorten(v.behind[i], s) + "\n";
        if (!s.showAll && v.behind.size() > 10) out += "    and " + std::to_string(v.behind.size() - 10) + " more\n";
        for (const Run& r : runs)
            if (r.holder == v.gaveNothing[0] && r.held == 0) {
                out += lastLines(r, "The run");
                break;
            }
    }
    if (v.stable == 0) {
        out += "NOT TESTED: no test passed in every plain run.\n";
        if (!runs.empty()) out += moreNames(runs[0]) + lastLines(runs[0], "The first plain run");
    } else if (!v.findings.empty()) {
        std::set<string> tests;   // one test may be listed for both holders
        for (const Change& c : v.findings) tests.insert(c.test);
        out += std::to_string(tests.size()) + " of " + plural(v.stable, "steady test") + " failed only while a file was held.\n";
        sometimes("more ");
    } else if (v.exitCode() == 2) {
        out += "No full answer. See above for what was not tested.\n";
    } else {
        out += string("No failure was tied to a held file") + (v.unsteady.empty() ? "" : " in every run") + " in " + plural(v.stable, "steady test") + ".";
        if (!v.unclear.empty()) out += " " + plural(v.unclear.size(), "test") + " changed for a reason the output does not show.";
        out += "\n";
        sometimes("");
    }
    if (v.stable > 0 && !runs.empty()) out += moreNames(runs[0]);
    if (!v.skipped.empty()) {
        const bool one = v.skipped.size() == 1;
        out += plural(v.skipped.size(), "test") + " skipped " + (one ? "itself" : "themselves") + " in every run with a held file, so " + (one ? "it was" : "they were") + " not tested then: ";
        size_t shown = 0;
        for (const string& name : v.skipped) {
            if (!s.showAll && shown == 10) break;
            string line = name;
            std::replace(line.begin(), line.end(), '\n', ' ');
            out += (shown++ ? ", " : "") + line;
        }
        out += shown < v.skipped.size() ? " and " + std::to_string(v.skipped.size() - shown) + " more\n" : "\n";
    }
    if (v.alone) out += plural(v.alone, "test") + " ran again alone, because the output did not show which files " + (v.alone == 1 ? "it uses" : "they use") + ".\n";
    if (v.notAlone) out += plural(v.notAlone, "more test") + " could have run alone too, but that would take too long. Run a part of the tests to see more.\n";
    if (v.renamed) out += plural(v.renamed, "test") + (v.renamed == 1 ? " was left out, because its name changes" : " were left out, because their names change") + " from run to run.\n";
    if (v.unchecked) out += "The last plain run gave no result for " + plural(v.unchecked, "changed test") + ", so what an earlier run left behind may be the cause there.\n";
    return printable(out);
}

string shortPaths(const string& s, const Setup& setup) { return shorten(s, setup); }

const char* callName(StoppedCall::Kind kind) {
    switch (kind) {
    case StoppedCall::Delete: return "delete the file";
    case StoppedCall::Rename: return "rename the file (or delete it)";
    case StoppedCall::Replace: return "rename another file onto it (or rename its folder)";
    case StoppedCall::Write: return "open the file for writing, alone";
    default: return "open the file, alone";
    }
}

int Use::exitCode() const {
    if (std::any_of(files.begin(), files.end(), [](const StoppedFile& f) { return f.outcome == StoppedFile::Never; })) return 1;
    return held == 0 ? 2 : 0;
}

string useReport(const Setup& s, const Use& u) {
    string out = "\nrsheldfile " + s.version + ", " + s.windows + "\n";
    out += u.holder + " holder, files held for " + std::to_string(s.holdMs) + " ms\n";
    out += plural(u.held, "file") + " held in " + format("%.0f", u.seconds) + " s, " + std::to_string(u.missed) + " missed, " + std::to_string(u.letThrough) + " let through\n";
    for (size_t i = 0; i < s.skip.size() && i < u.skipped.size(); i++)
        out += "--skip " + s.skip[i] + (u.skipped[i] ? " left out " + plural(u.skipped[i], "file") + ".\n" : " matched no new file.\n");
    if (u.lostEvents) out += "Windows dropped file notices " + plural(u.lostEvents, "time") + ", so some files were not held.\n";
    if (u.unheard) out += "Windows did not tell about calls to " + plural(u.unheard, "held file") + (u.why.empty() ? "" : " (error " + u.why + ")") + ". Some that were stopped may be missing here.\n";

    auto part = [&](StoppedFile::Outcome outcome, const string& title, const string& note) {
        size_t all = 0;
        for (const StoppedFile& f : u.files) all += f.outcome == outcome;
        if (!all) return all;
        out += "\n" + title + " (" + std::to_string(all) + ")\n" + (note.empty() ? "" : "  " + note + "\n");
        size_t shown = 0;
        for (size_t i = 0; i < u.files.size() && (s.showAll || shown < 20); i++) {
            const StoppedFile& f = u.files[i];
            if (f.outcome != outcome) continue;
            shown++;
            out += "\n  " + shorten(f.path, s) + "\n";
            out += "    at         " + u.times[i] + "\n";
            out += string("    a call to  ") + callName(f.kind) + "\n";
            if (!f.how.empty()) out += "    later      " + f.how + (f.after < 100 ? ", less than 0.1 s" : ", " + format("%.1f s", f.after / 1000.0)) + " after the call\n";
            else if (outcome == StoppedFile::Unclear) out += "    later      nothing that shows if it was tried again\n";
        }
        if (shown < all) out += "\n  and " + std::to_string(all - shown) + " more, shown with --all\n";
        return all;
    };
    const size_t never = part(StoppedFile::Never, "STOPPED BY A HELD FILE AND NOT DONE LATER", "");
    const size_t unclear = part(StoppedFile::Unclear, "Stopped by a held file, and not clear what the program did about it", "Not counted. Look whether the program lost something at that time.");
    part(StoppedFile::Later, "Stopped at first, and done a moment later", "The program tried again, as it should.");

    out += "\n";
    if (u.held == 0) {
        out += "NOT TESTED: no new file could be held in\n";
        for (const string& f : u.folders) out += "    " + f + "\n";
        out += "Name the folder where the program saves with --watch, and make it save something. If a copy of the program was\nrunning before, close it first: many programs hand over to it and end at once.\n";
    } else if (never) {
        out += plural(never, "file") + (never == 1 ? " was" : " were") + " in the way of a call that the program did not get done later.\n";
    } else {
        out += "No call was stopped for good.\n";
    }
    if (never || unclear) out += "This does not say which program made the call. Close others that use these folders before you try again.\n";
    if (u.running) out += "The program is still running. Its temp folder stays, and you can delete it later: " + s.workFolder + "\n";
    else if (u.left) out += "The program left files in its temp folder. They stay, because a program that it started may still need them. You can delete them later: " + s.workFolder + "\n";
    return printable(out);
}

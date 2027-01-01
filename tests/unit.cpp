#include <random>
// Tests for the parts that need no Windows. The runner output below was copied from real runs
// of small sample suites; the Windows error lines are in the form those runners print them.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "../src/compare.hpp"
#include "../src/limit.hpp"
#include "../src/opened.hpp"
#include "../src/report.hpp"
#include "../src/stopped.hpp"
#include "../src/text.hpp"
#include "check.hpp"

using std::string;

static Status statusOf(const Results& r, const string& name) {
    const TestResult* t = r.find(name);
    if (!t) printf("no test named '%s'\n", name.c_str());
    CHECK(t);
    return t ? t->status : Status::Started;
}

static void goText() {
    Results r = readOutput("auto", R"(=== RUN   TestOK
    a_test.go:3: fine
--- PASS: TestOK (0.00s)
=== RUN   TestSub
=== RUN   TestSub/one
=== RUN   TestSub/two_words
    a_test.go:4: rename x y: Access is denied.
--- FAIL: TestSub (0.00s)
    --- PASS: TestSub/one (0.00s)
    --- FAIL: TestSub/two_words (0.00s)
=== RUN   TestPar
=== PAUSE TestPar
=== RUN   TestGlue
no newline--- PASS: TestGlue (0.00s)
=== CONT  TestPar
    a_test.go:5: p
--- PASS: TestPar (0.00s)
FAIL
FAIL	example.com/m/a	0.002s
=== RUN   TestOK
--- PASS: TestOK (0.00s)
=== RUN   TestPanic
--- FAIL: TestPanic (0.00s)
panic: rename a b: boom [recovered, repanicked]
FAIL	example.com/m/b	0.004s
=== RUN   TestOK
FAIL	example.com/m/c	0.004s
ok  	example.com/m/d	(cached)
)", 1);
    CHECK(r.format == "go");
    CHECK(r.cached);
    CHECK(statusOf(r, "example.com/m/a TestOK") == Status::Pass);
    CHECK(statusOf(r, "example.com/m/a TestSub/two_words") == Status::Fail);
    CHECK(contains(r.find("example.com/m/a TestSub/two_words")->detail, "Access is denied"));
    CHECK(statusOf(r, "example.com/m/a TestGlue") == Status::Pass);
    CHECK(statusOf(r, "example.com/m/a TestPar") == Status::Pass);
    CHECK(statusOf(r, "example.com/m/b TestPanic") == Status::Fail);
    CHECK(statusOf(r, "example.com/m/c TestOK") == Status::Started);
    CHECK(statusOf(readGo("=== RUN   TestA\n--- PASS: TestA (0.00s)\nPASS\n"), "TestA") == Status::Pass);
}

static void goJson() {
    Results r = readOutput("auto", R"({"Time":"2026-12-25T13:53:45Z","Action":"run","Package":"m/b","Test":"TestX"}
{"Action":"output","Package":"m/b","Test":"TestX","Output":"    b_test.go:4: rename \"C:\\t\\a\" -\u003e b\n","OutputType":"frame"}
{"Action":"fail","Package":"m/b","Test":"TestX","Elapsed":0}
{"Action":"fail","Package":"m/b","Elapsed":0}
)", 1);
    CHECK(statusOf(r, "m/b TestX") == Status::Fail);
    CHECK(r.find("m/b TestX")->detail == "    b_test.go:4: rename \"C:\\t\\a\" -> b\n");
}

static void pytest() {
    Results r = readOutput("auto", R"(F.F..Es                                                                  [100%]
==================================== ERRORS ====================================
_________________________ ERROR at teardown of test_td _________________________
>       shutil.rmtree("x")
test_a.py:10: 
==================================== FAILURES ====================================
________________________________ TestC.test_in _________________________________
E   FileNotFoundError: gone
test_a.py:3: FileNotFoundError
________________________________ test_p[c - d] _________________________________
E   AssertionError: no
test_a.py:5: AssertionError
==================================== PASSES ====================================
============================ short test summary info =============================
PASSED test_a.py::test_p[a b]
PASSED test_a.py::test_ok
PASSED test_a.py::test_td
SKIPPED [1] test_a.py:16: unconditional skip
ERROR test_a.py::test_td - FileNotFoundError: gone
FAILED test_a.py::TestC::test_in - FileNotFoundError: gone
FAILED test_a.py::test_p[c - d] - AssertionError: no
3 failed, 3 passed, 1 skipped, 1 error in 0.05s
)", 1);
    CHECK(r.format == "pytest");
    CHECK(r.tests.size() == 5);
    CHECK(statusOf(r, "test_a.py::test_p[a b]") == Status::Pass);
    CHECK(statusOf(r, "test_a.py::test_p[c - d]") == Status::Fail);
    CHECK(statusOf(r, "test_a.py::test_td") == Status::Fail);
    CHECK(contains(r.find("test_a.py::test_td")->detail, "rmtree"));
    CHECK(contains(r.find("test_a.py::TestC::test_in")->detail, "gone"));
    Results v = readPytest("test_a.py::TestC::test_in FAILED                 [ 16%]\ntest_a.py::test_p[a b] PASSED     [ 33%]\ntest_a.py::test_s SKIPPED (no)    [100%]\n");
    CHECK(statusOf(v, "test_a.py::TestC::test_in") == Status::Fail);
    CHECK(statusOf(v, "test_a.py::test_p[a b]") == Status::Pass);
    CHECK(statusOf(v, "test_a.py::test_s") == Status::Skip);
    // a bracket in the message is not a parameter
    v = readPytest("FAILED test_a.py::test_l - AssertionError: assert not [1, 2]\nFAILED test_a.py::test_p[a - b] - assert [1] == [2]\n");
    CHECK(v.tests.size() == 2 && statusOf(v, "test_a.py::test_l") == Status::Fail && statusOf(v, "test_a.py::test_p[a - b]") == Status::Fail);

    // a long name leaves one underscore on each side, and "_ _ _" only separates frames
    r = readPytest("_ ERROR at teardown of TestPaths.test_a_very_long_name _\n_ _ _ _ _ _\ntests\\test_x.py:3: PermissionError\n==== short ====\nERROR tests/test_x.py::TestPaths::test_a_very_long_name - x\n");
    CHECK(r.tests.size() == 1 && contains(r.tests[0].detail, "test_x.py:3"));

    // a parameter with "::" in it, such as an address: the heading has it as it is
    r = readPytest("____ TestNet.test_save[::1] ____\ntests\\test_x.py:4: PermissionError\n==== short ====\nFAILED tests/test_x.py::TestNet::test_save[::1] - x\n");
    CHECK(r.tests.size() == 1 && contains(r.tests[0].detail, "test_x.py:4"));
}

// pytest 9 and the plugin pytest-subtests give each failed subtest a line, a heading and a summary of its own.
// The test around it may have passed.
static void pytestSubtests() {
    const std::string texts =
        "===== FAILURES =====\n____ test_s [msg] (i=0) ____\nE   PermissionError: [WinError 5] first\ntests\\test_a.py:5: PermissionError\n"
        "____ test_s ____\ncontains 1 failed subtest\n"
        "____ T.test_u [a :: b] (i=1) ____\nE   PermissionError: [WinError 32] second\ntests\\test_a.py:10: PermissionError\n"
        "____ T.test_v (<subtest>) ____\nE   assert 0\ntests\\test_a.py:12: AssertionError\n===== short test summary info =====\n";
    const std::string lines =
        "tests/test_a.py::test_s SUBFAILED[msg] (i=0)   [ 25%]\ntests/test_a.py::test_s FAILED   [ 25%]\ntests/test_a.py::T::test_u SUBFAILED[a :: b] (i=1)   [ 50%]\ntests/test_a.py::T::test_u PASSED   [ 50%]\n"
        "tests/test_a.py::T::test_v SUBFAILED(<subtest>)   [ 75%]\ntests/test_a.py::T::test_v PASSED   [ 75%]\ntests/test_a.py::T::test_w SUBPASSED(i=1)   [100%]\ntests/test_a.py::T::test_w PASSED   [100%]\n";
    const std::string summary =
        "PASSED tests/test_a.py::T::test_u\nPASSED tests/test_a.py::T::test_v\nPASSED tests/test_a.py::T::test_w\nSUBFAILED[msg] (i=0) tests/test_a.py::test_s - PermissionError: [WinError 5] first\n"
        "FAILED tests/test_a.py::test_s - contains 1 failed subtest\nSUBFAILED[a :: b] (i=1) tests/test_a.py::T::test_u - PermissionError: a - b\nSUBFAILED(<subtest>) tests/test_a.py::T::test_v\n";
    const std::string plugin =
        "tests/test_a.py::test_s [msg] (i=0) SUBFAIL   [ 25%]\ntests/test_a.py::test_s PASSED   [ 25%]\ntests/test_a.py::T::test_u PASSED   [ 50%]\ntests/test_a.py::T::test_v PASSED   [ 75%]\ntests/test_a.py::T::test_w PASSED   [100%]\n" + texts +
        "[msg] (i=0) SUBFAIL tests/test_a.py::test_s - PermissionError: [WinError 5] first\n[a :: b] (i=1) SUBFAIL tests/test_a.py::T::test_u - PermissionError: x\n(<subtest>) SUBFAIL tests/test_a.py::T::test_v - assert 0\n";
    for (const std::string& text : {lines + texts, texts + summary, lines + texts + summary, plugin}) {
        const Results r = readPytest(text);
        CHECK(r.tests.size() == 4);
        const TestResult *s = r.find("tests/test_a.py::test_s"), *u = r.find("tests/test_a.py::T::test_u"), *v = r.find("tests/test_a.py::T::test_v"), *w = r.find("tests/test_a.py::T::test_w");
        CHECK(s && s->status == Status::Fail && contains(s->detail, "[WinError 5] first"));
        CHECK(u && u->status == Status::Fail && contains(u->detail, "[WinError 32] second") && !contains(u->detail, "first"));
        CHECK(v && v->status == Status::Fail && contains(v->detail, "assert 0"));
        CHECK(w && w->status == Status::Pass && w->detail.empty());
    }
    // A parameter may look like the text of a subtest.
    const Results r = readPytest("a_test.py::test_p[x [y] (z)] PASSED [ 50%]\na_test.py::test_p[x] PASSED [ 90%]\n____ test_p[x [y] (z)] ____\na_test.py:3: in f\n==== short ====\n");
    CHECK(r.tests.size() == 2 && r.tests[1].detail.empty() && !r.tests[0].detail.empty());
}

static void tap() {
    Results r = readOutput("auto", R"(TAP version 13
# Subtest: plain ok
ok 1 - plain ok
  ---
  duration_ms: 0.6
  ...
# Subtest: group
    # Subtest: inner bad
    not ok 1 - inner bad
      ---
      error: "EPERM: operation not permitted, rename 'a' -> 'b'"
      ...
    # Subtest: inner ok
    ok 2 - inner ok
    1..2
not ok 2 - group
# Subtest: skipped
ok 3 - skipped # SKIP
1..3
# tests 4
)", 1);
    CHECK(r.format == "tap");
    CHECK(statusOf(r, "plain ok") == Status::Pass);
    CHECK(statusOf(r, "group > inner bad") == Status::Fail);
    CHECK(contains(r.find("group > inner bad")->detail, "EPERM"));
    CHECK(statusOf(r, "group") == Status::Fail);
    CHECK(statusOf(r, "skipped") == Status::Skip);
    Results m = readTap("ok 1 M good\nnot ok 2 M bad\n  Error: EBUSY: resource busy or locked, unlink 'x'\nok 3 M good\n# pass 1\n1..3\n");
    CHECK(statusOf(m, "M good") == Status::Pass);
    CHECK(statusOf(m, "M good #2") == Status::Pass);
    CHECK(contains(m.find("M bad")->detail, "EBUSY"));
}

// Whose lines are they? Text that a test prints comes before its result.
static void tapOutput() {
    // Mocha: the error follows the result and is indented, console.log is not
    Results r = readTap("ok 1 first\nusing C:\\t\\second-1\nnot ok 2 second\n  Error: got 500\n      at Context.<anonymous> (test/a.js:3:9)\nusing C:\\t\\third-2\nok 3 third\n# tests 3\n");
    CHECK(r.tests.size() == 3 && r.tests[0].detail.empty());
    CHECK(contains(r.tests[1].detail, "second-1") && contains(r.tests[1].detail, "got 500") && !contains(r.tests[1].detail, "third-2"));
    CHECK(contains(r.tests[2].detail, "third-2"));
    // Node: a comment may come from this test or from the next one, so it belongs to none
    r = readTap("TAP version 13\n# Subtest: a\n# log-a\nok 1 - a\n  ---\n  duration_ms: 1.5\n  ...\n# note-a\n# Subtest: b\n# log-b\nnot ok 2 - b\n  ---\n  error: 'x'\n  ...\n1..2\n");
    CHECK(r.tests.size() == 2 && !contains(r.tests[0].detail, "note-a") && !contains(r.tests[0].detail, "log-b"));
    CHECK(contains(r.tests[1].detail, "error: 'x'") && !contains(r.tests[1].detail, "note-a"));
}

static void cargo() {
    Results r = readOutput("auto", R"(running 3 tests
test tests::good ... ok
test tests::ign ... ignored
test tests::bad ... FAILED

failures:

---- tests::bad stdout ----

thread 'tests::bad' (12953) panicked at src\lib.rs:1:115:
called `Result::unwrap()` on an `Err` value: Os { code: 32, kind: Uncategorized, message: "..." }

failures:
    tests::bad

test result: FAILED. 1 passed; 1 failed; 1 ignored; 0 measured; 0 filtered out; finished in 0.00s
)", 101);
    CHECK(r.format == "cargo");
    CHECK(r.tests.size() == 3);
    CHECK(statusOf(r, "tests::good") == Status::Pass);
    CHECK(statusOf(r, "tests::ign") == Status::Skip);
    CHECK(contains(r.find("tests::bad")->detail, "code: 32"));

    // two test programs with a test of the same name: each keeps its own output
    r = readCargo("     Running tests/a.rs (target/a)\nrunning 1 test\ntest save ... ok\n\ntest result: ok. 1 passed; 0 failed\n"
                  "     Running tests/b.rs (target/b)\nrunning 1 test\ntest save ... FAILED\n\nfailures:\n\n---- save stdout ----\nos error 5\n\nfailures:\n    save\n\ntest result: FAILED. 0 passed; 1 failed\n");
    CHECK(r.tests.size() == 2 && r.tests[0].detail.empty() && r.tests[1].status == Status::Fail && contains(r.tests[1].detail, "os error 5"));
    // a program that the test starts prints between the name and the result
    const char* noisy = "running 3 tests\ntest a ... running 1 test\ntest child ... ok\n\ntest result: ok. 1 passed; 0 failed\n\nok\n"
                        "test b ... noise\nFAILED\ntest c ... noise\n";
    r = readCargo(string(noisy) + "ok\n\nfailures:\n\n---- b stdout ----\nlost\n\nfailures:\n    b\n\ntest result: FAILED. 2 passed; 1 failed\n");
    CHECK(r.find("a")->status == Status::Pass && r.find("b")->status == Status::Fail && r.find("c")->status == Status::Pass && contains(r.find("b")->detail, "lost"));
    CHECK(readCargo(noisy).find("c")->status == Status::Started);   // the program died
    // what a project prints is not a new program, and a test that should panic is listed by its name alone
    r = readCargo("running 1 test\ntest a - should panic ... FAILED\n\nfailures:\n\n---- a stdout ----\n     Running late\nlost\n\nfailures:\n    a\n\ntest result: FAILED. 0 passed; 1 failed\n");
    CHECK(contains(r.find("a - should panic")->detail, "lost"));
    // a program that a failed test started
    r = readCargo("running 2 tests\ntest a ... FAILED\ntest b ... FAILED\n\nfailures:\n\n---- a stdout ----\nrunning 0 tests\n\ntest result: ok. 0 passed; 0 failed\n\nleft\n"
                  "---- b stdout ----\nlost\n\nfailures:\n    a\n    b\n\ntest result: FAILED. 0 passed; 2 failed\n");
    CHECK(contains(r.find("a")->detail, "left") && contains(r.find("b")->detail, "lost"));
}

static void unittest() {
    const string rule(70, '='), thin(70, '-');
    const string started = R"(test_doc (ut.A.test_doc)
Saves the file ... hello
ok
test_ok (ut.A.test_ok) ... no newlineok
test_sk (ut.A.test_sk) ... skipped 'not here'
test_sub (ut.A.test_sub) ... 
  test_sub (ut.A.test_sub) (i=0) ... FAIL
  test_sub (ut.A.test_sub) (i=2) ... FAIL
test_xf (ut.A.test_xf) ... expected failure
test_save (old.B)
test case x ... ok
test_quiet (old.B) ... quietok
)";
    const string output = started + "ERROR\n\n" + rule + "\nERROR: setUpClass (ut.B)\n" + thin + "\nTraceback (most recent call last):\nFileNotFoundError: x\n\n" +
                          rule + "\nFAIL: test_sub (ut.A.test_sub) (i=0)\n" + thin + "\nAssertionError: 0 != 1\n\n" + rule + "\nFAIL: test_sub (ut.A.test_sub) (i=2)\n" + thin + "\nAssertionError: 2 != 1\n\n" +
                          thin + "\nRan 7 tests in 0.002s\n\nFAILED (failures=2, errors=1)\nbye\n";
    // a test that is described as "test case x" must not pass for Cargo's output
    Results r = readOutput("auto", output, 1);
    CHECK(r.format == "unittest" && r.tests.size() == 8);
    for (const char* good : {"ut.A.test_doc", "ut.A.test_ok", "old.B.test_save", "old.B.test_quiet"}) CHECK(statusOf(r, good) == Status::Pass);
    CHECK(statusOf(r, "ut.A.test_sk") == Status::Skip && statusOf(r, "ut.A.test_xf") == Status::Skip);
    CHECK(statusOf(r, "ut.B.setUpClass") == Status::Fail && contains(r.find("ut.B.setUpClass")->detail, "FileNotFoundError"));
    const TestResult* s = r.find("ut.A.test_sub");
    CHECK(s->status == Status::Fail && contains(s->detail, "0 != 1") && contains(s->detail, "2 != 1") && !contains(s->detail, "bye") && s->own == "test_sub");
    // the process died: what gave no result stays open
    r = readOutput("auto", started, 1);
    CHECK(r.format == "unittest" && statusOf(r, "ut.A.test_doc") == Status::Pass && statusOf(r, "old.B.test_quiet") == Status::Started);
    // no test of a class runs when its setUpClass fails, and that is the reason to show
    Run before, during;
    before.results = readOutput("auto", "test_b (ut.B.test_b) ... ok\nRan 1 test in 1s\n", 0);
    during.results = readOutput("auto", "ERROR\n" + rule + "\nERROR: setUpClass (ut.B)\n" + thin + "\nTraceback (most recent call last):\n  File \"D:\\p\\save.py\", line 3, in save\n    os.rename(a, b)\n"
                                "PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\\\t\\\\a.tmp' -> 'D:\\\\t\\\\a'\n" + thin + "\nRan 0 tests in 1s\n", 1);
    during.holder = "strict";
    during.held = 1;
    during.heldPaths = {"D:\\t\\a.tmp"};
    Sources none("nowhere");
    Verdict v = compare({before}, {during}, none);
    CHECK(v.findings.size() == 1 && v.findings[0].test == "ut.B.test_b" && v.unfinished.empty());
    // brackets in other output are no tests
    CHECK(readOutput("auto", "compiled (a.b) ... ok\nfoo (bar.baz)\nRan 3 tests in 1s\n", 0).format == "command");
    // pytest shows the output of a unittest run that one of its tests started
    CHECK(readOutput("auto", started + thin + "\nRan 7 tests in 0.002s\nFAILED tests/a.py::test_a - x\nPASSED tests/a.py::test_b\nPASSED tests/a.py::test_c\n", 1).format == "unittest");
    CHECK(readOutput("auto", "test_in (x.C.test_in) ... ok\nRan 1 test in 0.002s\nFAILED tests/a.py::test_a - x\nPASSED tests/a.py::test_b\n", 1).format == "pytest");
}

static void junit() {
    Results r = readJunit(R"(<?xml version="1.0"?><testsuites><testsuite tests="4">
<testcase classname="A" name="ok &lt;1&gt;" time="0"/>
<testcase classname="A" name="bad"><failure message="cannot rename: a -&gt; b"><![CDATA[x.cpp:4 <here>]]></failure></testcase>
<testcase name="off" status="notrun" />
<testcase name="err"><error message='say "no"'>text &amp; more</error></testcase>
</testsuite></testsuites>)");
    CHECK(r.tests.size() == 4);
    CHECK(statusOf(r, "A.ok <1>") == Status::Pass);
    CHECK(statusOf(r, "A.bad") == Status::Fail);
    CHECK(contains(r.find("A.bad")->detail, "a -> b"));
    CHECK(contains(r.find("A.bad")->detail, "x.cpp:4 <here>"));
    CHECK(statusOf(r, "off") == Status::Skip);
    CHECK(contains(r.find("err")->detail, "text & more"));

    // What the test printed. Vitest writes it before the failure, the others after it.
    r = readJunit(R"(<testsuites><testsuite name="a.test.mjs"><testcase classname="a.test.mjs" name="bad">
            <system-out>
out 1
            </system-out>
            <failure message="expected 1 to be 2">
AssertionError: expected 1 to be 2
            </failure>
        </testcase><testcase name="good"><system-out>C:\t\x1</system-out></testcase><system-out>of the suite</system-out></testsuite></testsuites>)");
    const string bad = r.find("a.test.mjs.bad")->detail;
    CHECK(trim(bad).starts_with("expected 1 to be 2") && bad.find("out 1") > bad.find("AssertionError") && contains(bad, "out 1"));
    CHECK(contains(r.find("good")->detail, "C:\\t\\x1") && !contains(r.find("good")->detail, "suite"));
    // pytest with junit_logging starts it on the line where the traceback ends
    r = readJunit("<testcase classname=\"a\" name=\"bad\"><failure message=\"x\">a.py:4: AssertionError</failure><system-err>---- Captured Err ----\nerr 1\n\n</system-err></testcase>");
    CHECK(contains(r.tests[0].detail, "\na.py:4: AssertionError\n") && contains(r.tests[0].detail, "\nerr 1\n"));
    // jest-junit gives both names the same text
    r = readJunit("<testcase classname=\"Store saves\" name=\"Store saves\"/><testcase classname=\" plain\" name=\" plain\"/>");
    CHECK(r.tests[0].name == "Store saves" && r.tests[1].name == "plain" && r.tests[1].own == "plain");
    // CTest has no other text than this
    r = readJunit("<testcase name=\"bad\" status=\"fail\"><failure message=\"Failed\"/><properties/><system-out>out 1\nerr 1\n</system-out></testcase>");
    CHECK(r.tests[0].detail == "Failed\nout 1\nerr 1\n");
}

static void runnerFiles() {
    for (const wchar_t* path : {L"C:\\T\\go-build12\\b001\\x.exe", L"D:\\p\\.git\\index.lock", L"C:\\T\\jest\\haste-map-1a", L"D:\\p\\testdata\\rapid\\TestA\\.rapid-failfile-tmp-123", L"D:\\p\\.jest-cache\\jest-transform-cache-3b1d06278548d215-869b39dc6cbce45b\\4e\\diff_4e90.map.2810572027", L"D:\\p\\.jest-cache\\haste-map-3b1d06278548d215-1", L"D:\\p\\tests\\__pycache__\\a.pyc",
                                L"C:\\T\\r1\\MC2oVyYUqfYr2geQm5mJv\\ssr\\.tmp-1798294818384-to23vi3u5w", L"C:\\T\\r1\\MC2oVyYUqfYr2geQ-5m_v\\client\\fc0811e621fdd4cbc56b3b30b717a39eaa90cf32",
                                L"D:\\p\\node_modules\\.vite\\vitest\\results.json", L"D:\\p\\node_modules\\.vite-temp\\vitest.config.ts.timestamp-1.mjs", L"D:\\p\\node_modules\\.vitest\\x",
                                L"D:\\p\\.coverage", L"D:\\p\\.coverage.host.pid1364.XHBpur1x", L"D:\\p\\.coverage-journal"})
        CHECK(runnerFile(path));
    for (const wchar_t* path : {L"D:\\p\\go-builder\\x", L"D:\\p\\data\\.tmp-1798294818384-to23vi3u5w", L"C:\\T\\r1\\MC2oVyYUqfYr2geQm5mJv\\ssr\\data.json", L"C:\\T\\MC2oVyYUqfYr2geQm5mJv\\.tmp-1798294818384-to23vi3u5w",
                                L"C:\\T\\pytest-of-runneradmin1\\pytest-0\\a.tmp", L"D:\\p\\node_modules\\conf\\a.tmp", L"D:\\p\\haste-map-new\\a.tmp", L"D:\\p\\jest-transform-cache-x\\a.tmp", L"C:\\T\\MC2oVyYUqfYr2geQm5mJ\\ssr\\.tmp-1798294818384-to23vi3u5w",
                                L"D:\\p\\.coveragerc", L"D:\\p\\coverage\\a.json",
                                L"C:\\T\\MC2oVyYUqfYr2geQm5mJv\\ssr\\.tmp-12", L"C:\\T\\MC2oVyYUqfYr2geQm5mJv\\ssr\\.tmp-1798294818384"})
        CHECK(!runnerFile(path));
}

static void wholeCommand() {
    CHECK(readOutput("auto", "all good\n", 0).tests[0].status == Status::Pass);
    CHECK(readOutput("auto", "bad\n", 3).tests[0].status == Status::Fail);
    CHECK(readOutput("go", "all good\n", 0).tests.empty());
}

static void codes() {
    CHECK(errorCode("PermissionError: [WinError 32] text") == "32");
    CHECK(errorCode("Access is denied. (os error 5)") == "5");
    CHECK(errorCode("Os { code: 32, kind: Uncategorized }") == "32");
    CHECK(errorCode("EPERM: operation not permitted, rename") == "5");
    CHECK(errorCode("rename a b: Access is denied.") == "5");
    CHECK(errorCode("[WinError 3] The system cannot find the path") == "");
    CHECK(errorCode("exit code: 1") == "");
    // the number that a program ended with is no error of Windows
    for (const char* line : {"exit code: 5", "app.exe exited with code: 32", "{ exitCode: 5 }", "Exit status code: 5", "return code: 5", "returncode: 32", "tool returned code: 5", "status code: 5"}) CHECK(errorCode(line) == "");
    CHECK(errorCode("CreateFile returned error code: 5") == "5");
    CHECK(errorCode("exit code: 5, Os { code: 32, kind: Uncategorized }") == "32" && errorCode("on exit: Os { code: 5, kind: PermissionDenied }") == "5");
    addErrorText("32", "Dosya ba\xC5\x9Fka bir i\xC5\x9Flem taraf\xC4\xB1ndan kullan\xC4\xB1ld\xC4\xB1\xC4\x9F\xC4\xB1ndan.\r\n");
    CHECK(errorCode("rename a b: Dosya ba\xC5\x9Fka bir i\xC5\x9Flem taraf\xC4\xB1ndan kullan\xC4\xB1ld\xC4\xB1\xC4\x9F\xC4\xB1ndan.") == "32");
}

static void evidence() {
    auto dir = std::filesystem::temp_directory_path() / "rsheldfile-unit";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "store_test.go") << "package store\n\nfunc open(t *testing.T) {\n\tif err := os.RemoveAll(\"data.db\"); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n\nfunc TestSave(t *testing.T) {\n\tif err := s.Save(); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n";
    Sources src(dir.string());
    std::vector<string> held = {"C:\\Temp\\r1\\TestSave1\\001\\data.db", "C:\\Temp\\r1\\TestSave1\\001\\snap\\meta.json"};

    Evidence e = findEvidence("    store_test.go:11: rename C:\\Temp\\r1\\TestSave1\\001\\data.tmp C:\\Temp\\r1\\TestSave1\\001\\data.db: Access is denied.\n", held, src);
    CHECK(e.operation == "rename" && e.code == "5" && e.origin == Origin::Project && e.countsAsFinding());

    e = findEvidence("    store_test.go:5: unlinkat .\\data.db: The process cannot access the file because it is being used by another process.\n", held, src);
    CHECK(e.operation == "delete" && e.code == "32" && e.origin == Origin::Test && !e.countsAsFinding());

    // The message around the error names another held file. What stands beside the error text is meant.
    {
        const string t = "C:\\Temp\\r1\\TestSave1\\001\\", used = "The process cannot access the file because it is being used by another process";
        const std::vector<string> three = {t + "data.db", t + "data.db.tmp1", t + "data.db.bak2"};
        e = findEvidence("    store_test.go:11: cannot save " + three[0] + ": failed to replace " + three[1] + ": remove " + three[2] + ": " + used + ".\n", three, src);
        CHECK(e.operation == "delete" && e.heldPath == three[2] && e.countsAsFinding());
        e = findEvidence("    store_test.go:11: cannot save " + three[2] + ": rename " + three[1] + " " + three[0] + ": " + used + ".\n", three, src);
        CHECK(e.operation == "rename" && e.heldPath == three[1]);
        e = findEvidence("    store_test.go:11: cannot save " + three[2] + ": rename " + three[1] + " " + three[0] + ": Access is denied.\n", three, src);
        CHECK(e.operation == "rename" && e.heldPath == three[0]);
        e = findEvidence("store.SaveError: cannot save '" + three[0] + "': [WinError 32] " + used + ": '" + three[2] + "'\n", three, src);
        CHECK(e.heldPath == three[2]);
        e = findEvidence("Error: cannot save " + three[2] + ": EBUSY: resource busy or locked, rename '" + three[1] + "' -> '" + three[0] + "'\n", three, src);
        CHECK(e.operation == "rename" && e.heldPath == three[1]);
        // the file beside the error text was not held, so no held file made this call fail
        e = findEvidence("    store_test.go:11: cannot save " + three[0] + ": remove " + t + "data.db.old: " + used + ".\n", three, src);
        CHECK(!e);
    }

    // the folder above a held file was moved
    e = findEvidence("    store_test.go:11: rename C:\\Temp\\r1\\TestSave1\\001\\snap C:\\Temp\\r1\\TestSave1\\001\\done: Access is denied.\n", held, src);
    CHECK(e.operation == "rename" && e.heldPath == held[1] && e.countsAsFinding());

    e = findEvidence("    testing.go:1369: TempDir RemoveAll cleanup: unlinkat C:\\Temp\\r1\\TestSave1\\001\\data.db: The process cannot access the file because it is being used by another process.\n", held, src);
    CHECK(e && e.origin == Origin::Test);

    // The line that Go reports calls a helper of the tests, and the helper deletes files itself
    std::filesystem::create_directories(dir / "kv");
    std::ofstream(dir / "kv" / "kv.go") << "package kv\n\nfunc Drop(p string) error {\n\tif err := os.Remove(p); err != nil {\n\t\treturn fmt.Errorf(\"drop: %w\", err)\n\t}\n\treturn nil\n}\n";
    std::ofstream(dir / "kv" / "kv_test.go") << "package kv\n\nfunc TestDrop(t *testing.T) {\n\ts := open(t)\n\tcheck(t, s)\n\tcheck(t, s)\n\tif err := Drop(s.path); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n";
    auto dropped = [&](const char* helper, const char* message) {
        std::ofstream(dir / "kv" / "helper_test.go") << "package kv\n\nfunc open(t *testing.T) *Store {\n\tt.Helper()\n" << helper << "\treturn New(p)\n}\n";
        Sources fresh(dir.string());
        return findEvidence(string("    kv_test.go:8: ") + message + "remove C:\\Temp\\r1\\TestSave1\\001\\data.db: The process cannot access the file because it is being used by another process.\n", held, fresh).countsAsFinding();
    };
    const char* wrapped = "\tif err := os.RemoveAll(p); err != nil {\n\t\tt.Fatalf(\"clean up: %s\", err)\n\t}\n";
    CHECK(!dropped(wrapped, "clean up: ") && dropped(wrapped, "drop: ") && dropped(wrapped, ""));
    CHECK(!dropped("\tif err := os.RemoveAll(p); err != nil {\n\t\tt.Fatal(err)\n\t}\n", "") && dropped("\tif err := os.RemoveAll(p); err != nil {\n\t\tt.Fatal(err)\n\t}\n", "drop: "));
    CHECK(dropped("\tdefer os.RemoveAll(p)\n\t_ = os.Remove(q)\n", ""));
    // A helper of the tests opens the file so that nobody else can, and that fails because the file is held
    auto opens = [&](const char* helper) {
        std::ofstream(dir / "kv" / "helper_test.go") << "package kv\n\nfunc TestRead(t *testing.T) {\n\tp := path(t)\n\tdefer exclusive(t, p)()\n}\n\nfunc exclusive(t *testing.T, p string) func() {\n\tt.Helper()\n" << helper << "\tif err != nil {\n\t\tt.Fatalf(\"opening %s exclusively: %v\", p, err)\n\t}\n\treturn h.Close\n}\n";
        Sources fresh(dir.string());
        return findEvidence("    helper_test.go:5: opening C:\\Temp\\r1\\TestSave1\\001\\data.db exclusively: The process cannot access the file because it is being used by another process.\n", held, fresh, "testread").countsAsFinding();
    };
    CHECK(!opens("\th, err := windows.CreateFile(name(p), windows.GENERIC_READ, 0, nil, windows.OPEN_EXISTING, 0, 0)\n") && opens("\th, err := Open(p)\n"));
    // Another test that deletes a folder itself is no helper
    auto beside = [&](const char* test) {
        std::ofstream(dir / "kv" / "helper_test.go") << "package kv\n\nfunc open(t *testing.T) *Store {\n\treturn New(p)\n}\n\nfunc TestGone(t *testing.T) {\n\tif err := os.RemoveAll(p); err != nil {\n\t\tt.Fatal(err)\n\t}\n}\n";
        Sources fresh(dir.string());
        return findEvidence("    kv_test.go:8: remove C:\\Temp\\r1\\TestSave1\\001\\data.db: The process cannot access the file because it is being used by another process.\n", held, fresh, test).countsAsFinding();
    };
    CHECK(beside("testdrop") && !beside("testgone") && !beside(""));
    // Neither is a function that the failed test does not use
    std::ofstream(dir / "kv" / "other_test.go") << "package kv\n\nfunc TestDrop(t *testing.T) {\n\tdrop(t)\n}\n\nfunc TestWipe(t *testing.T) {\n\twipe(t)\n}\n\nfunc wipe(t *testing.T) error {\n\treturn os.RemoveAll(p)\n}\n";
    CHECK(beside("testdrop") && !beside("testwipe"));
    std::filesystem::remove(dir / "kv" / "other_test.go");
    // "replace a b" is how a library may word its rename
    e = findEvidence("    kv_test.go:8: open store: replace C:\\Temp\\r1\\TestSave1\\001\\data.db C:\\x: Access is denied.\n", held, src);
    CHECK(e.operation == "rename");

    // "remove" is not "move", and a helper file outside *_test.go is read as well
    std::ofstream(dir / "helpers.go") << "package store\n\nfunc check(t *testing.T, err error) {\n\tif err != nil {\n\t\tt.Fatalf(\"err: %v\", err)\n\t}\n}\n";
    Sources src2(dir.string());
    e = findEvidence("    helpers.go:5: err: permissions test failed: remove C:\\Temp\\r1\\TestSave1\\001\\data.db: The process cannot access the file because it is being used by another process.\n", held, src2);
    CHECK(e.operation == "delete" && e.origin == Origin::Project && e.countsAsFinding());

    // a held file named LOG has nothing to do with the word "log"
    CHECK(!findEvidence("opening log\n    store_test.go:11: Save: got error: Access is denied.\nlog closed\n", {"C:\\Temp\\r1\\db\\LOG"}, src));
    CHECK(findEvidence("    store_test.go:11: rename C:\\Temp\\r1\\db\\LOG C:\\Temp\\r1\\db\\LOG.old: Access is denied.\n", {"C:\\Temp\\r1\\db\\LOG"}, src));

    // an error about some other file proves nothing
    // a test that panics with an error the project returned, and one that made the call itself
    // The program logs a failed delete, so the line has no place in the source. It is the project's if no test here deletes files.
    std::filesystem::create_directories(dir / "logs");
    auto logged = [&](const char* own) {
        std::ofstream(dir / "logs" / "logs_test.go") << "package logs\n\nfunc TestTrim(t *testing.T) {\n" << own << "\tif got := Trim(p); got != 1 {\n\t\tt.Fatal(got)\n\t}\n}\n";
        Sources fresh(dir.string());
        return findEvidence("{\"level\":\"WARN\",\"err\":\"remove C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db: The process cannot access the file because it is being used by another process.\"}\n    logs_test.go:5: 0\n", held, fresh).countsAsFinding();
    };
    CHECK(logged(""));
    CHECK(!logged("\tdefer os.RemoveAll(p)\n"));
    std::filesystem::remove_all(dir / "logs");
    // "go test -trimpath" prints the files of Go itself without a folder in front. The test made this call.
    CHECK(findCrash("panic: remove C:\\Temp\\r1\\TestSave1\\001\\data.db: Access is denied. [recovered]\n\ngoroutine 7 [running]:\ntesting.tRunner.func1.2({0x1})\n\ttesting/testing.go:1631 +0x24a\npanic({0x1})\n\truntime/panic.go:770 +0x132\nstore.TestSave(0x1)\n\texample.com/store/gone_test.go:9 +0x125\n", held, src).origin == Origin::Test);
    std::string panic = "panic: cannot save: unlinkat C:\\Temp\\r1\\TestSave1\\001\\data.db: The process cannot access the file because it is being used by another process.\n\ngoroutine 7 [running]:\nstore.TestSave(0x1)\n\t" + (dir / "store_test.go").generic_string();
    CHECK(findCrash(panic + ":11 +0x125\n", held, src).origin == Origin::Project);
    // Jest: the program prints the error and ends the process
    auto exits = [&](const char* file) {
        return findCrash("  console.error\n    Vacuum failed: EPERM: operation not permitted, rename 'C:\\Temp\\r1\\TestSave1\\001\\data.db' -> 'C:\\Temp\\r1\\TestSave1\\001\\old.db'\n\n      at Object.fail (src/cli/term.ts:36:35)\n      at Command.<anonymous> (src/cli/vacuum.ts:36:15)\n      at Object.<anonymous> (tests/cli.spec.ts:86:11)\n\n  \u25cf  process.exit called with \"1\"\n\n      at Command.<anonymous> (" + string(file) + ":37:15)\n      at Command.parseAsync (node_modules/commander/lib/command.js:936:5)\n      at Object.<anonymous> (tests/cli.spec.ts:86:11)\n", held, src);
    };
    e = exits("src/cli/vacuum.ts");
    CHECK(e.countsAsFinding() && e.operation == "rename" && e.where == "src/cli/vacuum.ts:37" && e.heldPath == held[0]);
    CHECK(!exits("src/cli/other.ts") && !exits("tests/cli.spec.ts"));
    // A summary may follow the error before the program ends
    string summary;
    for (int i = 0; i < 9; i++) summary += "  console.log\n    0 saved | 1 errors\n\n      at summary (src/cli/save.ts:" + std::to_string(20 + i) + ":13)\n\n";
    auto ends = [&](const string& between, const char* file) {
        return findCrash("  console.log\n    Error: EBUSY: resource busy or locked, unlink 'C:\\Temp\\r1\\TestSave1\\001\\data.db'\n\n      at Function.error (src/cli/term.ts:36:35)\n\n" + between + "  \u25cf  process.exit called with \"1\"\n\n      at save (" + file + ":40:13)\n      at Object.<anonymous> (tests/cli.spec.ts:9:5)\n", held, src);
    };
    e = ends(summary, "src/cli/save.ts");
    CHECK(e.countsAsFinding() && e.operation == "delete" && e.where == "src/cli/save.ts:40" && e.heldPath == held[0]);
    CHECK(!ends(summary, "src/cli/other.ts") && !ends("", "src/cli/save.ts"));
    // Both files of a rename are held. Error 32 is about the one that should move, error 5 about the one in its place.
    auto both = [&](const char* code, const char* first, const char* second) {
        return findEvidence("Traceback (most recent call last):\n  File \"C:\\w\\save.py\", line 3, in save\n    os.replace(a, b)\nPermissionError: [WinError " + string(code) + "] in use: 'C:\\\\t\\\\one\\\\.conf-d6kf2az_' -> 'C:\\\\t\\\\one\\\\conf.toml'\n", {first, second}, src).heldPath;
    };
    const char *moves = "C:\\t\\one\\.conf-d6kf2az_", *place = "C:\\t\\one\\conf.toml";
    CHECK(both("32", place, moves) == moves && both("32", moves, place) == moves && both("32", place, "C:\\t\\x") == place);
    CHECK(both("5", place, moves) == place && both("5", moves, place) == place && both("5", moves, "C:\\t\\x") == moves);
    // Nobody caught an error, so Node ended the process and Jest wrote no results.
    auto uncaught = [&](const string& frames, const char* end) {
        return findCrash("C:\\w\\node_modules\\check\\check.js:2512\n\tthrow new Failed(text, { cause });\n\t^\n\nError: Property failed after 1 tests\n    at build (C:\\w\\node_modules\\check\\check.js:2512:16) {\n  [cause]: StoreError: Replace failed: Error: EPERM: operation not permitted, rename 'C:\\Temp\\r1\\TestSave1\\001\\data.db.tmp' -> 'C:\\Temp\\r1\\TestSave1\\001\\data.db'\n" + frames + "}\n\n" + end, held, src);
    };
    e = uncaught("      at Store.replace (C:\\w\\src\\store.ts:118:19)\n      at C:\\w\\src\\store.test.ts:343:30\n", "Node.js v20.20.2\n");
    CHECK(e.countsAsFinding() && e.operation == "rename" && e.code == "5" && contains(e.where, "store.ts:118"));
    CHECK(!uncaught("      at C:\\w\\src\\store.test.ts:343:30\n", "Node.js v20.20.2\n").countsAsFinding());   // the test's own call
    CHECK(!uncaught("      at Store.replace (C:\\w\\src\\store.ts:118:19)\n", "Tests: 3 passed\n"));
    CHECK(findCrash(panic + ":5 +0x125\n", held, src).origin == Origin::Test);

    // Node's util.inspect puts the call on a line of its own
    e = findEvidence("  Error {\n    code: 'EBUSY',\n    dest: 'D:\\\\w\\\\test.db',\n    path: 'C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db',\n    syscall: 'rename',\n  }\n", held, src);
    CHECK(e.code == "32" && e.operation == "rename");
    // Jest shows an error object that a test compares as JSON
    for (const char* rest : {"+       \"message\": \"EBUSY: resource busy or locked, unlink 'C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db'\",\n", "+       \"syscall\": \"unlink\",\n"}) {
        e = findEvidence(string("Error: expect(received).toEqual(expected) // deep equality\n\n  Object {\n+     \"error\": Object {\n+       \"code\": \"EBUSY\",\n") + rest + "+     },\n      \"path\": \"C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db\",\n", held, src);
        CHECK(e.operation == "delete" && e.code == "32");
    }

    // Rust names no file. The source line tells the project's call from the test's own.
    std::filesystem::create_directories(dir / "src");
    std::ofstream(dir / "src" / "disk.rs") << "fn a() {\n    save(&p).unwrap();\n}\n\nfn b() {\n    std::fs::write(&p, \"x\").unwrap();\n}\n\n"
        "fn c() {\n    std::fs::write(&p, \"x\").unwrap();\n    save(&p).unwrap();\n}\n\nfn d() {\n    let r = std::fs::rename(&p, &q);\n    r.unwrap();\n}\n";
    Sources rust(dir.string());
    std::string os32 = ":15:\ncalled `Result::unwrap()` on an `Err` value: Os { code: 32, kind: Uncategorized, message: \"The process cannot access the file because it is being used by another process.\" }\n";
    e = findEvidence("thread 'a' panicked at src\\disk.rs:2" + os32, held, rust);
    CHECK(e.countsAsFinding() && e.heldPath.empty() && e.code == "32");
    e = findEvidence("thread 'b' panicked at src\\disk.rs:6" + os32, held, rust);
    CHECK(e && !e.countsAsFinding() && e.origin == Origin::Test);
    CHECK(!findEvidence("thread 'c' panicked at src\\gone.rs:6" + os32, held, rust).countsAsFinding());
    // a file call above that handles its own error is not the one that failed
    CHECK(findEvidence("thread 'c' panicked at src\\disk.rs:11" + os32, held, rust).countsAsFinding());
    CHECK(!findEvidence("thread 'd' panicked at src\\disk.rs:16" + os32, held, rust).countsAsFinding());
    e = findEvidence("thread 'a' panicked at src\\disk.rs:2:15:\nOs { code: 5, kind: PermissionDenied, message: \"Access is denied.\" }\n", held, rust);
    CHECK(e.code == "5" && !e.countsAsFinding());   // compare() looks for the blocked rename

    // closing a TempDir deletes it, closing a store is the project's call
    std::ofstream(dir / "src" / "closing.rs") << "fn a() {\n    temp_dir.close().expect(\"deleted temp dir\");\n}\n\nfn b() {\n    db.close().expect(\"deleted old files\");\n}\n";
    Sources closing(dir.string());
    const string pathError = ":9:\ndeleted temp dir: Custom { kind: Uncategorized, error: PathError { path: \"C:\\\\Temp\\\\r1\\\\TestSave1\", err: Os { code: 32, kind: Uncategorized, message: \"The process cannot access the file because it is being used by another process.\" } } }\n";
    e = findEvidence("thread 'a' panicked at src\\closing.rs:2" + pathError, held, closing);
    CHECK(e.origin == Origin::Test && !e.countsAsFinding());
    CHECK(findEvidence("thread 'b' panicked at src\\closing.rs:6" + pathError, held, closing).countsAsFinding());

    // testify prints the error in Go syntax
    e = findEvidence("    move_test.go:68: \n        \tError:      \tExpected nil, but got: &os.LinkError{Op:\"rename\", Old:\"C:/Temp/r1/TestSave1/001/data.db\", New:\"C:/x\", Err:0x20}\n", held, src);
    CHECK(e.code == "32" && e.operation == "rename" && e.countsAsFinding());
    std::string trace = "        \tError Trace:\t" + (dir / "store_test.go").generic_string() + ":", received = "\n        \tError:      \tReceived unexpected error:\n        \t            \trename C:\\Temp\\r1\\TestSave1\\001\\data.db C:\\x: Access is denied.\n";
    CHECK(findEvidence(trace + "11" + received, held, src).where.ends_with("store_test.go:11"));
    CHECK(findEvidence(trace + "11" + received, held, src).countsAsFinding());
    std::ofstream(dir / "move_test.go") << "package store\n\nfunc TestMove(t *testing.T) {\n\trequire.NoError(t, os.Rename(a, b))\n}\n";
    Sources moved(dir.string());
    trace = "        \tError Trace:\t" + (dir / "move_test.go").generic_string() + ":4";
    CHECK(findEvidence(trace + received, held, moved).origin == Origin::Test);
    CHECK(errorCode("Err:0x2}") == "" && errorCode("Err:0x5}") == "5" && errorCode("Err:0x91}") == "145" && errorCode("Err:0x200}") == "");

    // a relative path, as the program was given it
    CHECK(findEvidence("    store_test.go:11: remove test/1: The process cannot access the file because it is being used by another process.\n", {"D:\\w\\p\\test\\1"}, src));
    CHECK(!findEvidence("    store_test.go:11: remove test/1: The process cannot access the file because it is being used by another process.\n", {"D:\\w\\p\\mytest\\1", "D:\\w\\1"}, src));
    CHECK(!findEvidence("    store_test.go:11: rename C:\\Temp\\r1\\other.tmp C:\\Temp\\r1\\other: Access is denied.\n", held, src));
    CHECK(!findEvidence("    store_test.go:11: open C:\\Temp\\r1\\TestSave1\\001\\data.db.bak: Access is denied.\n", held, src));

    // a name without a dot counts in quotes only
    CHECK(findEvidence("PermissionError: [WinError 32] being used by another process: 'store'\n", {"D:\\w\\p\\store"}, src));
    CHECK(!findEvidence("PermissionError: [WinError 32] store is being used by another process: 'x store'\n", {"D:\\w\\p\\store"}, src));
    CHECK(bestHint("Saves the file\n----\nTraceback (most recent call last):\n  File \"a.py\", line 1, in f\n    g()\nFileExistsError: 'a'\n\n") == "FileExistsError: 'a'");

    // Python: doubled backslashes, and the frames say whose call it was
    held = {"D:\\t\\pytest-0\\test_set0\\.env"};
    e = findEvidence(R"(tests\test_set.py:12: 
_ _ _
src\conf\main.py:215: in rewrite
    os.replace(tmp, path)
E   PermissionError: [WinError 5] Access is denied: 'D:\\t\\pytest-0\\test_set0\\.tmp_ab' -> 'D:\\t\\pytest-0\\test_set0\\.env'

src\conf\main.py:215: PermissionError
)", held, src);
    CHECK(e.operation == "rename" && e.origin == Origin::Project && e.where == "src\\conf\\main.py:215");
    e = findEvidence(R"(>       shutil.rmtree(p)
tests\test_set.py:12: 
_ _ _
C:\Python312\Lib\shutil.py:770: in rmtree
E   PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\t\\pytest-0\\test_set0\\.env'

C:\Python312\Lib\shutil.py:666: PermissionError
)", held, src);
    CHECK(e.operation == "delete" && e.origin == Origin::Test);
    // unittest removes a folder after the test: every frame is in the standard library
    e = findEvidence(R"(>                   os.unlink(fullname)
E                   PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\t\\pytest-0\\test_set0\\.env'

C:\Python312\Lib\shutil.py:625: PermissionError

During handling of the above exception, another exception occurred:
C:\Python312\Lib\tempfile.py:952: in __exit__
    self.cleanup()
C:\Python312\Lib\shutil.py:790: in rmtree
    return _rmtree_unsafe(path, onexc)

>                   _os.unlink(path)
E                   PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\t\\pytest-0\\test_set0\\.env'

C:\Python312\Lib\tempfile.py:911: PermissionError
)", held, src);
    CHECK(e && e.origin == Origin::Test);
    // pytest prints the arguments of a standard library function under the traceback of a test's own cleanup
    const string cleanup = R"(>                   os.unlink(fullname)
E                   PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\t\\pytest-0\\test_set0\\.env'

C:\Python312\Lib\shutil.py:625: PermissionError

During handling of the above exception, another exception occurred:

>       with tempfile.TemporaryDirectory() as base:

tests\test_set.py:185: 
_ _ _
C:\Python312\Lib\tempfile.py:952: in __exit__
    self.cleanup()

path = 'D:\\t\\pytest-0\\test_set0\\.env'
exc = PermissionError(13, 'The process cannot access the file because it is being used by another process')

>                   _os.unlink(path)
E                   PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\t\\pytest-0\\test_set0\\.env'

C:\Python312\Lib\tempfile.py:911: PermissionError
)";
    e = findEvidence(cleanup, held, src);
    CHECK(e.origin == Origin::Test && e.operation == "delete" && !e.countsAsFinding());
    // with nothing but the object, it still counts
    CHECK(findEvidence("exc = PermissionError(13, 'The process cannot access the file because it is being used by another process', 'D:\\t\\pytest-0\\test_set0\\.env')\n", held, src).countsAsFinding());
    // Python's own traceback, as in JUnit XML from unittest or in what a child process printed
    auto native = [&](const string& file, const string& code) {
        return findEvidence("Traceback (most recent call last):\n  File \"D:\\w\\p\\tests\\test_set.py\", line 9, in test_set\n    save(p)\n  File \"" + file + "\", line 215, in save\n    " + code +
                            "\n  File \"C:\\Python312\\Lib\\shutil.py\", line 850, in move\nPermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\\\t\\\\pytest-0\\\\test_set0\\\\.env'\n", held, src);
    };
    e = native("D:\\w\\p\\src\\main.py", "shutil.move(a, b)");
    CHECK(e.origin == Origin::Project && e.where == "D:\\w\\p\\src\\main.py:215" && e.operation == "rename");
    e = native("D:\\w\\p\\tests\\test_set.py", "shutil.move(a, b)");
    CHECK(e.origin == Origin::Test);
    e = native("D:\\w\\p\\src\\main.py", "os.unlink(p)");
    CHECK(e.countsAsFinding() && e.operation == "delete");

    std::filesystem::create_directories(dir / "tests");
    // The test replaces os.replace by a function of its own, which calls the real one. The call is the project's.
    std::ofstream(dir / "src" / "saver.py") << "def save(tmp, path):\n    try:\n        os.replace(tmp, path)\n    finally:\n        done(path)\n";
    std::ofstream(dir / "tests" / "test_wrap.py") << "def record(s, d):\n    real(s, d)\n\ndef spoil(s, d):\n    os.unlink(s)\n\ndef before(s, d):\n    record(s, d)\n";
    Sources wraps(dir.string());
    const string used = "PermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'D:\\\\t\\\\pytest-0\\\\test_set0\\\\.env' -> 'D:\\\\x'\n";
    auto replaced = [&](int caller, std::vector<int> frames) {
        string text = "Traceback (most recent call last):\n  File \"" + (dir / "src" / "saver.py").string() + "\", line " + std::to_string(caller) + ", in save\n    code(a, b)\n  File \"C:\\Python312\\Lib\\unittest\\mock.py\", line 1169, in __call__\n    return self._mock_call()\n";
        for (int line : frames) text += "  File \"" + (dir / "tests" / "test_wrap.py").string() + "\", line " + std::to_string(line) + ", in f\n    code(a, b)\n";
        return findEvidence(text + used, held, wraps);
    };
    e = replaced(3, {2});
    CHECK(e.countsAsFinding() && e.where.ends_with("saver.py:3") && e.operation == "rename");
    CHECK(replaced(3, {5}).origin == Origin::Test);      // it deletes the file itself
    CHECK(replaced(5, {2}).origin == Origin::Test);      // the project makes no file call there
    CHECK(replaced(3, {8, 2}).origin == Origin::Test);   // called by another function of the test
    e = findEvidence((dir / "tests" / "test_wrap.py").string() + ":40: in test_save\n    save(a, b)\n" + (dir / "src" / "saver.py").string() + ":3: in save\n    os.replace(tmp, path)\n" + (dir / "tests" / "test_wrap.py").string() + ":2: in record\n    real(s, d)\nE   " + used, held, wraps);
    CHECK(e.countsAsFinding() && e.where.ends_with("saver.py:3"));
    // pytest quotes what a child process printed, traceback included
    e = findEvidence("tests\\test_wrap.py:12: in test_run\n    assert p.returncode == 0, p.stderr\nE   AssertionError: stderr=Traceback (most recent call last):\nE       File \"<string>\", line 5, in <module>\nE       File \"" + (dir / "src" / "saver.py").string() + "\", line 3, in save\nE         os.replace(tmp, path)\nE     " + used + "E     \nE   assert 1 == 0\n", held, wraps);
    CHECK(e.countsAsFinding() && e.where.ends_with("saver.py:3"));
    // the source lines of a traceback are not messages
    e = findEvidence("Traceback (most recent call last):\n  File \"D:\\w\\tests\\test_wrap.py\", line 62, in denied\n    raise PermissionError(errno.EACCES, 'Permission denied',\n                          'D:\\t\\pytest-0\\test_set0\\.env')\nValueError: 'D:\\\\t\\\\pytest-0\\\\test_set0\\\\.env'\n", held, wraps);
    CHECK(!e);
    CHECK(errorCode("raise OSError(errno.EACCES, 'x')").empty() && errorCode("EACCES: permission denied") == "EACCES");
    // unittest's assertRaises cuts the traceback off. The one before it says who was at work.
    const string gone = used.substr(0, used.find(" -> ")) + "\n";
    auto cut = [&](const string& file) {
        return findEvidence("Traceback (most recent call last):\n  File \"" + file + "\", line 3, in save\n    os.replace(tmp, path)\nPermissionError: denied\n\nDuring handling of the above exception, another exception occurred:\n\n"
                            "Traceback (most recent call last):\n  File \"C:\\Python312\\Lib\\shutil.py\", line 625, in _rmtree_unsafe\n    os.unlink(fullname)\n    ~~~~~~~~~^^^^^^^^^^\n" + gone + "\nDuring handling of the above exception, another exception occurred:\n\n" + gone, held, wraps);
    };
    e = cut((dir / "src" / "saver.py").string());
    CHECK(e.countsAsFinding() && e.operation == "delete" && e.where.empty());
    CHECK(!cut((dir / "tests" / "test_wrap.py").string()).countsAsFinding());
    // an error that the test raises itself is made up, whoever called it, and not the one to show
    std::ofstream(dir / "tests" / "test_raise.py") << "def denied(s, d):\n    raise PermissionError(EACCES, 'Permission denied', s)\n";
    const string raised = "Traceback (most recent call last):\n  File \"" + (dir / "src" / "saver.py").string() + "\", line 3, in save\n    os.replace(tmp, path)\n  File \"" + (dir / "tests" / "test_raise.py").string() + "\", line 2, in denied\n    raise PermissionError()\n" + used;
    Sources raises(dir.string());
    CHECK(!findEvidence(raised, held, raises));
    // so is the one that the project makes of it
    CHECK(!findEvidence(raised + "\nThe above exception was the direct cause of the following exception:\n\nTraceback (most recent call last):\n  File \"" + (dir / "src" / "saver.py").string() + "\", line 5, in save\n    raise type(e)(e.errno, path) from e\n" + gone, held, raises));
    e = findEvidence(raised + "\nDuring handling of the above exception, another exception occurred:\n\n" + gone, held, raises);
    CHECK(e.countsAsFinding() && e.where.empty());
    // a Rust test that returns its error: no line is printed, so the whole test function is read
    std::ofstream(dir / "tests" / "returns.rs") << "#[test]\nfn stores() -> R {\n    fs::write(&p, b\"x\")?;\n    store.put(&p)?;\n    Ok(())\n}\n\n#[test]\nfn moves() -> R {\n    fs::rename(&p, &q)?;\n    store.put(&p)?;\n    Ok(())\n}\n";
    Sources returns(dir.string());
    const string plain32 = "Error: Os { code: 32, kind: Uncategorized, message: \"used by another process\" }\n";
    CHECK(findEvidence(plain32, {}, returns, "stores").countsAsFinding() && !findEvidence(plain32, {}, returns, "moves").countsAsFinding());
    CHECK(!findEvidence(plain32, {}, returns, "elsewhere").countsAsFinding() && !findEvidence(plain32, {}, returns).countsAsFinding());
    const string plain5 = "Error: IOError(Os { code: 5, kind: PermissionDenied, message: \"Access is denied.\" })\n";
    CHECK(findEvidence(plain5, {}, returns, "stores").origin == Origin::Project && !findEvidence(plain5, {}, returns, "moves"));

    // JUnit XML starts with the message, which does not say what was called
    e = findEvidence("PermissionError: [WinError 32] being used by another process: 'D:\\\\t\\\\a.tmp'\n>   os.replace(a, b)\nE   PermissionError: [WinError 32] being used by another process: 'D:\\\\t\\\\a.tmp' -> 'D:\\\\t\\\\a'\n\nsrc\\main.py:9: PermissionError\n", {"D:\\t\\a.tmp"}, src);
    CHECK(e.operation == "rename" && e.where == "src\\main.py:9" && e.countsAsFinding());

    // An assertion that prints an error object: its place says nothing about the call
    std::ofstream(dir / "tests" / "test_cli.py") << "def test_run(tmp):\n    r = invoke(tmp)\n    assert r.exit_code == 0\n\n\ndef test_own(tmp):\n    r = attempt(lambda: os.rename(tmp, 'x'))\n    assert r.exit_code == 0\n";
    Sources cli(dir.string());
    const string quoted = "    args = ['D:\\\\t\\\\pytest-0\\\\a.tmp']\n>   assert r.exit_code == 0\nE   assert 1 == 0\nE    +  where 1 = <Result PermissionError(13, 'The process cannot access the file because it is being used by another process')>.exit_code\n\ntests\\test_cli.py:3: AssertionError\n";
    CHECK(findEvidence(quoted, {"D:\\t\\pytest-0\\a.tmp"}, cli, "test_run").countsAsFinding());
    e = findEvidence(quoted, {"D:\\t\\pytest-0\\a.tmp"}, cli, "test_own");
    CHECK(e && !e.countsAsFinding());
    // Every test has a file of this name in a folder of its own. The held one is in the folder of another test.
    e = findEvidence("called `Result::unwrap()` on an `Err` value: Io { path: \"C:\\\\t\\\\.tmpM2TReR\\\\prefs.json\", source: Os { code: 32, kind: Uncategorized, message: \"x\" } }\n", {"C:\\t\\.tmpLsm4rw\\prefs.json", "C:\\t\\.tmpM2TReR\\.tmpQ1w2E3"}, src);
    CHECK(e.heldPath.empty());
    auto heldFor = [&](const char* shown, const char* path) { return !findEvidence(string("EBUSY: resource busy or locked, rename '") + shown + "' -> 'b'\n", {path}, src).heldPath.empty(); };
    CHECK(!heldFor("C:\\t\\3\\.tmpM2TReR\\ws\\out\\fresh.bin", "C:\\t\\3\\.tmpLsm4rw\\ws\\out\\fresh.bin"));   // the difference may be further up
    CHECK(!heldFor("C:\\t\\3\\x\\a\\out\\fresh.bin", "C:\\t\\3\\x\\b\\out\\fresh.bin") && !heldFor("ws\\out\\fresh.bin", "C:\\t\\3\\a\\out\\fresh.bin"));
    CHECK(heldFor("ws\\out\\fresh.bin", "C:\\t\\3\\ws\\out\\fresh.bin") && heldFor(".\\out\\fresh.bin", "C:\\t\\3\\out\\fresh.bin") && heldFor("..\\out\\fresh.bin", "C:\\t\\3\\out\\fresh.bin"));
    CHECK(heldFor("C:\\Users\\RUNNER~1\\my app\\out\\fresh.bin", "C:\\Users\\runneradmin\\my app\\out\\fresh.bin") && heldFor("D:\\link\\out\\fresh.bin", "C:\\real\\out\\fresh.bin"));
    e = findEvidence("EPERM: operation not permitted, rename 'C:\\Users\\RUNNER~1\\prefs.json' -> 'b'\n", {"C:\\Users\\runneradmin\\prefs.json"}, src);
    CHECK(e.heldPath == "C:\\Users\\runneradmin\\prefs.json");
    CHECK(findEvidence("EPERM: operation not permitted, rename 'my app\\prefs.json' -> 'b'\n", {"C:\\Users\\my app\\prefs.json"}, src).heldPath == "C:\\Users\\my app\\prefs.json");
    // Vitest and Jest show what they compare as a difference. An error in it was caught, and the place is that of the assertion.
    e = findEvidence("expected Error: EPERM: operation not permitted, re... to match object\n+   \"message\": \"EPERM: operation not permitted, rename 'C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db' -> 'b'\",\n    at C:\\w\\test\\save.test.ts:129:5\n", {"C:\\Temp\\r1\\TestSave1\\001\\data.db"}, src);
    CHECK(e && e.countsAsFinding() && e.where.empty());
    // The line of the assertion tells who made the call: the test itself, or the project's function in it
    std::filesystem::create_directories(dir / "test");
    auto thrown = [&](const char* line) {
        std::ofstream(dir / "test" / "gone.test.ts") << "test('goes', () => {\n  save()\n  " << line << "\n})\nafterEach(() => { fs.rmSync(tmp) })\n";
        Sources fresh(dir.string());
        return findEvidence("AssertionError: expected [Function] to not throw an error but 'Error: EBUSY: resource busy...' was thrown\n\n- Expected:\nundefined\n\n+ Received:\n\"Error: EBUSY: resource busy or locked, unlink 'C:\\\\Temp\\\\r1\\\\TestSave1\\\\001\\\\data.db'\"\n\n \u276F test/gone.test.ts:3:59\n", {"C:\\Temp\\r1\\TestSave1\\001\\data.db"}, fresh);
    };
    CHECK(thrown("expect(() => uninstall(dir)).not.toThrow()").countsAsFinding() && thrown("expect(() => fs.unlinkSync(file)).not.toThrow()").origin == Origin::Test);
    std::filesystem::remove(dir / "test" / "gone.test.ts");
    // A hook of the test removes its folder with a function of the program. That is still the test's cleanup.
    auto byHook = [&](const char* removes, const string& calls, int line) {
        std::ofstream(dir / "src" / "folders.js") << "function remove(folder) {\n  " << removes << "\n}\n";
        std::ofstream(dir / "test" / "hook.test.js") << calls;
        Sources fresh(dir.string());
        return findEvidence("Error: EBUSY: resource busy or locked, unlink 'C:\\Temp\\r1\\TestSave1\\001\\data.db'\n    at Object.unlinkSync (node:fs:1904:11)\n    at remove (" + (dir / "src" / "folders.js").string() + ":2:6)\n    at Array.forEach (<anonymous>)\n    at Object.<anonymous> (" + (dir / "test" / "hook.test.js").string() + ":" + std::to_string(line) + ":29)\n", {"C:\\Temp\\r1\\TestSave1\\001\\data.db"}, fresh).origin;
    };
    const char* whole = "fs.rmSync(folder, { recursive: true, force: true });";
    CHECK(byHook(whole, "test('a', () => {\n  run();\n});\nafterEach(() => folders.forEach(remove));\n", 4) == Origin::Test);
    CHECK(byHook(whole, "describe('b', () => {\n  afterEach(() => {\n    jest.restoreAllMocks();\n    remove(folder);\n  });\n});\n", 4) == Origin::Test);
    CHECK(byHook(whole, "test('a', () => {\n  try {\n    run();\n  } finally {\n    remove(folder);\n  }\n});\n", 5) == Origin::Test);
    CHECK(byHook(whole, "afterEach(() => {\n  check();\n});\ntest('a', () => {\n  remove(folder);\n});\n", 5) == Origin::Project);
    CHECK(byHook("fs.unlinkSync(folder.lock);", "afterEach(() => folders.forEach(remove));\n", 1) == Origin::Project);   // the program's own file
    std::filesystem::remove(dir / "src" / "folders.js");
    std::filesystem::remove(dir / "test" / "hook.test.js");
    CHECK(findEvidence("EBUSY: resource busy or locked, rename 'C:\\Temp\\r1\\TestSave1\\001\\data.db' -> 'b'\n    at save (src/Store.tsx:12:5)\n    at test/Store.test.tsx:3:1\n", {"C:\\Temp\\r1\\TestSave1\\001\\data.db"}, src).where == "src/Store.tsx:12");
    e = findEvidence("  expected [Error: EPERM: operation not permitted, rename 'C:\\Temp\\r1\\TestSave1\\001\\data.db' -> 'b'] to be falsy\n      at Context.<anonymous> (test/expect.js:96:13)\n", {"C:\\Temp\\r1\\TestSave1\\001\\data.db"}, src);
    CHECK(e.countsAsFinding() && e.origin == Origin::Unknown);

    // pytest shows two failures of one test, first that of tearDown. Each error belongs to its own traceback.
    const string teardown = "tests\\test_a.py:82: in tearDown\n    self.temp_dir.cleanup()\n>   os.rmdir(path)\nE   OSError: [WinError 145] The directory is not empty: 'D:\\\\w\\\\a\\\\b'\n\nC:\\py\\Lib\\shutil.py:617: OSError\n";
    const string saving = "tests\\test_a.py:12: in test_save\n    save(p)\n>   os.replace(tmp, p)\nE   PermissionError: [WinError 5] Access is denied: 'D:\\\\w\\\\a\\\\b\\\\tmp1' -> 'D:\\\\w\\\\a\\\\b\\\\test.db'\n\nstore\\disk.py:35: PermissionError\n";
    held = {"D:\\w\\a\\b\\test.db"};
    for (const string& both : {teardown + saving, saving + teardown}) {
        e = findEvidence(both, held, src);
        CHECK(e.countsAsFinding() && e.operation == "rename" && e.where == "store\\disk.py:35");
    }
    CHECK(findEvidence(teardown, held, src).origin == Origin::Test);
    // In JUnit XML the message comes first. It is that of the last error, here a cleanup after an error the test expects.
    const string message = "PermissionError: [WinError 32] in use: 'D:\\\\w\\\\a\\\\b\\\\test.db'";
    e = findEvidence(message + "\ntests\\test_a.py:12: in test_type\n    load(p)\n>   raise ValueError(kind)\nE   ValueError: x\n\nstore\\disk.py:171: ValueError\n\nDuring handling of the above exception, another exception occurred:\n\n>   os.remove(p)\nE   " + message + "\n\ntests\\test_a.py:18: PermissionError\n", held, src);
    CHECK(e.origin == Origin::Test && e.where == "tests\\test_a.py:18");
    // The test compares what the program printed. The traceback shows the assertion, not the call that failed.
    std::filesystem::path py = std::filesystem::temp_directory_path() / "rsheldfile-unit-py";
    std::filesystem::create_directories(py / "tests");
    std::ofstream(py / "tests" / "test_a.py") << "def test_check(tmp_path):\n    out = run(tmp_path)\n    assert out == ''\n\n\ndef test_clean(tmp_path):\n    os.remove(tmp_path / 'x')\n    assert log == ''\n";
    Sources tests(py.string());
    const string printed = "[WinError 32] in use: 'D:\\\\w\\\\a\\\\b\\\\test.db'";
    const string differs = "tests\\test_a.py:3: in test_check\n    assert out == ''\nE   AssertionError: assert 'Error: [WinError 32]...' == ''\nE     \nE     + Error:\nE     +    " + printed + "\n\ntests\\test_a.py:3: AssertionError\n";
    e = findEvidence(differs, held, tests, "test_check");
    CHECK(e.countsAsFinding() && e.origin == Origin::Unknown && e.where.empty());
    CHECK(!findEvidence(differs, held, tests, "test_clean").countsAsFinding());
    const string code = "tests\\test_a.py:3: in test_check\n    assert code == 0\nE   assert 3 == 0\n\ntests\\test_a.py:3: AssertionError\n---------------------------- Captured stdout call -----------------------------\nError: " + printed + "\n";
    e = findEvidence(code, held, tests, "test_check");
    CHECK(e.countsAsFinding() && e.where.empty());
    CHECK(!findEvidence(code, held, tests, "test_clean").countsAsFinding());
    // Python draws a margin around the tracebacks of an ExceptionGroup
    string group = "  + Exception Group Traceback (most recent call last):\n  |   File \"D:\\site\\_pytest\\runner.py\", line 353, in from_call\n  |     result = func()\n  | ExceptionGroup: errors (1 sub-exception)\n  +-+---------------- 1 ----------------\n"
                         "    | Traceback (most recent call last):\n    |   File \"D:\\w\\tests\\test_a.py\", line 7, in worker\n    |     with tempfile.TemporaryDirectory() as d:\n    |   File \"C:\\py\\Lib\\tempfile.py\", line 911, in onexc\n    |     _os.unlink(path)\n    | PermissionError: " + printed + "\n    +------------------------------------\n";
    e = findEvidence(group, held, tests, "test_clean");
    CHECK(e.origin == Origin::Test && e.where == "D:\\w\\tests\\test_a.py:7" && e.line.starts_with("PermissionError"));
    group.replace(group.find("tests\\test_a.py"), 15, "store\\disk.py");
    CHECK(findEvidence(group, held, tests, "test_clean").where == "D:\\w\\store\\disk.py:7");
    // the same in JUnit XML: pytest with junit_logging, then unittest-xml-reporting
    const string asserted = "<testcase classname=\"tests.test_a\" name=\"test_check\"><failure message=\"assert 3 == 0\">out = 3\n\n&gt;   assert code == 0\nE   assert 3 == 0\n\ntests\\test_a.py:3: AssertionError</failure>";
    for (const char* tag : {"system-out", "system-err"}) {
        const string text = readJunit(asserted + "<" + tag + ">--------------------------------- Captured Err ---------------------------------\nError: " + printed + "\n\n</" + tag + "></testcase>").tests[0].detail;
        e = findEvidence(text, held, tests, "test_check");
        CHECK(e.countsAsFinding() && e.origin == Origin::Unknown && e.where.empty());
        CHECK(!findEvidence(text, held, tests, "test_clean").countsAsFinding());
    }
    // The message at the top is that of the traceback, without the name of the error
    const string removed = readJunit("<testcase classname=\"tests.test_a.T\" name=\"test_check\"><error type=\"PermissionError\" message=\"" + printed + "\"><![CDATA[Traceback (most recent call last):\n  File \"D:\\w\\tests\\test_a.py\", line 9, in tearDown\n    os.unlink(self.path)\n    ~~~~~~~~~^^^^^^^^^^^\nPermissionError: " + printed + "\n]]></error></testcase>").tests[0].detail;
    e = findEvidence(removed, held, tests, "test_check");
    CHECK(e.origin == Origin::Test && e.operation == "delete" && e.where == "D:\\w\\tests\\test_a.py:9");
    const string listed = readJunit("<testcase classname=\"tests.test_a.T\" name=\"test_check\"><failure type=\"AssertionError\" message=\"3 != 0\"><![CDATA[Traceback (most recent call last):\n  File \"tests\\test_a.py\", line 3, in test_check\n    self.assertEqual(code, 0)\nAssertionError: 3 != 0\n]]></failure>\n<system-out><![CDATA[Error: " + printed + "\n]]></system-out></testcase>").tests[0].detail;
    CHECK(findEvidence(listed, held, tests, "test_check").countsAsFinding());
    CHECK(!findEvidence(listed, held, tests, "test_clean").countsAsFinding());
    std::filesystem::remove_all(py);
    // Node: file URLs and the deepest frame first
    held = {"D:\\w\\test.db"};
    e = findEvidence(R"(      error: "EPERM: operation not permitted, rename 'D:\\w\\test.db~' -> 'D:\\w\\test.db'"
      stack: |-
        Object.renameSync (node:fs:1012:11)
        save (file:///D:/w/lib/storage.js:40:9)
        TestContext.<anonymous> (file:///D:/w/test/a.test.js:3:54)
)", held, src);
    CHECK(e.operation == "rename" && e.origin == Origin::Project && e.where == "D:/w/lib/storage.js:40");
    e = findEvidence("  EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'\n      at Object.unlinkSync (node:fs:1948:11)\n      at Context.<anonymous> (test\\a.js:1:81)\n", held, src);
    CHECK(e.operation == "delete" && e.origin == Origin::Test);
    // the test's hook deletes with a package: the deepest frame is in node_modules, but the call is the test's
    const char* library = "  EBUSY: resource busy or locked, %s 'D:\\w\\test.db'\n      at Object.rmSync (node:fs:1215:18)\n      at Object.removeSync [as removeSync] (D:\\w\\node_modules\\fs-extra\\lib\\remove\\index.js:11:6)\n      at Object.<anonymous> (D:\\w\\%s:9:6)\n      at new Promise (<anonymous>)\n      at _callCircusHook (D:\\w\\node_modules\\jest-circus\\build\\run.js:281:40)\n";
    auto through = [&](const char* call, const char* file) {
        char text[900];
        snprintf(text, sizeof text, library, call, file);
        return findEvidence(text, held, src);
    };
    CHECK(through("rm", "test\\a.js").origin == Origin::Test);
    e = through("rm", "lib\\storage.js");
    CHECK(e.countsAsFinding() && contains(e.where, "storage.js:9"));
    CHECK(through("rm", "test-utils\\tmp.ts").origin == Origin::Test && through("rm", "src\\testing\\tmp.ts").origin == Origin::Test);   // the tests' helpers
    CHECK(through("rm", "src\\latest\\tmp.ts").origin == Origin::Project && through("rm", "src\\test-plan.ts").origin == Origin::Project);
    // the error has no stack, and below it stands a warning of the program with the stack of another error
    e = findEvidence("Error: EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'\n----\nSerialized Error: { errno: -4082, code: 'EBUSY', syscall: 'unlink', path: 'D:\\w\\test.db' }\n[urls] Could not read the file: SyntaxError: Expected ',' in JSON at position 31\n    at JSON.parse (<anonymous>)\n    at readUrls (D:/w/lib/storage.js:43:29)\n    at D:/w/test/a.test.js:209:12\n", held, src);
    CHECK(e && !e.countsAsFinding());
    e = findEvidence("Error: EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'\nSyntaxError: Expected ',' in JSON at position 31\n    at readUrls (D:/w/lib/storage.js:43:29)\n", held, src);
    CHECK(e && !e.countsAsFinding());
    // no stack: a delete proves nothing, a rename does
    e = findEvidence("  Error: EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'\n", held, src);
    CHECK(e && !e.countsAsFinding());
    // the test's afterEach deletes its folder; the stack ends inside Node, and the code stands on a line of its own
    e = findEvidence(R"(  type: 'test'
  failureType: 'hookFailed'
  error: "EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'"
  code: 'EBUSY'
  stack: |-
    unlinkSync (node:fs:1948:11)
    rimrafSync (node:internal/fs/rimraf:196:7)
)", held, src);
    CHECK(e.operation == "delete" && e.origin == Origin::Test);
    // Node's promises give no place. If no test file deletes anything, the project did.
    auto promise = [&](const char* body) {
        std::filesystem::path js = std::filesystem::temp_directory_path() / "rsheldfile-unit-js";
        std::filesystem::create_directories(js / "test");
        std::ofstream(js / "test" / "a.js") << body;
        std::ofstream(js / "index.js") << "await fs.promises.unlink(p);\n";
        Sources files(js.string());
        bool counts = findEvidence("  Error: EBUSY: resource busy or locked, unlink 'D:\\w\\test.db'\n", held, files).countsAsFinding();
        std::filesystem::remove_all(js);
        return counts;
    };
    CHECK(promise("it('rmfr', async () => { await dir.rmfr(p); });\n"));
    CHECK(!promise("after(() => fs.rmSync(d, { recursive: true }));\n") && !promise("const { rm } = require('fs/promises');\nawait rm(d);\n") && !promise("const rimraf = require('rimraf');\n"));
    CHECK(!promise("import { withDir } from 'tmp-promise';\n") && !promise("import { temporaryDirectoryTask } from \"tempy\";\n"));   // these delete the folder after the test
    CHECK(promise("import { template } from './template.js';\n"));
    e = findEvidence("  Error: EBUSY: resource busy or locked, rename 'D:\\w\\test.db' -> 'D:\\w\\old.db'\n", held, src);
    CHECK(e.countsAsFinding());
    std::filesystem::remove_all(dir);
}

static Run run(const string& holder, std::vector<TestResult> tests, int held = 1) {
    Run r;
    r.holder = holder;
    r.results.tests = std::move(tests);
    r.held = holder.empty() ? 0 : held;
    r.heldPaths = {"C:\\t\\one\\two\\a.dat"};
    for (auto& t : r.results.tests) r.output += t.detail;
    return r;
}

static void comparing() {
    // Node's details start with the time and the kind of the test
    CHECK(bestHint("  ---\n  duration_ms: 8.1\n  type: 'test'\n  location: 'C:\\a.cjs:66:3'\n  failureType: 'testCodeFailure'\n  error: |-\n    Expected values to be strictly equal:\n    \n    true !== false\n    \n  code: 'ERR_ASSERTION'\n") == "Expected values to be strictly equal: true !== false");
    CHECK(bestHint("  ---\n  duration_ms: 8.1\n  failureType: 'testCodeFailure'\n  error: 'removal failed'\n  code: 'X'\n") == "removal failed");
    Sources src("does-not-exist");
    // Python writes "测试" as "\\u6d4b\\u8bd5" where the code page does not have it.
    Run named = run("strict", {{"a", Status::Fail, "OSError: [WinError 32] in use: 'C:\\\\t\\\\\\u6d4b\\u8bd52\\\\\\xe9\\U0001f600.txt' -> 'C:\\\\t\\\\b'"}});
    named.heldPaths = {"C:\\t\\\u6d4b\u8bd52\\\u00e9\U0001f600.txt"};
    spellNames(named);
    CHECK(contains(named.results.tests[0].detail, "\u6d4b\u8bd52") && findEvidence(named.results.tests[0].detail, named.heldPaths, src).heldPath == named.heldPaths[0]);
    // Mocha runs no more tests of a suite after one of its hooks failed.
    auto hook = [&](const char* title, const char* call) {
        Run all = run("", {}), cut = run("strict", {});
        all.results = readTap("ok 1 store all keys()\nok 2 store all length()\nok 3 store ttl\n1..3\n");
        cut.results = readTap("ok 1 store all keys()\nnot ok 2 store all " + string(title) + "\n  EBUSY: resource busy or locked, " + call + " 'C:\\t\\one\\a.dat'" + (string(call) == "rename" ? " -> 'b'" : "") + "\nok 2 store ttl\n1..2\n");
        cut.heldPaths = {"C:\\t\\one\\a.dat"};
        return compare({all}, {cut}, src);
    };
    Verdict v = hook("\"after each\" hook for \"keys()\"", "rename");
    CHECK(v.unfinished.empty() && v.findings.size() == 1 && v.findings[0].test == "store all length()");
    v = hook("\"before all\" hook", "rename");
    CHECK(v.unfinished.empty() && v.findings.size() == 1);
    v = hook("keeps \"after each\" value", "rename");   // a test, not a hook
    CHECK(v.unfinished.size() == 1 && v.findings.empty());
    const string bad = "  Error: EBUSY: resource busy or locked, rename 'C:\\t\\one\\two\\a.dat' -> 'b'\n";
    const Status P = Status::Pass, F = Status::Fail;
    std::vector<Run> plain = {run("", {{"a", P, ""}, {"b", P, ""}, {"flaky", P, ""}, {"c", P, ""}, {"p", P, ""}, {"p/x", P, ""}, {"broken", F, ""}}),
                              run("", {{"a", P, ""}, {"b", P, ""}, {"flaky", F, ""}, {"c", P, ""}, {"p", P, ""}, {"p/x", P, ""}, {"broken", F, ""}})};
    std::vector<Run> held = {run("strict", {{"a", F, bad}, {"b", F, "expected 1, got 2"}, {"flaky", F, bad}, {"c", F, bad}, {"p", F, ""}, {"p/x", F, bad}, {"broken", F, bad}}),
                             run("strict", {{"a", F, bad}, {"b", F, "expected 1, got 2"}, {"flaky", F, bad}, {"c", P, ""}, {"p", F, ""}, {"p/x", F, bad}, {"broken", F, bad}})};
    v = compare(plain, held, src);
    CHECK(v.stable == 5);
    CHECK(v.findings.size() == 2 && v.findings[0].test == "a" && v.findings[1].test == "p/x");
    CHECK(v.unclear.size() == 1 && v.unclear[0].test == "b");
    CHECK(v.unsteady.size() == 1 && v.unsteady[0].test == "c");
    string text = report({}, plain, v);
    CHECK(contains(text, "  c\n    failed in  1 of 2 runs\n") && contains(text, "that file made it fail"));
    CHECK(contains(text, "2 of 5 steady tests failed only while a file was held.\n1 more failed in some held runs and passed in others.\n"));
    // what such a test printed is shown, and a test that printed nothing says so
    std::vector<Run> now = {run("strict", {{"a", F, ""}, {"b", F, "expected 1, got 2"}}), run("strict", {{"a", F, ""}, {"b", P, ""}})};
    text = report({}, plain, compare({run("", {{"a", P, ""}, {"b", P, ""}})}, now, src));
    CHECK(contains(text, "output     expected 1, got 2\n") && contains(text, "  a\n    holder     strict\n    output     none for this test\n"));
    Verdict none = v;
    none.findings.clear();
    CHECK(contains(report({}, plain, none), "No failure was tied to a held file in every run in 5 steady tests."));
    CHECK(v.exitCode() == 1);

    // the last plain run stopped early: a test without a result was not proven wrong
    Verdict early = v;
    size_t before = early.findings.size();
    confirm(early, run("", {{"b", P, ""}}));
    CHECK(early.findings.size() == before && early.stillFailing.empty() && early.unchecked > 0);
    CHECK(contains(report({}, plain, early), "The last plain run gave no result for "));
    // a mess left behind is not a finding
    confirm(v, run("", {{"a", F, ""}, {"b", P, ""}, {"p/x", P, ""}}));
    CHECK(v.findings.size() == 1 && v.findings[0].test == "p/x");
    CHECK(v.stillFailing.size() == 1);

    // nothing held is not a pass
    v = compare(plain, {run("strict", {{"a", P, ""}}, 0), run("strict", {{"a", P, ""}}, 0)}, src);
    CHECK(v.notTested.size() == 1 && v.exitCode() == 2);
    CHECK(contains(report({}, plain, v), "NOT TESTED with the strict holder"));

    // a held run leaves a file in the project, and then the runner stops before the first test
    Run first = run("strict", {{"a", P, ""}, {"b", P, ""}}, 1), second = run("strict", {}, 0), usually = run("", {{"a", P, ""}, {"b", P, ""}});
    usually.record.temp = "C:\\t\\1";
    first.record.temp = "C:\\t\\3";
    usually.record.events = {{FileEvent::Added, 1, "C:\\w\\tmp\\package.json", {}}, {FileEvent::Removed, 2, "C:\\w\\tmp\\package.json", {}}, {FileEvent::Added, 1, "C:\\w\\out.log", {}}};
    first.record.events = {{FileEvent::Added, 1, "C:\\w\\tmp\\package.json", {}}, {FileEvent::Added, 1, "C:\\w\\out.log", {}}, {FileEvent::Added, 1, "C:\\t\\3\\x.json", {}}};
    second.output = "Cannot parse package.json\n";
    v = compare({usually}, {first, second}, src);
    CHECK(v.notTested.empty() && v.gaveNothing.size() == 1 && v.exitCode() == 2 && v.behind == std::vector<string>{"C:\\w\\tmp\\package.json"});
    for (Run* lossy : {&usually, &first}) {   // it may be gone, and nobody was told
        lossy->lostEvents = 1;
        CHECK(compare({usually}, {first, second}, src).behind.empty());
        lossy->lostEvents = 0;
    }
    CHECK(contains(report({}, {usually, first, second}, v), "Delete them before the next run") && contains(report({}, {usually, first, second}, v), "Cannot parse package.json"));
    // the runner ran tests and did not name them
    auto advice = [&](const char* format, const char* output) {
        Run r = run("", {{format == string("command") ? "(the whole command)" : "t.py::test_a", format == string("command") ? P : F, ""}});
        r.results.format = format;
        r.output = output;
        return report({}, {r}, compare({r}, {}, src));
    };
    CHECK(contains(advice("pytest", "tests/test_a.py ..F [100%]\n==== 1 failed, 151 passed, 2 skipped in 5.41s ====\n"), "Run it with -rA"));
    CHECK(contains(advice("command", "...\n3 passed in 0.12s\n"), "Run it with -rA"));
    CHECK(contains(advice("command", "ok  \texample.com/kv\t0.120s\n"), "Run it with -v or -json"));
    CHECK(contains(advice("command", "...\nRan 3 tests in 0.120s\n\nOK\n"), "unittest did not name"));
    CHECK(contains(advice("command", "Tests:       4 passed, 4 total\n"), "--reporters=jest-junit") && contains(advice("command", " Test Files  2 passed (2)\n"), "--reporter=junit"));
    CHECK(!contains(advice("command", "checks passed in all folders\n"), "Run it with"));

    // tests that vanish are not a pass either
    plain = {run("", {{"a", P, ""}, {"b", P, ""}})};
    v = compare(plain, {run("strict", {{"a", P, ""}}), run("strict", {{"a", P, ""}, {"b", Status::Started, ""}})}, src);
    CHECK(v.unfinished.size() == 1 && v.unfinished[0].test == "b" && v.exitCode() == 2);

    // but a test that the last plain run does not know either has a name that changes from run to run
    Verdict names = v;
    confirm(names, run("", {{"a", P, ""}, {"c", P, ""}}));
    CHECK(names.unfinished.empty() && names.renamed == 1 && names.exitCode() == 0);
    CHECK(contains(report({}, plain, names), "1 test was left out, because its name changes from run to run.\n"));
    names = v;
    confirm(names, run("", {{"a", P, ""}}));   // that run stopped early as well
    CHECK(names.unfinished.size() == 1 && names.renamed == 0);

    // a crash that names a held file is a finding, whichever test was running
    Run c1 = run("strict", {{"a", P, ""}}), c2 = run("strict", {{"b", P, ""}});
    c1.output = c2.output = "panic: store: rename C:\\t\\one\\two\\a.dat C:\\t\\one\\b: Access is denied.\n\ngoroutine 7 [running]:\npanic({0x6b, 0x56})\n\tC:/go/src/runtime/panic.go:859 +0x125\nstore.(*DB).Save(...)\n\tC:/p/store.go:40 +0x25\n";
    v = compare(plain, {c1, c2}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].evidence.where == "C:/p/store.go:40" && v.exitCode() == 1);

    // all quiet
    v = compare(plain, {run("shared", {{"a", P, ""}, {"b", P, ""}})}, src);
    CHECK(v.exitCode() == 0);
    CHECK(contains(report({}, plain, v), "No failure was tied to a held file in 2 steady tests."));
}

static void blocked() {
    CHECK(nameShape("data.tmp-20413") == nameShape("DATA.tmp-7"));
    CHECK(nameShape(".tmpAbCdEf") == nameShape(".tmpzzzzzz") && nameShape("tmpav40crtq.txt") == nameShape("tmp_b3dkqxz.txt"));
    CHECK(nameShape("3f2a9c1be0.json") == nameShape("77aa01c9ff2.json"));
    // a time in hexadecimal digits: long or short, and sometimes without a letter
    CHECK(nameShape(".s.json.tmp-1432-2-14484b58-0") == nameShape(".s.json.tmp-1432-11-2e5d88-0") && nameShape("s.tmp-2e5d88") == nameShape("s.tmp-14484958"));
    // six random letters and digits, as Rust's tempfile puts between a prefix and a suffix
    CHECK(nameShape(".test.txt.1J0uZS.tmp") == nameShape(".test.txt.xUjkfK.tmp") && nameShape("save-3zHnkH") == nameShape("save-oxym8e"));
    // Python's mkstemp(prefix=".a.html.", suffix=".tmp"): eight characters, maybe with "_" and without a digit
    CHECK(nameShape(".a.html.uknokjnt.tmp") == nameShape(".a.html.jrg5w8sm.tmp") && nameShape(".a.html.vqm_bk3r.tmp") == nameShape(".a.html.099_2k8w.tmp"));
    CHECK(nameShape(".log-uknokjnt.tmp") == nameShape(".log-3d46zm5c.tmp") && nameShape(".a.html.uknokjnt.tmp") != nameShape(".b.html.uknokjnt.tmp"));
    CHECK(nameShape(".a.svg.0w2u1he_.svg") == nameShape(".a.svg.262t7e4e.svg") && nameShape(".a.svg.uknokjnt.svg") == nameShape(".a.svg._f2of91s.svg"));   // NamedTemporaryFile(suffix=target.suffix)
    CHECK(nameShape(".cli-8f1x_275.part") == nameShape(".cli-uknokjnt.part") && nameShape(".a.md.8x9y_sqz") == nameShape(".a.md.43tsd8wx"));
    CHECK(nameShape(".a.svg.settings.png") != nameShape(".a.svg.messages.png") && nameShape(".a.json.settings") != nameShape(".a.json.messages"));
    CHECK(nameShape("a.settings.tmp") != nameShape("a.messages.tmp") && nameShape(".settings.tmp") != nameShape(".messages.tmp"));
    CHECK(nameShape("config.tmp") != nameShape("backup.tmp") && nameShape(".config.json") != nameShape(".backup.json"));
    CHECK(nameShape(".x-tmp-7e0-973659f9b202e7e7.a") == nameShape(".x-tmp-814-2bff4acebd5112fb.a"));   // a process number
    CHECK(nameShape("sha256.txt") != nameShape("sha.txt") && nameShape("v2.tmp") != nameShape("14.tmp"));
    CHECK(nameShape("template.txt") != nameShape("tempfile.txt") && nameShape("tmpl.c") != nameShape("tmpx.c"));

    using E = FileEvent;
    auto added = [](long long ms, const char* p) { return E{E::Added, ms, p, {}}; };
    auto renamed = [](long long ms, const char* a, const char* b) { return E{E::Renamed, ms, a, b}; };
    Record plain{{added(1, "C:\\t\\1\\x\\db.json"), added(5, "C:\\t\\1\\x\\db.json.tmp-11"), renamed(6, "C:\\t\\1\\x\\db.json.tmp-11", "C:\\t\\1\\x\\db.json")}, {}, false};
    Record held{{added(1, "C:\\t\\3\\x\\db.json"), added(5, "C:\\t\\3\\x\\db.json.tmp-29")}, {{"C:\\t\\3\\x\\db.json", 2, 202}}, true};
    auto b = blockedRenames({&plain, &plain}, held);
    CHECK(b.size() == 1 && b[0].onto && b[0].sure && b[0].blocker == "C:\\t\\3\\x\\db.json");

    Record r = held;
    r.holds[0].to = 3;   // let go before the temp file was there
    CHECK(blockedRenames({&plain}, r).empty());
    r = held;
    r.holds[0].path = "C:\\t\\3\\y\\db.json";   // another folder
    CHECK(blockedRenames({&plain}, r).empty());
    r = held;
    r.events.push_back(renamed(250, "C:\\t\\3\\x\\db.json.tmp-29", "C:\\t\\3\\x\\db.json"));   // a retry worked
    CHECK(blockedRenames({&plain}, r).empty());
    r = held;
    r.events.push_back(added(100, "C:\\t\\3\\x\\db.json.tmp-30"));   // a retry with a new name worked
    r.events.push_back(renamed(250, "C:\\t\\3\\x\\db.json.tmp-30", "C:\\t\\3\\x\\db.json"));
    CHECK(blockedRenames({&plain}, r).empty());
    CHECK(blockedRenames({&plain, &held}, held).empty());   // does not always happen in the plain runs

    // the same temp name twice: the first rename worked, the second did not
    r = held;
    r.events.insert(r.events.end(), {renamed(6, held.events[1].path.c_str(), "C:\\t\\3\\x\\db.json"), added(30, held.events[1].path.c_str())});
    CHECK(blockedRenames({&plain}, r).size() == 1);

    // the file itself is held: only the strict holder is in its way
    r = held;
    r.holds = {{"C:\\t\\3\\x\\db.json.tmp-29", 5, 205}};
    CHECK(blockedRenames({&plain}, r).empty());
    r.allowDelete = false;
    b = blockedRenames({&plain}, r);
    CHECK(b.size() == 1 && !b[0].onto);

    // the first temp file is held, gets its final name and is in the way of the second one
    r = held;
    r.holds = {{"C:\\t\\3\\x\\db.json.tmp-28", 1, 201}};
    r.events = {added(1, "C:\\t\\3\\x\\db.json.tmp-28"), renamed(2, "C:\\t\\3\\x\\db.json.tmp-28", "C:\\t\\3\\x\\db.json"), added(5, "C:\\t\\3\\x\\db.json.tmp-29")};
    CHECK(blockedRenames({&plain}, r).empty());
    followRenames(r);
    b = blockedRenames({&plain}, r);
    CHECK(b.size() == 1 && b[0].onto && b[0].blocker == "C:\\t\\3\\x\\db.json");
    CHECK(r.holds.size() == 2 && r.holds[1].from == 2 && r.holds[1].to == 201);
    CHECK(r.holds[0].to == 2);   // nothing has the old name any more
    // a log that is rotated again and again within one hold, each file up to its fourth name
    Record rotated;
    long long now = 0;
    auto named = [](int n) { return "C:\\t\\3\\app.log" + (n ? "." + std::to_string(n) : string()); };
    for (int i = 0; i < 12; i++) {
        for (int k = std::min(i, 4); k-- > 0;) rotated.events.push_back({E::Renamed, ++now, named(k), named(k + 1)});
        rotated.events.push_back({E::Added, ++now, named(0), {}});
        rotated.holds.push_back({named(0), now, now + 200});
    }
    followRenames(rotated);
    CHECK(rotated.holds.size() < 60);
    // a held file whose name changes in nothing but the case, and then to another one
    Record letters{{renamed(2, "C:\\t\\3\\Data.tmp", "C:\\t\\3\\data.tmp"), renamed(3, "C:\\t\\3\\data.tmp", "C:\\t\\3\\data.db")}, {{"C:\\t\\3\\Data.tmp", 1, 201}}, true};
    followRenames(letters);
    CHECK(letters.holds.size() == 3 && letters.holds.back().path == "C:\\t\\3\\data.db" && letters.holds.back().to == 201);
    r.holds.resize(1);
    r.holds[0].to = 1;   // let go before the rename
    followRenames(r);
    CHECK(r.holds.size() == 1);

    // a folder with a held file in it
    auto asFolder = [](E e) { e.folder = true; return e; };
    Record folder{{asFolder(added(1, "C:\\t\\1\\snap.12")), asFolder(renamed(4, "C:\\t\\1\\snap.12", "C:\\t\\1\\snap"))}, {}, true};
    Record stays{{asFolder(added(1, "C:\\t\\3\\snap.77"))}, {{"C:\\t\\3\\snap.77\\meta", 2, 202}}, true};
    b = blockedRenames({&folder}, stays);
    CHECK(b.size() == 1 && b[0].blocker == "C:\\t\\3\\snap.77\\meta" && b[0].targets.empty());
    // files with such a name are renamed, folders are not
    for (E& e : folder.events) e.folder = false;
    CHECK(blockedRenames({&folder}, stays).empty());

    // The same test with other arguments renames such a file, this one never does.
    Record cases{{added(1, "C:\\t\\1\\case0\\src.txt"), renamed(2, "C:\\t\\1\\case0\\src.txt", "C:\\t\\1\\case0\\dest"), added(3, "C:\\t\\1\\case4\\src.txt")}, {}, false, "C:\\t\\1"};
    auto inCase = [&](const string& name) { return Record{{added(1, ("C:\\t\\3\\" + name + "\\src.txt").c_str())}, {{"C:\\t\\3\\" + name + "\\src.txt", 1, 201}}, false, "C:\\t\\3"}; };
    CHECK(blockedRenames({&cases, &cases}, inCase("case0")).size() == 1 && blockedRenames({&cases, &cases}, inCase("case7")).size() == 1);
    CHECK(blockedRenames({&cases, &cases}, inCase("case4")).empty());

    // a log that is renamed now and then: worth showing, no proof
    Record log{{added(1, "C:\\p\\a.log"), renamed(4, "C:\\p\\a.log", "C:\\p\\a.1.log"), added(5, "C:\\p\\b.log")}, {}, true};
    b = blockedRenames({&log}, {{added(1, "C:\\p\\a.log")}, {{"C:\\p\\a.log", 1, 201}}, false});
    CHECK(b.size() == 1 && b[0].sure && b[0].targets.size() == 1 && b[0].targets[0] == "a.1.log");
    log.events.push_back(added(9, "C:\\p\\a.log"));
    b = blockedRenames({&log}, {{added(1, "C:\\p\\a.log")}, {{"C:\\p\\a.log", 1, 201}}, false});
    CHECK(b.size() == 1 && !b[0].sure);

    // the same name in a folder where the plain runs never rename it, and in one they do not know
    log.events.back() = added(9, "C:\\q\\a.log");
    CHECK(blockedRenames({&log}, {{added(1, "C:\\q\\a.log")}, {{"C:\\q\\a.log", 1, 201}}, false}).empty());
    b = blockedRenames({&log}, {{added(1, "C:\\p\\a.log")}, {{"C:\\p\\a.log", 1, 201}}, false});
    CHECK(b.size() == 1 && b[0].sure);
    b = blockedRenames({&log}, {{added(1, "C:\\new\\a.log")}, {{"C:\\new\\a.log", 1, 201}}, false});
    CHECK(b.size() == 1 && !b[0].sure);
}

// Failures whose output hides the error or the file
static void hidden() {
    auto dir = std::filesystem::temp_directory_path() / "rsheldfile-unit";
    std::filesystem::create_directories(dir / "src");
    std::ofstream(dir / "src" / "disk.rs") << "fn a() {\n    save(&p).unwrap();\n}\n";
    Sources src(dir.string());
    using E = FileEvent;
    const char* five = "thread 'x' panicked at src\\disk.rs:2:15:\ncalled `Result::unwrap()` on an `Err` value: Os { code: 5, kind: PermissionDenied, message: \"Access is denied.\" }\n";
    auto run = [&](const char* holder, std::vector<TestResult> tests, std::vector<std::string> folders) {
        Run r;
        r.holder = holder;
        r.results.tests = tests;
        std::string root = *holder ? "C:\\t\\3\\" : "C:\\t\\1\\";
        r.roots = {"C:\\t\\3"};
        r.record.allowDelete = true;
        for (auto& f : folders) {
            std::string target = root + f + "\\db.json", temp = target + ".tmp-5";
            r.record.events.push_back({E::Added, 1, target, {}});
            r.record.events.push_back({E::Added, 9, temp, {}});
            if (*holder) r.record.holds.push_back({target, 1, 201});
            else r.record.events.push_back({E::Renamed, 10, temp, target});
            r.heldPaths.push_back(target);
        }
        r.held = *holder ? 5 : 0;
        return r;
    };
    auto P = Status::Pass, F = Status::Fail;
    std::vector<Run> plain = {run("", {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", P, ""}}, {"one"})};
    // pytest: the folder of a test whose parameter has "::" in it, also with the name that JUnit XML gives
    for (const char* own : {"", "test_save[::1]", "test_save[a b]"}) {
        const std::string name = *own ? std::string("tests.test_net.") + own : "tests/test_net.py::test_save[::1]", folder = contains(name, "a b") ? "test_save_a_b_0" : "test_save___1_0";
        auto one = [&](const char* holder, Status s) { return run(holder, {{name, s, "assert 1 == 2\n", own}}, {folder}); };
        Verdict v = compare({one("", P)}, {one("shared", F)}, src);
        CHECK(v.findings.size() == 1 && !v.findings[0].moved.empty());
        // The test renames a file itself, so the project is not to blame.
        std::filesystem::create_directories(dir / "tests");
        std::ofstream(dir / "tests" / "test_net.py") << "def test_save(tmp_path, a):\n    os.replace(tmp_path / 'db.json.tmp-5', tmp_path / 'db.json')\n";
        Sources fresh(dir.string());
        CHECK(compare({one("", P)}, {one("shared", F)}, fresh).findings.empty());
        std::filesystem::remove_all(dir / "tests");
    }

    // error 5 without a file name, and a rename onto a held file that did not happen
    Verdict v = compare(plain, {run("shared", {{"a", F, five}, {"b", P, ""}}, {"one"})}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].test == "a" && v.findings[0].evidence.operation == "rename" && v.findings[0].evidence.heldPath == "C:\\t\\3\\one\\db.json");
    CHECK(contains(report({}, plain, v), "rename failed with error 5, shared holder"));
    CHECK(compare(plain, {run("shared", {{"a", F, "no reason"}, {"b", P, ""}}, {"one"})}, src).unexplained.contains("shared") && compare(plain, {run("shared", {{"a", F, "no reason"}, {"b", P, ""}}, {})}, src).unexplained.empty());
    // Two renames did not happen. One is this test's, but nothing says which.
    v = compare(plain, {run("shared", {{"a", F, five}, {"b", P, ""}}, {"one", "two"})}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].evidence.heldPath.empty());
    // the same error with every rename done has another cause
    v = compare(plain, {run("shared", {{"a", F, five}, {"b", P, ""}}, {})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1 && contains(v.unclear[0].hint, "code: 5"));
    // in the plain runs one such file is never renamed, so one of the blocked renames may be that file's
    std::vector<Run> idle = plain;
    idle[0].record.events.push_back({E::Added, 20, "C:\\t\\1\\one\\db.json.tmp-6", {}});
    CHECK(compare(idle, {run("shared", {{"a", F, five}, {"b", P, ""}}, {"one"})}, src).findings.empty());
    CHECK(compare(idle, {run("shared", {{"a", F, five}, {"b", P, ""}}, {"one", "two"})}, src).findings.size() == 1);
    CHECK(compare(idle, {run("shared", {{"a", F, five}, {"b", F, five}}, {"one", "two"})}, src).findings.empty());
    // two such tests and one blocked rename: no telling which
    v = compare(plain, {run("shared", {{"a", F, five}, {"b", F, five}}, {"one"})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 2);

    // the program hides the error, but the temp folder has the test's name
    v = compare(plain, {run("shared", {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", F, "    web_test.go:40: got 500, want 200\n"}}, {"TestSave123\\001"})}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].test == "pkg TestSave/web" && v.exitCode() == 1);
    CHECK(contains(report({}, plain, v), "a rename did not happen, shared holder"));
    v.alone = 5, v.notAlone = 2;
    CHECK(contains(report({}, plain, v), "5 tests ran again alone") && contains(report({}, plain, v), "\n2 more tests could have run alone too"));
    v = compare(plain, {run("shared", {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", F, "    web_test.go:40: got 500, want 200\n"}}, {"TestSaveAll123\\001"})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1 && v.unclear[0].moved.empty() && v.blocked.size() == 1);

    // a rename that a failed test shows itself is not listed as one without a test
    v = compare(plain, {run("shared", {{"a", F, "rename C:\\t\\3\\one\\db.json.tmp-5 C:\\t\\3\\one\\db.json: Access is denied."}, {"b", F, "got 500"}}, {"one", "two"})}, src);
    CHECK(v.findings.size() == 1 && v.unclear.size() == 1 && v.blocked.size() == 1 && contains(v.blocked[0], "\\two\\"));

    Run tap = run("shared", {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", F, "got 500"}}, {"store-x1y2z3w4"});
    std::vector<Run> tapBefore = plain;
    tap.results.format = tapBefore[0].results.format = "tap";
    CHECK(contains(report({}, tapBefore, compare(tapBefore, {tap}, src)), "TAP does not say which folder a test uses"));

    // a subtest has a folder of its own
    std::vector<TestResult> web = {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", F, "    web_test.go:40: got 500, want 200\n"}};
    v = compare(plain, {run("shared", web, {"TestSaveweb7\\001"})}, src);
    CHECK(v.findings.size() == 1);
    // the same folders with the names from JUnit XML: Go, then pytest
    auto junit = [&](const char* cls, const char* name, const char* folder, const char* more) {
        std::string head = std::string("<testsuite><testcase classname=\"") + cls + "\" name=\"" + name + "\">";
        std::vector<Run> before = {run("", {}, {"one"})};
        before[0].results = readJunit(head + "</testcase>" + more + "</testsuite>");
        Run after = run("shared", {}, {folder});
        after.results = readJunit(head + "<failure message=\"got 500\"/></testcase>" + more + "</testsuite>");
        return compare(before, {after}, src).findings.size();
    };
    CHECK(junit("example.com/web", "TestPut/web", "TestPutweb7\\001", "") == 1);
    CHECK(junit("example.com/web", "TestPut/web", "TestPut123\\001", "") == 1);
    CHECK(junit("example.com/web", "TestPut", "TestPut123\\001", "<testcase classname=\"example.com/api\" name=\"TestPut\"/>") == 0);
    CHECK(junit("tests.test_web", "test_put[a.b]", "test_put_a_b_0", "") == 1);
    CHECK(junit("tests.test_web", "test_put[a.b]", "test_put_a_c_0", "") == 0);
    CHECK(junit("WebTest", "put", "junit123", "") == 0);
    // The test's cleanup trips over a temp file that the program always renames. So the program failed before.
    auto trips = [&](const char* file) {
        const string text = "SystemExit: 1\n\nTraceback (most recent call last):\n  File \"D:\\w\\tests\\test_cli.py\", line 9, in tearDown\n    shutil.rmtree(d)\nPermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'C:\\\\t\\\\3\\\\one\\\\" + string(file) + "'\n";
        Run r = run("strict", {{"a", F, text}, {"b", P, ""}}, {"one"});
        r.heldPaths.push_back("C:\\t\\3\\one\\db.json.tmp-5");
        return compare(plain, {r}, src);
    };
    v = trips("db.json.tmp-5");
    CHECK(v.findings.size() == 1 && !v.findings[0].moved.empty() && v.testOwn.empty());
    CHECK(trips("db.json").testOwn.size() == 1);
    // Jest: the program hides why it failed, and then the test's cleanup trips over the file. A promise gives no place.
    auto promises = [&](const char* file) {
        Run r = run("strict", {{"a", F, "Error: could not save\n    at save (C:\\w\\src\\store.js:63:11)\n    at C:\\w\\src\\store.test.js:87:5\nError: EBUSY: resource busy or locked, unlink 'C:\\t\\3\\one\\" + string(file) + "'\n"}, {"b", P, ""}}, {"one"});
        r.heldPaths.push_back("C:\\t\\3\\one\\db.json.tmp-5");
        return compare(plain, {r}, src);
    };
    v = promises("db.json.tmp-5");
    CHECK(v.findings.size() == 1 && contains(v.findings[0].moved, "db.json.tmp-5 -> ") && v.unclear.empty());
    CHECK(promises("db.json").findings.empty());
    // The program prints the error, and the test deletes another file itself. The temp file is the program's.
    std::filesystem::create_directories(dir / "tests");
    auto prints = [&](const char* own) {
        std::ofstream(dir / "tests" / "test_prints.py") << "def a(tmp):\n    " << own << "(tmp)\n    assert run(tmp) == 0\n";
        Sources fresh(dir.string());
        Run r = run("strict", {{"a", F, "E   AssertionError: [WinError 32] in use: 'C:\\\\t\\\\3\\\\one\\\\db.json.tmp-5'\nE   assert 1 == 0\n\ntests\\test_prints.py:3: AssertionError\n"}, {"b", P, ""}}, {"one"});
        r.heldPaths.push_back("C:\\t\\3\\one\\db.json.tmp-5");
        return compare(plain, {r}, fresh);
    };
    CHECK(prints("os.remove").findings.size() == 1);
    CHECK(prints("os.replace").findings.empty());
    std::filesystem::remove(dir / "tests" / "test_prints.py");
    // Every run has its own temp folder. The file and the output shown have to be from the same one.
    auto oneRun = [&](const string& folder) {
        Run r = run("strict", {{"a", F, "Traceback (most recent call last):\n  File \"D:\\w\\tests\\test_cli.py\", line 9, in tearDown\n    shutil.rmtree(d)\nPermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'C:\\\\t\\\\3\\\\" + folder + "\\\\db.json.tmp-5'\n"}, {"b", P, ""}}, {folder});
        r.heldPaths.push_back("C:\\t\\3\\" + folder + "\\db.json.tmp-5");
        return r;
    };
    v = compare(plain, {oneRun("one"), oneRun("two")}, src);
    CHECK(v.findings.size() == 1 && contains(v.findings[0].moved, "\\two\\") && contains(v.findings[0].hint, "\\two\\"));
    // Some files of this kind stay in the plain runs too. Then the test must also have failed by itself.
    auto stays = [&](const string& text, int more) {
        std::vector<Run> some = plain;
        some[0].record.events.push_back({E::Added, 20, "C:\\t\\1\\one\\db.json.tmp-6", {}});
        std::vector<string> dirs = {"one"};
        for (int i = 0; i < more; i++) dirs.push_back("more" + std::to_string(i));
        Run r = run("strict", {{"a", F, text + "\nTraceback (most recent call last):\n  File \"D:\\w\\tests\\test_cli.py\", line 9, in tearDown\n    shutil.rmtree(d)\nPermissionError: [WinError 32] The process cannot access the file because it is being used by another process: 'C:\\\\t\\\\3\\\\one\\\\db.json.tmp-5'\n"}, {"b", P, ""}}, dirs);
        r.heldPaths.push_back("C:\\t\\3\\one\\db.json.tmp-5");
        Verdict now = compare(some, {r}, src);
        return now.findings.size() == 1 && !now.findings[0].moved.empty() && now.testOwn.empty();
    };
    const string exits = "Traceback (most recent call last):\n  File \"D:\\w\\tests\\test_cli.py\", line 5, in test_a\n    main(['x'])\nSystemExit: 1\n";
    CHECK(stays(exits, 1));
    CHECK(!stays(exits, 0));   // only the file that always stays
    CHECK(!stays("", 1));
    CHECK(!stays(exits + "\nDuring handling of the above exception, another exception occurred:\n", 1));
    // The cleanup trips over a file that the setup made, and another test has the program rename a file of that name.
    // If a file that the program always renames is in the test's folder too, that one stopped the program.
    auto setUpFile = [&](bool temp, bool twice) {
        auto cookies = [](int n, const string& where) { return "C:\\t\\" + std::to_string(n) + "\\" + where + (n == 1 ? "k" : "") + "\\cookies.txt"; };
        std::vector<Run> some = plain;
        for (size_t i = 0; i < some.size(); i++)
            for (const char* where : {"q1w2e3r4", "a5s6d7f8", "z9x8c7v6"}) {
                some[i].record.events.push_back({E::Added, 20, cookies((int)i + 1, where), {}});
                if (where == string("z9x8c7v6")) some[i].record.events.push_back({E::Renamed, 21, cookies((int)i + 1, where), cookies((int)i + 1, where) + ".bak"});
            }
        auto text = [&](const string& where) {
            string path;
            for (char c : cookies(3, where)) path += c == '\\' ? "\\\\" : string(1, c);
            return exits + "\nTraceback (most recent call last):\n  File \"D:\\w\\tests\\test_cli.py\", line 9, in tearDown\n    shutil.rmtree(d)\nPermissionError: [WinError 32] The process cannot access the file because it is being used by another process: '" + path + "'\n";
        };
        Run r = run("strict", {{"a", F, text("q1w2e3r4")}, {"b", twice ? F : P, twice ? text("a5s6d7f8") : ""}}, temp ? std::vector<string>{"q1w2e3r4"} : std::vector<string>{});
        r.record.allowDelete = false;
        for (const char* where : {"q1w2e3r4", "a5s6d7f8", "z9x8c7v6"}) {
            r.record.events.push_back({E::Added, 20, cookies(3, where), {}});
            r.record.holds.push_back({cookies(3, where), 20, 220});
            r.heldPaths.push_back(cookies(3, where));
        }
        return compare(some, {r}, src);
    };
    v = setUpFile(true, false);
    CHECK(v.findings.size() == 1 && contains(v.findings[0].moved, "db.json.tmp-5 -> "));
    v = setUpFile(false, true);   // one rename is missing, and two tests could have it
    CHECK(v.findings.empty() && v.testOwn.size() == 2);
    // the output gives a bare name, but the only such file lies in the folder of another test
    std::vector<TestResult> bare = {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", F, "missing db.json"}, {"pkg TestLoad", P, ""}};
    CHECK(compare(plain, {run("shared", bare, {"x9\\001"})}, src).findings.size() == 1);
    CHECK(compare(plain, {run("shared", bare, {"TestLoad77\\001"})}, src).findings.empty());
    // the output names db.json, but also a held temp file that is in another folder than the blocked rename
    auto twoNames = [&](const char* text) {
        std::vector<Run> was = {run("", {{"a", P, ""}, {"b", P, ""}}, {"one"})};
        was[0].record.events.push_back({E::Added, 30, "C:\\t\\1\\two\\.db.json.a1b2c3.tmp", {}});
        was[0].record.events.push_back({E::Removed, 31, "C:\\t\\1\\two\\.db.json.a1b2c3.tmp", {}});
        Run r = run("strict", {{"a", F, text}, {"b", P, ""}}, {"one"});
        r.record.allowDelete = false;
        r.record.events.push_back({E::Added, 30, "C:\\t\\3\\two\\.db.json.k3x9q2.tmp", {}});
        r.record.holds.push_back({"C:\\t\\3\\two\\.db.json.k3x9q2.tmp", 30, 230});
        r.heldPaths.push_back("C:\\t\\3\\two\\.db.json.k3x9q2.tmp");
        return compare(was, {r}, src);
    };
    v = twoNames("left: [\"db.json\"]");
    CHECK(v.findings.size() == 1 && !v.findings[0].moved.empty());
    v = twoNames("left: [\".db.json.k3x9q2.tmp\", \"db.json\"]");
    CHECK(v.findings.size() == 1 && v.findings[0].left && v.findings[0].moved.empty());
    // The program hides the failed rename of a temp file with a random name. Not every such file is renamed in
    // the plain runs, but the output names the file that it would have become.
    auto missing = [&](const char* text, bool there, int lost = 0) {
        std::vector<Run> was = {run("", {{"a", P, ""}, {"b", P, ""}}, {})};
        was[0].record.events = {{E::Added, 10, "C:\\t\\1\\s-Kd83Qa\\.tmp-179-0a1b2c3", {}}, {E::Renamed, 11, "C:\\t\\1\\s-Kd83Qa\\.tmp-179-0a1b2c3", "C:\\t\\1\\s-Kd83Qa\\day.md"}, {E::Added, 20, "C:\\t\\1\\s-Pw47Zx\\.tmp-180-9z8y7x6", {}}};
        Run r = run("strict", {{"a", F, text}, {"b", P, ""}}, {});
        r.record.events = {{E::Added, 10, "C:\\t\\3\\s-Uj52Lm\\.tmp-181-5g6h7j8", {}}, {E::Added, 20, "C:\\t\\3\\s-Bn19Yt\\.tmp-182-1q2w3e4", {}}};
        r.record.allowDelete = false;
        if (there) r.record.events.push_back({E::Added, 30, "C:\\t\\3\\s-Uj52Lm\\day.md", {}});
        for (const E& e : r.record.events) r.record.holds.push_back({e.path, e.ms, e.ms + 200}), r.heldPaths.push_back(e.path);
        r.held = 2;
        r.lostEvents = lost;
        return compare(was, {r}, src);
    };
    v = missing("Error: ENOENT: no such file or directory, open 'C:\\t\\3\\s-Uj52Lm\\day.md'\n", false);
    CHECK(v.findings.size() == 1 && contains(v.findings[0].moved, "5g6h7j8 -> day.md"));
    CHECK(missing("Error: ENOENT: no such file or directory, open 'C:\\t\\3\\s-Uj52Lm\\day.md'\n", true).findings.empty());
    CHECK(missing("Error: ENOENT: no such file or directory, open 'C:\\t\\3\\s-Uj52Lm\\night.md'\n", false).findings.empty());
    CHECK(missing("Error: day.md is missing\n", false).findings.empty());
    CHECK(missing("Error: ENOENT: no such file or directory, open 'C:\\t\\3\\s-Uj52Lm\\day.md'\n", false, 1).findings.empty());   // it may have been renamed after all
    // Two renames did not happen. The archive is made first and renamed last, after that of the index has failed.
    auto two = [&](const char* text) {
        std::vector<Run> runs = {run("", {{"t.py::test_pack", P, ""}}, {}), run("strict", {{"t.py::test_pack", F, text}}, {})};
        for (int i = 0; i < 2; i++) {
            const string at = i ? "C:\\t\\3\\test_pack0\\" : "C:\\t\\1\\test_pack0\\";
            for (string name : {"a.zim.tmp", "index.tmp"}) {
                runs[i].record.events.push_back({E::Added, 1, at + name, {}});
                if (i) runs[i].record.holds.push_back({at + name, 1, 201}), runs[i].heldPaths.push_back(at + name);
            }
            if (!i) runs[i].record.events.insert(runs[i].record.events.end(), {{E::Renamed, 5, at + "index.tmp", at + "index"}, {E::Renamed, 9, at + "a.zim.tmp", at + "a.zim"}});
        }
        runs[1].held = 2;
        runs[1].record.allowDelete = false;
        const Verdict w = compare({runs[0]}, {runs[1]}, src);
        return w.findings.size() == 1 ? w.findings[0].moved : "";
    };
    CHECK(contains(two("root = WindowsPath('C:/t/3/test_pack0/a.zim')\nRuntimeError: Unknown exception"), "index.tmp"));
    CHECK(contains(two("RuntimeError: Cannot move file C:\\t\\3\\test_pack0\\a.zim.tmp"), "a.zim.tmp"));
    // The program hides that it could not delete its temp file. No output names it, but it lies in the test's folder.
    int dropped = 0;   // notices that Windows dropped in the held run
    auto retained = [&](const char* folder, const char* own) {
        std::ofstream(dir / "fetch_test.go") << "func TestFetch(t *testing.T) {\n" << own << "\tfetch(d)\n}\n";
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"pkg TestFetch", P, ""}, {"pkg TestOther", P, ""}}, bad = good;
        bad[0] = {"pkg TestFetch", F, "    fetch_test.go:3: failed download retained\n"};
        std::vector<Run> was = {run("", good, {})};
        was[0].record.events = {{E::Added, 30, string("C:\\t\\1\\") + folder + "5\\001\\.download-81", {}}, {E::Removed, 31, string("C:\\t\\1\\") + folder + "5\\001\\.download-81", {}}};
        Run r = run("strict", bad, {});
        r.record.allowDelete = false;
        const string file = string("C:\\t\\3\\") + folder + "77\\001\\.download-92";
        r.record.events = {{E::Added, 30, file, {}}};
        r.record.holds = {{file, 30, 230}};
        r.heldPaths = {file};
        r.held = 1;
        r.lostEvents = dropped;
        return compare(was, {r}, fresh);
    };
    v = retained("TestFetch", "");
    CHECK(v.findings.size() == 1 && v.findings[0].left && contains(v.findings[0].clue, ".download-92"));
    dropped = 1;
    CHECK(retained("TestFetch", "").findings.empty() && retained("TestFetch", "").unclear.size() == 1);
    dropped = 0;
    CHECK(retained("TestOther", "").findings.empty());
    CHECK(retained("TestFetch", "\tos.Remove(d)\n").findings.empty());
    // what runs after the test cannot have made it fail
    CHECK(retained("TestFetch", "\tdefer os.RemoveAll(d)\n").findings.size() == 1 && retained("TestFetch", "\tt.Cleanup(func() { os.RemoveAll(d) })\n").findings.size() == 1);
    CHECK(retained("TestFetch", "\tdefer func() {\n\t\t_ = os.RemoveAll(d)\n\t}()\n").findings.size() == 1);
    CHECK(retained("TestFetch", "\tdefer func() {\n\t\t_ = os.RemoveAll(d)\n\t}()\n\tos.Remove(d)\n").findings.empty());
    // but a function that the test calls ends before that, and so does what it defers
    CHECK(retained("TestFetch", "\tfunc() {\n\t\tdefer os.RemoveAll(d)\n\t\tfetch(d)\n\t}()\n").findings.empty());
    CHECK(retained("TestFetch", "\tt.Run(\"again\", func(t *testing.T) {\n\t\tdefer os.RemoveAll(d)\n\t\tfetch(d)\n\t})\n").findings.size() == 1);
    std::filesystem::remove(dir / "fetch_test.go");
    // Rust: the program cannot delete an old folder, so it does not rename the new one either. The delete is the reason.
    auto staging = [&](const char* text) {
        std::vector<TestResult> good = {{"base::tests::publishes", P, ""}}, bad = good;
        bad[0].status = F;
        bad[0].detail = text;
        std::vector<Run> runs;
        for (int i = 1; i < 4; i++) {
            Run r = run(i == 3 ? "strict" : "", i == 3 ? bad : good, {});
            r.results.format = "cargo";
            const string at = "C:\\t\\" + std::to_string(i) + "\\.tmpA1b2C" + std::to_string(i) + "\\";
            r.record.events = {{E::Added, 30, at + ".stage", {}, true}, {E::Added, 30, at + ".stage\\old", {}}};
            if (i < 3) r.record.events.insert(r.record.events.end(), {{E::Removed, 31, at + ".stage\\old", {}}, {E::Removed, 31, at + ".stage", {}, true}, {E::Added, 32, at + ".stage", {}, true}, {E::Renamed, 33, at + ".stage", at + "data", true}});
            else r.record.holds = {{at + ".stage\\old", 30, 230}}, r.heldPaths = {at + ".stage\\old"}, r.held = 1;
            runs.push_back(r);
        }
        Sources fresh(dir.string());
        Verdict w = compare({runs[0], runs[1]}, {runs[2], runs[2]}, fresh);
        return w.findings.size() == 1 ? w.findings[0].evidence.operation + "|" + w.findings[0].evidence.code + "|" + w.findings[0].moved.substr(0, 1) + "|" + baseName(w.findings[0].evidence.heldPath) : string("none");
    };
    CHECK(staging("Error: cannot remove C:\\t\\3\\.tmpA1b2C3\\.stage\n\nCaused by:\n    Directory is not empty. (os error 145)\n") == "delete|145||old");
    // If the test deletes the folder itself, the failed delete is not the program's. The name in unittest has a class in front.
    {
        std::ofstream(dir / "test_stage.py") << "class TestStage:\n    def test_publish(self):\n        shutil.rmtree(self.stage)\n        publish(self.stage)\n";
        std::vector<Run> runs;
        for (int i = 1; i < 4; i++) {
            Run r = run(i == 3 ? "strict" : "", {{"tests.test_stage.TestStage.test_publish", i == 3 ? F : P, i == 3 ? "cannot remove C:\\t\\3\\tmpA1b2C3d4\\.stage\nOSError: [WinError 145] The directory is not empty\n" : "", "test_publish"}}, {});
            r.results.format = "unittest";
            const string at = "C:\\t\\" + std::to_string(i) + "\\tmpA1b2C3d" + std::to_string(i + 1) + "\\";
            r.record.events = {{E::Added, 30, at + ".stage", {}, true}, {E::Added, 30, at + ".stage\\old", {}}};
            if (i < 3) r.record.events.push_back({E::Renamed, 33, at + ".stage", at + "data", true});
            else r.record.holds = {{at + ".stage\\old", 30, 230}}, r.heldPaths = {at + ".stage\\old"}, r.held = 1;
            runs.push_back(r);
        }
        Sources fresh(dir.string());
        Verdict w = compare({runs[0], runs[1]}, {runs[2], runs[2]}, fresh);
        CHECK(w.findings.empty() && w.unclear.size() == 1 && w.blocked.size() == 1);
        std::filesystem::remove(dir / "test_stage.py");
    }
    // The same if nothing but the run of this test alone shows its files
    {
        Run runs[3];
        for (int i = 0; i < 3; i++) {
            runs[i].results.format = "cargo";
            runs[i].results.tests = {{"base::tests::publishes", i == 2 ? F : P, i == 2 ? "Error: Sharing violation. (os error 32)\n" : ""}};
            runs[i].record.temp = "C:\\t\\" + std::to_string(i);
            const string at = runs[i].record.temp + "\\.tmpA1b2C" + std::to_string(i) + "\\";
            runs[i].record.events = {{E::Added, 30, at + ".stage", {}, true}, {E::Added, 30, at + ".stage\\old", {}}};
            if (i < 2) runs[i].record.events.insert(runs[i].record.events.end(), {{E::Removed, 31, at + ".stage\\old", {}}, {E::Removed, 31, at + ".stage", {}, true}, {E::Added, 32, at + ".stage", {}, true}, {E::Renamed, 33, at + ".stage", at + "data", true}});
            else runs[i].record.holds = {{at + ".stage\\old", 30, 230}};
        }
        Change c = {"base::tests::publishes", "strict", {}, "", {}, {}, {}};
        Sources fresh(dir.string());
        CHECK(explainAlone(c, runs[0], runs[1], runs[2], fresh) && c.evidence.operation == "delete" && c.evidence.code == "32" && baseName(c.evidence.heldPath) == "old" && c.moved.empty() && c.alone);
        Verdict w;
        w.findings = {c};
        CHECK(contains(report({}, {runs[0]}, w), "delete failed with error 32, strict holder\n    held file  ") && contains(report({}, {runs[0]}, w), "\n    seen when  the test ran by itself\n"));
    }
    CHECK(staging("the folder C:\\t\\3\\.tmpA1b2C3\\.stage is still there\n") == "||C|");   // no error, so only the rename is known
    // The program hides that it could not delete the only file of the test. The output has its name without a folder.
    auto only = [&](const char* text, const char* second, const char* own = "") {
        std::ofstream(dir / "prompt_test.go") << "func TestPrompt(t *testing.T) {\n\tt.Chdir(t.TempDir())\n" << own << "\tclean()\n}\n";
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"pkg TestPrompt", P, ""}, {"pkg TestOther", P, ""}}, bad = good;
        bad[0].status = F;
        bad[0].detail = text;
        std::vector<Run> runs;
        for (int i = 1; i < 4; i++) {
            Run r = run(i == 3 ? "strict" : "", i == 3 ? bad : good, {});
            r.record.allowDelete = false;
            const string at = "C:\\t\\" + std::to_string(i) + "\\TestPrompt" + std::to_string(i * 77) + "\\001\\";
            for (const string& name : {string("PROMPT.md"), string(second)}) {
                if (name.empty()) continue;
                r.record.events.insert(r.record.events.begin(), {E::Added, 30, at + name, {}});
                r.record.events.push_back({E::Removed, i == 3 ? 236 : 31, at + name, {}});
                if (i == 3) r.record.holds.push_back({at + name, 30, 230}), r.heldPaths.push_back(at + name), r.held++;
            }
            r.record.events.push_back({E::Removed, i == 3 ? 236 : 31, at.substr(0, at.size() - 1), {}, true});
            runs.push_back(r);
        }
        return compare({runs[0], runs[1]}, {runs[2]}, fresh).findings.size();
    };
    CHECK(only("    prompt_test.go:9: PROMPT.md should be removed, stat err = <nil>\n", "") == 1);
    CHECK(only("    prompt_test.go:9: PROMPT.md should be removed, stat err = <nil>\n", "", "\tos.Remove(p)\n") == 0);
    CHECK(only("    prompt_test.go:9: PROMPT.md should be removed, stat err = <nil>\n", "other.md") == 0);   // either may be the reason
    CHECK(only("    prompt_test.go:9: too slow\n", "") == 0);
    std::filesystem::remove(dir / "prompt_test.go");
    // Python: the same with "finally:", which is the end of the test only if nothing follows
    auto lastly = [&](const char* own) {
        std::ofstream(dir / "test_fetch.py") << "def test_fetch(tmp_path):\n" << own << "\ndef test_other():\n    pass\n";
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"test_fetch.py::test_fetch", P, ""}, {"test_fetch.py::test_other", P, ""}}, bad = good;
        bad[0].status = F;
        bad[0].detail = "E   AssertionError: failed download retained\n";
        std::vector<Run> was = {run("", good, {})};
        was[0].record.events = {{E::Added, 30, "C:\\t\\1\\test_fetch0\\.download-81", {}}, {E::Removed, 31, "C:\\t\\1\\test_fetch0\\.download-81", {}}};
        Run r = run("strict", bad, {});
        r.record.allowDelete = false;
        const string file = "C:\\t\\3\\test_fetch0\\.download-92";
        r.record.events = {{E::Added, 30, file, {}}};
        r.record.holds = {{file, 30, 230}};
        r.heldPaths = {file};
        r.held = 1;
        return compare(was, {r}, fresh).findings.size();
    };
    CHECK(lastly("    try:\n        fetch(tmp_path)\n    finally:\n        shutil.rmtree(tmp_path, ignore_errors=True)\n") == 1);
    CHECK(lastly("    try:\n        fetch(tmp_path)\n    finally:\n        shutil.rmtree(tmp_path, ignore_errors=True)\n    assert not list(tmp_path.iterdir())\n") == 0);
    CHECK(lastly("    for n in range(2):\n        try:\n            fetch(tmp_path)\n        finally:\n            shutil.rmtree(tmp_path, ignore_errors=True)\n") == 0);
    std::filesystem::remove(dir / "test_fetch.py");
    // The program hides that it could not delete a file with a plain name. Nothing in the test's folder is
    // ever renamed, so the held file can only have been in the way of a delete.
    int lostPlain = 0, lostHeld = 0;   // notices that Windows dropped
    auto locked = [&](const char* helper, const char* text, bool goesOn, std::vector<E> more = {}, bool xml = false) {
        std::ofstream(dir / "lock_test.go") << "func TestLock(t *testing.T) {\n\td := open(t)\n\tlock(d)\n}\n\n" << helper;
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"pkg TestLock", P, ""}, {"pkg TestOther", P, ""}}, bad = good;
        bad[0] = {"pkg TestLock", F, text};
        if (xml)   // from gotestsum
            for (auto* list : {&good, &bad})
                for (TestResult& t : *list) t.own = t.name.substr(4), t.name = "example.com/m/pkg." + t.own;
        const string was = "C:\\t\\1\\TestLock5\\001\\app\\run.lock", now = "C:\\t\\3\\TestLock77\\001\\app\\run.lock";
        std::vector<Run> before = {run("", good, {})};
        before[0].record.events = {{E::Added, 30, was, {}}, {E::Removed, 31, was, {}}};
        if (goesOn) before[0].record.events.insert(before[0].record.events.end(), {{E::Added, 31, was, {}}, {E::Removed, 32, was, {}}});
        before[0].record.events.insert(before[0].record.events.end(), more.begin(), more.end());
        Run r = run("strict", bad, {});
        r.record.allowDelete = false;
        r.record.events = {{E::Added, 30, now, {}}, {E::Removed, 260, now, {}}, {E::Removed, 261, "C:\\t\\3\\TestLock77\\001\\app", {}, true}};
        r.record.holds = {{now, 30, 230}};
        r.heldPaths = {now};
        r.held = 1;
        before[0].lostEvents = lostPlain;
        r.lostEvents = lostHeld;
        return compare(before, {r}, fresh);
    };
    const char *running = "    lock_test.go:3: already running\n", *names = "    lock_test.go:3: still there: C:\\t\\3\\TestLock77\\001\\app\n", *open = "func open(t *testing.T) string {\n\treturn t.TempDir()\n}\n";
    v = locked(open, running, true);
    CHECK(v.findings.size() == 1 && v.findings[0].left && contains(v.findings[0].clue, "run.lock"));
    // the notice about its delete may be the one that was dropped
    for (int* lost : {&lostPlain, &lostHeld}) {
        *lost = 1;
        CHECK(locked(open, running, true).findings.empty() && locked(open, running, true).unclear.size() == 1);
        *lost = 0;
    }
    CHECK(locked(open, running, true, {}, true).findings.size() == 1);
    CHECK(locked("func open(t *testing.T) string {\n\tos.Remove(p)\n}\n", running, true, {}, true).findings.empty());
    CHECK(locked(open, running, false).findings.empty());   // it may have gone in the cleanup
    CHECK(locked(open, names, false).findings.size() == 1);
    CHECK(locked(open, running, true, {{E::Renamed, 40, "C:\\t\\1\\TestLock5\\001\\a.db", "C:\\t\\1\\TestLock5\\001\\b.db"}}).findings.empty());
    CHECK(locked("func open(t *testing.T) string {\n\tos.Remove(p)\n}\n", running, true).findings.empty());
    CHECK(locked("func open(t *testing.T) string {\n\treturn clean(t)\n}\n\nfunc clean(t *testing.T) string {\n\tos.RemoveAll(p)\n}\n", running, true).findings.empty());
    CHECK(locked("func TestGone(t *testing.T) {\n\tos.Remove(p)\n}\n\nfunc other() {\n\tos.Remove(p)\n}\n", running, true).findings.size() == 1);
    // a package for the tests deletes files, and the test uses it
    std::filesystem::create_directories(dir / "internal" / "testutil");
    std::ofstream(dir / "internal" / "testutil" / "reset.go") << "package testutil\n\nfunc Reset(p string) {\n\t_ = os.Remove(p)\n}\n";
    CHECK(locked("func open(t *testing.T) string {\n\ttestutil.Reset(p)\n\treturn t.TempDir()\n}\n", running, true).findings.empty());
    CHECK(locked(open, running, true).findings.size() == 1);
    std::filesystem::remove_all(dir / "internal");
    CHECK(locked("func TestMain(m *testing.M) {\n\tos.Remove(p)\n}\n", running, true).findings.empty());
    // The program prints that it could not delete a file, and the test shows that text. Another test in the folder deletes files.
    auto logs = [&](const char* own, const char* text) {
        std::ofstream(dir / "lock_test.go") << "func TestLock(t *testing.T) {\n\tt.Chdir(t.TempDir())\n" << own << "\tt.Fatal(stderr)\n}\n\nfunc TestGone(t *testing.T) {\n\tos.Remove(p)\n}\n";
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"pkg TestLock", P, ""}, {"pkg TestGone", P, ""}}, bad = good;
        bad[0] = {"pkg TestLock", F, text};
        Run r = run("strict", bad, {});
        r.heldPaths = {"C:\\t\\3\\TestGone5\\001\\app.yaml", "C:\\t\\3\\TestLock77\\001\\app.yaml"};
        r.held = 2;
        return compare({run("", good, {})}, {r}, fresh);
    };
    const char* stderrText = "    lock_test.go:3: exit code 1\n        stderr: removing old config: remove .\\app.yaml: The process cannot access the file because it is being used by another process.\n";
    v = logs("", stderrText);
    CHECK(v.findings.size() == 1 && contains(v.findings[0].evidence.heldPath, "TestLock77"));   // not the file of the other test
    CHECK(logs("\tos.Remove(p)\n", stderrText).findings.empty());
    // A log line of a test that runs at the same time can land in the output of this one.
    CHECK(logs("", "2026/12/27 12:00:00 remove C:\\t\\3\\TestGone5\\001\\app.yaml: The process cannot access the file because it is being used by another process.\n    lock_test.go:3: too slow\n").findings.empty());
    CHECK(logs("", "2026/12/27 12:00:00 remove C:\\t\\3\\TestLock77\\001\\app.yaml: The process cannot access the file because it is being used by another process.\n    lock_test.go:3: too slow\n").findings.size() == 1);
    v = logs("", "    lock_test.go:3: rename app.yaml app.yaml.bak: The process cannot access the file because it is being used by another process.\n");
    CHECK(v.findings.size() == 1 && contains(v.findings[0].evidence.heldPath, "TestLock77"));
    std::filesystem::remove(dir / "lock_test.go");
    // The same with pytest. It cuts the folder's name and leaves the folder, so a file that goes alone was not cleaned up.
    auto keeps = [&](const char* source, const char* conftest, const char* text = "AssertionError: a.lock must be deleted\nroot = WindowsPath('C:/t/3/pytest-0/test_the_lock_file_is_deleted_12')\n", std::vector<E> more = {}, long long later = 0) {
        std::ofstream(dir / "test_lock.py") << source;
        std::ofstream(dir / "conftest.py") << conftest;
        Sources fresh(dir.string());
        std::vector<TestResult> good = {{"test_lock.py::test_the_lock_file_is_deleted_after_use", P, ""}, {"test_lock.py::test_the_lock_file_is_deleted_at_exit", P, ""}}, bad = good;
        bad[0].status = F;
        bad[0].detail = text;
        const string was = "C:\\t\\1\\pytest-0\\test_the_lock_file_is_deleted_12\\a.lock", now = "C:\\t\\3\\pytest-0\\test_the_lock_file_is_deleted_12\\a.lock";
        std::vector<Run> before = {run("", good, {})};
        before[0].record.events = {{E::Added, 30, was, {}}, {E::Removed, 31, was, {}}};
        before[0].record.events.insert(before[0].record.events.end(), more.begin(), more.end());
        Run r = run("strict", bad, {});
        r.results.format = "pytest";
        r.roots = {"C:\\t\\3"};
        r.record.allowDelete = false;
        r.record.events = {{E::Added, 30, now, {}}};
        if (later) r.record.events.push_back({E::Removed, later, now, {}});
        r.record.holds = {{now, 30, 230}};
        r.heldPaths = {now};
        r.held = 1;
        return compare(before, {r}, fresh).findings.size();
    };
    const char* plainTest = "class TestLock:\n    def test_the_lock_file_is_deleted_after_use(\n        self, store, tmp_path\n    ) -> None:\n        use(store)\n        assert not (tmp_path / 'a.lock').exists()\n\n    def test_other(self):\n        os.remove(p)\n";
    CHECK(keeps(plainTest, "") == 1);
    CHECK(keeps(plainTest, "@pytest.fixture\ndef store(tmp_path):\n    yield open_store(tmp_path)\n\n@pytest.fixture\ndef unused():\n    os.remove(p)\n") == 1);
    CHECK(keeps(plainTest, "@pytest.fixture\ndef store(tmp_path):\n    clear(tmp_path)\n    return open_store(tmp_path)\n\ndef clear(p):\n    (p / 'a.lock').unlink()\n") == 0);   // a fixture deletes
    CHECK(keeps(plainTest, "@pytest.fixture(autouse=True)\ndef wipe(tmp_path):\n    shutil.rmtree(tmp_path)\n") == 0);
    CHECK(keeps(plainTest, "@pytest.fixture(\n    autouse=True,\n)\ndef wipe(tmp_path):\n    shutil.rmtree(tmp_path)\n") == 0);
    CHECK(keeps("def test_the_lock_file_is_deleted_after_use(tmp_path):\n    (tmp_path / 'a.lock').unlink()\n", "") == 0);
    CHECK(keeps("def test_the_lock_file_is_deleted_after_use(request, tmp_path):\n    request.addfinalizer(partial(os.remove, tmp_path / 'a.lock'))\n    use(tmp_path)\n", "") == 0);   // passed on, not called
    CHECK(keeps("def test_the_lock_file_is_deleted_after_use(tmp_path):\n    with tempfile.NamedTemporaryFile(dir=tmp_path) as f:\n        use(f)\n", "") == 0);
    // The test names a fixture in other ways than as an argument
    const char* wipes = "@pytest.fixture\ndef clean(tmp_path):\n    wipe(tmp_path)\n\ndef wipe(p):\n    shutil.rmtree(p)\n";
    const char* body = "(tmp_path):\n    use(tmp_path)\n";
    CHECK(keeps((string("@pytest.mark.usefixtures(\"clean\")\ndef test_the_lock_file_is_deleted_after_use") + body).c_str(), wipes) == 0);
    CHECK(keeps((string("pytestmark = pytest.mark.usefixtures('clean')\n\ndef test_the_lock_file_is_deleted_after_use") + body).c_str(), wipes) == 0);
    CHECK(keeps((string("@pytest.mark.usefixtures(\n    'clean',\n)\nclass TestLock:\n    def test_the_lock_file_is_deleted_after_use") + "(self, tmp_path):\n        use(tmp_path)\n").c_str(), wipes) == 0);
    CHECK(keeps((string("@pytest.mark.usefixtures('other')\ndef test_the_lock_file_is_deleted_after_use") + body).c_str(), wipes) == 1);
    CHECK(keeps("def test_the_lock_file_is_deleted_after_use(clean, tmp_path):\n    use(tmp_path)\n", "@pytest.fixture(name=\"clean\")\ndef clean_fixture(tmp_path):\n    shutil.rmtree(tmp_path)\n") == 0);
    // or uses a function of another test file
    std::ofstream(dir / "test_base.py") << "def wipe(p):\n    shutil.rmtree(p)\n";
    CHECK(keeps((string("from .test_base import wipe\n\ndef test_the_lock_file_is_deleted_after_use") + "(tmp_path):\n    wipe(tmp_path)\n    use(tmp_path)\n").c_str(), "") == 0);
    std::filesystem::remove(dir / "test_base.py");
    CHECK(keeps(plainTest, "", "AssertionError: a.lock must be deleted\n") == 0);   // which of the two tests?
    CHECK(keeps(plainTest, "", "root = WindowsPath('C:/t/3/pytest-0/test_the_lock_file_is_deleted_12')\n", {{E::Removed, 40, "C:\\t\\1\\pytest-0\\test_the_lock_file_is_deleted_12", {}, true}}) == 0);   // with its folder
    CHECK(keeps(plainTest, "", "root = WindowsPath('C:/t/3/pytest-0/test_the_lock_file_is_deleted_12')\n", {}, 400) == 0);   // the second try worked
    CHECK(keeps(plainTest, "", "root = WindowsPath('C:/t/3/pytest-0/test_the_lock_file_is_deleted_12')\n", {{E::Renamed, 40, "C:\\t\\1\\pytest-0\\test_the_lock_file_is_deleted_12\\x", "C:\\t\\1\\pytest-0\\test_the_lock_file_is_deleted_12\\y"}}) == 0);
    std::filesystem::remove(dir / "test_lock.py");
    std::filesystem::remove(dir / "conftest.py");
    // The test stops at a temp file that is still there, so it never got to the rename of another file.
    auto stopped = [&](const char* holder, const char* text) {
        std::vector<Run> runs = {run("", {{"t.py::test_undo", P, ""}}, {}), run(holder, {{"t.py::test_undo", F, text}}, {})};
        for (int i = 0; i < 2; i++) {
            string at = i ? "C:\\t\\3\\test_undo0\\" : "C:\\t\\1\\test_undo0\\";
            for (string p : {at + "conf.json", at + (i ? "conf.json.k3x9q2w8.part" : "conf.json.a1b2c3d4.part")}) {
                runs[i].record.events.push_back({E::Added, 1, p, {}});
                if (i) runs[i].record.holds.push_back({p, 1, 201}), runs[i].heldPaths.push_back(p);
                else runs[i].record.events.push_back(p.ends_with("json") ? E{E::Renamed, 9, p, p + ".bak"} : E{E::Removed, 5, p, {}});
            }
        }
        runs[1].held = 2;
        runs[1].record.allowDelete = string(holder) == "shared";
        return compare({runs[0]}, {runs[1]}, src);
    };
    v = stopped("strict", "assert 1 == 0");
    CHECK(v.findings.size() == 1 && contains(v.findings[0].moved, "conf.json.bak"));
    v = stopped("strict", "p = d / 'conf.json'\nassert not True\n  where exists = WindowsPath('C:/t/3/test_undo0/conf.json.k3x9q2w8.part').exists");
    CHECK(v.findings.size() == 1 && v.findings[0].left && v.findings[0].moved.empty() && contains(v.findings[0].clue, "k3x9q2w8"));
    // pytest cuts long names, so several tests share one. The output shows which folder is this test's.
    std::vector<Run> cuts = {run("", {{"t.py::test_set_options_with_a_long_name_1", P, ""}, {"t.py::test_set_options_with_a_long_name_2", P, ""}}, {"one"})};
    auto shares = [&](const char* text) {
        return compare(cuts, {run("shared", {{"t.py::test_set_options_with_a_long_name_1", P, ""}, {"t.py::test_set_options_with_a_long_name_2", F, text}}, {"test_set_options_with_a_long_n0"})}, src).findings.size();
    };
    CHECK(shares("p = d / 'db.json'\nassert not Path('C:/t/3/test_set_options_with_a_long_n1/x.old')") == 0);
    CHECK(shares("p = d / 'db.json'\nassert not Path('C:/t/3/test_set_options_with_a_long_n0/x.old')") == 1);
    // two packages have a test with this name
    std::vector<TestResult> twice = web;
    twice.push_back({"other TestSave", P, ""});
    CHECK(compare(plain, {run("shared", twice, {"TestSave123\\001"})}, src).findings.empty());
    // pytest puts the parameters into the folder name and cuts it after 30 characters
    std::vector<Run> py = {run("", {{"t.py::test_set_options[auto]", P, ""}, {"t.py::test_set_options[always]", P, ""}}, {"one"})};
    std::vector<TestResult> set = {{"t.py::test_set_options[auto]", F, "assert 1 == 0"}, {"t.py::test_set_options[always]", F, "assert 1 == 0"}};
    v = compare(py, {run("shared", set, {"test_set_options_always_0"})}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].test == "t.py::test_set_options[always]");
    py[0].results.tests = {{"t.py::test_set_options_with_a_long_name_1", P, ""}, {"t.py::test_set_options_with_a_long_name_2", P, ""}};
    set[0].name = py[0].results.tests[0].name;
    set[1].name = py[0].results.tests[1].name;
    CHECK(compare(py, {run("shared", set, {"test_set_options_with_a_long_n0"})}, src).findings.empty());
    // a folder that only happens to have the test's name may belong to any test
    v = compare(plain, {run("shared", web, {"testsave\\cache"})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1);
    // a lost notice may be the missing rename
    Run lossy = run("shared", web, {"TestSave123\\001"});
    lossy.lostEvents = 1;
    v = compare(plain, {lossy}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1 && !v.unclear[0].moved.empty());
    // the test renames the file itself
    std::ofstream(dir / "src" / "web_test.go") << "func TestOther(t *testing.T) {\n\tos.Rename(a, b)\n}\n\nfunc TestSave(t *testing.T) {\n\tSave(a)\n}\n";
    {
        Sources fresh(dir.string());
        CHECK(compare(plain, {run("shared", web, {"TestSave123\\001"})}, fresh).findings.size() == 1);
    }
    std::ofstream(dir / "src" / "web_test.go") << "func TestSave(t *testing.T) {\n\tt.Run(\"web\", func(t *testing.T) {\n\t\tos.Rename(a, b)\n\t})\n}\n";
    {
        Sources fresh(dir.string());
        v = compare(plain, {run("shared", web, {"TestSave123\\001"})}, fresh);
        CHECK(v.findings.empty() && v.unclear.size() == 1);
    }

    // not every such file is renamed in the plain runs, but the output has an error without a file name
    std::vector<Run> mixed = {run("", {{"a", P, ""}, {"b", P, ""}, {"pkg TestSave/web", P, ""}}, {"one"})};
    mixed[0].record.events.push_back({E::Added, 20, "C:\\t\\1\\one\\db.json.tmp-6", {}});
    web[2].detail = "    web_test.go:40: got 500\n";
    CHECK(compare(mixed, {run("shared", web, {"TestSave123\\001"})}, src).findings.empty());
    web[2].detail += "    save failed: Access is denied.\n";
    CHECK(compare(mixed, {run("shared", web, {"TestSave123\\001"})}, src).findings.size() == 1);

    // the output names the file: with its folder, with another folder, and without one
    auto says = [&](const char* text, std::vector<std::string> folders) { return compare(plain, {run("shared", {{"a", F, text}, {"b", P, ""}}, folders)}, src); };
    CHECK(says("lost C:\\t\\3\\one\\db.json", {"one", "two"}).findings.size() == 1);
    CHECK(says("lost one/db.json, sorry", {"one", "two"}).findings.size() == 1);
    CHECK(says("lost C:\\t\\3\\six\\db.json", {"one", "two"}).findings.empty());
    CHECK(says("nothing in C:\\t\\3\\one", {"one"}).findings.empty());
    CHECK(says("using C:\\t\\3\\db-7731, failed", {"db-7731", "db-77312"}).findings.size() == 1);
    CHECK(says("using C:\\t\\3\\db-7731, failed", {"db-77312"}).findings.empty());
    v = compare(plain, {run("shared", {{"a", F, "using C:\\t\\3\\db-7731"}, {"b", P, "using C:\\t\\3\\db-7731"}}, {"db-7731"})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1);
    CHECK(says("lost db.json", {"one", "two"}).findings.size() == 1);
    v = compare(plain, {run("shared", {{"a", F, "lost db.json"}, {"b", F, "db.json is old"}}, {"one"})}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 2);
    // a third test has a file of that name too, and nothing happened to it: the output may mean that one
    Run third = run("shared", {{"a", F, "expected no lock, found db.json"}, {"b", P, ""}}, {"one"});
    third.record.events.push_back({E::Added, 3, "C:\\t\\3\\three\\db.json", {}});
    CHECK(compare(plain, {third}, src).findings.empty());

    // error 32 without a file name, in a file whose helper deletes files and returns the error
    const char* busy = "thread 'x' panicked at tests\\roll.rs:9:15:\ncalled `Result::unwrap()` on an `Err` value: Os { code: 32, kind: Uncategorized, message: \"used by another process\" }\n";
    std::filesystem::create_directories(dir / "tests");
    auto rust = [&](const char* helper, std::vector<std::string> folders) {
        std::ofstream(dir / "tests" / "roll.rs") << helper << "\n\n#[test]\nfn a() {\n    log.write(1);\n    log.write(2).unwrap();\n}\n";
        Sources fresh(dir.string());
        return compare(plain, {run("shared", {{"a", F, busy}, {"b", P, ""}}, folders)}, fresh);
    };
    CHECK(rust("fn help(p: &Path) {\n    fs::remove_file(p).unwrap();\n}", {}).findings.size() == 1);   // would fail on its own line
    CHECK(rust("fn help(p: &Path) -> R {\n    fs::remove_file(p)?;\n}", {}).findings.empty());
    CHECK(rust("fn help(p: &Path) -> R {\n    fs::remove_file(p)?;\n}", {"one"}).unclear.size() == 1);
    CHECK(rust("fn help(p: &Path) -> R {\n    fs::rename(p, q)?;\n}", {"one"}).findings.empty());
    CHECK(rust("#[test]\nfn b() -> R {\n    fs::rename(p, q)?;\n}", {}).findings.size() == 1);
    // a test that wants the file for itself gets error 32 from every other reader
    CHECK(rust("#[test]\nfn b() {\n    let alone = || OpenOptions::new().read(true).share_mode(0).open(&p);\n    alone().unwrap();\n}", {}).findings.empty());
    CHECK(rust("#[test]\nfn b() {\n    let f = OpenOptions::new().read(true).share_mode(7).open(&p);\n}", {}).findings.size() == 1);

    // the program adds the path it wanted to write, which was never held. The rename that did not happen has the file.
    {
        std::ofstream(dir / "tests" / "roll.rs") << "#[test]\nfn a() {\n    log.write(1);\n\n\n\n\n    log.write(2);\n    log.write(3).unwrap();\n}\n";
        Sources fresh(dir.string());
        const string wanted = "thread 'x' panicked at tests\\roll.rs:9:15:\ncalled `Result::unwrap()` on an `Err` value: Io { path: \"C:\\\\t\\\\3\\\\x1y2z3q\\\\new.json\", source: Os { code: 32, kind: Uncategorized } }\n";
        v = compare(plain, {run("strict", {{"a", F, wanted}, {"b", P, ""}}, {"x1y2z3q"})}, fresh);
        CHECK(v.findings.size() == 1 && v.findings[0].evidence.operation == "rename" && v.findings[0].evidence.heldPath == "C:\\t\\3\\x1y2z3q\\db.json");
        v = compare(plain, {run("strict", {{"a", F, wanted}, {"b", P, ""}}, {"other"})}, fresh);
        CHECK(v.findings.size() == 1 && v.findings[0].evidence.heldPath.empty());
    }

    // the program hides that it could not delete its temp file, and the test finds the file
    int droppedHere = 0;
    auto left = [&](const char* holder, const char* text, bool stays, const char* body, string was = ".state-3511", string is = ".state-97", size_t listed = 0) {
        std::ofstream(dir / "src" / "left_test.go") << "package a\n\nfunc TestLeft(t *testing.T) {\n" << body << "\tSave(p)\n}\n";
        Run before = run("", {{"pkg TestLeft", P, ""}}, {}), now = run(holder, {{"pkg TestLeft", F, text}}, {});
        before.record.events = {{E::Added, 5, "C:\\t\\1\\x\\" + was, {}}};
        if (!stays) before.record.events.push_back({E::Removed, 6, "C:\\t\\1\\x\\" + was, {}});
        now.record.events = {{E::Added, 5, "C:\\t\\3\\x\\" + is, {}}, {E::Removed, 300, "C:\\t\\3\\x\\" + is, {}}, {E::Removed, 301, "C:\\t\\3\\x", {}, true}};
        if (contains(is, "again")) now.record.events.pop_back();   // the program tried again and that worked
        now.record.holds = {{"C:\\t\\3\\x\\" + is, 5, 205}};
        now.heldPaths = {"C:\\t\\3\\x\\" + is};
        now.held = 1;
        now.record.allowDelete = now.holder == "shared";
        now.lostEvents = droppedHere;
        Sources fresh(dir.string());
        Verdict r = compare({before}, {now}, fresh);
        CHECK(r.findings.empty() || contains(report({}, {before}, r), "a delete did not happen, strict holder\n    held file  C:\\t\\3\\x\\" + is + "\n"));
        CHECK(r.stayed.size() == listed);
        if (listed) CHECK(contains(report({}, {before}, r), "Temp files that stayed while they were held (1)\n") && contains(report({}, {before}, r), "\n  C:\\t\\3\\x\\" + is + ", strict holder\n"));
        return r.findings.size() == 1;
    };
    CHECK(!left("strict", "temp file leaked", false, "", ".again-3511", ".again-97", 0));
    CHECK(left("strict", "temp file leaked: [- .state-97 - a.json]", false, ""));
    CHECK(!left("shared", "temp file leaked: [- .state-97 - a.json]", false, ""));   // this holder lets it delete
    // when the output names no file, the report lists it without a test
    CHECK(!left("strict", "temp file leaked", false, "", ".state-3511", ".state-97", 1) && !left("strict", "found .state-98", false, "", ".state-3511", ".state-97", 1));
    CHECK(!left("strict", "temp file leaked: [- .state-97 - a.json]", true, ""));   // stays in the plain runs too
    CHECK(!left("strict", "temp file leaked: [- .state-97 - a.json]", false, "\tos.Remove(q)\n"));   // the test may have done it
    // a name that the plain runs use as well is no temp name, and another test may have made the file
    CHECK(!left("strict", "lists differ: [12345.ext, name] != [12345.ext]", false, "", "12345.ext", "12345.ext"));
    CHECK(left("strict", "stays: C:\\t\\3\\x\\12345.ext", false, "", "12345.ext", "12345.ext"));
    // the same with a folder that could not be deleted because of a file in it
    auto folder = [&](const char* holder, const char* text, const char* path) {
        std::vector<Run> before(1, run("", {{"t.py::test_left", P, ""}}, {}));
        Run now = run(holder, {{"t.py::test_left", F, text}}, {});
        for (Run* r : {&before[0], &now}) {
            string root = r == &now ? "C:\\t\\3" : "C:\\t\\1", dir2 = root + path;
            r->roots = {root};
            size_t cut = dir2.rfind('\\');
            r->record.events = {{E::Added, 1, dir2.substr(0, cut), {}, true}, {E::Added, 2, dir2, {}, true}, {E::Added, 3, dir2 + "\\part.txt", {}}, {E::Removed, 4, dir2 + "\\part.txt", {}}, {E::Removed, 5, dir2, {}, true}, {E::Removed, 6, dir2.substr(0, cut), {}, true}};
        }
        now.record.allowDelete = string(holder) == "shared";
        now.record.holds = {{"C:\\t\\3" + string(path) + "\\part.txt", 3, 203}};
        now.heldPaths = {now.record.holds[0].path};
        return compare(before, {now}, src);
    };
    v = folder("strict", "assert not [WindowsPath('C:/t/3/test_left0/item.k3x9q2.partial')]", "\\test_left0\\item.k3x9q2.partial");
    CHECK(v.findings.size() == 1 && v.findings[0].left);
    CHECK(folder("shared", "assert not [WindowsPath('C:/t/3/test_left0/item.k3x9q2.partial')]", "\\test_left0\\item.k3x9q2.partial").findings.empty());
    CHECK(folder("strict", "nothing in C:/t/3/test_left0", "\\test_left0\\item.k3x9q2.partial").findings.empty());
    CHECK(folder("strict", "nothing in C:\\t\\3\\TestLeft55\\001", "\\TestLeft55\\001").findings.empty());   // Go's own folder of the test
    CHECK(folder("strict", "nothing in C:\\t\\3\\tmpk3x9q2", "\\tmpk3x9q2").findings.empty());

    // in a file with code and tests, only what is compiled for tests alone can be such a helper
    auto inCode = [&](const string& code) {
        std::ofstream(dir / "src" / "mix.rs") << code << "\n#[cfg(test)]\nmod tests {\n    #[test]\n    fn a() {\n        log.write(1);\n        log.write(2).unwrap();\n    }\n}\n";
        Sources fresh(dir.string());
        auto line = std::to_string(std::count(code.begin(), code.end(), '\n') + 8);
        return findEvidence("thread 'x' panicked at src\\mix.rs:" + line + ":15:\nOs { code: 32, kind: Uncategorized }\n", {}, fresh).countsAsFinding();
    };
    CHECK(inCode("fn save() -> R {\n    #[cfg(test)]\n    if fault() {\n        return Err(e);\n    }\n    fs::rename(p, q)\n}"));
    CHECK(inCode("#[cfg(test)]\nfn fault() {}\nfn save() -> R {\n    fs::rename(p, q)\n}\n"));
    CHECK(!inCode("#[cfg(test)]\nfn help() -> R {\n    fs::rename(p, q)\n}\n"));
    CHECK(inCode("#[cfg(any(windows, test))]\nfn save() -> R {\n    fs::rename(p, q)\n}\n") && inCode("#[cfg(not(test))]\nfn save() -> R {\n    fs::rename(p, q)\n}\n"));
    CHECK(!inCode("#[cfg(any(test, feature = \"testing\"))]\nfn help() -> R {\n    fs::rename(p, q)\n}\n") && !inCode("#[cfg(all(test, windows))]\nfn help() -> R {\n    fs::rename(p, q)\n}\n"));
    CHECK(!inCode("#[cfg(test)]\nimpl Store {\n    fn move(&self) -> R { fs::rename(p, q) }\n}"));

    // the reported line is the last one of a longer statement
    auto spread = [&](const char* body) {   // line 9 has the unwrap()
        std::ofstream(dir / "tests" / "roll.rs") << "#[test]\nfn a() {\n" << body;
        Sources fresh(dir.string());
        return compare(plain, {run("shared", {{"a", F, busy}, {"b", P, ""}}, {})}, fresh).findings.size();
    };
    CHECK(spread("    log.write(1);\n    std::fs::rename(\n        &from,\n        &to,\n    )\n\n    .unwrap();\n}\n") == 0);
    CHECK(spread("    fs::write(&from, b\"1\").unwrap();\n    log.rename(\n        &from,\n        &to,\n    )\n\n    .unwrap();\n}\n") == 1);
    CHECK(spread("    run(|| {\n        fs::remove_file(&from)?;\n        n += 1;\n        Ok(())\n    })\n\n    .unwrap();\n}\n") == 0);
    CHECK(spread("    fs::write(&from, b\"1\").unwrap();\n    log.update(|v| {\n        n += 1;\n        Ok(())\n    })\n\n    .unwrap();\n}\n") == 1);

    // Vitest: a file that cannot be loaded has a result of its own and none for its tests
    const string vfile = "C:\\t\\r1\\conf.json.tmp";
    auto vitest = [&](const char* cases) { Run r = run("strict", {}, {}); r.heldPaths = {vfile}; r.results = readJunit(string("<testsuite>") + cases + "</testsuite>"); return r; };
    const char* passed = "<testcase classname=\"a.test.ts\" name=\"s &gt; one\"/><testcase classname=\"b.test.ts\" name=\"two\"/>";
    Run asUsual = vitest(passed);
    asUsual.holder.clear();
    v = compare({asUsual, asUsual}, {vitest("<testcase classname=\"a.test.ts\" name=\"a.test.ts\"><failure message=\"EBUSY: resource busy or locked, rename 'C:\\t\\r1\\conf.json.tmp' -&gt; 'C:\\t\\r1\\conf.json'\"/></testcase><testcase classname=\"b.test.ts\" name=\"two\"/>")}, src);
    CHECK(v.unfinished.empty() && v.findings.size() == 1 && v.findings[0].test == "a.test.ts.s > one");
    // pytest: the same for a file that it cannot import
    auto pytest = [&](const char* text) { Run r = run("strict", {}, {}); r.heldPaths = {vfile}; r.results = readPytest(text); return r; };
    asUsual = pytest("tests/test_a.py::test_one PASSED [ 50%]\ntests/test_b.py::test_two PASSED [100%]\n");
    asUsual.holder.clear();
    v = compare({asUsual, asUsual}, {pytest("tests/test_b.py::test_two PASSED [100%]\n==== ERRORS ====\n____ ERROR collecting tests/test_a.py ____\ntests\\test_a.py:3: in <module>\n    CONFIG = conf.load()\nsrc\\conf.py:9: in load\n    os.replace(tmp, path)\nE   PermissionError: [WinError 32] in use: 'C:\\\\t\\\\r1\\\\conf.json.tmp'\n===== short test summary info =====\nERROR tests/test_a.py - PermissionError: [WinError 32]\nERROR something else\n")}, src);
    CHECK(v.unfinished.empty() && v.findings.size() == 1 && v.findings[0].test == "tests/test_a.py::test_one" && v.findings[0].evidence.where == "src\\conf.py:9");
    // and for a subtest that failed while the test around it passed, as pytest 9 prints it
    v = compare({asUsual, asUsual}, {pytest("tests/test_a.py::test_one SUBFAILED[new] (i=1) [ 50%]\ntests/test_a.py::test_one PASSED [ 50%]\ntests/test_b.py::test_two PASSED [100%]\n==== FAILURES ====\n____ test_one [new] (i=1) ____\ntests\\test_a.py:3: \n_ _ _ _\nsrc\\conf.py:9: in load\n    os.replace(tmp, path)\nE   PermissionError: [WinError 32] in use: 'C:\\\\t\\\\r1\\\\conf.json.tmp' -> 'C:\\\\t\\\\r1\\\\conf.json'\n==== short test summary info ====\nSUBFAILED[new] (i=1) tests/test_a.py::test_one - PermissionError: x\n")}, src);
    CHECK(v.findings.size() == 1 && v.findings[0].test == "tests/test_a.py::test_one" && v.findings[0].evidence.where == "src\\conf.py:9");
    // only a clue: the output names a held file
    v = compare(plain, {run("shared", {{"a", F, "expected C:\\t\\3 to have no db.json\n"}, {"b", P, ""}}, {})}, src);
    CHECK(v.unclear.size() == 1 && v.unclear[0].clue.empty());
    Run r = run("shared", {{"a", F, "expected C:\\t\\3 to be empty, found old.dat\n"}, {"b", P, ""}}, {});
    r.heldPaths = {"C:\\t\\3\\two\\new.dat", "C:\\t\\3\\two\\old.dat"};
    v = compare(plain, {r}, src);
    CHECK(v.findings.empty() && v.unclear.size() == 1 && v.unclear[0].clue == r.heldPaths[1]);
    std::filesystem::remove_all(dir);
}

void alone() {
    using Args = std::vector<string>;
    CHECK(aloneCommand({"cargo", "test"}, "store::tests::save") == Args({"cargo", "test", "--", "--exact", "store::tests::save"}));
    CHECK(aloneCommand({"C:\\bin\\Cargo.exe", "+nightly", "test", "--", "--nocapture"}, "save - should panic") == Args({"C:\\bin\\Cargo.exe", "+nightly", "test", "--", "--nocapture", "--exact", "save"}));
    CHECK(aloneCommand({"cargo", "test"}, "save #2").empty() && aloneCommand({"cargo", "test"}, "src\\lib.rs - save (line 3)").empty());
    CHECK(aloneCommand({"cargo test && dir"}, "save").empty() && aloneCommand({"cargo", "nextest", "run"}, "save").empty());
    CHECK(aloneCommand({"python", "-m", "unittest", "-v"}, "tests.test_a.T.test_save") == Args({"python", "-m", "unittest", "-v", "-k", "*tests.test_a.T.test_save"}));
    CHECK(aloneCommand({"py", "-3", "-m", "xmlrunner", "discover"}, "test_a.T.test_save") == Args({"py", "-3", "-m", "xmlrunner", "discover", "-k", "*test_a.T.test_save"}));
    // Jest and Vitest take a pattern. What cmd or a pattern could misread is left open in it.
    CHECK(aloneCommand({"npx", "vitest", "run"}, "store > save (new)", "store > save (new)") == Args({"npx", "vitest", "run", "-t", "^store.+save .+new.+$"}));
    CHECK(aloneCommand({"node", "node_modules\\jest\\bin\\jest.js"}, "saves a&b", "saves a&b") == Args({"node", "node_modules\\jest\\bin\\jest.js", "-t", "^saves a.+b$"}));
    CHECK(aloneCommand({"npm", "test"}, "saves", "saves").empty() && aloneCommand({"npx", "vitest"}, "?!", "?!").empty());
    CHECK(aloneCommand({"cargo", "test"}, "a&b").empty() && aloneCommand({"python", "-m", "unittest"}, "a.T.test_\"x").empty());
    CHECK(aloneCommand({"python", "-m", "pytest"}, "a.py::test_save").empty() && aloneCommand({"go", "test", "-v"}, "TestSave").empty());

    const auto dir = std::filesystem::temp_directory_path() / "rsheldfile-alone-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "src");
    auto write = [&](const char* tests) { std::ofstream(dir / "src" / "lib.rs") << "fn save() {\n    let _ = fs::rename(a, b);\n}\n#[cfg(test)]\nmod tests {\n" << tests << "}\n"; return Sources(dir.string()); };
    const string body = "    #[test]\n    fn saves() {\n        super::save();\n        assert_eq!(super::load(), Some(1));\n    }\n";
    auto run = [&](const char* holder, Status s) {
        Run r;
        r.holder = holder;
        r.results.format = "cargo";
        r.results.tests = {{"tests::saves", s, s == Status::Fail ? "thread panicked at src\\lib.rs:9:9:\nassertion failed: None\n" : "", {}}};
        r.record.events.push_back({FileEvent::Added, 10, "C:\\t\\1\\a.tmp", "", false});
        if (s == Status::Pass) r.record.events.push_back({FileEvent::Renamed, 11, "C:\\t\\1\\a.tmp", "C:\\t\\1\\a.db", false});
        else r.record.holds.push_back({"C:\\t\\1\\a.tmp", 10, 210});
        r.record.temp = "C:\\t\\1";
        return r;
    };
    const Run plain = run("", Status::Pass), held = run("strict", Status::Fail);
    Run all = plain;
    all.results.tests.push_back({"tests::other", Status::Pass, "", {}});
    auto tell = [&](const Run& plain, const Run& held, Sources sources, Change c = {"tests::saves", "strict", {}, "None", {}, {}, {}}) { return explainAlone(c, all, plain, held, sources) ? c.moved + " | " + c.clue : ""; };
    CHECK(tell(plain, held, write(body.c_str())) == "C:\\t\\1\\a.tmp -> a.db | C:\\t\\1\\a.tmp");
    CHECK(tell(run("", Status::Fail), held, write(body.c_str())).empty());   // needs the other tests
    CHECK(tell(plain, run("strict", Status::Pass), write(body.c_str())).empty());
    Run more = held;   // the runner did not leave the others out
    more.results.tests.push_back({"tests::other", Status::Pass, "", {}});
    CHECK(tell(plain, more, write(body.c_str())).empty());
    more.results.tests[1].status = Status::Skip;
    CHECK(!tell(plain, more, write(body.c_str())).empty());
    more.results.tests[1].status = Status::Fail;
    CHECK(tell(plain, more, write(body.c_str())).empty());
    more.results.tests[1].name = "tearDownClass (tests)";   // no test, and only there because of the held file
    CHECK(!tell(plain, more, write(body.c_str())).empty());
    Run usual = held;   // the rename worked, so something else went wrong
    usual.record.events = plain.record.events;
    CHECK(tell(plain, usual, write(body.c_str())).empty());
    usual = held;
    usual.record.holds.clear();
    CHECK(tell(plain, usual, write(body.c_str())).empty());
    // a rotated log gets a new file with the old name, which keeps it. No rename at all is still telling, one of two is not.
    Run log = plain, stuck = held;
    log.record.events.push_back({FileEvent::Added, 12, "C:\\t\\1\\a.tmp", "", false});
    CHECK(tell(log, stuck, write(body.c_str())) == "C:\\t\\1\\a.tmp -> a.db | C:\\t\\1\\a.tmp");
    stuck.record.events.push_back({FileEvent::Added, 12, "C:\\t\\1\\x\\a.tmp", "", false});
    stuck.record.events.push_back({FileEvent::Renamed, 13, "C:\\t\\1\\x\\a.tmp", "C:\\t\\1\\x\\a.db", false});
    CHECK(tell(log, stuck, write(body.c_str())).empty());
    // the test or a helper next to it renames files itself
    CHECK(tell(plain, held, write("    #[test]\n    fn saves() {\n        let _ = fs::rename(a, b);\n    }\n")).empty());
    CHECK(tell(plain, held, write((body + "    fn swap() -> io::Result<()> {\n        fs::rename(a, b)\n    }\n").c_str())).empty());
    CHECK(!tell(plain, held, write((body + "    fn clean() -> io::Result<()> {\n        fs::remove_file(a)\n    }\n").c_str())).empty());
    // Vitest: the same, unless the test's file renames files
    std::filesystem::create_directories(dir / "test");
    auto js = [&](const char* line, const char* other = "test('moves it', () => { fs.renameSync(a, b) })\n", const string& title = "saves it") {
        std::ofstream(dir / "test" / "a.test.ts") << "import { save } from '../src/save'\ntest('saves it', () => {\n  " << line << "\n})\n";
        std::ofstream(dir / "test" / "b.test.ts") << other;
        Run p = plain, h = held;
        for (Run* r : {&p, &h}) r->results.format = "junit", r->results.tests[0].name = "test/a.test.ts.store > " + title, r->results.tests[0].own = "store > " + title;
        return tell(p, h, Sources(dir.string()), {"test/a.test.ts.store > " + title, "strict", {}, "", {}, {}, {}});
    };
    CHECK(!js("save(a)").empty() && js("fs.renameSync(a, b)").empty());
    // a title that no file has as it is: then no test file may rename anything, but SQL is no file operation
    CHECK(js("save(a)", "test('moves it', () => { fs.renameSync(a, b) })\n", "saves 5 files").empty());
    CHECK(!js("save(a)", "test('blocks RENAME TABLE a TO b', () => {})\n", "saves 5 files").empty());
    // Node's promises give no place. The error of a delete counts if the test's own file and the helpers delete nothing.
    auto noPlace = [&](const char* mine, const char* helper, const string& test, const char* text = "EBUSY: resource busy or locked, unlink 'C:\\t\\3\\up\\u-1.part'\n") {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "src");
        std::filesystem::create_directories(dir / "tests" / "support");
        std::ofstream(dir / "src" / "up.test.ts") << "it('stores it', async () => {\n  await up();\n});\n" << mine;
        std::ofstream(dir / "src" / "cli.test.ts") << "afterEach(async () => {\n  await rm(dir, { recursive: true });\n});\nit('runs it', async () => {});\n";
        std::ofstream(dir / "tests" / "support" / "tools.ts") << helper;
        Run p, h;
        for (Run* r : {&p, &h}) {
            r->results.format = "junit";
            r->results.tests = {{test, r == &h ? Status::Fail : Status::Pass, r == &h ? text : "", {}}, {"other", Status::Pass, "", {}}};
        }
        h.holder = "strict";
        h.held = 1;
        h.heldPaths = {"C:\\t\\3\\up\\u-1.part"};
        h.record.holds = {{h.heldPaths[0], 10, 210}};
        Sources fresh(dir.string());
        return compare({p}, {h}, fresh).findings.size();
    };
    const char* wipes = "export async function wipe() {\n  await rm(p);\n}\n";
    CHECK(noPlace("", "", "src/up.test.ts.uploads > stores it") == 1);   // Vitest names the file
    CHECK(noPlace("", "", "uploads stores it") == 1);                    // Jest gives the title
    CHECK(noPlace("", "", "src/cli.test.ts.cli > runs it") == 0 && noPlace("", "", "cli runs it") == 0);
    CHECK(noPlace("", "", "uploads stores 5 of them") == 0);             // any of the files may be meant
    CHECK(noPlace("import { readFile } from 'node:fs/promises';\n", "", "src/up.test.ts.uploads > stores it") == 1);
    CHECK(noPlace(wipes, "", "src/up.test.ts.uploads > stores it") == 0);
    CHECK(noPlace("", wipes, "src/up.test.ts.uploads > stores it") == 0);
    // The program returned the error and the test compares it. Then only the test's body could have made the call.
    const char* shown = "Error: expect(received).toEqual(expected)\n\n  Object {\n+   \"error\": Object {\n+     \"code\": \"EBUSY\",\n+     \"message\": \"EBUSY: resource busy or locked, unlink 'C:\\\\t\\\\3\\\\up\\\\u-1.part'\",\n+   },\n";
    CHECK(noPlace("", wipes, "uploads stores it", shown) == 1);
    CHECK(noPlace("function wipe() {\n  fs.rmSync(p);\n}\n", "", "uploads stores it", shown) == 0);

    // Jest: the program hides that it could not delete a file. If the test runs alone, a held file that is
    // deleted without a holder can only have been in the way of that.
    const char* helper = "";
    auto removes = [&](const char* body, const char* more, std::vector<const char*> files, const char* text = "Error: expect(received).toBe(expected)\n", bool lettersOnly = false) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "tests" / "support");
        std::ofstream(dir / "tests" / "support" / "tools.js") << helper;
        std::ofstream(dir / "tests" / "clean.test.js") << "import { clean } from '../clean.js';\n" << more << "describe('clean', () => {\n  afterEach(async () => {\n    await fs.rm(d, { recursive: true });\n  });\n\n  it('other', () => {\n    fs.unlinkSync(p);\n  });\n\n  it('drops old files', async () => {\n" << body << "  });\n});\n";
        Run runs[3];
        for (int i = 0; i < 3; i++) {
            const Status s = i == 2 ? Status::Fail : Status::Pass;
            runs[i].results.format = "junit";
            runs[i].results.tests = {{"clean drops old files", s, i == 2 ? text : "", {}}, {"clean other", i ? Status::Skip : Status::Pass, "", {}}};
            runs[i].record.temp = "C:\\t\\" + std::to_string(i);
            long long ms = 10;
            for (const char* f : files) {
                const string path = runs[i].record.temp + (lettersOnly ? string("\\c-HqWxY") + char('p' + i) : "\\c-Kd83Q" + std::to_string(i)) + "\\" + f;
                runs[i].record.events.push_back({FileEvent::Added, ms, path, "", false});
                if (i == 2) runs[i].record.holds.push_back({path, ms, ms + 200});
                if (i < 2) runs[i].record.events.push_back({FileEvent::Removed, ms + 1, path, "", false});
                ms += 10;
            }
        }
        Change c = {"clean drops old files", "strict", {}, "", {}, {}, {}};
        return explainAlone(c, runs[0], runs[1], runs[2], *std::make_unique<Sources>(dir.string())) && c.left && c.moved.empty() ? c.clue : "";
    };
    CHECK(removes("    expect(await clean(d)).toBe(1);\n", "", {"old.tmp"}) == "C:\\t\\2\\c-Kd83Q2\\old.tmp");
    CHECK(!removes("", "", {"old.tmp"}, "Error: expect(received).toBe(expected)\n", true).empty());   // a third of mkdtemp's names have no digit
    CHECK(removes("    fs.rmSync(p);\n", "", {"old.tmp"}).empty());
    CHECK(removes("", "function wipe() {\n  fs.rmSync(p);\n}\n", {"old.tmp"}).empty());
    CHECK(!removes("", "const move = (a, b) => fs.renameSync(a, b);\n", {"old.tmp"}).empty());   // nothing was renamed when it ran
    CHECK(removes("", "", {"old.tmp", "new.txt"}) == "C:\\t\\2\\c-Kd83Q2\\old.tmp");   // the other one goes after everything else
    CHECK(removes("", "", {"a.tmp", "b.tmp", "new.txt"}).empty());   // which of the two?
    CHECK(removes("", "", {"a.tmp", "b.tmp", "new.txt"}, "Error: found C:\\t\\2\\c-Kd83Q2\\b.tmp\n") == "C:\\t\\2\\c-Kd83Q2\\b.tmp");
    CHECK(removes("", "", {}).empty());
    // The hook hides that it could not delete the file, and then its folder is not empty. That is no proof against the program.
    CHECK(removes("", "", {"old.tmp"}, "Error: ENOTEMPTY: directory not empty, rmdir 'C:\\t\\2\\c-Kd83Q2'\n    at Object.rmdirSync (node:fs:1215:18)\n    at Object.<anonymous> (tests\\clean.test.js:5:8)\n").empty());
    CHECK(removes("", "", {"old.tmp"}, "Error: ENOTEMPTY: directory not empty, rmdir 'C:\\t\\2\\c-Kd83Q2'\n").empty());
    CHECK(!removes("", "", {"old.tmp"}, "Error: ENOTEMPTY: directory not empty, rmdir 'C:\\t\\2\\c-Kd83Q2'\n    at Object.rmdirSync (node:fs:1215:18)\n    at clean (clean.js:7:8)\n").empty());
    // A helper of the tests deletes files. That matters if the test calls it.
    auto withHelper = [&](const char* body) {
        helper = "import fs from 'fs';\nexport function wipe(p) {\n  try {\n    fs.unlinkSync(p);\n  } catch {}\n}\nexport const reset = async (d) => {\n  wipe(d + '/old.tmp');\n};\nexport function read(p) {\n  return fs.readFileSync(p);\n}\n";
        const string found = removes(body, "import { wipe, reset, read } from './support/tools.js';\n", {"old.tmp"});
        helper = "";
        return found;
    };
    CHECK(withHelper("    wipe(p);\n").empty() && withHelper("    await reset(d);\n").empty());
    CHECK(!withHelper("    expect(read(p)).toBe(1);\n").empty());

    // The same with Cargo and unittest
    bool record = false;
    auto gone = [&](const char* file, const char* source, const char* test, const char* own, const char* text = "assertion failed: !tmp.exists()\n") {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "src");
        std::filesystem::create_directories(dir / "tests" / "common");
        std::ofstream(dir / "tests" / "common" / "mod.rs") << "pub fn sweep(p: &Path) {\n    let _ = fs::remove_file(p);\n}\n";
        std::ofstream(dir / file) << source;
        Run runs[3];
        for (int i = 0; i < 3; i++) {
            runs[i].results.format = *own ? "unittest" : "cargo";
            runs[i].results.tests = {{test, i == 2 ? Status::Fail : Status::Pass, i == 2 ? text : "", own}};
            runs[i].record.temp = "C:\\t\\" + std::to_string(i);
            const string path = runs[i].record.temp + "\\.tmpa1B2c" + std::to_string(i) + "\\out.part";
            runs[i].record.events.push_back({FileEvent::Added, 10, path, "", false});
            if (i == 2) runs[i].record.holds.push_back({path, 10, 210});
            else runs[i].record.events.push_back({FileEvent::Removed, 11, path, "", false});
            // The program moves a record out of the way before it deletes it. Held, it stays, and so does the file beside it.
            if (record) {
                const string at = path.substr(0, path.rfind('\\') + 1);
                std::vector<FileEvent> more = {{FileEvent::Added, 10, at + "a.tmp", "", false}, {FileEvent::Renamed, 10, at + "a.tmp", at + "a", false}};
                if (i < 2) more.insert(more.end(), {{FileEvent::Renamed, 11, at + "a", at + "a.tmp", false}, {FileEvent::Removed, 11, at + "a.tmp", "", false}});
                runs[i].record.events.insert(runs[i].record.events.begin() + 1, more.begin(), more.end());
            }
        }
        Change c = {test, "strict", {}, "", {}, {}, {}};
        Sources fresh(dir.string());
        return worthAlone({}, c, fresh) && explainAlone(c, runs[0], runs[1], runs[2], fresh) && c.left ? c.clue : "";
    };
    auto rust = [&](const char* body, const char* more = "") {
        return gone("src/lib.rs", (string("pub fn stop(p: &Path) {\n    let _ = fs::remove_file(p);\n}\n\n#[cfg(test)]\nmod tests {\n    #[test]\n    fn drops() {\n        let dir = tempdir().unwrap();\n") + body + "        assert!(!tmp.exists());\n    }\n" + more + "}\n").c_str(), "tests::drops", "");
    };
    CHECK(rust("        stop(&tmp);\n") == "C:\\t\\2\\.tmpa1B2c2\\out.part");
    CHECK(!rust("        stop(&tmp);\n", "    #[test]\n    fn other() {\n        fs::remove_file(p).unwrap();\n    }\n").empty());
    record = true;
    CHECK(rust("        stop(&tmp);\n").empty());
    record = false;
    CHECK(rust("        fs::remove_file(&tmp).ok();\n").empty());
    CHECK(rust("        drop(dir);\n").empty() && rust("        let file = NamedTempFile::new_in(&dir).unwrap();\n").empty());
    CHECK(rust("        {\n            let inner = tempdir().unwrap();\n        }\n").empty());
    CHECK(rust("        wipe(&tmp);\n", "    fn wipe(p: &Path) {\n        let _ = fs::remove_file(p);\n    }\n").empty());
    CHECK(rust("        common::sweep(&tmp);\n").empty());
    CHECK(!rust("        stop(&tmp);\n", "    impl Drop for Root {\n        fn drop(&mut self) {\n            let _ = fs::remove_dir_all(&self.0);\n        }\n    }\n").empty());   // that is the end of the test
    // rstest makes "drops::case_1_plain" of it
    // An error that the output shows is not hidden. Here a lock file cannot be opened a second time.
    CHECK(gone("src/lib.rs", "#[cfg(test)]\nmod tests {\n    #[test]\n    fn locks() {\n        let second = lock(&root)?;\n    }\n}\n", "tests::locks", "", "Error: the lock is unavailable\n\nCaused by:\n    0: Sharing violation. (os error 32)\n").empty());
    CHECK(!gone("src/lib.rs", "#[cfg(test)]\nmod tests {\n    #[rstest]\n    fn drops(#[case] n: i32) {\n        stop(&tmp);\n    }\n}\n", "tests::drops::case_1_plain", "").empty());
    auto python = [&](const char* body, const char* more = "") {
        return gone("tests/test_a.py", (string("class TestA(unittest.TestCase):\n") + more + "    def tearDown(self):\n        shutil.rmtree(self.d)\n\n    def test_stop(self):\n        stop(self.d)\n" + body + "        self.assertEqual(os.listdir(self.d), [])\n").c_str(), "tests.test_a.TestA.test_stop", "test_stop", "AssertionError: Lists differ\n");
    };
    // unittest: the program hides that it could not delete the old file, and then the cleanup of the test fails too. Its
    // error stands first in the output. The test's own assertion failed as well, so the cleanup is not the reason.
    const string cleanup = "Traceback (most recent call last):\n  File \"C:\\py\\Lib\\tempfile.py\", line 911, in onexc\n    _os.unlink(path)\nPermissionError: [WinError 32] in use: 'C:\\t\\2\\tmpa1b2c3d2\\input.json'\n";
    const string assertion = "Traceback (most recent call last):\n  File \"C:\\w\\tests\\test_a.py\", line 9, in test_stop\n    self.assertEqual(code, 2)\nAssertionError: 64 != 2\n";
    bool again = true;
    auto both = [&](const char* source, const string& text) {
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir / "tests");
        std::ofstream(dir / "tests" / "test_a.py") << source;
        Run runs[3];
        for (int i = 0; i < 3; i++) {
            runs[i].results.format = "unittest";
            runs[i].results.tests = {{"tests.test_a.TestA.test_stop", i == 2 ? Status::Fail : Status::Pass, i == 2 ? text : "", "test_stop"}};
            runs[i].record.temp = "C:\\t\\" + std::to_string(i);
            const string at = runs[i].record.temp + (i == 2 ? "\\tmpa1b2c3d2\\" : i ? "\\tmpx9_k2qw1\\" : "\\tmp77hgt0z0\\");
            // Python tries the temp folder with a file of its own
            const string probe = runs[i].record.temp + "\\wn4dltw" + std::to_string(i);
            runs[i].record.events.push_back({FileEvent::Added, 9, probe, "", false});
            if (i == 2) runs[i].record.holds.push_back({probe, 9, 209}), runs[i].heldPaths.push_back(probe);
            else runs[i].record.events.push_back({FileEvent::Removed, 9, probe, "", false});
            for (const char* f : {"input.json", "out.json"}) {
                runs[i].record.events.push_back({FileEvent::Added, 10, at + f, "", false});
                if (i == 2) runs[i].record.holds.push_back({at + f, 10, 210}), runs[i].heldPaths.push_back(at + f);
            }
            if (i < 2) runs[i].record.events.insert(runs[i].record.events.end(), {{FileEvent::Removed, 11, at + "out.json", "", false}, {FileEvent::Added, 12, at + (again ? "out.json" : "input.json"), "", false}, {FileEvent::Removed, 20, at + "input.json", "", false}, {FileEvent::Removed, 20, at + "out.json", "", false}});
            if (i < 2 && !again) std::erase_if(runs[i].record.events, [](const FileEvent& e) { return e.ms == 11 || e.ms == 12; });
        }
        runs[2].holder = "strict";
        runs[2].held = 2;
        Sources fresh(dir.string());
        Verdict w = compare({runs[0], runs[1]}, {runs[2]}, fresh);
        if (w.testOwn.size() != 1) return string("not its own");
        Change c = w.testOwn[0];
        return worthAlone(w, c, fresh) && explainAlone(c, runs[0], runs[1], runs[2], fresh) && c.left ? c.clue : "";
    };
    const char* setUp = "class TestA(unittest.TestCase):\n    def setUp(self):\n        self.temp = tempfile.TemporaryDirectory()\n        self.addCleanup(self.temp.cleanup)\n\n    def test_stop(self):\n        self.assertEqual(stop(), 2)\n";
    CHECK(both(setUp, cleanup + "\n" + assertion) == "C:\\t\\2\\tmpa1b2c3d2\\out.json");
    again = false;   // the program makes no new one, so the end of the test deletes two files at once
    CHECK(both(setUp, cleanup + "\n" + assertion).empty());
    again = true;
    CHECK(both(setUp, cleanup).empty());   // only the cleanup failed
    CHECK(both("class TestA(unittest.TestCase):\n    def test_stop(self):\n        with tempfile.TemporaryDirectory() as d:\n            code = stop(d)\n            self.assertEqual(code, 2)\n\n    def test_b(self):\n        os.remove(p)\n", cleanup + "\n" + assertion) == "C:\\t\\2\\tmpa1b2c3d2\\out.json");
    CHECK(both("class TestA(unittest.TestCase):\n    def test_stop(self):\n        with tempfile.TemporaryDirectory() as d:\n            code = stop(d)\n        self.assertEqual(code, 2)\n", cleanup + "\n" + assertion).empty());   // the folder goes before the assertion
    CHECK(both("class TestA(unittest.TestCase):\n    def test_stop(self):\n        for n in range(2):\n            with tempfile.TemporaryDirectory() as d:\n                self.assertEqual(stop(d), 2)\n", cleanup + "\n" + assertion).empty());
    CHECK(both("class TestA(unittest.TestCase):\n    def test_stop(self):\n        temp = tempfile.TemporaryDirectory()\n        temp.cleanup()\n        self.assertEqual(stop(d), 2)\n", cleanup + "\n" + assertion).empty());
    CHECK(both("class TestA(unittest.TestCase):\n    def invoke(self):\n        with tempfile.TemporaryDirectory() as d:\n            return stop(d)\n\n    def test_stop(self):\n        self.assertEqual(self.invoke(), 2)\n", cleanup + "\n" + assertion).empty());   // it goes when the helper is done
    CHECK(!python("").empty() && python("        os.remove(p)\n").empty() && python("", "    def setUp(self):\n        clean(self)\n\n    def clean(self):\n        os.unlink(p)\n\n").empty());
    std::filesystem::remove_all(dir);
}

// Very large or hostile input must neither crash the tool nor keep it busy for hours.
static void largeInput() {
    auto seconds = [](auto&& work) {
        const auto begin = std::chrono::steady_clock::now();
        work();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    };
    std::string deep;   // a test can nest thousands of folders
    for (int i = 0; i < 100000; i++) deep += "\\d";
    CHECK(nameShape(deep + "\\x12") == deep + "\\x#");

    std::string nested;
    for (int i = 0; i < 100000; i++) nested += "running 1 test\n";
    for (int i = 0; i < 100000; i++) nested += "x\n";
    CHECK(seconds([&] { readCargo(nested); }) < 5);

    std::string text = "===== FAILURES =====\n";
    for (int i = 0; i < 100000; i++) text += "____ test_" + std::to_string(i) + " ____\na.py:1: Error\n";
    text += "===== short test summary info =====\n";
    for (int i = 0; i < 100000; i++) text += "FAILED a.py::test_" + std::to_string(i) + "\n";
    Results many;
    CHECK(seconds([&] { many = readPytest(text); }) < 5);
    CHECK(many.tests.size() == 100000 && many.tests[7].detail == "a.py:1: Error\n");

    Record plain, held;
    for (long long i = 0; i < 20000; i++) {
        const std::string folder = "C:\\t\\d" + std::to_string(i) + "\\", file = folder + "a.tmp";
        plain.events.push_back({FileEvent::Added, i, file, {}});
        plain.events.push_back({FileEvent::Renamed, i, file, folder + "a.db"});
        held.events.push_back({FileEvent::Added, i, file, {}});
        held.holds.push_back({file, i, i + 200});
    }
    size_t blocked = 0;
    CHECK(seconds([&] { blocked = blockedRenames({&plain}, held).size(); }) < 5);
    CHECK(blocked == 20000);
}

// GitHub Actions carries out what a line of output says if it starts with "::", blanks aside, or has "##[" in it.
// A test name can hold both, and a line break too.
static void commands() {
    Verdict v;
    v.stable = 4;
    v.unclear.push_back({"a\n::error::one", "strict", {}, "##[error]two", {}, {}, {}});
    v.unclear.push_back({"::add-mask::three", "strict", {}, "\xc2\xa0::error::four", {}, {}, {}});
    v.unclear.push_back({"tests/a.py::test_save", "strict", {}, "x", {}, {}, {}});
    Run first;
    first.output = "::stop-commands::five\n";
    const Setup setup;
    for (int stable : {4, 0}) {
        v.stable = stable;   // without a steady test the report shows the end of the output
        const std::string text = report(setup, {first}, v);
        CHECK(!contains(text, "##["));
        CHECK(contains(text, "tests/a.py::test_save"));
        for (const std::string& line : splitLines(text)) {
            size_t at = 0;
            while (at < line.size() && (line[at] == ' ' || (unsigned char)line[at] > 127)) at++;
            CHECK(!std::string_view(line).substr(at).starts_with("::"));
        }
    }
    CHECK(printableLine("unknown option a\n::error::b\r\n") == "unknown option a ::error::b");
    CHECK(printableLine("::error::b") == ": :error::b");
}

// Output of blank lines only, or of nothing but tests, takes many times its size in memory.
static void tooMuch() {
    auto refused = [](auto&& work) {
        try { work(); } catch (const std::exception& e) { return contains(e.what(), "million"); }
        return false;
    };
    CHECK(refused([] { splitLines(std::string(10000001, '\n')); }));
    std::string xml;
    for (int i = 0; i < 1000001; i++) xml += "<testcase name='a'/>";
    CHECK(refused([&] { readJunit(xml); }));
    // A source file of that size is no source file.
    const auto folder = std::filesystem::temp_directory_path() / "rsheldfile-unit-large";
    std::filesystem::create_directories(folder);
    std::ofstream(folder / "store.py") << "x\n";
    std::ofstream(folder / "large.py") << "x\n";
    std::filesystem::resize_file(folder / "large.py", (16 << 20) + 1);
    Sources sources(folder.string());
    CHECK(sources.files("store.py").size() == 1 && sources.files("store.py")[0].size() == 1);
    CHECK(sources.files("large.py").size() == 1 && sources.files("large.py")[0].empty());
    std::filesystem::remove_all(folder);
}

// Faults of the sixth review
static void namesAround() {
    namespace fs = std::filesystem;
    const fs::path top = fs::temp_directory_path() / "rsheldfile-unit-names";
    fs::remove_all(top);
    // The project itself, or a folder around it, may have a name like that of a folder with tests.
    const std::vector<string> held = {"C:\\Temp\\r1\\k\\data.db"};
    const string saved = "[WinError 5] Access is denied: 'C:\\\\Temp\\\\r1\\\\k\\\\data.tmp' -> 'C:\\\\Temp\\\\r1\\\\k\\\\data.db'\n";
    auto python = [&](const fs::path& root, const string& file) {
        Sources src(root.string());
        return findEvidence("Traceback (most recent call last):\n  File \"" + (root / "tests" / "test_a.py").string() + "\", line 3, in test_save\n    save()\n  File \"" + (root / file).string() + "\", line 2, in save\n    os.replace(tmp, p)\nPermissionError: " + saved, held, src, "test_save").origin;
    };
    auto node = [&](const fs::path& root, const string& file) {
        Sources src(root.string());
        return findEvidence("Error: EPERM: operation not permitted, rename 'C:\\Temp\\r1\\k\\data.tmp' -> 'C:\\Temp\\r1\\k\\data.db'\n    at save (" + (root / file).string() + ":3:5)\n    at " + (root / "test" / "a.test.js").string() + ":9:3\n", held, src).origin;
    };
    fs::create_directories(top / "test" / "store");
    CHECK(python(top / "test" / "store", "store.py") == Origin::Project && node(top / "test" / "store", "src/store.js") == Origin::Project);
    CHECK(python(top / "test" / "store", "tests/helper.py") == Origin::Test && node(top / "test" / "store", "test/helper.js") == Origin::Test);
    fs::create_directories(top / "test-utils" / ".git");
    fs::create_directories(top / "test-utils" / "tests");
    CHECK(python(top / "test-utils", "store.py") == Origin::Project && node(top / "test-utils", "src/store.js") == Origin::Project);
    // --dir names the folder with the tests
    CHECK(python(top / "test-utils" / "tests", "helper.py") == Origin::Test);
    // Many projects have a folder "lib". Python's own library is in one too, and that one has os.py in it.
    fs::create_directories(top / "app" / ".git");
    fs::create_directories(top / "app" / "env" / "Lib");
    std::ofstream(top / "app" / "env" / "Lib" / "os.py") << "x\n";
    CHECK(python(top / "app", "lib/store.py") == Origin::Project && python(top / "app", "src/lib/store/disk.py") == Origin::Project);
    CHECK(python(top / "app", "env/Lib/shutil.py") == Origin::Test);   // called by the test itself
    CHECK(python(top / "app", "env/Lib/site-packages/store.py") == Origin::Project);
    {
        Sources src((top / "app").string());
        const Evidence e = findEvidence("tests\\test_a.py:3: in test_save\n    save()\nsrc\\lib\\store.py:2: in save\n    os.replace(tmp, p)\nE   PermissionError: " + saved + "\nsrc\\lib\\store.py:2: PermissionError\n", held, src, "test_save");
        CHECK(e.origin == Origin::Project && e.where == "src\\lib\\store.py:2");
        // the same with Go, whose own code is in "src\runtime" and "src\testing"
        const string place = (top / "app" / "src" / "runtime" / "store.go").generic_string() + ":7";
        CHECK(findCrash("panic: rename C:\\Temp\\r1\\k\\data.tmp C:\\Temp\\r1\\k\\data.db: Access is denied.\n\ngoroutine 7 [running]:\npanic({0x6b, 0x56})\n\tC:/go/src/runtime/panic.go:859 +0x125\nstore.Save(...)\n\t" + place + " +0x25\nstore.TestSave(...)\n\tC:/w/x_test.go:9 +0x25\n", held, src).where == place);
    }
    fs::remove_all(top);

    // Go's encoder, which gotestsum uses, writes tabs, quotes and returns as numbers.
    Results r = readJunit("<testcase classname=\"m/a\" name=\"TestSave\"><failure message=\"Failed\">&#x9;a_test.go:8: open &#34;x&#34; &#233; &#x1F600;&#xD;&#xA;</failure></testcase>");
    CHECK(r.tests.size() == 1 && r.tests[0].detail == "Failed\n\ta_test.go:8: open \"x\" \xC3\xA9 \xF0\x9F\x98\x80\r\n");
    r = readJunit("<testcase name=\"a\"><failure>&#; &#x; &#xZ; &#0; &#x110000; &#99999999999; &# &</failure></testcase>");
    CHECK(r.tests[0].detail == "\n&#; &#x; &#xZ; &#0; &#x110000; &#99999999999; &# &");

    // the name of an attribute can stand in the text of another one
    r = readJunit("<testcase classname=\"reads name=x and status='notrun'\" name = \"saves 'a'\" time=\"1\"><failure type=\"a message=b\" message='no \"b\"'/></testcase>");
    CHECK(r.tests.size() == 1 && r.tests[0].name == "reads name=x and status='notrun'.saves 'a'" && r.tests[0].own == "saves 'a'");
    CHECK(r.tests[0].status == Status::Fail && r.tests[0].detail == "no \"b\"\n");
}

// Faults of the eleventh review
static void namesWithBlanks() {
    namespace fs = std::filesystem;
    const fs::path top = fs::temp_directory_path() / "rsheldfile-unit-blanks";
    fs::remove_all(top);
    fs::create_directories(top);
    std::ofstream(top / "dial_test.go") << "package dial\n\nfunc TestDial(t *testing.T) {\n\tos.Rename(a, b)\n}\n";
    Sources src(top.string()), none("nowhere");
    // Go and Python are installed in "C:\\Program Files" unless somebody chooses another folder. The test made these calls.
    const std::vector<string> held = {"C:\\Temp\\r1\\k\\data.db"};
    for (const string go : {"C:/go", "C:/Program Files/Go", "C:/Program Files (x86)/Go", "//server/my tools/Go"})
        CHECK(findCrash("panic: rename C:\\Temp\\r1\\k\\data.tmp C:\\Temp\\r1\\k\\data.db: Access is denied.\n\ngoroutine 7 [running]:\npanic({0x6b, 0x56})\n\t" + go + "/src/runtime/panic.go:859 +0x125\ndial.TestDial(...)\n\tC:/w/dial_test.go:4 +0x25\n", held, src).origin == Origin::Test);
    for (const string python : {"C:\\Python312", "C:\\Program Files\\Python312", "\\\\server\\my tools\\Python312", "\\\\file-1.local\\tools$\\of all\\Python312"}) {
        const Evidence e = findEvidence(">       shutil.rmtree(p)\ntests\\test_set.py:12: \n_ _ _\n" + python + "\\Lib\\shutil.py:770: in rmtree\nE   PermissionError: [WinError 32] being used by another process: 'C:\\\\Temp\\\\r1\\\\k\\\\data.db'\n\n" + python + "\\Lib\\shutil.py:666: PermissionError\n", held, src);
        CHECK(e && e.origin == Origin::Test);
    }
    // a folder in front of the project with a blank and "test" in its name
    Sources inside("C:/my test/store");
    const Evidence e = findEvidence("Error: EPERM: operation not permitted, rename 'C:\\Temp\\r1\\k\\data.tmp' -> 'C:\\Temp\\r1\\k\\data.db'\n    at save (C:/my test/store/src/store.js:3:5)\n", held, inside);
    CHECK(e.countsAsFinding() && e.where == "C:/my test/store/src/store.js:3");
    // what stands in front of a place is not a part of it
    CHECK(findEvidence("EPERM: operation not permitted, rename 'C:\\Temp\\r1\\k\\data.db' -> 'b'\n    at save C:\\w: in src/store.js:3:5\n", held, src).where == "src/store.js:3");

    for (const string front : {"at save https://x.org/a: in ", "at save //see ", "at save a//b/c ", "at save \\\\ "})
        CHECK(findEvidence("EPERM: operation not permitted, rename 'C:\\Temp\\r1\\k\\data.db' -> 'b'\n    " + front + "src/store.js:3:5\n", held, src).where == "src/store.js:3");

    // The temp folder of a test, as Go and pytest name it. Both were run to see these names.
    using E = FileEvent;
    auto found = [&](const string& name, const string& own, const string& folder, Sources& sources, const string& passes = {}, const std::vector<string>& more = {}) {
        std::vector<Run> runs;
        for (const char* holder : {"", "shared"}) {
            Run r;
            r.holder = holder;
            r.results.tests = {{name, *holder ? Status::Fail : Status::Pass, *holder ? "got 500\n" : "", own}};
            if (!passes.empty()) r.results.tests.push_back({passes, Status::Pass, ""});
            r.roots = {"C:\\t\\3"};
            r.record.allowDelete = true;
            const string file = string("C:\\t\\") + (*holder ? "3" : "1") + "\\" + folder + "\\db.json";
            for (const string& name : more) r.record.events.push_back({E::Added, 0, string("C:\\t\\") + (*holder ? "3" : "1") + "\\" + name, {}, true});
            r.record.events.push_back({E::Added, 1, file, {}});
            r.record.events.push_back({E::Added, 9, file + ".tmp-5", {}});
            if (*holder) r.record.holds = {{file, 1, 201}}, r.held = 1;
            else r.record.events.push_back({E::Renamed, 10, file + ".tmp-5", file});
            r.heldPaths = {file};
            runs.push_back(r);
        }
        return compare({runs[0]}, {runs[1]}, sources).findings.size() == 1;
    };
    const string longName = "TestDial/" + string(90, 'a');
    for (const auto& [name, folder] : std::vector<std::pair<string, string>>{{"TestDial/::1", "TestDial19\\001"}, {"TestDial/a::b", "TestDialab7\\001"}, {"TestDial/a:b", "TestDialab7\\001"}, {"TestDial/\"q\"", "TestDialq7\\001"}, {"TestDial/[::1]:80", "TestDial1807\\001"},
                                                                             {"TestDial/k=v", "TestDialk=v7\\001"}, {"TestDial/\u00e9", "TestDial\u00e97\\001"}, {longName, "TestDial" + string(55, 'a') + "7\\001"}, {longName, "TestDial" + string(90, 'a') + "7\\001"}})
        for (const string& own : {string(), name}) {
            CHECK(found((own.empty() ? "m/dial " : "m/dial.") + name, own, folder, none));
            CHECK(!found((own.empty() ? "m/dial " : "m/dial.") + name, own, folder, src));   // the test renames a file itself
        }
    CHECK(!found("m/dial TestDial/a:b", "", "TestDialac7\\001", none));
    // "TestDial1907" may be the folder of TestDial or of TestDial/1, and "test_load20" that of test_load or test_load2.
    CHECK(!found("m/dial TestDial/a", "", "TestDial1907\\001", none, "m/dial TestDial/1") && found("m/dial TestDial/a", "", "TestDial1907\\001", none));
    CHECK(found("m/dial TestDial/a", "", "TestDial2907\\001", none, "m/dial TestDial/1") && found("m/dial TestDial/1/a", "", "TestDial1907\\001", none, "m/dial TestDial/1"));
    CHECK(!found("m/dial TestDial", "", "TestDial1907\\001", none, "m/dial TestDial1") && !found("m/dial TestDial1", "", "TestDial1907\\001", none, "m/dial TestDial"));
    // Go's number is one of 32 bits, and pytest counts from 0, so most folders fit one name only.
    CHECK(!found("m/dial TestDial2", "", "TestDial2123456789\\001", none, "m/dial TestDial") && found("m/dial TestDial2", "", "TestDial21234567890\\001", none, "m/dial TestDial"));
    CHECK(!found("m/dial.TestDial/12", "TestDial/12", "TestDial12123456\\001", none, "m/dial TestDial/1") && found("m/dial.TestDial/12", "TestDial/12", "TestDial124123456789\\001", none, "m/dial TestDial/1"));
    CHECK(!found("m/dial TestDial/12", "", "TestDial12123456\\001", none, "m/dial TestDial/1") && found("m/dial TestDial/12", "", "TestDial124123456789\\001", none, "m/dial TestDial/1"));
    CHECK(found("m/dial TestDial5", "", "TestDial5123456789\\001", none, "m/dial TestDial"));
    CHECK(!found("a.py::test_load2", "", "test_load21", none, "a.py::test_load", {"test_load0", "test_load20"}) && found("a.py::test_load2", "", "test_load21", none, "a.py::test_load", {"test_load0"}));
    CHECK(!found("a.py::test_load", "", "test_load20", none, "a.py::test_load2") && found("a.py::test_load2", "", "test_load20", none, "a.py::test_load") && found("a.py::test_load", "", "test_load0", none, "a.py::test_load2"));
    for (const auto& [name, folder] : std::vector<std::pair<string, string>>{{"test_\u00f6de", "test_\u00f6de0"}, {"test_\u4fdd\u5b58[::1]", "test_\u4fdd\u5b58___1_0"}, {"test_\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7", "test_\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e7\u00e70"}}) {
        CHECK(found("tests/test_net.py::" + name, "", folder, none));
        CHECK(found("tests.test_net." + name, name, folder, none));
    }
    const Results r = readPytest("____ test_\u4fdd\u5b58[::1] ____\ntests\\test_x.py:4: PermissionError\n==== short ====\nFAILED tests/test_x.py::test_\u4fdd\u5b58[::1] - x\n");
    CHECK(r.tests.size() == 1 && contains(r.tests[0].detail, "test_x.py:4"));
    fs::remove_all(top);
}

// Fault of the thirteenth review: "a.json" can be made at once and deleted, or get its name from "a.json.tmp" and stay.
static void staysRenamed() {
    using E = FileEvent;
    Sources none("nowhere");
    auto left = [&](bool saves) {
        std::vector<Run> runs;
        for (const char* holder : {"", "strict"}) {
            const bool held = *holder;
            const string root = held ? "C:\\t\\3" : "C:\\t\\1", saved = root + (held ? "\\5e8a71c04b.json" : "\\91bd07f3a2.json"), scratch = root + (held ? "\\c27f60de19.json" : "\\08a4be5d73.json");
            Run r;
            r.holder = holder;
            r.results.tests = {{"m/kv TestList", held ? Status::Fail : Status::Pass, held ? "kv_test.go:9: 1 file: " + (saves ? saved : scratch) + "\n" : ""}};
            r.roots = {root};
            r.record.events = {{E::Added, 1, scratch, {}}};
            if (!held) r.record.events.push_back({E::Removed, 2, scratch, {}});
            if (saves) r.record.events.insert(r.record.events.end(), {{E::Added, 5, saved + ".tmp", {}}, {E::Renamed, 300, saved + ".tmp", saved}});
            if (held) r.record.holds = {{saves ? saved : scratch, 300, 500}}, r.heldPaths = {r.record.holds[0].path}, r.held = 1;
            runs.push_back(r);
        }
        return !compare({runs[0]}, {runs[1]}, none).findings.empty();
    };
    CHECK(left(false) && !left(true));
}

static void stopped() {
    using E = FileEvent;
    using C = StoppedCall;
    auto of = [](std::vector<C> calls, std::vector<E> events, long long written = -1) { return stoppedFiles(calls, events, [&](const std::string&, const C&) { return written; }); };
    const std::string t = "C:\\app\\settings.json.tmp", s = "C:\\app\\settings.json";
    const E made{E::Added, 100, t, {}};

    auto r = of({{C::Rename, 120, 110, 310, t}}, {made});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never && r[0].path == t && r[0].ms == 120);
    // tried again until it worked, 4 calls stopped
    r = of({{C::Rename, 120, 110, 310, t}, {C::Rename, 170, 110, 310, t}, {C::Rename, 220, 110, 310, t}, {C::Rename, 270, 110, 310, t}}, {made, {E::Renamed, 320, t, s}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Later && r[0].after == 200 && r[0].how == "renamed");
    // half a minute later: may be the next save
    r = of({{C::Rename, 120, 110, 310, t}}, {made, {E::Renamed, 30000, t, s}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Unclear);
    // gave up and cleaned up
    r = of({{C::Rename, 120, 110, 310, t}}, {made, {E::Removed, 400, t, {}}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Unclear && r[0].how == "deleted");
    // tried again with a new random name
    r = of({{C::Rename, 120, 110, 310, "C:\\app\\a.json.8812"}}, {{E::Added, 100, "C:\\app\\a.json.8812", {}}, {E::Added, 130, "C:\\app\\a.json.7731", {}}, {E::Renamed, 140, "C:\\app\\a.json.7731", "C:\\app\\a.json"}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Unclear && r[0].after == 20);
    // a rename of another file of that kind before the call says nothing, nor does one in another folder
    r = of({{C::Rename, 120, 110, 310, "C:\\app\\a.json.8812"}}, {{E::Renamed, 90, "C:\\app\\a.json.7731", "C:\\app\\a.json"}, {E::Added, 100, "C:\\app\\a.json.8812", {}}, {E::Renamed, 200, "C:\\app\\b\\a.json.7731", "C:\\app\\b\\a.json"}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    // a delete
    r = of({{C::Delete, 120, 110, 310, t}}, {made});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    r = of({{C::Delete, 120, 110, 310, t}}, {made, {E::Removed, 330, t, {}}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Later);
    // onto the held file, with and without success; and with POSIX semantics, which goes through at once
    r = of({{C::Replace, 120, 110, 310, s}}, {made});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    r = of({{C::Replace, 120, 110, 310, s}}, {made, {E::Renamed, 500, t, s}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Later && r[0].how == "replaced");
    CHECK(of({{C::Replace, 120, 110, 310, s}}, {made, {E::Renamed, 121, t, s}}).empty());
    // the folder of the held file, here two folders up
    r = of({{C::Replace, 120, 110, 310, "C:\\app\\new\\in\\x.txt"}}, {{E::Renamed, 400, "C:\\app\\new", "C:\\app\\old", true}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Later);
    r = of({{C::Replace, 120, 110, 310, "C:\\app\\newer\\x.txt"}}, {{E::Renamed, 400, "C:\\app\\new", "C:\\app\\old", true}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    // with the shared holder a held file may have another name by then
    r = of({{C::Replace, 150, 110, 310, t}}, {made, {E::Renamed, 120, t, s}, {E::Added, 130, t, {}}, {E::Renamed, 400, t, s}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Later && r[0].how == "replaced");
    // The folder of the file went somewhere else, say into the recycle bin. Nothing shows what became of the file in it.
    for (const E& gone : {E{E::Removed, 5000, "C:\\app", {}, true}, E{E::Renamed, 5000, "C:\\app", "C:\\old", true}})
        for (C::Kind kind : {C::Delete, C::Rename, C::Write}) {
            r = of({{kind, 120, 110, 310, t}}, {made, gone});
            CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Unclear && r[0].how == "its folder was moved or deleted" && r[0].after == 4880);
        }
    r = of({{C::Rename, 120, 110, 310, t}}, {{E::Removed, 50, "C:\\app", {}, true}, made, {E::Removed, 5000, "C:\\ap", {}, true}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    // if Windows dropped notices, the second try may be among them
    r = stoppedFiles({{C::Rename, 120, 110, 310, t}}, {made}, [](const std::string&, const C&) { return -1LL; }, true);
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Unclear && r[0].how.empty());
    // writing: only the time of the last write tells
    CHECK(of({{C::Write, 120, 110, 310, s}}, {}, -1)[0].outcome == StoppedFile::Never);
    CHECK(of({{C::Write, 120, 110, 310, s}}, {}, 340)[0].outcome == StoppedFile::Later);
    CHECK(of({{C::Read, 120, 110, 310, s}}, {}, 340)[0].outcome == StoppedFile::Unclear);
    // All of this in one tick of the clock: the file got its name just before the call, or an older one was deleted.
    CHECK(of({{C::Replace, 110, 110, 310, s, 3, 2}}, {{E::Renamed, 110, t, s, false, 1}})[0].outcome == StoppedFile::Never);
    CHECK(of({{C::Replace, 110, 110, 310, s, 3, 2}}, {{E::Renamed, 110, "C:\\app\\x", s, false, 1}, {E::Renamed, 110, t, s, false, 4}}).empty());
    CHECK(of({{C::Delete, 110, 110, 310, t, 3, 2}}, {{E::Removed, 110, t, {}, false, 1}, {E::Added, 110, t, {}, false, 1}})[0].outcome == StoppedFile::Never);
    CHECK(of({{C::Rename, 110, 110, 310, t, 4, 2}}, {{E::Renamed, 110, t, "C:\\app\\old", false, 1}, {E::Renamed, 110, t, s, false, 3}, {E::Renamed, 330, s, t, false, 5}})[0].how == "renamed");
    // the worse of two saves counts
    r = of({{C::Rename, 120, 110, 310, t}, {C::Rename, 9000, 8990, 9190, t}}, {made, {E::Renamed, 320, t, s}, {E::Added, 8990, t, {}}});
    CHECK(r.size() == 1 && r[0].outcome == StoppedFile::Never);
    // many files, many calls
    std::vector<C> calls;
    std::vector<E> events;
    for (int i = 0; i < 100000; i++) {
        const std::string f = "C:\\app\\f" + std::string(1, char('a' + i % 26)) + std::to_string(i) + ".tmp";
        events.push_back({E::Added, i, f, {}});
        calls.push_back({C::Rename, i + 1, i, i + 200, f});
    }
    CHECK(of(calls, events).size() == 100000);
}

static void openedOnLinux() {
    CHECK(programKind("/usr/bin/python3.13", false, false) == "python" && programKind("/usr/bin/python3.13 (deleted)", false, false) == "python");
    CHECK(programKind("/opt/node22/bin/node", false, true) == "node" && programKind("/tmp/x.test", true, false) == "go" && programKind("/t/deps/a-1f", false, true) == "rust");
    CHECK(programKind("/usr/bin/rm", false, false) == "c" && programKind("/usr/bin/nodejs-like", false, false) == "c" && programKind("/usr/bin/php8.3", false, false) == "other");
    auto of = [](OpenedFile::Call call, const char* opener, const char* caller) { return onWindows({call, "/a", {}, "x", opener, "y", caller, false}); };
    using O = OpenedFile;
    for (const char* k : {"python", "go", "c", "ruby"}) CHECK(of(O::Delete, k, "c").error == 32 && of(O::Rename, k, "rust").result == OnWindows::Fails && of(O::Replace, k, "rust").error == 5);
    for (const char* k : {"node", "rust"}) CHECK(of(O::Delete, k, "c").result == OnWindows::Works && of(O::Rename, k, "c").result == OnWindows::Works && of(O::Replace, k, "go").error == 5 && of(O::Replace, k, "rust").result == OnWindows::Works && of(O::Folder, k, k).error == 5);
    CHECK(of(O::Delete, "java", "java").result == OnWindows::Unknown && of(O::Folder, "java", "java").result == OnWindows::Fails);
    // The project opens files on Windows so that others may delete them. That helps no replaced file and no folder.
    auto sharing = [](OpenedFile::Call call) { return onWindows({call, "/a", {}, "x", "go", "y", "go", false}, true).result; };
    CHECK(sharing(OpenedFile::Delete) == OnWindows::Unknown && sharing(OpenedFile::Rename) == OnWindows::Unknown && sharing(OpenedFile::Replace) == OnWindows::Fails && sharing(OpenedFile::Folder) == OnWindows::Fails);
    CHECK(leaveOut("/dev/shm/sem.x") && leaveOut("/tmp/a.db-shm") && leaveOut("/p/.git/index.lock") && !leaveOut("/tmp/a.db"));
    // Measured on Windows Server 2022 and 2025
    auto used = [](OpenedFile::Call call, OpenedFile::Use use) { return onWindows({call, "/a", {}, "x", "node", "y", "node", false, use}); };
    CHECK(used(O::Delete, O::Current).error == 32 && used(O::Rename, O::Current).error == 32 && used(O::Folder, O::Current).error == 5);
    CHECK(used(O::Delete, O::Runs).error == 5 && used(O::Replace, O::Runs).error == 5 && used(O::Rename, O::Runs).result == OnWindows::Works && used(O::Delete, O::Runs).result == OnWindows::Fails);
    CHECK(used(O::Delete, O::Locked).result == OnWindows::Unknown && used(O::Folder, O::Locked).result == OnWindows::Fails);
    CHECK(used(O::Delete, O::Mapped).result == OnWindows::Unknown && used(O::Replace, O::Mapped).result == OnWindows::Works);
    CHECK(testIn("/tmp/TestSave2345/001/a") == "TestSave" && testIn("/tmp/pytest-of-me/pytest-3/test_save_a_0/x/b") == "test_save_a_" && testIn("/tmp/TestSave/001/a").empty() && testIn("/w/Test1/a").empty() && testIn("/tmp/pytest-of-me/pytest-3").empty() && testIn("").empty());
    // The name of a test may end in a number itself. Go's own has ten digits at most, pytest counts from 0 and cuts names at 30.
    CHECK(testIn("/tmp/TestSave21234567890/001/a") == "TestSave2" && testIn("/tmp/TestSave23999999999/001/a") == "TestSave2" && testIn("/tmp/TestSave25999999999/001/a") == "TestSave25" && testIn("/tmp/TestSave1234567890/001/a") == "TestSave");
    CHECK(testIn("/tmp/pytest-of-me/pytest-3/test_load20/a") == "test_load2 or test_load" && testIn("/tmp/pytest-of-me/pytest-3/test_load0/a") == "test_load" && testIn("/tmp/pytest-of-me/pytest-3/popen-gw1/test_load0/a") == "test_load");
    CHECK(testIn("/tmp/pytest-of-me/pytest-3/test_" + string(25, 'a') + "20/a") == "test_" + string(25, 'a'));
    Watched w;
    CHECK(w.code() == 2 && contains(openedReport("9", w), "NOT TESTED"));
    w.calls = 5;
    CHECK(w.code() == 0);
    for (int i = 0; i < 3; i++) w.files.push_back({O::Delete, "/tmp/TestA" + std::to_string(100 + i) + "/001/f.txt", {}, "/t/x.test", "go", "/t/x.test", "go", true});
    w.files.push_back({O::Delete, "/tmp/n", {}, "/usr/bin/node", "node", "/usr/bin/node", "node", true});
    w.files.push_back({O::Rename, "/tmp/a\n::error::x", "/tmp/b", "/usr/bin/php", "other", "/usr/bin/rm", "c", false});
    const std::string r = openedReport("9", w);
    CHECK(w.code() == 1 && contains(r, "STILL IN USE (1)") && contains(r, "2 more with a similar name") && !contains(r, "/tmp/n\n") && contains(r, "depends on how") && !contains(r, "\n::error::"));
}

static void usedByHand() {
    Setup setup{"9", "Windows", {}, {}, 200, 1, false, "C:\\T\\rsheldfile-1", {}, {"*.log"}};
    Use u;
    u.holder = "strict";
    u.folders = {"C:\\app"};
    u.skipped = {2};
    CHECK(u.exitCode() == 2 && contains(useReport(setup, u), "NOT TESTED"));
    u.left = true;
    CHECK(contains(useReport(setup, u), "left files in its temp folder") && contains(useReport(setup, u), "C:\\T\\rsheldfile-1\n"));
    u.running = true;
    CHECK(!contains(useReport(setup, u), "left files in its temp folder"));
    u.running = u.left = false;
    u.held = 3;
    CHECK(u.exitCode() == 0 && contains(useReport(setup, u), "No call was stopped for good") && contains(useReport(setup, u), "left out 2 files"));
    u.files.push_back({StoppedCall::Rename, StoppedFile::Later, 5, "C:\\app\\a.tmp", "renamed", 40});
    u.files.push_back({StoppedCall::Read, StoppedFile::Unclear, 5, "C:\\app\\b.tmp", {}});
    u.times = {"12:00:00", "12:00:01"};
    std::string r = useReport(setup, u);
    CHECK(u.exitCode() == 0 && contains(r, "less than 0.1 s after the call") && contains(r, "nothing that shows"));
    for (int i = 0; i < 25; i++) u.files.push_back({StoppedCall::Delete, StoppedFile::Never, 5, "C:\\T\\rsheldfile-1\\1\\x\n::error::y" + std::to_string(i), {}}), u.times.push_back("12:00:02");
    r = useReport(setup, u);
    CHECK(u.exitCode() == 1 && contains(r, "NOT DONE LATER (25)") && contains(r, "and 5 more, shown with --all") && contains(r, "25 files were in the way"));
    CHECK(contains(r, "%TEMP%\\x") && !contains(r, "\n::error"));
}

// Programs that try again for some time, and a search that has to find out for how long
// Passes without a holder, and with one the test skips itself or gives no result at all.
static void skippedWhileHeld() {
    Sources none("");
    auto run = [](string holder, std::vector<TestResult> tests) {
        Run r;
        r.holder = std::move(holder), r.held = 1, r.results.format = "go", r.results.tests = std::move(tests);
        return r;
    };
    const Run plain = run("", {{"a", Status::Pass, ""}, {"b", Status::Pass, ""}, {"c", Status::Pass, ""}});
    const Run one = run("strict", {{"a", Status::Pass, ""}, {"b", Status::Skip, ""}, {"c", Status::Skip, ""}}), two = run("strict", {{"a", Status::Pass, ""}, {"b", Status::Skip, ""}, {"c", Status::Pass, ""}});
    const Verdict v = compare({plain, plain}, {one, two}, none);
    CHECK(v.skipped.size() == 1 && v.skipped.contains("b") && v.exitCode() == 0);
    CHECK(contains(report({}, {plain, plain, one, two}, v), "1 test skipped itself in every run with a held file, so it was not tested then: b\n"));
    CHECK(compare({plain, plain}, {two, run("strict", plain.results.tests)}, none).skipped.empty());

    // "limit": the process ends early with any held file
    for (const bool ended : {true, false}) {
        LimitSearch search({"a", "b"}, {});
        std::map<int, std::vector<Run>> held;
        while (const int hold = search.next()) {
            held[hold].push_back(ended ? run("strict", {{"a", Status::Pass, ""}, {"b", Status::Started, ""}}) : run("strict", {{"a", Status::Pass, ""}, {"b", Status::Pass, ""}}));
            search.add(hold, held[hold].back().results);
        }
        Limits l;
        l.stable = 2, l.held = true;
        tellWhy(l, search, {"a", "b"}, {plain, plain}, held, none, {});
        CHECK(l.silent == (ended ? 1 : 0) && l.patient == (ended ? 1 : 2) && l.exitCode() == (ended ? 2 : 0));
        CHECK(contains(limitReport("x", "Windows", l, false), "1 test gave no result in some of these runs, so its limit is not known. rsheldfile run shows more.\n") == ended);
    }
    CHECK(errorCode("raise OSError(errno.EBUSY) -> EBUSY: resource busy") == "32");
    CHECK(errorCode("{ code: 5, details: 'no such user' }").empty() && errorCode("{ code: 5, kind: PermissionDenied }") == "5");
}

static void limits() {
    std::mt19937 random(5);
    struct Program { string name; int sure, never; };   // gets through "sure" always and through "never" never; in between chance decides
    const std::vector<Program> all = {{"none", 0, 1}, {"short", 60, 61}, {"loop", 220, 300}, {"clock", 180, 200}, {"random", 260, 900}, {"long", 2000, 2010}, {"patient", 9999, 9999}};
    int worst = 0;
    for (int round = 0; round < 300; round++) {
        std::vector<Program> programs = all;
        const bool wide = round % 2;   // one that chance decides about over a wide range takes all runs, and the report says so
        if (!wide) programs.erase(programs.begin() + 4);
        std::vector<string> names;
        for (const Program& p : programs) names.push_back(p.name);
        LimitSearch search(names, {});
        while (const int hold = search.next()) {
            Results r;
            for (const Program& p : programs) {
                const bool works = hold <= p.sure || (hold < p.never && (int)(random() % (p.never - p.sure)) >= hold - p.sure);
                r.tests.push_back({p.name, works ? Status::Pass : Status::Fail, ""});
            }
            search.add(hold, r);
        }
        if (!wide) worst = std::max(worst, search.tries());
        for (const Program& p : programs) {
            const Ends e = search.ends(p.name);
            if (p.name == "patient") { CHECK(!e.sometimes && !e.failed && e.worked == 3200); continue; }
            CHECK(e.worked < p.never && (!e.failed || e.failed > p.sure) && e.sometimes > p.sure);   // never a wrong end
            if (!wide) CHECK(e.sure && e.worked + std::max(20, e.worked / 4) >= p.sure && e.failed - std::max(20, e.failed / 4) <= p.never);
        }
        if (failures) return;
    }
    printf("limit: at most %d runs\n", worst);
    CHECK(worst < 40);

    // a run that gives no results does not go on forever
    LimitSearch dead({"a", "b"}, {});
    Results one;
    one.tests = {{"a", Status::Fail, ""}};
    int n = 0;
    while (const int hold = dead.next()) dead.add(hold, n++ % 2 ? one : Results{});
    CHECK(n <= 40);
    LimitSearch nothing({}, {});
    CHECK(nothing.next() == 0);

    // Programs that do not wait at all. Now and then the tool opens the file too late, with any hold time, and then they
    // pass. That is no end to look for.
    {
        std::vector<string> names;
        for (int i = 0; i < 10; i++) names.push_back("t" + std::to_string(i));
        LimitSearch search(names, {});
        while (const int hold = search.next()) {
            Results r;
            for (const string& name : names) r.tests.push_back({name, random() % 4 ? Status::Fail : Status::Pass, ""});
            search.add(hold, r);
        }
        Limits l;
        l.stable = 10, l.held = true, l.missed = 7;
        int early = 0;
        for (const string& name : names) {
            const Ends e = search.ends(name);
            CHECK(e.sometimes);
            early += e.atOnce && e.sure;
            if (e.atOnce) l.found.push_back({name, e, {}});
        }
        printf("limit: %d runs for programs that do not wait\n", search.tries());
        CHECK(search.tries() < 20 && early >= 8);
        const string text = limitReport("9", "Windows", l, true);
        CHECK(!contains(text, "always failed  from 3") && contains(text, "it hardly waits") && contains(text, "7 files were gone before they could be held"));
    }

    Limits l;
    l.stable = 3, l.patient = 1, l.held = true, l.tries = 12, l.times = {100, 200, 3200};
    l.found = {{"TestSave", {100, 200, 100 + 50, true}, {}}, {"TestLong", {400, 0, 800, false}, {}}};
    string text = limitReport("x", "Windows", l, false);
    CHECK(l.exitCode() == 1 && contains(text, "GIVES UP BEFORE 200 ms (1)") && contains(text, "always worked  up to 100 ms\n    failed at times from 150 ms\n    always failed  from 200 ms"));
    CHECK(contains(text, "Gets through 200 ms, but not through any time (1)") && contains(text, "never, up to 3200 ms\n    not sure") && contains(text, "1 of 3 tests never failed"));
    l.found.erase(l.found.begin());
    CHECK(l.exitCode() == 0);
    l.held = false;
    CHECK(l.exitCode() == 2 && contains(limitReport("x", "Windows", l, false), "NOT TESTED: no file was held"));
    // only the subtest is shown, and a long line is not cut inside a letter
    CHECK(aroundAnother("m TestA", {"m TestA", "m TestA/x"}) && !aroundAnother("m TestA", {"m TestA", "m TestAB"}) && aroundAnother("group", {"group > saves"}));
    {
        Limits l;
        l.stable = 1, l.held = true;
        l.found = {{"a", {20, 40, 40, true}, {}}};
        l.found[0].why.hint = std::string(199, 'x') + "\u00e9 and more";
        CHECK(contains(limitReport("9", "Windows", l, false), std::string(199, 'x') + "...\n"));
    }

    // Under load one run shows the cleanup of the test and the next one the program. All runs with this hold time count.
    const string program = "Error: EBUSY: resource busy or locked, rename 'C:\\t\\one\\two\\a.dat' -> 'b'\n    at save (lib/save.js:10:3)\n", cleanup = "Error: EBUSY: resource busy or locked, unlink 'C:\\t\\one\\two\\a.dat'\n    at clean (test/save.test.js:5:3)\n";
    auto why = [&](std::vector<std::pair<Status, string>> results) {   // each run is held for 200 ms, and one more test always passes
        LimitOptions options;
        options.runs = (int)results.size();
        LimitSearch search({"a", "b"}, options);
        std::map<int, std::vector<Run>> held;
        for (auto& [status, text] : results) {
            held[200].push_back(run("strict", {{"a", status, text}, {"b", Status::Pass, ""}}));
            search.add(200, held[200].back().results);
        }
        Limits l;
        Sources none("C:\\nowhere");
        tellWhy(l, search, {"a", "b"}, {run("", {{"a", Status::Pass, ""}, {"b", Status::Pass, ""}})}, held, none, {});
        CHECK(l.patient == 1 && l.found.size() + l.own.size() == 1);
        return l;
    };
    const Status F = Status::Fail;
    for (auto results : {std::vector<std::pair<Status, string>>{{F, cleanup}, {F, program}, {F, cleanup}}, {{F, program}, {F, cleanup}}, {{F, cleanup}, {F, program}}}) {
        const Limits l = why(results);
        CHECK(l.found.size() == 1 && l.found[0].why.evidence.operation == "rename");
    }
    CHECK(why({{F, cleanup}, {F, cleanup}}).own.size() == 1);
    // chance decides here, and the first run passed
    Limits chance = why({{Status::Pass, ""}, {F, program}});
    CHECK(chance.found.size() == 1 && chance.found[0].why.evidence.operation == "rename");
    CHECK(why({{Status::Pass, ""}, {F, cleanup}}).own.size() == 1);
}

int main() {
    limits();
    skippedWhileHeld();
    namesAround();
    namesWithBlanks();
    staysRenamed();
    stopped();
    usedByHand();
    openedOnLinux();
    commands();
    tooMuch();
    largeInput();
    goText();
    goJson();
    pytest();
    pytestSubtests();
    tap();
    tapOutput();
    cargo();
    junit();
    runnerFiles();
    unittest();
    wholeCommand();
    codes();
    evidence();
    comparing();
    blocked();
    hidden();
    alone();
    puts(failures ? "unit tests FAILED" : "unit tests passed");
    return failures != 0;
}

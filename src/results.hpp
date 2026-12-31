// Reads what a test runner printed and turns it into a list of tests.
#pragma once
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

enum class Status { Pass, Fail, Skip, Started };   // Started: began but never reported

struct TestResult {
    std::string name;
    Status status = Status::Started;
    std::string detail;   // the output that belongs to this test
    std::string own = {};   // JUnit XML and unittest: the name without the class
};

struct Results {
    std::string format;   // "go", "pytest", "tap", "cargo", "unittest", "junit" or "command"
    std::vector<TestResult> tests;
    bool cached = false;  // go test answered from its cache and ran nothing

    const TestResult* find(std::string_view name) const;

private:
    mutable std::unordered_map<std::string, size_t> places;   // made by the first call of find
    mutable size_t known = 0;                                 // tests in it
};

Results readGo(std::string_view output);
Results readGoJson(std::string_view output);
Results readPytest(std::string_view output);
Results readTap(std::string_view output);
Results readCargo(std::string_view output);
Results readUnittest(std::string_view output);
Results readJunit(std::string_view xml);

// Where do the parameters begin that pytest puts behind a name, "[::1]" in "a.py::test_save[::1]"? There may be
// anything in them. The length of the name if it has none.
size_t parametersAt(std::string_view test);

// format "auto" tries every text reader. If none finds a test, the command as a whole is the only test.
Results readOutput(std::string_view format, std::string_view output, unsigned exitCode);

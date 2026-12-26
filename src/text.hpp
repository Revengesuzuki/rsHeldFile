// Small string helpers. Everything is UTF-8.
#pragma once
#include <string>
#include <string_view>
#include <vector>

std::vector<std::string> splitLines(std::string_view text);
std::string lower(std::string_view s);   // ASCII only
std::string_view trim(std::string_view s);
bool contains(std::string_view s, std::string_view part);
size_t indentOf(std::string_view line);

// Forward slashes become backslashes, doubled backslashes become one, ASCII is lowered.
// Test output prints the same path in all of these ways.
std::string normalPath(std::string_view s);
// "\\xe9" for "é" and so on, as Python writes letters that its output cannot show
std::string pythonEscaped(std::string_view utf8);
std::string baseName(std::string_view path);

// A cache or build file of a test runner, which the project's own code does not write.
bool runnerFile(std::wstring_view path);

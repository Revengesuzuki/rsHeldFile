// Small string helpers. Everything is UTF-8.
#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

std::vector<std::string> splitLines(std::string_view text);   // throws if there are more than 10 million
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

// Calls "file" for every file below the folder. Links are not followed, and neither are folders that "skip"
// wants left out. A folder that cannot be read, say because its path is too long, does not stop the rest.
void walk(const std::filesystem::path& root, const std::function<bool(const std::filesystem::path&)>& skip, const std::function<void(const std::filesystem::path&)>& file);

// A cache or build file of a test runner, which the project's own code does not write.
bool runnerFile(std::wstring_view path);

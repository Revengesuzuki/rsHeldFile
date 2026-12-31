#pragma once
#include <string>

// Holds a file in a new folder under "parent" and tries what the held runs depend on.
// Returns an empty string when holding works there, or what went wrong.
std::string selfCheck(const std::wstring& parent, bool allowDelete, bool tell = false);

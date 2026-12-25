#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <string_view>

std::wstring wide(std::string_view s);
std::string utf8(std::wstring_view s);
std::string systemText(DWORD error);           // in the language Windows runs in
std::wstring fullPath(const std::wstring& p);  // absolute, long names, no trailing backslash
std::string driveInfo(const std::wstring& path);   // "D: NTFS"
bool sameDrive(const std::wstring& a, const std::wstring& b);
std::string windowsVersion();

// Deletes a folder this program made. Links inside it are removed, never followed.
bool removeTree(const std::wstring& dir);

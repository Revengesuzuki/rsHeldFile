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
std::wstring finalPath(const std::wstring& p); // the same, with links in it followed. For a folder that is there
std::string driveInfo(const std::wstring& path);   // "D: NTFS"
bool sameDrive(const std::wstring& a, const std::wstring& b);
bool within(const std::wstring& folder, const std::wstring& other);   // or the same; both as fullPath gives them
std::string windowsVersion();

// Deletes a folder this program made. Links inside it are removed, never followed.
// Makes the folder, or one with "-2", "-3" ... behind the name when a killed run left the first one.
bool makeNewFolder(std::wstring& path);
bool removeTree(const std::wstring& dir);

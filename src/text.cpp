#include "text.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

std::vector<std::string> splitLines(std::string_view text) {
    std::vector<std::string> out;
    while (!text.empty()) {
        size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (out.size() == 10'000'000) throw std::runtime_error("the tests printed more than 10 million lines");
        out.emplace_back(line);
        if (end == std::string_view::npos) break;
        text.remove_prefix(end + 1);
    }
    return out;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return out;
}

std::string_view trim(std::string_view s) {
    const char* blank = " \t\r\n";
    size_t a = s.find_first_not_of(blank);
    if (a == std::string_view::npos) return {};
    return s.substr(a, s.find_last_not_of(blank) - a + 1);
}

bool contains(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

size_t indentOf(std::string_view line) {
    size_t n = line.find_first_not_of(' ');
    return n == std::string_view::npos ? line.size() : n;
}

std::string normalPath(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : lower(s)) {
        if (c == '/') c = '\\';
        if (c == '\\' && !out.empty() && out.back() == '\\') continue;
        out += c;
    }
    return out;
}

std::string baseName(std::string_view path) {
    size_t cut = path.find_last_of("\\/");
    return std::string(cut == std::string_view::npos ? path : path.substr(cut + 1));
}

std::string pythonEscaped(std::string_view utf8) {
    std::string out;
    for (size_t i = 0; i < utf8.size();) {
        unsigned char c = utf8[i];
        size_t length = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        unsigned code = length == 1 ? c : c & (0x7f >> length);
        for (size_t k = 1; k < length && i + k < utf8.size(); k++) code = code << 6 | (utf8[i + k] & 0x3f);
        char text[11];
        snprintf(text, sizeof text, code < 0x100 ? "\\x%02x" : code < 0x10000 ? "\\u%04x" : "\\U%08x", code);
        if (length == 1) out += (char)c;
        else out += text;
        i += length;
    }
    return out;
}

void walk(const std::filesystem::path& root, const std::function<bool(const std::filesystem::path&)>& skip, const std::function<void(const std::filesystem::path&)>& file) {
    namespace fs = std::filesystem;
    std::vector<fs::path> folders = {root};
    while (!folders.empty()) {
        const fs::path folder = std::move(folders.back());
        folders.pop_back();
        std::error_code ec, unknown;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->symlink_status(unknown).type() != fs::file_type::directory) {   // also not a junction
                if (!it->is_directory(unknown)) file(it->path());
            } else if (!skip(it->path())) {
                folders.push_back(it->path());
            }
        }
    }
}

bool runnerFile(std::wstring_view path) {
    using std::wstring_view;
    auto digits = [](wstring_view s) { return !s.empty() && s.find_first_not_of(L"0123456789") == wstring_view::npos; };
    if (size_t at = path.find(L"\\go-build"); at != wstring_view::npos && digits(path.substr(at + 9, 1))) return true;
    for (wstring_view part : {L"\\.git\\", L"\\__pycache__\\", L"\\.pytest_cache\\", L"\\node-compile-cache\\", L"\\rustdoctest", L"\\jest\\haste-map-",
                              L"\\jest\\jest-transform-cache-", L"\\jest\\perf-cache-", L"\\node_modules\\.vite",
                              L"\\.rapid-failfile-tmp-"})
        if (path.find(part) != wstring_view::npos) return true;
    // coverage.py, which pytest-cov uses: ".coverage", and ".coverage.host.pid12.XaBc" for each process
    if (wstring_view name = path.substr(path.rfind(L'\\') + 1); name == L".coverage" || name.starts_with(L".coverage.") || name.starts_with(L".coverage-")) return true;
    // Jest's cache in a folder of the project's choice: the names go on with a hash
    for (wstring_view part : {L"\\haste-map-", L"\\jest-transform-cache-", L"\\perf-cache-"})
        if (size_t at = path.find(part); at != wstring_view::npos && path.substr(at + part.size()).find_first_not_of(L"0123456789abcdef") >= 8 && path.size() >= at + part.size() + 8) return true;
    // Vitest: a temp folder with a random name of 21 letters, in it one folder for each environment
    size_t file = path.rfind(L'\\'), folder = file == 0 || file == wstring_view::npos ? file : path.rfind(L'\\', file - 1);
    if (folder == wstring_view::npos || folder < 22 || path[folder - 22] != L'\\' || path.substr(folder - 21, 21).find(L'\\') != wstring_view::npos) return false;
    wstring_view name = path.substr(file + 1);
    return (name.starts_with(L".tmp-") && name.size() > 18 && digits(name.substr(5, 13)) && name.substr(18, 1) == L"-") || (name.size() == 40 && name.find_first_not_of(L"0123456789abcdef") == wstring_view::npos);
}

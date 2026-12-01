#include "core/csv_io.hpp"
#include "core/math_utils.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#endif

namespace aaplot {

static bool is_valid_utf8(std::string_view s) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) ++i;
        else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= n || (static_cast<unsigned char>(s[i + 1]) & 0xC0) != 0x80 || c < 0xC2) return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= n) return false;
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]), c2 = static_cast<unsigned char>(s[i + 2]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
            if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 >= 0xA0)) return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= n) return false;
            unsigned char c1 = static_cast<unsigned char>(s[i + 1]), c2 = static_cast<unsigned char>(s[i + 2]), c3 = static_cast<unsigned char>(s[i + 3]);
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
            if ((c == 0xF0 && c1 < 0x90) || c > 0xF4 || (c == 0xF4 && c1 >= 0x90)) return false;
            i += 4;
        } else return false;
    }
    return true;
}

static std::string ansi_or_gbk_to_utf8(const std::string& raw) {
#ifdef _WIN32
    if (raw.empty()) return {};
    UINT cp = 54936;
    int wlen = MultiByteToWideChar(cp, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wlen <= 0) { cp = CP_ACP; wlen = MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0); }
    if (wlen <= 0) return raw;
    std::wstring wide(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(cp, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wlen);
    int ulen = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) return raw;
    std::string out(static_cast<size_t>(ulen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wlen, out.data(), ulen, nullptr, nullptr);
    return out;
#else
    return raw;
#endif
}

std::string read_text_file_utf8(const std::filesystem::path& path, bool* had_crlf) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open file for reading: " + path.string());
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (had_crlf) *had_crlf = (raw.find("\r\n") != std::string::npos);
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF) {
        raw.erase(0, 3);
        return raw;
    }
    return is_valid_utf8(raw) ? raw : ansi_or_gbk_to_utf8(raw);
}

std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> lines;
    size_t start = 0, n = text.size();
    while (start < n) {
        size_t pos = text.find('\n', start);
        if (pos == std::string_view::npos) pos = n;
        size_t end = pos;
        if (end > start && text[end - 1] == '\r') --end;
        lines.emplace_back(text.substr(start, end - start));
        start = pos + 1;
    }
    return lines;
}

std::vector<std::string> parse_csv_line(std::string_view line, char delimiter) {
    std::vector<std::string> fields;
    std::string cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        char c = line[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') { cur.push_back('"'); ++i; }
                else in_quotes = false;
            } else cur.push_back(c);
        } else {
            if (c == '"' && cur.empty()) in_quotes = true;
            else if (c == delimiter) { fields.push_back(std::move(cur)); cur.clear(); }
            else cur.push_back(c);
        }
    }
    fields.push_back(std::move(cur));
    return fields;
}

std::string csv_escape(std::string_view field) {
    bool needs = false;
    for (char c : field) if (c == ',' || c == '"' || c == '\n' || c == '\r') { needs = true; break; }
    if (!needs) return std::string(field);
    std::string out = "\"";
    for (char c : field) { if (c == '"') out.push_back('"'); out.push_back(c); }
    out.push_back('"');
    return out;
}

std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
                else out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string normalize_col_name(std::string_view name) {
    if (name.size() >= 3 && static_cast<unsigned char>(name[0]) == 0xEF &&
        static_cast<unsigned char>(name[1]) == 0xBB && static_cast<unsigned char>(name[2]) == 0xBF) {
        name.remove_prefix(3);
    }
    std::string out;
    for (unsigned char c : name) if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

std::optional<size_t> find_column_alias(const std::vector<std::string>& headers, const std::vector<std::string>& aliases) {
    std::vector<std::string> nh;
    for (const auto& h : headers) nh.push_back(normalize_col_name(h));
    for (const auto& a : aliases) {
        std::string na = normalize_col_name(a);
        for (size_t i = 0; i < nh.size(); ++i) if (nh[i] == na) return i;
    }
    return std::nullopt;
}

std::optional<double> parse_finite_double(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    if (s.empty()) return std::nullopt;
    double val = 0.0;
    auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), val);
    if (ec == std::errc() && ptr == s.data() + s.size() && std::isfinite(val)) return val;
    std::string tmp(s);
    char* endp = nullptr;
    val = std::strtod(tmp.c_str(), &endp);
    if (endp == tmp.c_str() + tmp.size() && std::isfinite(val)) return val;
    return std::nullopt;
}

double parse_double_or_nan(std::string_view s) {
    auto v = parse_finite_double(s);
    return v.has_value() ? *v : kNaN;
}

CsvTable read_csv_table(const std::filesystem::path& path, size_t skip_rows, char delimiter) {
    auto lines = split_lines(read_text_file_utf8(path));
    CsvTable table;
    if (lines.size() <= skip_rows) return table;
    if (skip_rows > 0) table.skipped_meta_line = lines[0];
    table.headers = parse_csv_line(lines[skip_rows], delimiter);
    for (auto& h : table.headers) {
        while (!h.empty() && std::isspace(static_cast<unsigned char>(h.front()))) h.erase(h.begin());
        while (!h.empty() && std::isspace(static_cast<unsigned char>(h.back()))) h.pop_back();
    }
    table.rows.reserve(lines.size() - skip_rows - 1);
    for (size_t i = skip_rows + 1; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        if (std::all_of(lines[i].begin(), lines[i].end(), [](unsigned char c) { return std::isspace(c); })) continue;
        table.rows.push_back(parse_csv_line(lines[i], delimiter));
    }
    return table;
}

void write_binary_atomic(const std::filesystem::path& path, const std::string& bytes) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    auto tmp = path;
    tmp += ".tmp_aafpa";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Cannot open output file for writing: " + tmp.string());
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out.good()) throw std::runtime_error("Failed writing output file: " + tmp.string());
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(path, ec);
        ec.clear();
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            throw std::runtime_error("Failed finalizing output file: " + path.string());
        }
    }
}

void write_file_atomic(const std::filesystem::path& path, std::string_view content) {
    write_binary_atomic(path, std::string(content));
}

bool paths_refer_to_same(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    if (std::filesystem::exists(a, ec) && std::filesystem::exists(b, ec)) {
        if (std::filesystem::equivalent(a, b, ec) && !ec) return true;
    }
    std::string sa = std::filesystem::weakly_canonical(a, ec).string();
    std::string sb = std::filesystem::weakly_canonical(b, ec).string();
#ifdef _WIN32
    std::transform(sa.begin(), sa.end(), sa.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(sb.begin(), sb.end(), sb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return sa == sb;
}

std::filesystem::path next_output_directory(const std::filesystem::path& parent, const std::string& base_name) {
    std::string clean = sanitize_filename(base_name);
    if (clean.empty()) clean = "output";
    auto cand = parent / clean;
    if (!std::filesystem::exists(cand)) return cand;
    for (int idx = 2; idx < 100000; ++idx) {
        cand = parent / (clean + "_" + std::to_string(idx));
        if (!std::filesystem::exists(cand)) return cand;
    }
    throw std::runtime_error("Could not allocate unique output folder name.");
}

std::string sanitize_filename(std::string_view name) {
    std::string out;
    for (char c : name) {
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') out.push_back('_');
        else if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    return out;
}

std::string current_timestamp_str() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

} // namespace aaplot

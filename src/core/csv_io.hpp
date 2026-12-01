#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aaplot {

std::string read_text_file_utf8(const std::filesystem::path& path, bool* had_crlf = nullptr);
std::vector<std::string> split_lines(std::string_view text);
std::vector<std::string> parse_csv_line(std::string_view line, char delimiter = ',');
std::string csv_escape(std::string_view field);
std::string json_escape(std::string_view text);
std::string normalize_col_name(std::string_view name);

std::optional<size_t> find_column_alias(
    const std::vector<std::string>& headers,
    const std::vector<std::string>& aliases);

std::optional<double> parse_finite_double(std::string_view s);
double parse_double_or_nan(std::string_view s);

struct CsvTable {
    std::string skipped_meta_line;
    std::vector<std::string> headers;
    std::vector<std::vector<std::string>> rows;
};

CsvTable read_csv_table(const std::filesystem::path& path, size_t skip_rows = 0, char delimiter = ',');

void write_file_atomic(const std::filesystem::path& path, std::string_view content);
void write_binary_atomic(const std::filesystem::path& path, const std::string& bytes);

bool paths_refer_to_same(const std::filesystem::path& a, const std::filesystem::path& b);
std::filesystem::path next_output_directory(const std::filesystem::path& parent, const std::string& base_name);
std::string sanitize_filename(std::string_view name);
std::string current_timestamp_str();

} // namespace aaplot

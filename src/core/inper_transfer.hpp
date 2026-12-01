#pragma once

#include "core/inper_db.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace aaplot {

struct InperTransferOptions {
    std::filesystem::path input_path;
    std::filesystem::path output_dir;
    bool overwrite = false;
    bool skip_unaligned = false;
    bool in_place = false;
    bool batch = false;
};

struct InperTransferStats {
    std::filesystem::path db_path;
    std::filesystem::path output_dir;
    size_t total_frames = 0;
    size_t aligned_rows = 0;
    size_t marker_count = 0;
    int n_channels = 0;
    double duration_s = 0.0;
    double measured_fps = 0.0;
    bool skipped = false;
    bool validation_ok = true;
    std::vector<std::string> warnings;
};

std::string build_inper_meta_line(const InperRecording& rec, double measured_fps_val);
double compute_measured_fps(const InperRecording& rec);
bool is_remote_drive_path(const std::filesystem::path& path);

InperTransferStats run_inper_transfer_single(
    const InperTransferOptions& opts,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

std::vector<InperTransferStats> run_inper_transfer_batch(
    const InperTransferOptions& opts,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

} // namespace aaplot

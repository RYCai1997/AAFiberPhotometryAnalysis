#pragma once

#include "core/fiber_pretreatment.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace aaplot {

enum class InjectionMode {
    StartEnd, // writes <Name>Start and <Name>End (or single epoch with duration in Marker Check)
    Single
};

enum class TimeUnitMode {
    Auto,
    Milliseconds,
    Seconds
};

struct InjectionFinderConfig {
    std::filesystem::path fluo_path;
    std::filesystem::path events_path;
    std::filesystem::path motion_path; // optional Any-maze FreezingOutput.csv
    std::filesystem::path out_dir;
    double start_min = 30.0;
    double end_min = 90.0;
    double threshold = 3.0;
    double min_duration_s = 1.0;
    std::string marker_name = "Injection";
    InjectionMode mode = InjectionMode::StartEnd;
    TimeUnitMode time_unit = TimeUnitMode::Auto;
};

struct ArtifactEvent {
    double start_s = 0.0;
    double end_s = 0.0;
    double peak = 0.0;
    double peak_t_s = 0.0;
    double duration_s = 0.0;
};

struct InjectionCandidate {
    double start_s = 0.0;
    double end_s = 0.0;
    double peak = 0.0;
    double peak_t_s = 0.0;
    int event_count = 0;
};

struct InjectionFinderResult {
    std::filesystem::path out_dir;
    std::filesystem::path out_fluo_path;
    std::filesystem::path out_events_path;
    std::filesystem::path out_figure_path;

    InjectionCandidate candidate;
    std::vector<std::pair<std::string, double>> snapped_markers;
    bool resolved_ms_unit = true;

    double search_start_min = 30.0;
    double search_end_min = 90.0;
    std::vector<double> uniform_t_s;
    std::vector<double> artifact_index;
    std::vector<std::string> channel_names;
    std::vector<std::vector<double>> detrended_channels;
    std::vector<double> motion_t_s;
    std::vector<double> motion_val;
    std::vector<std::string> warnings;
};

// Direct in-memory detection on an already-loaded RWD CSV or Inper data.db recording (used inside Marker Check!)
InjectionFinderResult detect_injection_in_memory(
    const RwdRecording& rec,
    const InjectionFinderConfig& cfg,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

// CLI/file pipeline: reads Fluorescence.csv and writes binary-preserved outputs
InjectionFinderResult run_injection_finder(
    const InjectionFinderConfig& cfg,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

} // namespace aaplot

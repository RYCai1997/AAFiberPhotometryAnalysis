#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace aaplot {

struct BatchItemPreview {
    std::filesystem::path input_path;
    std::string display_name;   // e.g. "C56 / output_C56_CH1_470"
    std::string animal_id;
    std::string channel_folder;
    std::string channel_name;       // Normalized channel token e.g. "CH1", "CH2"
    std::string channel_wavelength; // Fluorescence wavelength e.g. "470", "410", "560"
    std::string event_name;         // Auto-detected event/marker name e.g. "shock"
    std::string detected_type;      // "Event Z-score CSV", "Event dF/F0 CSV", "Ignored (Full Trace)", etc.
    std::filesystem::path resolved_data_file;
    bool valid = false;
    std::string note;
};

struct BatchDetectedMetadata {
    std::vector<std::string> channels;     // e.g. {"CH1", "CH2"}
    std::vector<std::string> events;       // e.g. {"shock"}
    std::vector<std::string> wavelengths;  // e.g. {"470", "410"}
    std::map<std::string, double> event_durations_s; // e.g. {"shock": 2.0}
};

struct FiberBatchConfig {
    // User-selected list of channel folders or event_trials_*.csv files
    std::vector<std::filesystem::path> input_items;
    std::filesystem::path output_dir;
    std::string signal_preference = "zscore";   // "zscore" or "dff"
    std::string wavelength_filter = "auto";     // "auto", "MotionCorrected", "470", "410", "560"
    std::string channel_filter;                 // Optional channel/folder filter (e.g. "CH1", "CH2", blank = all)
    std::string align_marker_name;              // Optional marker filename filter (blank = all / first)
    bool pool_individual_trials = false;

    std::string time_unit = "s";                // "s", "min", or "h"
    std::string color_scheme = "Yellow";        // "Yellow" or "Blue"
    double plot_width_in = 4.0;                 // Custom plot width (default 4:3)
    double plot_height_in = 3.0;                // Custom plot height
    bool auto_scale = true;
    double x_min = -5.0;
    double x_max = 30.0;
    double x_tick_step = 10.0;
    double y_min = -5.0;
    double y_max = 30.0;
    double y_tick_step = 10.0;
    double auc_start = 0.0;
    double auc_end = 30.0;
    double mean_center = 5.0;
    bool show_sem_band = false;
    bool write_files = true; // false for Preview-only (in-memory, no disk writes)

    // Trace, axis, and tick geometry styling
    double individual_trace_width = 2.0;
    double mean_trace_width = 5.0;
    double axis_line_width = 2.0;
    double tick_length_px = 5.0;
    double tick_label_pad_px = 6.0;
    double xlabel_pad_px = 8.0;
    double ylabel_pad_px = 8.0;

    // Event marker styling ("dashed" above traces | "shadow" below traces | "none")
    std::string event_marker_style = "dashed";
    double event_dash_width = 5.0;
    double event_dash_len = 20.0;
    double event_dash_gap = 20.0;
    std::string event_dash_color = "#000000";
    double event_duration = 2.0; // in cfg.time_unit
    std::string event_shadow_color = "#94A3B8";
    double event_shadow_alpha = 0.25;

    // Custom plot title & per-element typography (all default to 30 pt)
    std::string plot_title;
    bool show_legend = false;
    std::string title_font_family = "Arial";
    double title_font_pt = 30.0;
    std::string xlabel_font_family = "Arial";
    double xlabel_font_pt = 30.0;
    std::string ylabel_font_family = "Arial";
    double ylabel_font_pt = 30.0;
    std::string tick_font_family = "Arial";
    double tick_font_pt = 30.0;
    std::string legend_font_family = "Arial";
    double legend_font_pt = 30.0;
};

struct FiberBatchFileMetrics {
    std::string file_stem;
    std::string source_type;
    int trial_count = 0;
    double dt_s = 0.0;
    double auc = 0.0;
    double mean_window = 0.0;
    std::vector<std::string> warnings;
};

struct FiberBatchResult {
    std::filesystem::path output_dir;
    std::filesystem::path plot_svg_path;
    std::filesystem::path plot_png_path;
    std::filesystem::path metrics_csv_path;
    std::filesystem::path summary_csv_path;
    std::filesystem::path params_txt_path;

    std::string time_unit = "s";
    std::vector<FiberBatchFileMetrics> file_metrics;
    std::vector<std::string> trace_names;
    std::vector<double> common_time_s;
    std::vector<double> common_time_unit;
    std::vector<std::vector<double>> aligned_traces;
    std::vector<double> mean_trace;
    std::vector<double> sd_trace;
    std::vector<double> sem_trace;
    std::vector<int> n_trace;

    double auto_x_min = -5.0;
    double auto_x_max = 30.0;
    double auto_x_step = 5.0;
    double auto_y_min = -5.0;
    double auto_y_max = 15.0;
    double auto_y_step = 5.0;

    std::vector<std::string> warnings;
    std::vector<std::string> skipped_files;
};

double batch_time_unit_divisor(const std::string& unit);

// Inspect a file or folder — recognizes Event Trial CSVs with animal/channel hierarchy & ignores full traces!
BatchItemPreview inspect_batch_item(
    const std::filesystem::path& path,
    const std::string& signal_preference = "zscore",
    const std::string& marker_filter = "",
    const std::string& channel_filter = "");

// Discover ALL matching channel folders / Event Trial CSVs inside a cohort/animal/-Analysis folder
std::vector<std::filesystem::path> discover_batch_items_in_folder(
    const std::filesystem::path& folder,
    const std::string& signal_preference = "zscore",
    const std::string& marker_filter = "",
    const std::string& channel_filter = "");

// Auto-detect available channels, event names, and fluorescence wavelengths across queued items
BatchDetectedMetadata discover_batch_metadata(
    const std::vector<std::filesystem::path>& items);

// Build standardized output subfolder name: <ParentFolder>_<Metric>_<Event>_<Channel>_<Wavelength>
std::string build_batch_output_subfolder_name(
    const std::filesystem::path& parent_output_dir,
    const FiberBatchConfig& cfg,
    const std::vector<std::string>& detected_events,
    const std::vector<std::string>& detected_channels,
    const std::vector<std::string>& detected_wavelengths);

FiberBatchResult run_fiber_batch_analysis(
    const FiberBatchConfig& cfg,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

} // namespace aaplot

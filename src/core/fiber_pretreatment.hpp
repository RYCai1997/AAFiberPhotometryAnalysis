#pragma once

#include "core/math_utils.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace aaplot {

inline const std::vector<std::string> kSupportedWavelengths = {"410", "470", "560"};
inline constexpr const char* kSessionBinaryFilename = "AAFiberPhotometry_session.aafpa";

struct RwdMarker {
    std::string id;
    double time_min = 0.0;
    double duration_s = 0.0; // Epoch duration in seconds (0 = point event)
    std::string name;
    std::string source = "original"; // "original", "manual", "batch", "auto_injection"
};

// Pre-bleaching Data QC: Artifact Removal (excise & splice) and Signal Jump Correction
struct ArtifactRemoveInterval {
    double start_min = 0.0;
    double end_min = 0.0;
    std::string note;
};

struct SignalJumpCorrection {
    std::string channel = "All";    // "All" or specific channel e.g. "CH1"
    std::string wavelength = "All"; // "All" or specific wavelength e.g. "470"
    double baseline_start_min = 0.0;
    double baseline_end_min = 0.0;
    double jump_start_min = 0.0;
    double jump_end_min = 0.0;
    bool apply_to_end = false;      // If true, shift extends from jump_start_min to end of recording
    std::string note;
};

struct RwdDataQcConfig {
    std::vector<ArtifactRemoveInterval> artifact_removals;
    std::vector<SignalJumpCorrection> jump_corrections;

    bool empty() const {
        return artifact_removals.empty() && jump_corrections.empty();
    }
};

struct RwdRecording {
    std::filesystem::path folder;
    std::filesystem::path source_file; // Fluorescence.csv or data.db
    std::string source_type = "RWD CSV"; // "RWD CSV", "Inper SQLite", "Inper SQLite (Legacy)"
    std::string metadata_line;
    std::string source_fingerprint;
    double sample_rate_hz = 10.0;

    std::vector<double> time_ms;
    std::vector<double> time_s;
    std::vector<double> time_min;
    // Key: "CH1-410", "CH1-470", etc.
    std::map<std::string, std::vector<double>> columns;
    std::map<std::string, GapFillInfo> gap_fills;
    std::map<std::string, std::vector<std::string>> channel_wavelengths;
    std::vector<std::string> channel_names; // sorted CH1, CH2, ...
    std::vector<RwdMarker> original_markers;
    std::vector<std::string> warnings;
    RwdDataQcConfig applied_qc;
};

struct DataQcApplyResult {
    RwdRecording recording;
    std::vector<RwdMarker> working_markers;
    size_t removed_samples = 0;
    size_t relocated_markers = 0;         // Markers inside removed intervals relocated to the splice point
    std::vector<double> splice_times_min; // Post-splice timestamps where artifact intervals were excised
    std::vector<std::string> log_notes;
};

struct ModelSuggestion {
    std::string model;
    std::string reason;
    double fade_fraction = kNaN;
    double log_r2 = kNaN;
    double decays_in_window = kNaN;
};

struct BleachingFitResult {
    std::string wavelength;
    std::string model = "double_exponential";
    std::string baseline_mode = "fit_constant";
    double offset = 0.0;
    double entered_baseline = 0.0;
    double effective_baseline = 0.0;
    bool converged = false;
    bool reused_from_cache = false;
    double rmse_selected = kNaN;
    double bic_selected = kNaN;
    double aicc_selected = kNaN;
    size_t selected_samples = 0;

    double constant = kNaN;
    double slope = kNaN;
    double amp1 = kNaN, tau1 = kNaN;
    double amp2 = kNaN, tau2 = kNaN;

    double pls_beta = 8.0;
    double pls_lambda = 10.0;
    double pls_smoothing_s = -1.0;
    double pls_cutoff_s = kNaN;
    int pls_iterations = 0;
    size_t pls_fit_points = 0;
    bool pls_downsampled = false;
    std::vector<double> knot_t;
    std::vector<double> knot_z;

    std::vector<double> fitted_curve;
    std::vector<std::string> warnings;

    nlohmann::json to_json() const;
    static BleachingFitResult from_json(const std::string& wl, const nlohmann::json& j);
};

struct RwdProcessingConfig {
    std::string source_channel = "CH1";
    double range_start_min = 0.0;
    double range_end_min = 0.0;
    std::string analysis_wavelength = "470";
    std::string reference_wavelength = "410"; // "None" for single-wavelength
    std::string combine_mode = "Regression";  // "Regression" (Soft-L1 motion fit) or "Ratio"
    std::string bleaching_form = "additive";  // "additive", "multiplicative"

    std::map<std::string, double> offsets;
    std::map<std::string, double> fitting_baselines;
    std::map<std::string, std::string> fit_models;
    std::map<std::string, std::string> baseline_modes;
    std::map<std::string, std::vector<std::pair<double, double>>> fit_regions_min;
    std::map<std::string, double> fit_betas;
    std::map<std::string, double> fit_smoothing_s;

    bool exclude_marker_windows = true;
    double exclude_before_s = 5.0;
    double exclude_after_s = 60.0;
    std::vector<std::pair<double, double>> exclusion_windows_min;
};

struct RegressionFitInfo {
    bool active = false;
    double slope = kNaN;
    double intercept = kNaN;
    size_t n_samples = 0;
    double median_raw_primary = kNaN;
};

struct ReferenceEventRow {
    double marker_time_min = 0.0;
    std::string marker_name;
    double primary_peak_pct = kNaN;
    double reference_peak_pct = kNaN;
    bool in_phase = false;
    double ratio = kNaN;
};

struct ReferencePolarityReport {
    std::string verdict = "no_events";
    std::string summary;
    double r_all = kNaN;
    double r_quiet = kNaN;
    double slope_all = kNaN;
    double slope_quiet = kNaN;
    double level_matched = kNaN;
    double ratio_mean = kNaN;
    double ratio_sd = kNaN;
    double ratio_cv = kNaN;
    double signal_size_cv = kNaN;
    double reference_size_cv = kNaN;
    double amplitude_correlation = kNaN;
    double in_phase_fraction = kNaN;
    std::vector<ReferenceEventRow> events;

    nlohmann::json to_json() const;
};

struct ReferenceLeakInfo {
    bool available = false;
    double removed_fraction = kNaN;
    double kept_fraction = kNaN;
    double weight_used = kNaN;
    std::string warning;
    nlohmann::json to_json() const;
};

struct RwdProcessedData {
    RwdProcessingConfig applied_config;
    std::vector<double> original_time_s;
    std::vector<double> original_time_min;
    std::vector<double> relative_time_s;
    std::vector<double> relative_time_min;
    double sample_rate_hz = 10.0;
    double zero_time_min = 0.0;

    std::vector<std::string> wavelengths;
    std::map<std::string, std::vector<double>> raw_traces;
    std::map<std::string, std::vector<double>> fitted_curves;
    std::map<std::string, std::vector<double>> corrected_traces;
    std::map<std::string, BleachingFitResult> fit_results;

    std::vector<double> combined_signal;
    std::vector<double> analysis_trace;
    double analysis_f0_declared = kNaN;
    double weight_used = kNaN;
    std::string analysis_label;

    RegressionFitInfo regression_fit;
    ReferenceLeakInfo reference_leak;
    std::optional<ReferencePolarityReport> reference_check;
    std::vector<std::string> warnings;
    std::string cache_split_summary;
};

struct RwdNormConfig {
    double baseline_start_min = 0.0;
    double baseline_end_min = 1.0;
    std::optional<double> zero_time_min;
    double display_smooth_s = 0.0;
    bool downsample_enabled = false;
    std::string downsample_mode = "points";
    double downsample_value = 1.0;
};

struct RwdNormalizedData {
    RwdNormConfig config;
    std::vector<double> relative_time_s;
    std::vector<double> relative_time_min;

    double analysis_f0_mean = kNaN;
    double analysis_dff_base_mean = kNaN;
    double analysis_dff_base_sd = kNaN;
    std::vector<double> dff_percent;
    std::vector<double> zscore;

    std::map<std::string, double> channel_f0_mean;
    std::map<std::string, double> channel_dff_base_sd;
    std::map<std::string, std::vector<double>> dff_by_wl;
    std::map<std::string, std::vector<double>> zscore_by_wl;
};

struct RwdEventConfig {
    std::vector<std::string> signal_keys;
    std::vector<RwdMarker> selected_markers;
    double pre_seconds = 5.0;
    double post_seconds = 30.0;
    double baseline_seconds = 5.0;
    bool pool_baseline_sd = false;
    // Baseline source: false = per-trial pre-stimulus window (baseline_seconds above),
    // true = the full-trace baseline window chosen in the Trace tab. In that mode the
    // F0 used for dF/F0 and the mean/SD used for Z come from the whole-trace window,
    // so every trial is referenced to the same baseline instead of its own pre-window.
    bool use_trace_baseline = false;
    double trace_baseline_start_min = 0.0;  // relative (valid-range) minutes
    double trace_baseline_end_min = 0.0;
    std::string average_z_mode = "mean_of_trials";
    // Post-calculation smoothing & downsampling (applied AFTER dF/F0 & Z-score calculation)
    double smooth_s = 0.0;
    bool downsample_enabled = false;
    std::string downsample_mode = "points"; // "points" (Every N pts) or "seconds" (Every T sec)
    double downsample_value = 1.0;
};

struct EventTrialData {
    int trial_index = 0;
    size_t source_event_index = 0;
    std::string marker_id;
    std::string marker_name;
    double marker_time_min = 0.0;
    double marker_duration_s = 0.0;
    double f0 = kNaN;
    double baseline_dff_sd = kNaN;
    double baseline_dff_sd_own = kNaN;
    size_t baseline_dff_n = 0;
    std::vector<double> corrected;
    std::vector<double> dff_percent;
    std::vector<double> zscore;
};

struct EventSignalResult {
    std::string signal_key;
    std::string signal_label;
    std::string export_prefix;
    double pooled_baseline_sd = kNaN;
    // Whole-trace baseline statistics (only filled when config.use_trace_baseline)
    double trace_baseline_f0 = kNaN;
    double trace_baseline_dff_mean = kNaN;
    double trace_baseline_dff_sd = kNaN;
    std::vector<EventTrialData> trials;
    std::vector<double> corrected_mean;
    std::vector<double> corrected_sem;
    std::vector<double> dff_mean;
    std::vector<double> dff_sem;
    std::vector<double> zscore_mean;
    std::vector<double> zscore_sem;
    std::vector<double> zscore_of_average;
    std::vector<std::string> skipped_reasons;
};

struct RwdEventAnalysisResult {
    RwdEventConfig config;
    std::vector<double> relative_time_s;
    std::map<std::string, EventSignalResult> by_signal;
    std::vector<std::string> signal_order;
};

// Thread-safe bleaching fit cache
class RwdFitCache {
public:
    std::string make_key(
        const std::string& fingerprint,
        const RwdProcessingConfig& cfg,
        const std::string& wl) const;

    std::optional<BleachingFitResult> get(const std::string& key) const;
    void put(const std::string& key, const BleachingFitResult& result);
    void clear();
    std::map<std::string, BleachingFitResult> snapshot() const;

private:
    mutable std::mutex mu_;
    std::map<std::string, BleachingFitResult> store_;
};

// Full non-destructive binary session state stored as AAFiberPhotometry_session.aafpa
struct SessionState {
    RwdRecording recording;
    std::vector<RwdMarker> working_markers;
    RwdDataQcConfig qc_config;
    bool has_saved_config = false;
    RwdProcessingConfig processing_config;
    RwdNormConfig norm_config;
    double event_pre_s = 5.0;
    double event_post_s = 30.0;
    double event_base_s = 5.0;
    bool event_trace_baseline = false;   // use the Trace-tab baseline window instead of pre-stimulus seconds
    bool event_pooled_sd = false;
    std::string event_z_mode = "mean_of_trials";
    double event_smooth_s = 0.0;
    bool event_downsample_enabled = false;
    std::string event_downsample_mode = "points";
    double event_downsample_value = 1.0;
    bool event_has_result = false;
    std::vector<std::string> event_signal_keys;
    std::vector<std::string> event_marker_names;
    std::string event_heatmap_cmap = "bgy";
    bool event_heatmap_auto = true;
    double event_heatmap_vmin = -5.0;
    double event_heatmap_vmax = 5.0;
    std::map<std::string, BleachingFitResult> saved_fits;
    bool loaded_from_binary_cache = false;
    std::string restored_analysis_source; // e.g. output_Mouse_CH1_470/analysis_params.json
    double load_elapsed_ms = 0.0;
};

// Analysis directory: <recording_folder>/<folder_name>-Analysis
std::filesystem::path get_analysis_directory(const std::filesystem::path& rec_folder);

// Fixed Pretreatment output folder name: output_<AnimalID>_<Channel>_<Wavelength>
std::string make_pretreatment_output_folder_name(
    const std::string& animal_id,
    const std::string& channel,
    const std::string& wavelength);

struct AutoOffsetF0Result {
    double offset = 0.0;       // Lowest stable floor (e.g. dark / laser-off baseline)
    double f0 = 100.0;         // Stable fluorescence plateau right before sharp drop to offset
    double offset_time_min = kNaN;
    double f0_time_min = kNaN;
    bool found_sharp_drop = false;
};

// Global search for lowest stable fluorescence Offset + stable F0 plateau before sharp drop
double find_lowest_stable_fluorescence(const std::vector<double>& y, double sample_rate_hz);
AutoOffsetF0Result auto_estimate_offset_and_f0(
    const std::vector<double>& time_min,
    const std::vector<double>& y,
    double sample_rate_hz);

// Normalize legacy combine strings ("rwd" -> "Regression", "ratio" -> "Ratio")
std::string canonical_combine_mode(const std::string& mode);

// Unified auto-loader: detects binary session cache -> RWD Fluorescence.csv -> Inper data.db!
SessionState load_recording_session_auto(
    const std::filesystem::path& folder_or_file,
    bool force_raw_reload = false,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

// Individual raw loaders
RwdRecording load_rwd_recording(const std::filesystem::path& folder);
RwdRecording load_inper_as_recording(
    const std::filesystem::path& folder_or_db,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

// Pre-bleaching Data QC: applies signal jump corrections (in original coordinates)
// followed by artifact interval removal (excise & splice with marker timestamp adjustment).
DataQcApplyResult apply_data_qc(
    const RwdRecording& raw_rec,
    const std::vector<RwdMarker>& raw_markers,
    const RwdDataQcConfig& qc_cfg);

// Non-destructive atomic binary session save/load
void save_session_binary(const std::filesystem::path& session_file, const SessionState& state);
std::optional<SessionState> load_session_binary(
    const std::filesystem::path& session_file,
    const std::string& expected_fingerprint = "");

// Fitting & Analysis
ModelSuggestion suggest_bleaching_model(
    const std::vector<double>& x_sec,
    const std::vector<double>& y_adj,
    const std::vector<uint8_t>& mask);

BleachingFitResult fit_bleaching_channel(
    const std::string& wavelength,
    const std::vector<double>& x_sec,
    const std::vector<double>& y_adj,
    const std::vector<uint8_t>& fit_mask,
    const std::string& model,
    const std::string& baseline_mode,
    double offset,
    double entered_baseline,
    double pls_beta = 8.0,
    double pls_smoothing_s = -1.0,
    const std::atomic<bool>* cancel = nullptr);

ReferencePolarityReport check_reference_polarity(
    const std::vector<double>& time_min,
    const std::vector<double>& primary_corr,
    const std::vector<double>& ref_corr,
    double f0_primary,
    double f0_ref,
    const std::vector<RwdMarker>& markers,
    double baseline_s = 5.0,
    double window_s = 30.0);

RwdProcessedData process_rwd_data(
    const RwdRecording& rec,
    const RwdProcessingConfig& cfg,
    const std::vector<RwdMarker>& working_markers,
    RwdFitCache* cache = nullptr,
    const std::atomic<bool>* cancel = nullptr);

// Recompute only the motion-correction combination (None / Ratio / Regression)
// on already bleaching-corrected traces without modifying bleaching fits.
// If fit_start_min < fit_end_min are finite, Regression slope/intercept is fitted
// on samples within [fit_start_min, fit_end_min] and applied across all samples.
void recompute_motion_correction_in_place(
    RwdProcessedData& proc,
    double fit_start_min,
    double fit_end_min,
    const std::string& analysis_wavelength,
    const std::string& reference_wavelength,
    const std::string& combine_mode,
    const std::atomic<bool>* cancel = nullptr);

// Crop & re-zero an already processed (bleaching- and/or motion-corrected) dataset
// to [range_start_min, range_end_min] WITHOUT refitting or changing any fit/correction parameters.
RwdProcessedData crop_processed_data(
    const RwdProcessedData& full,
    double range_start_min,
    double range_end_min);

RwdNormalizedData calculate_rwd_normalization(
    const RwdProcessedData& proc,
    const RwdNormConfig& cfg);

RwdEventAnalysisResult calculate_rwd_events(
    const RwdProcessedData& proc,
    const RwdEventConfig& cfg);

std::vector<size_t> compute_display_stride_indices(size_t n, double fs_hz, const RwdNormConfig& cfg);
std::vector<double> apply_display_smoothing(const std::vector<double>& y, double fs_hz, double smooth_s);

// Export options: defaults to Batch Analysis Event CSVs (dF/F0 & Z-score); all others optional!
struct RwdExportOptions {
    std::string output_folder_name;
    bool export_corrected_csv = false;
    bool export_corrected_png = false;
    bool export_dff_csv = false;
    bool export_dff_png = false;
    bool export_dff_svg = false;
    bool export_zscore_csv = false;
    bool export_zscore_png = false;
    bool export_zscore_svg = false;
    bool export_event_dff_csv = true;     // Batch input default #1
    bool export_event_zscore_csv = true;  // Batch input default #2
    bool export_event_avg_csv = false;
    bool export_event_overview_png = false;
    bool export_event_overview_svg = false;
    bool export_event_trials_png = false;
    bool export_event_heatmap_png = false;
    std::string heatmap_colormap = "bgy";
    bool heatmap_auto_scale = true;
    double heatmap_vmin = -5.0;
    double heatmap_vmax = 5.0;
    std::string export_annotation = "none";
    // Optional pre-QC working markers so reloading a saved analysis with Data QC restores raw markers cleanly
    std::vector<RwdMarker> raw_working_markers;
};

std::filesystem::path export_rwd_tables_and_json(
    const RwdRecording& rec,
    const RwdProcessedData& proc,
    const RwdNormalizedData* norm,
    const RwdEventAnalysisResult* events,
    const std::vector<RwdMarker>& working_markers,
    const RwdExportOptions& opts,
    std::vector<std::string>* out_written_files = nullptr);

// JSON Restore & Diff (1.x compatible)
struct SavedAnalysisDiffRow {
    std::string scope;
    std::string field;
    std::string saved_value;
    std::string current_value;
};

struct SavedAnalysisSummary {
    std::filesystem::path json_path;
    std::string folder_name;
    std::string export_time;
    std::string channel;
    std::string analysis_wavelength;
    std::string reference_wavelength;
    std::string combine_mode;
    std::vector<std::string> events;
    bool has_qc = false;
    bool has_full_snapshot = false;
};

struct LoadedSavedAnalysis {
    std::filesystem::path json_path;
    nlohmann::json raw_json;
    std::string export_time;
    RwdProcessingConfig config;
    RwdNormConfig norm_config;
    bool has_norm_config = false;
    RwdDataQcConfig qc_config;
    std::vector<RwdMarker> restored_markers;
    bool has_restored_markers = false;
    std::string suggested_output_name;
    std::map<std::string, BleachingFitResult> saved_fits;
    bool fingerprint_matches = true;

    bool has_event_config = false;
    double event_pre_s = 5.0;
    double event_post_s = 30.0;
    double event_base_s = 5.0;
    bool event_trace_baseline = false;   // use the Trace-tab baseline window instead of pre-stimulus seconds
    bool event_pooled_sd = false;
    std::string event_z_mode = "mean_of_trials";
    double event_smooth_s = 0.0;
    bool event_downsample_enabled = false;
    std::string event_downsample_mode = "points";
    double event_downsample_value = 1.0;
    std::vector<std::string> event_signal_keys;
    std::vector<std::string> event_marker_names;
    std::string event_heatmap_cmap = "bgy";
    bool event_heatmap_auto = true;
    double event_heatmap_vmin = -5.0;
    double event_heatmap_vmax = 5.0;
};

// Discover all saved analysis_params.json (and legacy parameters_and_marker_edits.json) inside <folder>-Analysis/
std::vector<SavedAnalysisSummary> discover_saved_analyses(const std::filesystem::path& rec_folder);

LoadedSavedAnalysis load_saved_rwd_analysis(
    const std::filesystem::path& json_path,
    const RwdRecording& current_rec);

void apply_saved_analysis_to_session(
    SessionState& st,
    const LoadedSavedAnalysis& saved);

std::vector<SavedAnalysisDiffRow> compare_rwd_configs(
    const RwdProcessingConfig& saved,
    const RwdProcessingConfig& current,
    std::vector<std::string>& out_reusable_wls,
    std::vector<std::string>& out_refit_wls,
    const LoadedSavedAnalysis* saved_meta = nullptr);

void seed_cache_from_saved_analysis(
    const LoadedSavedAnalysis& saved,
    const RwdRecording& rec,
    const RwdProcessingConfig& target_cfg,
    RwdFitCache& cache);

void seed_cache_from_session_fits(
    const std::map<std::string, BleachingFitResult>& saved_fits,
    const RwdRecording& rec,
    const RwdProcessingConfig& target_cfg,
    RwdFitCache& cache);

} // namespace aaplot

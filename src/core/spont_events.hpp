#pragma once

#include "core/fiber_pretreatment.hpp"
#include "core/math_utils.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace aaplot {

// ---------------------------------------------------------------------------
// Spontaneous (non-stimulus-locked) event / transient detection
//
// Workflow: pick one signal (470 dF/F0, 410 dF/F0 or the 470/410 ratio dF/F0),
// build a sliding local baseline + local SD, threshold at baseline +/- n * SD,
// segment suprathreshold excursions into events, then extract peri-event
// windows (pre/post seconds) around every onset and align them into a matrix.
// ---------------------------------------------------------------------------

struct SpontSignal {
    std::string source_key;   // "470", "410", "ratio"
    std::string label;        // "470 dF/F0", "410 dF/F0", "Ratio 470/410 dF/F0"
    std::string unit = "%";   // always dF/F0 percent
    std::vector<double> time_min;  // relative time (min), zero = valid range start
    std::vector<double> y;         // dF/F0 (%)
    double sample_rate_hz = 10.0;
    bool ok = false;
    std::string error;
    std::vector<std::string> warnings;
};

struct SpontEventConfig {
    std::string channel = "CH1";
    std::string source = "470";          // "470", "410", "ratio"
    double n_sd = 3.0;                   // threshold = baseline +/- n_sd * local_sd
    double baseline_window_s = 30.0;     // sliding baseline / SD window (s)
    bool robust_baseline = true;         // median + 1.4826*MAD instead of mean + SD
    double smooth_s = 0.2;               // pre-detection moving average (s), 0 = off
    double min_inter_event_s = 2.0;      // refractory period between two onsets (s)
    double min_duration_s = 0.05;        // minimum time above threshold (s)
    double max_duration_s = 30.0;        // maximum time above threshold (s)
    double min_prominence_percent = 0.0; // absolute minimum amplitude (dF/F0 %), 0 = off
    bool detect_downward = false;        // negative transients instead of positive
    // Peri-event extraction
    double pre_s = 5.0;
    double post_s = 10.0;
    double peri_baseline_s = 5.0;        // mean of [-peri_baseline, 0) subtracted per trial
    bool align_to_peak = false;          // align to event peak instead of onset
    // Analysis window (min, in the same relative time as SpontSignal::time_min)
    double window_start_min = 0.0;
    double window_end_min = 0.0;         // <= start -> whole recording
    // Stimulus-marker exclusion: keep evoked responses out of the spontaneous
    // statistics. Marker times are given in the SpontSignal time base (see
    // marker_times_min below); [t - pre, t + post] is masked.
    bool exclude_markers = false;
    double exclude_pre_s = 5.0;
    double exclude_post_s = 30.0;
    std::vector<double> marker_times_min;  // absolute times, same base as SpontSignal::time_min
};

struct SpontEvent {
    int index = 0;
    double onset_min = kNaN;
    double peak_min = kNaN;
    double offset_min = kNaN;
    double onset_s = kNaN;
    double peak_s = kNaN;
    double offset_s = kNaN;
    double peak_percent = kNaN;      // signal value at peak
    double amplitude_percent = kNaN; // peak - local baseline
    double amplitude_zs = kNaN;      // amplitude / local SD
    double width_s = kNaN;           // time above threshold
    double fwhm_s = kNaN;            // full width at half maximum
    double rise_s = kNaN;            // onset -> peak
    double decay_s = kNaN;           // peak -> offset
    double auc_percent_s = kNaN;     // area above baseline over [onset, offset]
    double baseline = kNaN;          // local baseline at peak
    double local_sd = kNaN;          // local SD at peak
    double threshold = kNaN;         // threshold value at onset
};

// One quartile group of events, used to report events of different amplitude and
// of different inter-event interval separately.
struct SpontBinStats {
    std::string dimension;  // "amplitude" or "interval"
    std::string label;      // "Q1" .. "Q4"
    double low = 0.0;       // inclusive lower bound (%, or s for interval)
    double high = 0.0;      // upper bound (inclusive for the last bin)
    size_t count = 0;
    double mean_amplitude = kNaN;
    double mean_width_s = kNaN;
    double mean_fwhm_s = kNaN;
    double mean_iei_s = kNaN;
    double rate_per_min = 0.0;
};

struct SpontEventResult {
    SpontEventConfig config;
    std::string source_key;
    std::string source_label;
    std::string signal_unit;
    double window_start_min = 0.0;
    double window_end_min = 0.0;
    double duration_min = 0.0;
    size_t total_samples = 0;

    // Traces restricted to the analysis window (for plotting / export preview)
    std::vector<double> trace_time_min;
    std::vector<double> trace_y;
    std::vector<double> baseline_curve;
    std::vector<double> threshold_curve;

    std::vector<SpontEvent> events;
    size_t n_rejected_short = 0;
    size_t n_rejected_close = 0;
    size_t n_rejected_amplitude = 0;
    size_t n_rejected_edge = 0;
    size_t n_rejected_marker = 0;   // suppressed because it fell in a stimulus window
    std::vector<std::pair<double, double>> exclusion_windows;  // merged stimulus masks (min)

    double rate_per_min = 0.0;
    double mean_amplitude = 0.0;
    double median_amplitude = 0.0;
    double sd_amplitude = 0.0;
    double mean_width_s = 0.0;
    double median_width_s = 0.0;
    double mean_fwhm_s = 0.0;
    double mean_iei_s = kNaN;
    double median_iei_s = kNaN;
    double cv_iei = kNaN;
    double active_fraction_percent = 0.0;
    double mean_local_sd = 0.0;

    // Peri-event matrix (rows = usable events, columns = peri_time_s)
    std::vector<double> peri_time_s;
    std::vector<std::vector<double>> peri_matrix;
    std::vector<double> peri_mean;
    std::vector<double> peri_sem;
    std::vector<double> peri_median;
    size_t n_peri_events = 0;

    // Events split into quartile groups by amplitude and by inter-event interval
    std::vector<SpontBinStats> amplitude_bins;
    std::vector<SpontBinStats> interval_bins;

    std::vector<std::string> warnings;
    double elapsed_ms = 0.0;
};

// Build a dF/F0 (%) signal for the requested source ("470", "410", "ratio").
SpontSignal build_spont_signal(
    const RwdProcessedData& proc,
    const RwdNormalizedData* norm,
    const std::string& source);

// Default detection direction per signal source: the 410 nm isosbestic channel
// dips while a transient is happening, whereas 470 dF/F0 and the 470/410 ratio
// rise. Used to preselect the Direction control when the source changes.
bool spont_default_downward(const std::string& source);

// Sliding-baseline SD thresholding + event segmentation + peri-event alignment.
SpontEventResult detect_spontaneous_events(const SpontSignal& sig, const SpontEventConfig& cfg);

// Multi-signal snapshot of one detected event: the 470, 410 and 470/410 ratio
// traces are resampled on a common time axis centred on the event onset, so the
// same transient can be inspected in all three channels at the same instant.
struct SpontEventPreview {
    int event_index = 0;          // 1-based index in SpontEventResult::events
    double onset_min = kNaN;
    double peak_min = kNaN;
    double half_window_s = 15.0;  // -half .. +half around the onset
    std::vector<double> time_s;   // -half .. +half, 0 = onset
    std::vector<double> y_470;
    std::vector<double> y_410;
    std::vector<double> y_ratio;
    bool has_470 = false;
    bool has_410 = false;
    bool has_ratio = false;
};

// Any of the three signals may be unavailable (e.g. no 410 channel); the
// corresponding has_* flag stays false and its vector stays empty.
SpontEventPreview extract_event_preview(
    const SpontSignal& s470,
    const SpontSignal& s410,
    const SpontSignal& s_ratio,
    const SpontEventResult& res,
    int event_index,
    double half_window_s = 15.0);

// Peri-event average of an arbitrary signal at the event times of another
// signal. Used to show the 470 mean together with the corresponding 410 and
// ratio means for the very same events.
struct SpontPeriCurve {
    std::string source_key;
    std::string source_label;
    std::string unit = "%";
    std::vector<double> time_s;
    std::vector<double> mean;
    std::vector<double> sem;
    std::vector<double> median;
    size_t n_events = 0;
    bool ok = false;
    std::string error;
};

SpontPeriCurve average_peri_events(
    const SpontSignal& sig,
    const std::vector<double>& anchors_min,
    const SpontEventConfig& cfg);

// CSV / TXT writers. Each flag controls one file; returns written file names.
std::vector<std::string> write_spont_outputs(
    const std::filesystem::path& out_dir,
    const std::string& prefix,
    const SpontEventResult& res,
    bool want_events_csv,
    bool want_peri_csv,
    bool want_summary_txt);

} // namespace aaplot

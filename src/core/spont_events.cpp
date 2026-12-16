#include "core/spont_events.hpp"

#include "core/csv_io.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace aaplot {
namespace {

constexpr double kActivityThresholdFraction = 0.35; // hysteresis: leave an event below 35% of the enter threshold

std::string fmt_num(double v, int prec = 6) {
    if (!std::isfinite(v)) return "nan";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    return std::string(buf);
}

double safe_median(std::vector<double>& v) {
    if (v.empty()) return kNaN;
    return nan_median(v);
}

// Index of the first sample in [lo, hi] where predicate is true (linear scan).
template <typename Pred>
size_t first_index_in_range(size_t lo, size_t hi, Pred pred) {
    for (size_t i = lo; i <= hi && i != std::numeric_limits<size_t>::max(); ++i) {
        if (pred(i)) return i;
    }
    return std::numeric_limits<size_t>::max();
}

// Linear interpolation of a crossing time between two samples.
double crossing_time(double t0, double v0, double t1, double v1, double level) {
    if (!std::isfinite(v0) || !std::isfinite(v1) || std::abs(v1 - v0) < 1e-15) return t0;
    double frac = (level - v0) / (v1 - v0);
    frac = std::clamp(frac, 0.0, 1.0);
    return t0 + frac * (t1 - t0);
}

double interp_at(const std::vector<double>& t, const std::vector<double>& y, double tx) {
    if (t.empty()) return kNaN;
    if (tx <= t.front()) return y.front();
    if (tx >= t.back()) return y.back();
    auto it = std::lower_bound(t.begin(), t.end(), tx);
    size_t hi = static_cast<size_t>(it - t.begin());
    if (hi == 0) return y.front();
    size_t lo = hi - 1;
    double t0 = t[lo], t1 = t[hi];
    double v0 = y[lo], v1 = y[hi];
    if (!std::isfinite(v0)) return v1;
    if (!std::isfinite(v1)) return v0;
    if (t1 - t0 < 1e-15) return v0;
    double frac = (tx - t0) / (t1 - t0);
    return v0 + frac * (v1 - v0);
}

std::string header_line(const SpontEventConfig& cfg, const SpontEventResult& res) {
    std::ostringstream os;
    os << "# AAFiberPhotometryAnalysis spontaneous event analysis\n"
       << "# generated: " << current_timestamp_str() << "\n"
       << "# source: " << res.source_label << " (" << res.source_key << "), unit=" << res.signal_unit << "\n"
       << "# analysis window: " << fmt_num(res.window_start_min, 4) << " .. " << fmt_num(res.window_end_min, 4)
       << " min (" << fmt_num(res.duration_min, 4) << " min)\n"
       << "# threshold: baseline " << (cfg.detect_downward ? "-" : "+") << " " << fmt_num(cfg.n_sd, 3)
       << " x local SD; baseline window " << fmt_num(cfg.baseline_window_s, 2) << " s ("
       << (cfg.robust_baseline ? "median + 1.4826*MAD" : "mean + SD") << ")\n"
       << "# smoothing: " << fmt_num(cfg.smooth_s, 3) << " s; refractory " << fmt_num(cfg.min_inter_event_s, 3)
       << " s; duration limits " << fmt_num(cfg.min_duration_s, 3) << ".." << fmt_num(cfg.max_duration_s, 3) << " s\n"
       << "# peri-event window: -" << fmt_num(cfg.pre_s, 3) << " .. +" << fmt_num(cfg.post_s, 3)
       << " s aligned to " << (cfg.align_to_peak ? "peak" : "onset") << ", per-trial baseline "
       << fmt_num(cfg.peri_baseline_s, 3) << " s\n";
    return os.str();
}

} // namespace

// ---------------------------------------------------------------------------
// Signal construction
// ---------------------------------------------------------------------------

bool spont_default_downward(const std::string& source) {
    return source == "410";
}

SpontSignal build_spont_signal(const RwdProcessedData& proc, const RwdNormalizedData* norm, const std::string& source) {
    SpontSignal out;
    out.source_key = source;
    const size_t n = proc.relative_time_min.size();
    if (n < 30) {
        out.error = "Processed recording has too few samples.";
        return out;
    }
    out.sample_rate_hz = (proc.sample_rate_hz > 0.0 && std::isfinite(proc.sample_rate_hz)) ? proc.sample_rate_hz : 10.0;

    // Prefer the normalized time axis so the numbers match the rest of the app.
    const std::vector<double>* times = &proc.relative_time_min;
    bool have_baseline_window = false;
    double bs = 0.0, be = 0.0;
    if (norm && norm->relative_time_min.size() == n) {
        times = &norm->relative_time_min;
        bs = norm->config.baseline_start_min;
        be = norm->config.baseline_end_min;
        have_baseline_window = std::isfinite(bs) && std::isfinite(be) && be > bs;
    }
    out.time_min = *times;

    auto normalize = [&](const std::vector<double>& tr, std::vector<double>& dff) -> bool {
        std::vector<double> bv;
        if (have_baseline_window) {
            for (size_t i = 0; i < n; ++i) {
                if ((*times)[i] >= bs && (*times)[i] <= be && std::isfinite(tr[i])) bv.push_back(tr[i]);
            }
        }
        if (bv.size() < 20) {
            bv.clear();
            for (size_t i = 0; i < n; ++i) {
                if (std::isfinite(tr[i])) bv.push_back(tr[i]);
            }
        }
        if (bv.size() < 20) return false;
        const double f0 = nan_mean(bv);
        if (!(std::isfinite(f0) && std::abs(f0) > 1e-12)) return false;
        dff.assign(n, kNaN);
        for (size_t i = 0; i < n; ++i) {
            if (std::isfinite(tr[i])) dff[i] = 100.0 * (tr[i] - f0) / f0;
        }
        return true;
    };

    if (source == "ratio") {
        const std::string pri = proc.applied_config.analysis_wavelength;
        std::string ref = proc.applied_config.reference_wavelength;
        if (ref.empty() || ref == "None") {
            // Fall back to the first non-primary wavelength so the ratio is still meaningful.
            for (const auto& wl : proc.wavelengths) {
                if (wl != pri) { ref = wl; break; }
            }
        }
        if (pri.empty() || !proc.corrected_traces.count(pri) || ref.empty() || !proc.corrected_traces.count(ref)) {
            out.error = "Ratio source needs both the analysis and the reference wavelength to be corrected.";
            return out;
        }
        const auto& c_pri = proc.corrected_traces.at(pri);
        const auto& c_ref = proc.corrected_traces.at(ref);
        // Guard the division: the reference trace can cross zero, and a near-zero
        // denominator produces enormous ratio spikes that would masquerade as events.
        std::vector<double> abs_ref;
        abs_ref.reserve(n);
        for (double v : c_ref) {
            if (std::isfinite(v) && std::abs(v) > 0.0) abs_ref.push_back(std::abs(v));
        }
        const double ref_med = abs_ref.empty() ? 0.0 : nan_median(abs_ref);
        const double ref_floor = std::max(1e-12, 0.02 * ref_med);
        std::vector<double> ratio(n, kNaN);
        size_t skipped = 0;
        for (size_t i = 0; i < n; ++i) {
            if (std::isfinite(c_pri[i]) && std::isfinite(c_ref[i]) && std::abs(c_ref[i]) > ref_floor) {
                ratio[i] = c_pri[i] / c_ref[i];
            } else {
                ++skipped;
            }
        }
        if (!normalize(ratio, out.y)) {
            out.error = "Ratio F0 is zero or the ratio trace has too few finite samples.";
            return out;
        }
        if (skipped > 0 && static_cast<double>(skipped) > 0.02 * static_cast<double>(n)) {
            out.warnings.push_back("Ratio skipped " + std::to_string(skipped) +
                                   " sample(s) where the reference trace approached zero.");
        }
        out.label = "Ratio " + pri + "/" + ref + " dF/F0";
    } else {
        if (!proc.corrected_traces.count(source)) {
            out.error = "Wavelength " + source + " is not available in this recording.";
            return out;
        }
        if (norm && norm->dff_by_wl.count(source) && norm->dff_by_wl.at(source).size() == n) {
            out.y = norm->dff_by_wl.at(source);
        } else if (!normalize(proc.corrected_traces.at(source), out.y)) {
            out.error = "F0 for " + source + " nm is zero or the trace has too few finite samples.";
            return out;
        }
        out.label = source + " dF/F0";
    }

    out.ok = true;
    return out;
}

SpontPeriCurve average_peri_events(const SpontSignal& sig,
                                   const std::vector<double>& anchors_min,
                                   const SpontEventConfig& cfg) {
    SpontPeriCurve out;
    out.source_key = sig.source_key;
    out.source_label = sig.label;
    out.unit = sig.unit;
    if (!sig.ok) {
        out.error = sig.error.empty() ? "Signal is not available." : sig.error;
        return out;
    }
    if (sig.time_min.size() < 2 || sig.y.size() != sig.time_min.size()) {
        out.error = "Signal is empty.";
        return out;
    }
    if (anchors_min.empty()) {
        out.error = "No events to average.";
        return out;
    }
    std::vector<double> diffs;
    diffs.reserve(sig.time_min.size() - 1);
    for (size_t i = 1; i < sig.time_min.size(); ++i) {
        const double d = sig.time_min[i] - sig.time_min[i - 1];
        if (d > 0.0 && std::isfinite(d)) diffs.push_back(d);
    }
    if (diffs.empty()) {
        out.error = "Time axis is not strictly increasing.";
        return out;
    }
    const double dt_min = nan_median(diffs);
    const double dt = dt_min * 60.0;
    const double pre = cfg.pre_s;
    const double post = cfg.post_s;
    size_t n_peri = static_cast<size_t>(std::lround((pre + post) / dt)) + 1;
    n_peri = std::max<size_t>(5, n_peri);
    out.time_s.resize(n_peri);
    for (size_t k = 0; k < n_peri; ++k) {
        out.time_s[k] = -pre + (pre + post) * static_cast<double>(k) / static_cast<double>(n_peri - 1);
    }

    const double t0 = sig.time_min.front();
    const double t1 = sig.time_min.back();
    std::vector<std::vector<double>> rows;
    rows.reserve(anchors_min.size());
    for (double anchor : anchors_min) {
        if (!std::isfinite(anchor)) continue;
        if (anchor - pre / 60.0 < t0 - 1e-9 || anchor + post / 60.0 > t1 + 1e-9) continue;
        std::vector<double> row(n_peri, kNaN);
        bool any = false;
        for (size_t gi = 0; gi < n_peri; ++gi) {
            row[gi] = interp_at(sig.time_min, sig.y, anchor + out.time_s[gi] / 60.0);
            any = any || std::isfinite(row[gi]);
        }
        if (!any) continue;
        std::vector<double> bvals;
        for (size_t gi = 0; gi < n_peri; ++gi) {
            if (out.time_s[gi] >= -cfg.peri_baseline_s && out.time_s[gi] < 0.0 && std::isfinite(row[gi])) {
                bvals.push_back(row[gi]);
            }
        }
        const double b0 = bvals.empty() ? 0.0 : nan_mean(bvals);
        for (size_t gi = 0; gi < n_peri; ++gi) {
            if (std::isfinite(row[gi])) row[gi] -= b0;
        }
        rows.push_back(std::move(row));
    }
    out.n_events = rows.size();
    if (rows.empty()) {
        out.error = "No event window is fully inside this signal.";
        return out;
    }
    out.mean.assign(n_peri, kNaN);
    out.median.assign(n_peri, kNaN);
    out.sem.assign(n_peri, kNaN);
    std::vector<double> col;
    col.reserve(rows.size());
    for (size_t gi = 0; gi < n_peri; ++gi) {
        col.clear();
        for (const auto& row : rows) {
            if (std::isfinite(row[gi])) col.push_back(row[gi]);
        }
        if (col.empty()) continue;
        out.mean[gi] = nan_mean(col);
        out.median[gi] = nan_median(col);
        if (col.size() >= 2) {
            const double sd = nan_std(col, 1);
            if (std::isfinite(sd)) out.sem[gi] = sd / std::sqrt(static_cast<double>(col.size()));
        } else {
            out.sem[gi] = 0.0;
        }
    }
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------------------
// Detection
// ---------------------------------------------------------------------------

SpontEventResult detect_spontaneous_events(const SpontSignal& sig, const SpontEventConfig& cfg) {
    const auto t_start = std::chrono::steady_clock::now();
    if (!sig.ok) throw std::runtime_error(sig.error.empty() ? "Signal is not ready." : sig.error);
    if (cfg.n_sd <= 0.0 || !std::isfinite(cfg.n_sd)) throw std::runtime_error("Threshold (x SD) must be positive.");
    if (!(cfg.baseline_window_s > 0.0)) throw std::runtime_error("Baseline window must be positive.");
    if (!(cfg.pre_s > 0.0 && cfg.post_s > 0.0)) throw std::runtime_error("Peri-event pre/post windows must be positive.");
    if (cfg.peri_baseline_s < 0.0 || cfg.peri_baseline_s > cfg.pre_s) {
        throw std::runtime_error("Peri-event baseline must be between 0 and the pre window.");
    }

    const size_t n_all = sig.y.size();
    if (n_all < 30) throw std::runtime_error("Signal has too few samples for spontaneous event detection.");

    // --- analysis window ---
    double ws = cfg.window_start_min;
    double we = cfg.window_end_min;
    if (!(std::isfinite(ws) && std::isfinite(we) && we > ws)) {
        ws = sig.time_min.front();
        we = sig.time_min.back();
    }
    std::vector<size_t> idx;
    idx.reserve(n_all);
    for (size_t i = 0; i < n_all; ++i) {
        if (sig.time_min[i] >= ws && sig.time_min[i] <= we) idx.push_back(i);
    }
    if (idx.size() < 30) throw std::runtime_error("Selected analysis window has fewer than 30 samples.");

    const size_t n = idx.size();
    SpontEventResult res;
    res.config = cfg;
    res.source_key = sig.source_key;
    res.source_label = sig.label;
    res.signal_unit = sig.unit;
    res.total_samples = n;
    res.window_start_min = sig.time_min[idx.front()];
    res.window_end_min = sig.time_min[idx.back()];
    res.duration_min = res.window_end_min - res.window_start_min;
    if (!(res.duration_min > 0.0)) throw std::runtime_error("Analysis window duration is zero.");
    for (const auto& w : sig.warnings) res.warnings.push_back(w);

    std::vector<double> t(n), y(n);
    for (size_t i = 0; i < n; ++i) {
        t[i] = sig.time_min[idx[i]];
        y[i] = sig.y[idx[i]];
    }

    std::vector<double> diffs;
    diffs.reserve(n - 1);
    for (size_t i = 1; i < n; ++i) {
        const double d = t[i] - t[i - 1];
        if (d > 0.0 && std::isfinite(d)) diffs.push_back(d);
    }
    if (diffs.empty()) throw std::runtime_error("Time axis is not strictly increasing.");
    const double dt_min = nan_median(diffs);
    const double dt = dt_min * 60.0;
    if (!(dt > 0.0 && std::isfinite(dt))) throw std::runtime_error("Invalid sample interval.");

    // --- stimulus-marker exclusion windows (merged, clipped to the analysis window) ---
    std::vector<std::pair<double, double>> excl;
    if (cfg.exclude_markers && !cfg.marker_times_min.empty()) {
        const double pre_min = std::max(0.0, cfg.exclude_pre_s) / 60.0;
        const double post_min = std::max(0.0, cfg.exclude_post_s) / 60.0;
        std::vector<std::pair<double, double>> raw;
        raw.reserve(cfg.marker_times_min.size());
        for (double m : cfg.marker_times_min) {
            if (!std::isfinite(m)) continue;
            double a = m - pre_min, b = m + post_min;
            a = std::max(a, res.window_start_min);
            b = std::min(b, res.window_end_min);
            if (b > a) raw.emplace_back(a, b);
        }
        std::sort(raw.begin(), raw.end());
        for (const auto& iv : raw) {
            if (excl.empty() || iv.first > excl.back().second) excl.push_back(iv);
            else excl.back().second = std::max(excl.back().second, iv.second);
        }
        res.exclusion_windows = excl;
    }
    // True when [a, b] (minutes) touches any stimulus window.
    const auto overlaps_excluded = [&excl](double a, double b) {
        for (const auto& iv : excl) {
            if (iv.first > b) break;
            if (iv.second >= a) return true;
        }
        return false;
    };
    const auto sample_excluded = [&excl](double tm) {
        for (const auto& iv : excl) {
            if (iv.first > tm) break;
            if (tm >= iv.first && tm <= iv.second) return true;
        }
        return false;
    };

    // --- optional smoothing ---
    std::vector<double> ys = y;
    if (cfg.smooth_s > 0.0) {
        int w = static_cast<int>(std::lround(cfg.smooth_s / dt));
        if (w < 1) w = 1;
        if (w % 2 == 0) w += 1;
        if (w > 3) ys = rolling_mean_centered(y, w);
        for (size_t i = 0; i < n; ++i) {
            if (!std::isfinite(ys[i])) ys[i] = y[i];
        }
    }

    // --- sliding local baseline + local SD (coarse grid, then interpolate) ---
    const size_t half = static_cast<size_t>(std::max<double>(2.0, static_cast<double>(std::lround(cfg.baseline_window_s / dt / 2.0))));
    const size_t stride = static_cast<size_t>(std::max<double>(1.0, static_cast<double>(std::lround(0.5 / dt))));
    std::vector<double> gx, gb, gs;
    gx.reserve(n / stride + 3);
    gb.reserve(n / stride + 3);
    gs.reserve(n / stride + 3);
    std::vector<double> buf;
    buf.reserve(2 * half + 1);
    std::vector<double> dev;
    dev.reserve(2 * half + 1);

    auto grid_stats = [&](size_t center) {
        const size_t lo = center > half ? center - half : 0;
        const size_t hi = std::min(n - 1, center + half);
        buf.clear();
        for (size_t k = lo; k <= hi; ++k) {
            if (!excl.empty() && sample_excluded(t[k])) continue;  // evoked responses inflate the baseline SD
            if (std::isfinite(ys[k])) buf.push_back(ys[k]);
        }
        if (buf.size() < 3) {
            gx.push_back(t[center]);
            gb.push_back(kNaN);
            gs.push_back(kNaN);
            return;
        }
        const double med = nan_median(buf);
        double sd = kNaN;
        if (cfg.robust_baseline) {
            dev.clear();
            for (double v : buf) dev.push_back(std::abs(v - med));
            sd = 1.4826 * nan_median(dev);
        } else {
            sd = nan_std(buf, 1);
        }
        gx.push_back(t[center]);
        gb.push_back(med);
        gs.push_back(std::isfinite(sd) ? sd : 0.0);
    };

    for (size_t c = 0; c < n; c += stride) grid_stats(c);
    if (gx.empty() || gx.back() < t[n - 1] - 1e-12) grid_stats(n - 1);

    std::vector<double> base = linear_interp(t, gx, gb, false);
    std::vector<double> sd_curve = linear_interp(t, gx, gs, false);

    // Global fallback SD keeps the threshold finite when a local window is degenerate.
    std::vector<double> finite_ys;
    finite_ys.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(ys[i])) finite_ys.push_back(ys[i]);
    }
    const double global_sd = finite_ys.size() > 5 ? nan_std(finite_ys, 1) : kNaN;
    double sd_sum = 0.0;
    size_t sd_cnt = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(base[i])) base[i] = std::isfinite(global_sd) ? nan_mean(finite_ys) : 0.0;
        if (!std::isfinite(sd_curve[i]) || sd_curve[i] <= 0.0) {
            sd_curve[i] = std::isfinite(global_sd) && global_sd > 0.0 ? global_sd : 1e-9;
        }
        sd_sum += sd_curve[i];
        ++sd_cnt;
    }
    res.mean_local_sd = sd_cnt ? sd_sum / static_cast<double>(sd_cnt) : kNaN;

    const double sign = cfg.detect_downward ? -1.0 : 1.0;
    std::vector<double> z(n, kNaN);
    std::vector<double> thr(n, kNaN);
    res.baseline_curve = base;
    res.threshold_curve.resize(n, kNaN);
    for (size_t i = 0; i < n; ++i) {
        z[i] = sign * (ys[i] - base[i]);
        thr[i] = cfg.n_sd * sd_curve[i];
        res.threshold_curve[i] = base[i] + sign * thr[i];
    }
    res.trace_time_min = t;
    res.trace_y = ys;

    // --- segmentation with hysteresis ---
    struct Cand {
        size_t onset = 0;
        size_t peak = 0;
        size_t offset = 0;
    };
    std::vector<Cand> cands;
    bool in_event = false;
    size_t onset = 0, peak = 0;
    double peak_z = -std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < n; ++i) {
        const double zi = z[i];
        const double ti = thr[i];
        if (!std::isfinite(zi) || !std::isfinite(ti) || ti <= 0.0) {
            if (in_event) {
                cands.push_back({onset, peak, i > 0 ? i - 1 : i});
                in_event = false;
            }
            continue;
        }
        if (!in_event) {
            if (zi >= ti) {
                in_event = true;
                onset = i;
                peak = i;
                peak_z = zi;
            }
        } else {
            if (zi > peak_z) {
                peak_z = zi;
                peak = i;
            }
            if (zi < kActivityThresholdFraction * ti) {
                cands.push_back({onset, peak, i});
                in_event = false;
            }
        }
    }
    if (in_event) cands.push_back({onset, peak, n - 1});

    // --- filter + refractory merge ---
    struct Kept {
        size_t onset = 0;
        size_t peak = 0;
        size_t offset = 0;
        double amplitude = 0.0;
    };
    std::vector<Kept> kept;
    for (const auto& c : cands) {
        if (c.offset <= c.onset) continue;
        if (!excl.empty() && overlaps_excluded(t[c.onset], t[c.offset])) {
            ++res.n_rejected_marker;
            continue;
        }
        const double dur = (t[c.offset] - t[c.onset]) * 60.0;
        if (dur < cfg.min_duration_s || dur > cfg.max_duration_s) {
            ++res.n_rejected_short;
            continue;
        }
        const double amp = z[c.peak];
        if (!std::isfinite(amp)) {
            ++res.n_rejected_amplitude;
            continue;
        }
        if (cfg.min_prominence_percent > 0.0 && amp < cfg.min_prominence_percent) {
            ++res.n_rejected_amplitude;
            continue;
        }
        kept.push_back({c.onset, c.peak, c.offset, amp});
    }

    std::vector<Kept> merged;
    merged.reserve(kept.size());
    for (const auto& k : kept) {
        if (!merged.empty()) {
            const double gap = (t[k.onset] - t[merged.back().onset]) * 60.0;
            if (gap < cfg.min_inter_event_s) {
                ++res.n_rejected_close;
                if (k.amplitude > merged.back().amplitude) merged.back() = k;
                continue;
            }
        }
        merged.push_back(k);
    }

    // --- per-event metrics + peri-event extraction ---
    res.events.reserve(merged.size());
    const double pre = cfg.pre_s;
    const double post = cfg.post_s;
    size_t n_peri = static_cast<size_t>(std::lround((pre + post) / dt)) + 1;
    n_peri = std::max<size_t>(5, n_peri);
    res.peri_time_s.resize(n_peri);
    for (size_t k = 0; k < n_peri; ++k) {
        res.peri_time_s[k] = -pre + (pre + post) * static_cast<double>(k) / static_cast<double>(n_peri - 1);
    }
    std::vector<std::vector<double>> rows;
    rows.reserve(merged.size());

    for (size_t e = 0; e < merged.size(); ++e) {
        const auto& k = merged[e];
        // An excursion that starts on the very first sample or is still above
        // threshold on the last sample was cut by the analysis window: its rise,
        // width and AUC are not measurable, so it is not reported as an event.
        if (k.onset == 0 || k.peak + 1 >= n || k.offset + 1 >= n) {
            ++res.n_rejected_edge;
            continue;
        }
        SpontEvent ev;
        ev.index = static_cast<int>(e + 1);
        ev.onset_min = t[k.onset];
        ev.peak_min = t[k.peak];
        ev.offset_min = t[k.offset];
        ev.onset_s = (t[k.onset] - res.window_start_min) * 60.0;
        ev.peak_s = (t[k.peak] - res.window_start_min) * 60.0;
        ev.offset_s = (t[k.offset] - res.window_start_min) * 60.0;
        ev.peak_percent = ys[k.peak];
        ev.amplitude_percent = z[k.peak];
        ev.local_sd = sd_curve[k.peak];
        ev.baseline = base[k.peak];
        ev.amplitude_zs = (std::isfinite(ev.local_sd) && ev.local_sd > 1e-12) ? ev.amplitude_percent / ev.local_sd : kNaN;
        ev.threshold = base[k.onset] + sign * thr[k.onset];
        ev.width_s = ev.offset_s - ev.onset_s;
        ev.rise_s = ev.peak_s - ev.onset_s;
        ev.decay_s = ev.offset_s - ev.peak_s;

        // AUC (trapezoid of z above baseline over the event)
        double auc = 0.0;
        for (size_t i = k.onset; i < k.offset; ++i) {
            const double z0 = z[i];
            const double z1 = z[i + 1];
            if (!std::isfinite(z0) || !std::isfinite(z1)) continue;
            auc += 0.5 * (z0 + z1) * dt;
        }
        ev.auc_percent_s = auc;

        // FWHM
        const double half_level = ev.amplitude_percent * 0.5;
        size_t left_i = std::numeric_limits<size_t>::max();
        for (size_t i = k.onset; i <= k.peak; ++i) {
            if (std::isfinite(z[i]) && z[i] >= half_level) { left_i = i; break; }
        }
        size_t right_i = std::numeric_limits<size_t>::max();
        for (size_t i = k.peak; i <= k.offset; ++i) {
            if (std::isfinite(z[i]) && z[i] < half_level) { right_i = i; break; }
        }
        if (left_i != std::numeric_limits<size_t>::max() && right_i != std::numeric_limits<size_t>::max() && right_i > 0) {
            const double tl = (left_i > k.onset)
                ? crossing_time(t[left_i - 1], z[left_i - 1], t[left_i], z[left_i], half_level)
                : t[left_i];
            const double tr2 = crossing_time(t[right_i - 1], z[right_i - 1], t[right_i], z[right_i], half_level);
            ev.fwhm_s = (tr2 - tl) * 60.0;
        }
        res.events.push_back(ev);

        // Peri-event window
        const double ref_s = cfg.align_to_peak ? ev.peak_s : ev.onset_s;
        const double ref_min = res.window_start_min + ref_s / 60.0;
        if (ref_s - pre < -1e-9 || ref_s + post > (res.duration_min * 60.0) + 1e-9) continue;
        std::vector<double> row(n_peri, kNaN);
        bool any = false;
        for (size_t gi = 0; gi < n_peri; ++gi) {
            const double tx = ref_min + res.peri_time_s[gi] / 60.0;
            row[gi] = interp_at(t, ys, tx);
            any = any || std::isfinite(row[gi]);
        }
        if (!any) continue;
        // per-trial baseline from [-peri_baseline, 0)
        std::vector<double> bvals;
        for (size_t gi = 0; gi < n_peri; ++gi) {
            if (res.peri_time_s[gi] >= -cfg.peri_baseline_s && res.peri_time_s[gi] < 0.0 && std::isfinite(row[gi])) {
                bvals.push_back(row[gi]);
            }
        }
        const double b0 = bvals.empty() ? 0.0 : nan_mean(bvals);
        for (size_t gi = 0; gi < n_peri; ++gi) {
            if (std::isfinite(row[gi])) row[gi] -= b0;
        }
        rows.push_back(std::move(row));
    }
    res.n_peri_events = rows.size();

    // --- group statistics ---
    if (!res.events.empty()) {
        std::vector<double> amps, widths, fwhms, onsets;
        amps.reserve(res.events.size());
        widths.reserve(res.events.size());
        fwhms.reserve(res.events.size());
        onsets.reserve(res.events.size());
        for (const auto& ev : res.events) {
            amps.push_back(ev.amplitude_percent);
            widths.push_back(ev.width_s);
            fwhms.push_back(ev.fwhm_s);
            onsets.push_back(ev.onset_s);
        }
        res.rate_per_min = static_cast<double>(res.events.size()) / res.duration_min;
        res.mean_amplitude = nan_mean(amps);
        res.median_amplitude = nan_median(amps);
        res.sd_amplitude = nan_std(amps, 1);
        res.mean_width_s = nan_mean(widths);
        res.median_width_s = nan_median(widths);
        res.mean_fwhm_s = nan_mean(fwhms);
        if (onsets.size() >= 2) {
            std::vector<double> iei;
            iei.reserve(onsets.size() - 1);
            for (size_t i = 1; i < onsets.size(); ++i) iei.push_back(onsets[i] - onsets[i - 1]);
            res.mean_iei_s = nan_mean(iei);
            res.median_iei_s = nan_median(iei);
            const double sd_iei = nan_std(iei, 1);
            if (std::isfinite(sd_iei) && std::isfinite(res.mean_iei_s) && res.mean_iei_s > 1e-12) {
                res.cv_iei = sd_iei / res.mean_iei_s;
            }
        }
    }
    // --- events split by amplitude and by inter-event interval (quartile groups) ---
    if (res.events.size() >= 4) {
        std::vector<double> amps, widths, fwhms, ieis(res.events.size(), kNaN);
        amps.reserve(res.events.size());
        widths.reserve(res.events.size());
        fwhms.reserve(res.events.size());
        for (const auto& ev : res.events) {
            amps.push_back(ev.amplitude_percent);
            widths.push_back(ev.width_s);
            fwhms.push_back(ev.fwhm_s);
        }
        for (size_t i = 1; i < res.events.size(); ++i) {
            ieis[i] = res.events[i].onset_s - res.events[i - 1].onset_s;
        }

        auto make_bins = [&](const std::string& dim, const std::vector<double>& keys) {
            std::vector<SpontBinStats> bins;
            std::vector<double> ks;
            ks.reserve(keys.size());
            for (double k : keys) {
                if (std::isfinite(k)) ks.push_back(k);
            }
            if (ks.size() < 4) return bins;

            std::vector<double> edges;
            edges.push_back(nan_percentile(ks, 0.0));
            for (double q : {25.0, 50.0, 75.0}) {
                const double c = nan_percentile(ks, q);
                if (std::isfinite(c) && c > edges.back() + 1e-12) edges.push_back(c);
            }
            const double top = nan_percentile(ks, 100.0);
            if (std::isfinite(top) && top > edges.back() + 1e-12) edges.push_back(top);
            if (edges.size() < 2) return bins;

            for (size_t b = 0; b + 1 < edges.size(); ++b) {
                SpontBinStats st;
                st.dimension = dim;
                st.label = "Q" + std::to_string(b + 1);
                st.low = edges[b];
                st.high = edges[b + 1];
                const bool last = (b + 2 == edges.size());
                std::vector<double> ba, bw, bf, bi;
                for (size_t i = 0; i < keys.size(); ++i) {
                    const double k = keys[i];
                    if (!std::isfinite(k)) continue;
                    const bool inside = (k >= st.low - 1e-12) && (last ? (k <= st.high + 1e-12) : (k < st.high));
                    if (!inside) continue;
                    ba.push_back(amps[i]);
                    bw.push_back(widths[i]);
                    bf.push_back(fwhms[i]);
                    if (std::isfinite(ieis[i])) bi.push_back(ieis[i]);
                }
                st.count = ba.size();
                if (st.count == 0) continue;
                st.mean_amplitude = nan_mean(ba);
                st.mean_width_s = nan_mean(bw);
                st.mean_fwhm_s = nan_mean(bf);
                st.mean_iei_s = bi.empty() ? kNaN : nan_mean(bi);
                if (res.duration_min > 0.0) {
                    st.rate_per_min = static_cast<double>(st.count) / res.duration_min;
                }
                bins.push_back(std::move(st));
            }
            return bins;
        };

        res.amplitude_bins = make_bins("amplitude", amps);
        res.interval_bins = make_bins("interval", ieis);
    }

    size_t above = 0;
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(z[i]) && std::isfinite(thr[i]) && z[i] >= thr[i]) ++above;
    }
    res.active_fraction_percent = 100.0 * static_cast<double>(above) / static_cast<double>(n);

    // --- peri-event mean / SEM / median ---
    if (!rows.empty()) {
        std::vector<double> col(rows.size(), kNaN);
        res.peri_mean.assign(n_peri, kNaN);
        res.peri_sem.assign(n_peri, kNaN);
        res.peri_median.assign(n_peri, kNaN);
        for (size_t gi = 0; gi < n_peri; ++gi) {
            for (size_t r = 0; r < rows.size(); ++r) col[r] = rows[r][gi];
            const double m = nan_mean(col);
            const double s = nan_sem(col);
            res.peri_mean[gi] = m;
            res.peri_sem[gi] = std::isfinite(s) ? s : 0.0;
            res.peri_median[gi] = nan_median(col);
        }
    }
    res.peri_matrix = std::move(rows);

    if (res.events.empty()) {
        res.warnings.push_back("No events detected: try a lower threshold (x SD), a longer baseline window, or a wider analysis range.");
    } else if (res.events.size() < 3) {
        res.warnings.push_back("Only " + std::to_string(res.events.size()) + " event(s) detected; statistics are unstable.");
    }
    if (res.n_peri_events < res.events.size()) {
        res.warnings.push_back(std::to_string(res.events.size() - res.n_peri_events) +
                               " event(s) dropped from the peri-event average because the window exceeds the analysis range.");
    }
    if (cfg.smooth_s <= 0.0 && dt > 0.3) {
        res.warnings.push_back("Sampling interval is " + fmt_num(dt, 2) + " s; a short smoothing window (0.1-0.5 s) is recommended.");
    }

    const auto t_end = std::chrono::steady_clock::now();
    res.elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
    return res;
}

// ---------------------------------------------------------------------------
// Output
// ---------------------------------------------------------------------------

SpontEventPreview extract_event_preview(
    const SpontSignal& s470,
    const SpontSignal& s410,
    const SpontSignal& s_ratio,
    const SpontEventResult& res,
    int event_index,
    double half_window_s) {
    SpontEventPreview out;
    out.half_window_s = half_window_s > 0.0 ? half_window_s : 15.0;
    if (res.events.empty()) return out;

    const SpontEvent* ev = nullptr;
    for (const auto& e : res.events) {
        if (e.index == event_index) {
            ev = &e;
            break;
        }
    }
    if (!ev) {
        if (event_index >= 1 && static_cast<size_t>(event_index) <= res.events.size()) {
            ev = &res.events[static_cast<size_t>(event_index) - 1];
        } else {
            ev = &res.events.front();
        }
    }
    out.event_index = ev->index;
    out.onset_min = ev->onset_min;
    out.peak_min = ev->peak_min;
    if (!std::isfinite(out.onset_min)) return out;

    double fs = 0.0;
    if (s470.ok && s470.sample_rate_hz > 0.0) fs = s470.sample_rate_hz;
    else if (s_ratio.ok && s_ratio.sample_rate_hz > 0.0) fs = s_ratio.sample_rate_hz;
    else if (s410.ok && s410.sample_rate_hz > 0.0) fs = s410.sample_rate_hz;
    if (!(fs > 0.0)) fs = 10.0;

    const size_t n = static_cast<size_t>(std::lround(2.0 * out.half_window_s * fs)) + 1;
    out.time_s.resize(n);
    std::vector<double> x_new(n);
    for (size_t k = 0; k < n; ++k) {
        const double frac = n > 1 ? static_cast<double>(k) / static_cast<double>(n - 1) : 0.0;
        out.time_s[k] = -out.half_window_s + 2.0 * out.half_window_s * frac;
        x_new[k] = out.onset_min + out.time_s[k] / 60.0;
    }

    auto resample = [&x_new](const SpontSignal& s, std::vector<double>& dst, bool& flag) {
        if (!s.ok || s.time_min.size() < 2 || s.time_min.size() != s.y.size()) return;
        dst = linear_interp(x_new, s.time_min, s.y, true);
        flag = true;
    };
    resample(s470, out.y_470, out.has_470);
    resample(s410, out.y_410, out.has_410);
    resample(s_ratio, out.y_ratio, out.has_ratio);
    return out;
}

std::vector<std::string> write_spont_outputs(
    const std::filesystem::path& out_dir,
    const std::string& prefix,
    const SpontEventResult& res,
    bool want_events_csv,
    bool want_peri_csv,
    bool want_summary_txt) {
    std::vector<std::string> written;
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    const std::string pre = prefix.empty() ? std::string("spontaneous") : prefix;

    if (want_events_csv) {
        std::ostringstream os;
        os << header_line(res.config, res);
        os << "event_index,onset_min,onset_s,peak_min,peak_s,offset_min,offset_s,"
              "amplitude_percent,amplitude_zs,peak_percent,fwhm_s,width_s,rise_s,decay_s,"
              "auc_percent_s,baseline_percent,local_sd,threshold_percent\n";
        for (const auto& ev : res.events) {
            os << ev.index << ',' << fmt_num(ev.onset_min) << ',' << fmt_num(ev.onset_s) << ','
               << fmt_num(ev.peak_min) << ',' << fmt_num(ev.peak_s) << ','
               << fmt_num(ev.offset_min) << ',' << fmt_num(ev.offset_s) << ','
               << fmt_num(ev.amplitude_percent) << ',' << fmt_num(ev.amplitude_zs) << ','
               << fmt_num(ev.peak_percent) << ',' << fmt_num(ev.fwhm_s) << ','
               << fmt_num(ev.width_s) << ',' << fmt_num(ev.rise_s) << ',' << fmt_num(ev.decay_s) << ','
               << fmt_num(ev.auc_percent_s) << ',' << fmt_num(ev.baseline) << ','
               << fmt_num(ev.local_sd) << ',' << fmt_num(ev.threshold) << '\n';
        }
        const auto p = out_dir / (pre + "_spontaneous_events.csv");
        write_file_atomic(p, os.str());
        written.push_back(p.filename().string());
    }

    if (want_events_csv && (!res.amplitude_bins.empty() || !res.interval_bins.empty())) {
        std::ostringstream os;
        os << header_line(res.config, res);
        os << "split,group,low,high,count,rate_per_min,mean_amplitude_percent,"
              "mean_width_s,mean_fwhm_s,mean_iei_s\n";
        auto emit_bins = [&](const char* split_name, const std::vector<SpontBinStats>& bins) {
            for (const auto& b : bins) {
                os << split_name << ',' << b.label << ',' << fmt_num(b.low) << ',' << fmt_num(b.high) << ','
                   << b.count << ',' << fmt_num(b.rate_per_min) << ',' << fmt_num(b.mean_amplitude) << ','
                   << fmt_num(b.mean_width_s) << ',' << fmt_num(b.mean_fwhm_s) << ','
                   << fmt_num(b.mean_iei_s) << '\n';
            }
        };
        emit_bins("amplitude", res.amplitude_bins);
        emit_bins("interval", res.interval_bins);
        const auto p = out_dir / (pre + "_spontaneous_bins.csv");
        write_file_atomic(p, os.str());
        written.push_back(p.filename().string());
    }

    if (want_peri_csv) {
        std::ostringstream os;
        os << header_line(res.config, res);
        os << "time_s";
        for (size_t r = 0; r < res.peri_matrix.size(); ++r) os << ",event_" << (r + 1);
        os << ",mean,sem,median\n";
        for (size_t gi = 0; gi < res.peri_time_s.size(); ++gi) {
            os << fmt_num(res.peri_time_s[gi]);
            for (size_t r = 0; r < res.peri_matrix.size(); ++r) {
                const double v = gi < res.peri_matrix[r].size() ? res.peri_matrix[r][gi] : kNaN;
                os << ',' << fmt_num(v);
            }
            os << ',' << fmt_num(gi < res.peri_mean.size() ? res.peri_mean[gi] : kNaN)
               << ',' << fmt_num(gi < res.peri_sem.size() ? res.peri_sem[gi] : kNaN)
               << ',' << fmt_num(gi < res.peri_median.size() ? res.peri_median[gi] : kNaN) << '\n';
        }
        const auto p = out_dir / (pre + "_spontaneous_peri_event.csv");
        write_file_atomic(p, os.str());
        written.push_back(p.filename().string());
    }

    if (want_summary_txt) {
        std::ostringstream os;
        os << header_line(res.config, res);
        os << "\nSignal        : " << res.source_label << " (" << res.signal_unit << ")\n"
           << "Analysis range: " << fmt_num(res.window_start_min, 4) << " - " << fmt_num(res.window_end_min, 4)
           << " min  (" << fmt_num(res.duration_min, 4) << " min, " << res.total_samples << " samples)\n"
           << "Events        : " << res.events.size() << "\n"
           << "Rate          : " << fmt_num(res.rate_per_min, 4) << " events/min\n"
           << "Amplitude     : mean " << fmt_num(res.mean_amplitude, 4) << " %, median "
           << fmt_num(res.median_amplitude, 4) << " %, SD " << fmt_num(res.sd_amplitude, 4) << " %\n"
           << "Width above threshold: mean " << fmt_num(res.mean_width_s, 4) << " s, median "
           << fmt_num(res.median_width_s, 4) << " s; FWHM mean " << fmt_num(res.mean_fwhm_s, 4) << " s\n"
           << "Inter-event interval : mean " << fmt_num(res.mean_iei_s, 4) << " s, median "
           << fmt_num(res.median_iei_s, 4) << " s, CV " << fmt_num(res.cv_iei, 4) << "\n"
           << "Active fraction      : " << fmt_num(res.active_fraction_percent, 3) << " % of samples above threshold\n"
           << "Mean local SD        : " << fmt_num(res.mean_local_sd, 5) << " %\n"
           << "Rejected             : " << res.n_rejected_short << " (duration), " << res.n_rejected_close
           << " (refractory), " << res.n_rejected_amplitude << " (amplitude), " << res.n_rejected_edge
           << " (window edge), " << res.n_rejected_marker << " (stimulus window)\n"
           << "Stimulus masking     : "
           << (res.config.exclude_markers
                   ? (std::to_string(res.config.marker_times_min.size()) + " marker(s), -" +
                      fmt_num(res.config.exclude_pre_s, 1) + " .. +" + fmt_num(res.config.exclude_post_s, 1) +
                      " s each, " + std::to_string(res.exclusion_windows.size()) + " merged window(s)")
                   : std::string("off"))
           << "\n"
           << "Peri-event trials    : " << res.n_peri_events << " aligned to "
           << (res.config.align_to_peak ? "peak" : "onset") << ", window -"
           << fmt_num(res.config.pre_s, 2) << "..+" << fmt_num(res.config.post_s, 2) << " s\n"
           ;
        auto emit_bins = [&](const char* title, const std::vector<SpontBinStats>& bins, const char* unit) {
            if (bins.empty()) return;
            os << title << "\n";
            for (const auto& b : bins) {
                os << "  " << b.label << ' ' << fmt_num(b.low, 3) << '-' << fmt_num(b.high, 3) << ' ' << unit
                   << " : n=" << b.count << ", rate " << fmt_num(b.rate_per_min, 3) << "/min, amplitude mean "
                   << fmt_num(b.mean_amplitude, 3) << " %, width " << fmt_num(b.mean_width_s, 2)
                   << " s, FWHM " << fmt_num(b.mean_fwhm_s, 2) << " s, IEI " << fmt_num(b.mean_iei_s, 2)
                   << " s\n";
            }
        };
        emit_bins("Amplitude groups", res.amplitude_bins, "%");
        emit_bins("Interval groups", res.interval_bins, "s");
        os << "Computation time     : " << fmt_num(res.elapsed_ms, 1) << " ms\n";
        for (const auto& w : res.warnings) os << "Warning: " << w << "\n";
        const auto p = out_dir / (pre + "_spontaneous_summary.txt");
        write_file_atomic(p, os.str());
        written.push_back(p.filename().string());
    }
    return written;
}

} // namespace aaplot

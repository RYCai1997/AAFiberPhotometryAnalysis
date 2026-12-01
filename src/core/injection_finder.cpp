#include "core/injection_finder.hpp"
#include "core/csv_io.hpp"
#include "core/math_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <map>
#include <numeric>
#include <regex>
#include <sstream>
#include <stdexcept>

namespace aaplot {

namespace {

constexpr double kAnalysisFs = 10.0;
constexpr double kDetrendSec = 300.0;
constexpr double kHfSec = 2.0;
constexpr double kMinGapSec = 0.5;
constexpr double kClusterGapSec = 60.0;
constexpr size_t kMaxGridPoints = 10'000'000;

bool detect_is_ms(const std::vector<double>& raw_t, TimeUnitMode mode) {
    if (mode == TimeUnitMode::Milliseconds) return true;
    if (mode == TimeUnitMode::Seconds) return false;
    std::vector<double> diffs;
    for (size_t i = 1; i < raw_t.size() && diffs.size() < 5000; ++i) {
        double d = raw_t[i] - raw_t[i - 1];
        if (std::isfinite(d) && d > 0.0) diffs.push_back(d);
    }
    double dt = nan_median(std::move(diffs));
    if (!std::isfinite(dt) || dt <= 0.0) return true;
    double span = raw_t.back() - raw_t.front();
    if (dt >= 5.0 && span > 5000.0) return true;
    if (dt < 1.0) return false;
    return span > 100000.0;
}

std::string sanitize_marker_name(std::string s) {
    std::string out;
    for (char c : s) out.push_back((c == ',' || c == '\r' || c == '\n' || c == ';') ? '_' : c);
    while (!out.empty() && out.front() == ' ') out.erase(out.begin());
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "Injection" : out;
}

void split_raw_line_eol(const std::string& raw_line, std::string& body, std::string& eol) {
    if (raw_line.size() >= 2 && raw_line[raw_line.size() - 2] == '\r' && raw_line.back() == '\n') {
        body = raw_line.substr(0, raw_line.size() - 2); eol = "\r\n";
    } else if (!raw_line.empty() && (raw_line.back() == '\n' || raw_line.back() == '\r')) {
        body = raw_line.substr(0, raw_line.size() - 1); eol = raw_line.substr(raw_line.size() - 1);
    } else { body = raw_line; eol.clear(); }
}

bool load_motion_csv(const std::filesystem::path& path, double duration_s,
                     std::vector<double>& out_t, std::vector<double>& out_val,
                     std::vector<std::string>& warnings, const std::function<void(const std::string&)>& log_cb) {
    if (path.empty()) return false;
    try {
        CsvTable tbl = read_csv_table(path, 0, ',');
        std::optional<size_t> mcol;
        for (size_t i = 0; i < tbl.headers.size(); ++i) {
            std::string lo = tbl.headers[i];
            std::transform(lo.begin(), lo.end(), lo.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lo.find("motion") != std::string::npos) { mcol = i; break; }
        }
        if (!mcol.has_value()) { warnings.push_back("Motion CSV missing 'motion' column."); return false; }
        std::vector<double> mv;
        for (const auto& r : tbl.rows) if (*mcol < r.size()) { if (auto v = parse_finite_double(r[*mcol])) mv.push_back(*v); }
        if (mv.empty() || !(duration_s > 0.0)) return false;
        double fps = static_cast<double>(mv.size()) / duration_s;
        size_t nb = static_cast<size_t>(std::ceil(duration_s)) + 1;
        out_val.assign(nb, 0.0); out_t.resize(nb);
        for (size_t b = 0; b < nb; ++b) out_t[b] = static_cast<double>(b);
        for (size_t i = 0; i < mv.size(); ++i) {
            size_t sec = static_cast<size_t>(std::floor(static_cast<double>(i) / fps));
            if (sec < nb) out_val[sec] = std::max(out_val[sec], mv[i]);
        }
        return true;
    } catch (const std::exception& e) {
        warnings.push_back(std::string("Failed reading motion CSV: ") + e.what());
        if (log_cb) log_cb("Warning: " + warnings.back());
        return false;
    }
}

void compute_artifact_core(
    const std::vector<double>& t_s,
    const std::vector<std::string>& ch_names,
    const std::vector<std::vector<double>>& ch_vals,
    const InjectionFinderConfig& cfg,
    InjectionFinderResult& res,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    if (!std::isfinite(cfg.start_min) || !std::isfinite(cfg.end_min) || cfg.start_min >= cfg.end_min)
        throw std::runtime_error("Search window start (min) must be < end (min).");
    if (!std::isfinite(cfg.threshold) || cfg.threshold <= 0.0) throw std::runtime_error("Threshold must be positive.");
    if (!std::isfinite(cfg.min_duration_s) || cfg.min_duration_s <= 0.0) throw std::runtime_error("Min duration must be positive.");
    if (t_s.size() < 20 || ch_vals.empty()) throw std::runtime_error("Insufficient fluorescence samples.");

    double span_s = t_s.back() - t_s.front();
    if (!(std::isfinite(span_s) && span_s > 0.0)) throw std::runtime_error("Zero or invalid recording time span.");
    size_t n_grid = static_cast<size_t>(std::llround(span_s * kAnalysisFs)) + 1;
    if (n_grid > kMaxGridPoints) throw std::runtime_error("Time span exceeds safe 10 Hz resampling limit.");

    res.search_start_min = cfg.start_min;
    res.search_end_min = cfg.end_min;
    res.channel_names = ch_names;
    res.uniform_t_s.resize(n_grid);
    for (size_t i = 0; i < n_grid; ++i) res.uniform_t_s[i] = t_s.front() + static_cast<double>(i) / kAnalysisFs;

    int detrend_win = static_cast<int>(std::llround(kDetrendSec * kAnalysisFs));
    int hf_win = static_cast<int>(std::llround(kHfSec * kAnalysisFs));
    res.detrended_channels.resize(ch_vals.size());
    std::vector<double> idx_sum(n_grid, 0.0);
    int active = 0;

    for (size_t c = 0; c < ch_vals.size(); ++c) {
        if (cancel && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Cancelled.");
        auto y_uni = linear_interp(res.uniform_t_s, t_s, ch_vals[c], false, -1.0);
        auto med_tr = rolling_median_centered(y_uni, detrend_win, 1);
        std::vector<double> hp(n_grid);
        for (size_t i = 0; i < n_grid; ++i) hp[i] = y_uni[i] - med_tr[i];
        auto rstd = rolling_std_centered(hp, hf_win, 1, 1);
        for (size_t i = 1; i < n_grid; ++i) if (!std::isfinite(rstd[i]) && std::isfinite(rstd[i - 1])) rstd[i] = rstd[i - 1];
        for (size_t i = n_grid; i-- > 1;) if (!std::isfinite(rstd[i - 1]) && std::isfinite(rstd[i])) rstd[i - 1] = rstd[i];
        double gm = nan_median(rstd);
        if (std::isfinite(gm) && gm > 1e-12) {
            for (size_t i = 0; i < n_grid; ++i) if (std::isfinite(rstd[i])) idx_sum[i] += (rstd[i] / gm);
            ++active;
        }
        res.detrended_channels[c] = std::move(hp);
    }
    if (active == 0) throw std::runtime_error("All channels are flat/zero-noise.");
    res.artifact_index.resize(n_grid);
    for (size_t i = 0; i < n_grid; ++i) res.artifact_index[i] = idx_sum[i] / static_cast<double>(active);

    const double dt = 1.0 / kAnalysisFs;
    std::vector<ArtifactEvent> raw_evs, merged;
    for (size_t i = 0; i < n_grid;) {
        if (!(res.artifact_index[i] > cfg.threshold)) { ++i; continue; }
        size_t s = i, pki = i; double pk = res.artifact_index[i];
        while (i < n_grid && res.artifact_index[i] > cfg.threshold) {
            if (res.artifact_index[i] > pk) { pk = res.artifact_index[i]; pki = i; }
            ++i;
        }
        double dur = static_cast<double>(i - s) * dt;
        if (dur >= cfg.min_duration_s) raw_evs.push_back({res.uniform_t_s[s], res.uniform_t_s[i - 1], pk, res.uniform_t_s[pki], dur});
    }
    for (const auto& ev : raw_evs) {
        if (!merged.empty() && (ev.start_s - merged.back().end_s) < kMinGapSec) {
            auto& pr = merged.back();
            pr.end_s = ev.end_s; pr.duration_s = pr.end_s - pr.start_s + dt;
            if (ev.peak > pr.peak) { pr.peak = ev.peak; pr.peak_t_s = ev.peak_t_s; }
        } else merged.push_back(ev);
    }

    double ws = cfg.start_min * 60.0, we = cfg.end_min * 60.0;
    std::vector<ArtifactEvent> in_win;
    for (const auto& ev : merged) if (ev.end_s >= ws && ev.start_s <= we) in_win.push_back(ev);
    if (in_win.empty()) throw std::runtime_error("No artifact events exceeded threshold inside the search window.");

    std::vector<std::vector<ArtifactEvent>> clusters;
    for (const auto& ev : in_win) {
        if (clusters.empty() || (ev.start_s - clusters.back().back().end_s) >= kClusterGapSec) clusters.push_back({ev});
        else clusters.back().push_back(ev);
    }

    InjectionCandidate best{}; best.peak = -1.0;
    for (const auto& cl : clusters) {
        double a = std::max(cl.front().start_s, ws), b = std::min(cl.back().end_s, we);
        double pk = -1.0, pkt = 0.5 * (a + b);
        auto it0 = std::lower_bound(res.uniform_t_s.begin(), res.uniform_t_s.end(), a);
        auto it1 = std::upper_bound(res.uniform_t_s.begin(), res.uniform_t_s.end(), b);
        for (auto it = it0; it != it1; ++it) {
            size_t k = static_cast<size_t>(it - res.uniform_t_s.begin());
            if (res.artifact_index[k] > pk) { pk = res.artifact_index[k]; pkt = res.uniform_t_s[k]; }
        }
        if (pk > best.peak) best = {a, b, pk, pkt, static_cast<int>(cl.size())};
    }
    res.candidate = best;

    if (!cfg.motion_path.empty()) {
        load_motion_csv(cfg.motion_path, span_s, res.motion_t_s, res.motion_val, res.warnings, log_cb);
    }
    if (log_cb) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(2) << "Detected window: " << (best.start_s / 60.0) << " - " << (best.end_s / 60.0)
            << " min (dur=" << (best.end_s - best.start_s) << " s, peak=" << best.peak << "x @ " << (best.peak_t_s / 60.0) << " min).";
        log_cb(oss.str());
    }
}

} // namespace

InjectionFinderResult detect_injection_in_memory(
    const RwdRecording& rec,
    const InjectionFinderConfig& cfg,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    if (rec.time_s.size() < 20 || rec.columns.empty()) {
        throw std::runtime_error("Recording has insufficient data for injection artifact detection.");
    }
    std::vector<std::string> names;
    std::vector<std::vector<double>> vals;
    for (const auto& [col_name, col_vec] : rec.columns) {
        names.push_back(col_name);
        vals.push_back(col_vec);
    }
    InjectionFinderResult res;
    compute_artifact_core(rec.time_s, names, vals, cfg, res, log_cb, cancel);
    std::string nm = sanitize_marker_name(cfg.marker_name);
    if (cfg.mode == InjectionMode::StartEnd) {
        res.snapped_markers.emplace_back(nm + "Start", res.candidate.start_s);
        res.snapped_markers.emplace_back(nm + "End", res.candidate.end_s);
    } else {
        res.snapped_markers.emplace_back(nm, res.candidate.start_s);
    }
    return res;
}

InjectionFinderResult run_injection_finder(
    const InjectionFinderConfig& cfg,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    if (cfg.fluo_path.empty() || !std::filesystem::exists(cfg.fluo_path))
        throw std::runtime_error("Fluorescence.csv does not exist: " + cfg.fluo_path.string());

    auto out_dir = cfg.out_dir.empty() ? (cfg.fluo_path.parent_path() / "injection_marker") : cfg.out_dir;
    auto out_fluo = out_dir / "Fluorescence.csv";
    auto out_events = out_dir / "Events.csv";
    auto out_fig = out_dir / "injection_window.png";
    if (paths_refer_to_same(out_dir, cfg.fluo_path.parent_path()) || paths_refer_to_same(out_fluo, cfg.fluo_path) ||
        (!cfg.events_path.empty() && paths_refer_to_same(out_events, cfg.events_path))) {
        throw std::runtime_error("Output directory must not overwrite source files.");
    }

    std::ifstream in(cfg.fluo_path, std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::string> raw_lines;
    for (size_t s = 0; s < data.size();) {
        size_t nl = data.find('\n', s);
        if (nl == std::string::npos) { raw_lines.push_back(data.substr(s)); break; }
        raw_lines.push_back(data.substr(s, nl - s + 1)); s = nl + 1;
    }
    if (raw_lines.size() < 4) throw std::runtime_error("Fluorescence.csv has too few lines.");

    std::string hb, he; split_raw_line_eol(raw_lines[1], hb, he);
    auto headers = parse_csv_line(hb, ',');
    std::vector<size_t> ch_cols;
    std::vector<std::string> ch_names;
    std::regex ch_re("^CH\\d+-(410|470|560)$", std::regex::icase);
    for (size_t i = 0; i < headers.size(); ++i) {
        std::string h = headers[i];
        while (!h.empty() && std::isspace(static_cast<unsigned char>(h.front()))) h.erase(h.begin());
        while (!h.empty() && std::isspace(static_cast<unsigned char>(h.back()))) h.pop_back();
        if (std::regex_match(h, ch_re)) { ch_cols.push_back(i); ch_names.push_back(h); }
    }
    if (ch_cols.empty()) for (size_t c = 2; c < std::min<size_t>(6, headers.size()); ++c) { ch_cols.push_back(c); ch_names.push_back("Ch" + std::to_string(c - 1)); }

    std::vector<size_t> data_line_idx;
    std::vector<double> row_raw_ts, valid_ts;
    std::vector<std::vector<double>> valid_ch(ch_cols.size());
    for (size_t li = 2; li < raw_lines.size(); ++li) {
        std::string b, e; split_raw_line_eol(raw_lines[li], b, e);
        if (std::all_of(b.begin(), b.end(), [](unsigned char c) { return std::isspace(c); })) continue;
        data_line_idx.push_back(li);
        auto f = parse_csv_line(b, ',');
        auto ts = (!f.empty()) ? parse_finite_double(f[0]) : std::nullopt;
        if (!ts.has_value()) { row_raw_ts.push_back(kNaN); continue; }
        row_raw_ts.push_back(*ts);
        bool ok = true; std::vector<double> smp(ch_cols.size(), kNaN);
        for (size_t c = 0; c < ch_cols.size(); ++c) {
            if (ch_cols[c] >= f.size()) { ok = false; break; }
            auto v = parse_finite_double(f[ch_cols[c]]);
            if (!v.has_value()) { ok = false; break; }
            smp[c] = *v;
        }
        if (ok) { valid_ts.push_back(*ts); for (size_t c = 0; c < ch_cols.size(); ++c) valid_ch[c].push_back(smp[c]); }
    }

    bool is_ms = detect_is_ms(valid_ts, cfg.time_unit);
    double sc = is_ms ? 0.001 : 1.0;
    std::vector<double> t_s(valid_ts.size());
    for (size_t i = 0; i < valid_ts.size(); ++i) t_s[i] = valid_ts[i] * sc;

    InjectionFinderResult res;
    res.out_dir = out_dir; res.out_fluo_path = out_fluo; res.out_events_path = out_events; res.out_figure_path = out_fig;
    res.resolved_ms_unit = is_ms;
    compute_artifact_core(t_s, ch_names, valid_ch, cfg, res, log_cb, cancel);

    std::string cn = sanitize_marker_name(cfg.marker_name);
    std::vector<std::pair<double, std::string>> want;
    if (cfg.mode == InjectionMode::StartEnd) { want.emplace_back(res.candidate.start_s, cn + "Start"); want.emplace_back(res.candidate.end_s, cn + "End"); }
    else want.emplace_back(0.5 * (res.candidate.start_s + res.candidate.end_s), cn);

    std::map<size_t, std::string> line_targets;
    for (const auto& [tm, mn] : want) {
        size_t bp = 0; double bd = 1e30;
        for (size_t k = 0; k < row_raw_ts.size(); ++k) {
            if (!std::isfinite(row_raw_ts[k])) continue;
            double d = std::abs(row_raw_ts[k] * sc - tm);
            if (d < bd) { bd = d; bp = k; }
        }
        size_t tli = data_line_idx[bp];
        if (line_targets.count(tli)) line_targets[tli] += ";" + mn; else line_targets[tli] = mn;
        res.snapped_markers.emplace_back(mn, row_raw_ts[bp] * sc);
    }

    std::filesystem::create_directories(out_dir);
    {
        auto tmp = out_fluo; tmp += ".tmp_aafpa";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        for (size_t li = 0; li < raw_lines.size(); ++li) {
            auto it = line_targets.find(li);
            if (it == line_targets.end()) out.write(raw_lines[li].data(), static_cast<std::streamsize>(raw_lines[li].size()));
            else {
                std::string b, e; split_raw_line_eol(raw_lines[li], b, e);
                size_t c1 = b.find(','); size_t c2 = (c1 == std::string::npos) ? std::string::npos : b.find(',', c1 + 1);
                std::string u = (c1 == std::string::npos) ? raw_lines[li] : (b.substr(0, c1 + 1) + it->second + (c2 == std::string::npos ? "" : b.substr(c2)) + e);
                out.write(u.data(), static_cast<std::streamsize>(u.size()));
            }
        }
        out.close();
        std::error_code ec; std::filesystem::remove(out_fluo, ec); std::filesystem::rename(tmp, out_fluo);
    }

    {
        std::string ev_c, eol = "\r\n";
        if (!cfg.events_path.empty() && std::filesystem::exists(cfg.events_path)) {
            bool crlf = false; ev_c = read_text_file_utf8(cfg.events_path, &crlf); eol = crlf ? "\r\n" : "\n";
            if (!ev_c.empty() && ev_c.back() != '\n') ev_c += eol;
        } else ev_c = "TimeStamp,Name,State" + eol;
        for (const auto& [mn, ss] : res.snapped_markers) {
            char b[64]; std::snprintf(b, sizeof(b), "%.3f", is_ms ? (ss * 1000.0) : ss);
            ev_c += std::string(b) + "," + csv_escape(mn) + ",1" + eol;
        }
        write_file_atomic(out_events, ev_c);
    }
    return res;
}

} // namespace aaplot

#include "core/fiber_batch.hpp"
#include "core/csv_io.hpp"
#include "core/fiber_pretreatment.hpp"
#include "core/math_utils.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <numeric>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace aaplot {

double batch_time_unit_divisor(const std::string& unit) {
    if (unit == "h") return 3600.0;
    if (unit == "min") return 60.0;
    return 1.0;
}

namespace {

std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool is_event_trials_csv_name(const std::string& fname_lower) {
    return fname_lower.rfind("event_trials_", 0) == 0 && fname_lower.size() > 17 &&
           fname_lower.substr(fname_lower.size() - 4) == ".csv";
}

bool is_event_avg_csv_name(const std::string& fname_lower) {
    return fname_lower == "event_aligned_average.csv";
}

bool is_full_trace_or_ignored_name(const std::string& fname_lower) {
    return fname_lower == "dff0_trace.csv" ||
           fname_lower == "zscore_trace.csv" ||
           fname_lower == "corrected_fluorescence_trace.csv" ||
           fname_lower == "fluorescence.csv" ||
           fname_lower == "events.csv" ||
           fname_lower == "markers_working_copy.csv" ||
           fname_lower.rfind("event_trial_map_", 0) == 0;
}

int file_matches_signal_pref(const std::string& fn_lo, bool want_dff) {
    bool has_dff = (fn_lo.find("_dff0.csv") != std::string::npos || fn_lo.find("_dff.csv") != std::string::npos);
    bool has_z = (fn_lo.find("_zscore.csv") != std::string::npos);
    if (want_dff) {
        if (has_dff) return 2;
        if (has_z) return 0;
        return 1;
    } else {
        if (has_z) return 2;
        if (has_dff) return 0;
        return 1;
    }
}

std::string upper_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

std::string parse_event_name_from_filename(const std::string& filename) {
    std::string lo = lower_str(filename);
    if (lo.rfind("event_trials_", 0) != 0 || lo.size() <= 17 || lo.substr(lo.size() - 4) != ".csv") return "";
    std::string core = filename.substr(13, filename.size() - 17);
    std::string core_lo = lower_str(core);
    const std::vector<std::string> suffixes = {"_dff0", "_dff", "_zscore"};
    for (const auto& suf : suffixes) {
        if (core_lo.size() > suf.size() && core_lo.substr(core_lo.size() - suf.size()) == suf) {
            core = core.substr(0, core.size() - suf.size());
            break;
        }
    }
    return core;
}

std::string extract_channel_token(const std::string& text) {
    static const std::regex ch_re("(?:^|[^A-Za-z0-9])(CH\\d+)(?:$|[^A-Za-z0-9])", std::regex::icase);
    std::smatch m;
    if (std::regex_search(text, m, ch_re)) return upper_str(m[1].str());
    return "";
}

std::string extract_wavelength_token(const std::string& text) {
    static const std::regex wl_re("(?:^|[^0-9])(410|470|560)(?:nm)?(?:$|[^0-9])", std::regex::icase);
    std::smatch m;
    if (std::regex_search(text, m, wl_re)) return m[1].str();
    return "";
}

struct ParamsJsonMeta {
    bool found = false;
    std::string animal_id;
    std::string channel;
    std::string analysis_wavelength;
    std::vector<std::string> events;
    std::map<std::string, double> event_durations_s;
};

ParamsJsonMeta read_params_json_in_dir(const std::filesystem::path& dir) {
    ParamsJsonMeta out;
    auto jp = dir / "analysis_params.json";
    if (!std::filesystem::is_regular_file(jp)) return out;
    try {
        auto j = nlohmann::json::parse(read_text_file_utf8(jp));
        if (!j.is_object()) return out;
        out.found = true;
        out.animal_id = j.value("animal_id", std::string{});
        out.channel = j.value("channel", std::string{});
        out.analysis_wavelength = j.value("analysis_wavelength", std::string{});
        if (j.contains("events") && j["events"].is_array()) {
            for (const auto& ev : j["events"]) {
                if (ev.is_string() && !ev.get<std::string>().empty()) out.events.push_back(ev.get<std::string>());
            }
        }
        if (j.contains("event_durations_s") && j["event_durations_s"].is_object()) {
            for (const auto& [k, v] : j["event_durations_s"].items()) {
                if (v.is_number() && v.get<double>() > 0.0) out.event_durations_s[k] = v.get<double>();
            }
        }
    } catch (...) {}
    return out;
}

// Parse hierarchy: <AnimalID>/<AnimalID>-Analysis/<ChannelFolder>/event_trials_*.csv
// Also reads analysis_params.json if present for exact animal, channel, wavelength, and event names!
void extract_animal_and_channel(
    const std::filesystem::path& data_file,
    std::string& out_animal,
    std::string& out_channel_folder,
    std::string& out_channel_name,
    std::string& out_channel_wl,
    std::string& out_event_name,
    std::string& out_display) {
    auto ch_dir = std::filesystem::is_directory(data_file) ? data_file : data_file.parent_path();
    auto an_dir = ch_dir.parent_path();
    auto rec_dir = an_dir.parent_path();

    std::string ch_name = ch_dir.filename().string();
    std::string an_name = an_dir.filename().string();
    std::string rec_name = rec_dir.filename().string();

    constexpr const char* kSuffix = "-Analysis";
    const size_t slen = 9;
    if (an_name.size() > slen && an_name.substr(an_name.size() - slen) == kSuffix) {
        out_animal = !rec_name.empty() ? rec_name : an_name.substr(0, an_name.size() - slen);
        out_channel_folder = ch_name;
    } else if (ch_name.size() > slen && ch_name.substr(ch_name.size() - slen) == kSuffix) {
        out_animal = !an_name.empty() ? an_name : ch_name.substr(0, ch_name.size() - slen);
        out_channel_folder = "";
    } else {
        out_animal = an_name;
        out_channel_folder = ch_name;
    }

    auto pj = read_params_json_in_dir(ch_dir);
    if (pj.found) {
        if (!pj.animal_id.empty()) out_animal = pj.animal_id;
        if (!pj.channel.empty()) out_channel_name = upper_str(pj.channel);
        if (!pj.analysis_wavelength.empty()) out_channel_wl = pj.analysis_wavelength;
    }
    if (out_channel_name.empty()) out_channel_name = extract_channel_token(out_channel_folder);
    if (out_channel_wl.empty()) out_channel_wl = extract_wavelength_token(out_channel_folder);

    if (!std::filesystem::is_directory(data_file)) {
        out_event_name = parse_event_name_from_filename(data_file.filename().string());
    }
    if (out_event_name.empty() && pj.found && !pj.events.empty()) {
        out_event_name = pj.events.front();
    }

    if (!out_animal.empty() && !out_channel_folder.empty()) {
        out_display = out_animal + " / " + out_channel_folder;
    } else if (!out_channel_folder.empty()) {
        out_display = out_channel_folder;
    } else if (!out_animal.empty()) {
        out_display = out_animal;
    } else {
        out_display = data_file.stem().string();
    }
}

bool path_matches_channel_filter(const std::filesystem::path& file_path, const std::string& channel_filter) {
    if (channel_filter.empty()) return true;
    std::string cf = lower_str(channel_filter);
    auto ch_dir_p = std::filesystem::is_directory(file_path) ? file_path : file_path.parent_path();
    std::string ch_dir = lower_str(ch_dir_p.filename().string());
    std::string fn = lower_str(file_path.filename().string());
    if (ch_dir.find(cf) != std::string::npos || fn.find(cf) != std::string::npos) return true;
    auto pj = read_params_json_in_dir(ch_dir_p);
    if (pj.found && !pj.channel.empty() && lower_str(pj.channel).find(cf) != std::string::npos) return true;
    return false;
}

double nice_axis_step(double span, int target_ticks = 5) {
    if (!(std::isfinite(span) && span > 0.0)) return 1.0;
    double raw = span / std::max(1, target_ticks);
    double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double norm = raw / mag;
    double nice = (norm <= 1.5) ? 1.0 : (norm <= 3.0 ? 2.0 : (norm <= 7.0 ? 5.0 : 10.0));
    return nice * mag;
}

void collect_event_csvs_recursive(
    const std::filesystem::path& dir,
    int depth,
    std::vector<std::filesystem::path>& trial_csvs,
    std::vector<std::filesystem::path>& avg_csvs) {
    if (depth > 8 || !std::filesystem::is_directory(dir)) return;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file()) {
            std::string fn = lower_str(entry.path().filename().string());
            if (is_event_trials_csv_name(fn)) trial_csvs.push_back(entry.path());
            else if (is_event_avg_csv_name(fn)) avg_csvs.push_back(entry.path());
        } else if (entry.is_directory()) {
            collect_event_csvs_recursive(entry.path(), depth + 1, trial_csvs, avg_csvs);
        }
    }
}

struct LoadedEventTrace {
    std::string stem;
    std::string source_type;
    std::string channel_name;
    std::string channel_wavelength;
    std::string event_name;
    std::vector<double> time_s;
    std::vector<double> signal;
    int trial_count = 1;
    double dt_s = 0.1;
};

bool load_event_traces_from_preview(
    const BatchItemPreview& prev,
    const FiberBatchConfig& cfg,
    std::vector<LoadedEventTrace>& out_traces,
    std::string& err) {
    if (!prev.valid) { err = prev.note; return false; }
    try {
        auto tbl = read_csv_table(prev.resolved_data_file, 0, ',');
        auto tcol = find_column_alias(tbl.headers, {"Time_s", "relative_time_s", "Time", "Time(s)"});
        if (!tcol.has_value()) { err = "CSV missing Time_s column"; return false; }

        std::string pref = lower_str(cfg.signal_preference);
        bool want_dff = (pref == "dff");
        std::string wf = lower_str(cfg.wavelength_filter.empty() ? "auto" : cfg.wavelength_filter);

        std::vector<size_t> all_metric_cols;
        std::vector<size_t> mc_cols;
        std::vector<size_t> wl_cols;
        std::vector<size_t> unprefixed_cols;

        for (size_t c = 0; c < tbl.headers.size(); ++c) {
            if (c == *tcol) continue;
            std::string hl = lower_str(tbl.headers[c]);
            bool is_dff_col = (hl.find("df/f0") != std::string::npos || hl.find("dff") != std::string::npos);
            bool is_z_col = (hl.find("z-score") != std::string::npos || hl.find("zscore") != std::string::npos);
            if ((want_dff && is_dff_col) || (!want_dff && is_z_col)) {
                if (hl.find("_sem") != std::string::npos || hl.find("zscore_of_average") != std::string::npos) continue;
                all_metric_cols.push_back(c);

                bool is_mc = (hl.rfind("motioncorrected_", 0) == 0);
                bool is_410 = (hl.rfind("410_", 0) == 0);
                bool is_470 = (hl.rfind("470_", 0) == 0);
                bool is_560 = (hl.rfind("560_", 0) == 0);
                if (is_mc) mc_cols.push_back(c);
                if (!is_mc && !is_410 && !is_470 && !is_560) unprefixed_cols.push_back(c);

                if (wf == "motioncorrected" && is_mc) wl_cols.push_back(c);
                else if (wf == "470" && is_470) wl_cols.push_back(c);
                else if (wf == "410" && is_410) wl_cols.push_back(c);
                else if (wf == "560" && is_560) wl_cols.push_back(c);
            }
        }

        std::vector<size_t> use_cols;
        if (wf == "auto") {
            if (!mc_cols.empty()) use_cols = mc_cols;
            else if (!unprefixed_cols.empty()) use_cols = unprefixed_cols;
            else use_cols = all_metric_cols;
        } else if (wf == "motioncorrected") {
            use_cols = !wl_cols.empty() ? wl_cols : unprefixed_cols;
        } else {
            // Specific wavelength ("470", "410", "560")
            use_cols = wl_cols;
            // Fallback: if single-signal CSV has no prefix and channel folder name ends with _<wf> (e.g. output_CH1_470), allow unprefixed!
            if (use_cols.empty() && !unprefixed_cols.empty()) {
                std::string chl = lower_str(prev.channel_folder);
                if (chl.find(wf) != std::string::npos) use_cols = unprefixed_cols;
            }
        }

        if (use_cols.empty()) {
            err = "No " + (want_dff ? std::string("dF/F0") : std::string("Z-score")) +
                  " columns matching '" + cfg.wavelength_filter + "' in " + prev.resolved_data_file.filename().string();
            return false;
        }

        std::vector<double> ts;
        std::vector<std::vector<double>> col_vals(use_cols.size());
        ts.reserve(tbl.rows.size());
        for (auto& v : col_vals) v.reserve(tbl.rows.size());

        for (const auto& r : tbl.rows) {
            if (*tcol >= r.size()) continue;
            auto tv = parse_finite_double(r[*tcol]);
            if (!tv.has_value()) continue;
            ts.push_back(*tv);
            for (size_t k = 0; k < use_cols.size(); ++k) {
                size_t ci = use_cols[k];
                col_vals[k].push_back((ci < r.size()) ? parse_double_or_nan(r[ci]) : kNaN);
            }
        }
        if (ts.size() < 2) { err = "Fewer than 2 time samples"; return false; }

        bool sorted = true;
        for (size_t i = 1; i < ts.size(); ++i) if (ts[i] < ts[i - 1]) { sorted = false; break; }
        if (!sorted) {
            std::vector<size_t> perm(ts.size()); std::iota(perm.begin(), perm.end(), 0);
            std::stable_sort(perm.begin(), perm.end(), [&](size_t a, size_t b) { return ts[a] < ts[b]; });
            std::vector<double> nts(perm.size());
            for (size_t i = 0; i < perm.size(); ++i) nts[i] = ts[perm[i]];
            ts = std::move(nts);
            for (auto& cv : col_vals) {
                std::vector<double> nv(perm.size());
                for (size_t i = 0; i < perm.size(); ++i) nv[i] = cv[perm[i]];
                cv = std::move(nv);
            }
        }

        std::vector<double> dts;
        for (size_t i = 1; i < ts.size() && dts.size() < 5000; ++i) {
            double d = ts[i] - ts[i - 1];
            if (std::isfinite(d) && d > 0.0) dts.push_back(d);
        }
        double dt_s = nan_median(std::move(dts));
        if (!(std::isfinite(dt_s) && dt_s > 0.0)) { err = "Invalid sampling interval"; return false; }

        if (cfg.pool_individual_trials && use_cols.size() > 1) {
            for (size_t k = 0; k < use_cols.size(); ++k) {
                LoadedEventTrace lt;
                lt.stem = prev.display_name + "_T" + std::to_string(k + 1);
                lt.source_type = prev.detected_type;
                lt.channel_name = prev.channel_name;
                lt.channel_wavelength = prev.channel_wavelength;
                lt.event_name = prev.event_name;
                lt.time_s = ts;
                lt.signal = std::move(col_vals[k]);
                lt.trial_count = 1;
                lt.dt_s = dt_s;
                out_traces.push_back(std::move(lt));
            }
        } else {
            LoadedEventTrace lt;
            lt.stem = prev.display_name;
            lt.source_type = prev.detected_type;
            lt.channel_name = prev.channel_name;
            lt.channel_wavelength = prev.channel_wavelength;
            lt.event_name = prev.event_name;
            lt.time_s = std::move(ts);
            lt.trial_count = static_cast<int>(use_cols.size());
            lt.dt_s = dt_s;
            lt.signal.assign(lt.time_s.size(), kNaN);
            std::vector<double> row_buf;
            row_buf.reserve(use_cols.size());
            for (size_t i = 0; i < lt.time_s.size(); ++i) {
                row_buf.clear();
                for (size_t k = 0; k < use_cols.size(); ++k) {
                    if (std::isfinite(col_vals[k][i])) row_buf.push_back(col_vals[k][i]);
                }
                if (!row_buf.empty()) lt.signal[i] = nan_mean(row_buf);
            }
            out_traces.push_back(std::move(lt));
        }
        return true;
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
}

} // namespace

BatchItemPreview inspect_batch_item(
    const std::filesystem::path& path,
    const std::string& signal_preference,
    const std::string& marker_filter,
    const std::string& channel_filter) {
    BatchItemPreview p;
    p.input_path = path;
    p.display_name = path.stem().string();
    std::string mf = lower_str(marker_filter);
    std::string pref = lower_str(signal_preference);
    bool want_dff = (pref == "dff");

    if (std::filesystem::is_directory(path)) {
        p.display_name = path.filename().string();
        std::vector<std::filesystem::path> trial_csvs, avg_csvs;
        collect_event_csvs_recursive(path, 0, trial_csvs, avg_csvs);
        std::sort(trial_csvs.begin(), trial_csvs.end());
        std::sort(avg_csvs.begin(), avg_csvs.end());

        for (int pass = 2; pass >= 1; --pass) {
            for (auto it = trial_csvs.rbegin(); it != trial_csvs.rend(); ++it) {
                std::string fn = lower_str(it->filename().string());
                if ((!mf.empty() && fn.find(mf) == std::string::npos) ||
                    !path_matches_channel_filter(*it, channel_filter) ||
                    file_matches_signal_pref(fn, want_dff) != pass) continue;
                p.resolved_data_file = *it;
                extract_animal_and_channel(*it, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
                p.detected_type = want_dff ? "Event dF/F0 CSV" : "Event Z-score CSV";
                p.note = it->filename().string();
                p.valid = true;
                return p;
            }
        }
        if (mf.empty() && !avg_csvs.empty()) {
            for (auto it = avg_csvs.rbegin(); it != avg_csvs.rend(); ++it) {
                if (!path_matches_channel_filter(*it, channel_filter)) continue;
                p.resolved_data_file = *it;
                extract_animal_and_channel(*it, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
                p.detected_type = "Event Average CSV";
                p.note = it->filename().string();
                p.valid = true;
                return p;
            }
        }
        extract_animal_and_channel(path, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
        if (!path_matches_channel_filter(path, channel_filter)) {
            p.detected_type = "Filtered Out (Channel)";
            p.note = "Does not match Channel Filter.";
        } else {
            p.detected_type = "No Event Trials CSV";
            p.note = "No matching event_trials_* CSV found for current metric/channel/event filter.";
        }
        return p;
    }

    if (!std::filesystem::exists(path)) {
        p.detected_type = "Missing";
        p.note = "File not found.";
        return p;
    }

    std::string fname = lower_str(path.filename().string());
    if (is_event_trials_csv_name(fname)) {
        if (!path_matches_channel_filter(path, channel_filter)) {
            extract_animal_and_channel(path, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
            p.detected_type = "Filtered Out (Channel)";
            p.note = "Does not match Channel Filter.";
            return p;
        }
        // If user switched Metric (e.g. Z-score -> dF/F0) or Event filter while a specific CSV file was queued,
        // automatically resolve the matching sibling CSV in the same channel folder!
        bool need_sibling = (file_matches_signal_pref(fname, want_dff) == 0) ||
                            (!mf.empty() && fname.find(mf) == std::string::npos);
        std::filesystem::path chosen = path;
        if (need_sibling) {
            std::string ev_name = parse_event_name_from_filename(path.filename().string());
            auto parent = path.parent_path();
            std::error_code ec;
            std::filesystem::path best_sib;
            int best_score = -1;
            for (const auto& entry : std::filesystem::directory_iterator(parent, ec)) {
                if (!entry.is_regular_file()) continue;
                std::string sfn = lower_str(entry.path().filename().string());
                if (!is_event_trials_csv_name(sfn)) continue;
                int pref_score = file_matches_signal_pref(sfn, want_dff);
                if (pref_score == 0) continue;
                if (!mf.empty() && sfn.find(mf) == std::string::npos) continue;
                int score = pref_score * 10;
                if (mf.empty() && !ev_name.empty() && lower_str(parse_event_name_from_filename(entry.path().filename().string())) == lower_str(ev_name)) {
                    score += 5;
                }
                if (score > best_score) {
                    best_score = score;
                    best_sib = entry.path();
                }
            }
            if (!best_sib.empty()) {
                chosen = best_sib;
            } else {
                extract_animal_and_channel(path, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
                if (!mf.empty() && fname.find(mf) == std::string::npos) {
                    p.detected_type = "Filtered Out (Event)";
                    p.note = "No matching event CSV in folder for Event Filter.";
                } else {
                    p.detected_type = want_dff ? "Z-score Only (No dF/F0 CSV)" : "dF/F0 Only (No Z-score CSV)";
                    p.note = "No sibling " + std::string(want_dff ? "dF/F0" : "Z-score") + " CSV found in folder.";
                }
                return p;
            }
        }
        extract_animal_and_channel(chosen, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
        p.resolved_data_file = chosen;
        p.detected_type = want_dff ? "Event dF/F0 CSV" : "Event Z-score CSV";
        p.note = chosen.filename().string();
        p.valid = true;
        return p;
    }
    if (is_event_avg_csv_name(fname)) {
        extract_animal_and_channel(path, p.animal_id, p.channel_folder, p.channel_name, p.channel_wavelength, p.event_name, p.display_name);
        p.resolved_data_file = path;
        p.detected_type = "Event Average CSV";
        p.valid = true;
        return p;
    }
    if (is_full_trace_or_ignored_name(fname) || lower_str(path.extension().string()) == ".aafpa" ||
        lower_str(path.extension().string()) == ".txt") {
        p.detected_type = "Ignored (Full Trace)";
        p.note = "Batch plot ignores full-trace files and only reads Event Trial CSVs (event_trials_*.csv).";
        return p;
    }
    p.detected_type = "Unsupported";
    p.note = "Select a channel folder or an event_trials_*.csv file.";
    return p;
}

std::vector<std::filesystem::path> discover_batch_items_in_folder(
    const std::filesystem::path& folder,
    const std::string& signal_preference,
    const std::string& marker_filter,
    const std::string& channel_filter) {
    std::vector<std::filesystem::path> found;
    if (!std::filesystem::is_directory(folder)) return found;
    std::vector<std::filesystem::path> trial_csvs, avg_csvs;
    collect_event_csvs_recursive(folder, 0, trial_csvs, avg_csvs);
    std::string mf = lower_str(marker_filter);
    bool want_dff = (lower_str(signal_preference) == "dff");

    // Return each distinct channel directory (so switching between Z-score and dF/F0 dynamically resolves both!),
    // while filtering by channel/marker when specified.
    std::set<std::filesystem::path> unique_dirs;
    for (const auto& p : trial_csvs) {
        std::string fn = lower_str(p.filename().string());
        if (!mf.empty() && fn.find(mf) == std::string::npos) continue;
        if (!path_matches_channel_filter(p, channel_filter)) continue;
        if (file_matches_signal_pref(fn, want_dff) == 0) continue;
        unique_dirs.insert(p.parent_path());
    }
    for (const auto& d : unique_dirs) {
        if (inspect_batch_item(d, signal_preference, marker_filter, channel_filter).valid) {
            found.push_back(d);
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

BatchDetectedMetadata discover_batch_metadata(const std::vector<std::filesystem::path>& items) {
    BatchDetectedMetadata meta;
    std::set<std::string> ch_set, ev_set, wl_set;

    auto inspect_csv = [&](const std::filesystem::path& csv_p) {
        auto dir = csv_p.parent_path();
        auto pj = read_params_json_in_dir(dir);
        if (pj.found) {
            if (!pj.channel.empty()) ch_set.insert(upper_str(pj.channel));
            if (!pj.analysis_wavelength.empty()) wl_set.insert(pj.analysis_wavelength);
            for (const auto& e : pj.events) if (!e.empty()) ev_set.insert(e);
            for (const auto& [ek, ed] : pj.event_durations_s) {
                if (ed > 0.0 && !meta.event_durations_s.count(ek)) meta.event_durations_s[ek] = ed;
            }
        }
        std::string ch = extract_channel_token(dir.filename().string());
        if (!ch.empty()) ch_set.insert(ch);
        std::string wl = extract_wavelength_token(dir.filename().string());
        if (!wl.empty()) wl_set.insert(wl);
        std::string ev = parse_event_name_from_filename(csv_p.filename().string());
        if (!ev.empty()) ev_set.insert(ev);
    };

    for (const auto& item : items) {
        if (std::filesystem::is_directory(item)) {
            auto pj = read_params_json_in_dir(item);
            if (pj.found) {
                if (!pj.channel.empty()) ch_set.insert(upper_str(pj.channel));
                if (!pj.analysis_wavelength.empty()) wl_set.insert(pj.analysis_wavelength);
                for (const auto& e : pj.events) if (!e.empty()) ev_set.insert(e);
            }
            std::vector<std::filesystem::path> tcsvs, acsvs;
            collect_event_csvs_recursive(item, 0, tcsvs, acsvs);
            for (const auto& p : tcsvs) inspect_csv(p);
        } else if (std::filesystem::is_regular_file(item)) {
            inspect_csv(item);
        }
    }

    meta.channels.assign(ch_set.begin(), ch_set.end());
    meta.events.assign(ev_set.begin(), ev_set.end());
    meta.wavelengths.assign(wl_set.begin(), wl_set.end());
    return meta;
}

std::string build_batch_output_subfolder_name(
    const std::filesystem::path& parent_output_dir,
    const FiberBatchConfig& cfg,
    const std::vector<std::string>& detected_events,
    const std::vector<std::string>& detected_channels,
    const std::vector<std::string>& detected_wavelengths) {
    auto norm_p = parent_output_dir.lexically_normal();
    std::string parent_name = norm_p.filename().string();
    if (parent_name.empty() || parent_name == "." || parent_name == "/" || parent_name == "\\") {
        parent_name = norm_p.parent_path().filename().string();
    }
    if (parent_name.empty()) parent_name = "Batch";

    std::string metric_tok = (lower_str(cfg.signal_preference) == "dff") ? "dFF0" : "zscore";

    std::string event_tok;
    if (!cfg.align_marker_name.empty()) event_tok = cfg.align_marker_name;
    else if (detected_events.size() == 1) event_tok = detected_events.front();
    else if (detected_events.size() > 1) event_tok = "AllEvents";
    else event_tok = "Event";

    std::string ch_tok;
    if (!cfg.channel_filter.empty()) ch_tok = cfg.channel_filter;
    else if (detected_channels.size() == 1) ch_tok = detected_channels.front();
    else if (detected_channels.size() > 1) ch_tok = "AllCH";
    else ch_tok = "CH";

    std::string wf = lower_str(cfg.wavelength_filter.empty() ? "auto" : cfg.wavelength_filter);
    std::string det_wl = (detected_wavelengths.size() == 1) ? (detected_wavelengths.front() + "nm") : "";
    std::string wl_tok;
    if (wf == "470" || wf == "410" || wf == "560") {
        wl_tok = wf + "nm";
    } else if (wf == "motioncorrected") {
        wl_tok = !det_wl.empty() ? ("MotionCorrected_" + det_wl) : "MotionCorrected";
    } else {
        wl_tok = !det_wl.empty() ? ("Auto_" + det_wl) : "Auto";
    }

    return sanitize_filename(parent_name) + "_" +
           sanitize_filename(metric_tok) + "_" +
           sanitize_filename(event_tok) + "_" +
           sanitize_filename(ch_tok) + "_" +
           sanitize_filename(wl_tok);
}

FiberBatchResult run_fiber_batch_analysis(
    const FiberBatchConfig& cfg,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    if (cfg.input_items.empty()) throw std::runtime_error("Add at least one Event Trial item to the left queue.");
    if (cfg.write_files && cfg.output_dir.empty()) throw std::runtime_error("Please specify a Batch Output Folder.");

    const double udiv = batch_time_unit_divisor(cfg.time_unit);

    FiberBatchResult res;
    res.time_unit = cfg.time_unit;

    // Expand any queued folder containing multiple channel subfolders so no channel is silently dropped!
    std::vector<std::filesystem::path> expanded_items;
    std::set<std::filesystem::path> seen_paths;
    for (const auto& item_path : cfg.input_items) {
        if (std::filesystem::is_directory(item_path)) {
            auto disc = discover_batch_items_in_folder(item_path, cfg.signal_preference, cfg.align_marker_name, cfg.channel_filter);
            if (!disc.empty()) {
                for (const auto& dp : disc) {
                    if (seen_paths.insert(dp).second) expanded_items.push_back(dp);
                }
                continue;
            }
        }
        if (seen_paths.insert(item_path).second) expanded_items.push_back(item_path);
    }

    std::vector<LoadedEventTrace> loaded;
    std::map<std::string, int> name_counts;
    std::set<std::string> det_events, det_channels, det_wls;
    for (const auto& item_path : expanded_items) {
        if (cancel && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Cancelled.");
        auto prev = inspect_batch_item(item_path, cfg.signal_preference, cfg.align_marker_name, cfg.channel_filter);
        std::vector<LoadedEventTrace> item_traces;
        std::string err;
        if (load_event_traces_from_preview(prev, cfg, item_traces, err)) {
            for (auto& lt : item_traces) {
                if (!lt.event_name.empty()) det_events.insert(lt.event_name);
                if (!lt.channel_name.empty()) det_channels.insert(lt.channel_name);
                if (!lt.channel_wavelength.empty()) det_wls.insert(lt.channel_wavelength);
                int cnt = ++name_counts[lt.stem];
                if (cnt > 1) lt.stem += "_" + std::to_string(cnt);
                if (log_cb) {
                    std::ostringstream oss;
                    oss << "Loaded [" << lt.source_type << " | " << cfg.wavelength_filter << "] " << lt.stem
                        << " (" << lt.trial_count << " trial(s), " << lt.time_s.size()
                        << " pts, dt=" << std::fixed << std::setprecision(3) << lt.dt_s << " s)";
                    log_cb(oss.str());
                }
                loaded.push_back(std::move(lt));
            }
        } else {
            std::string msg = item_path.filename().string() + ": skipped (" + err + ")";
            res.skipped_files.push_back(msg);
            if (log_cb) log_cb("  [SKIP] " + msg);
        }
    }
    if (loaded.empty()) {
        throw std::runtime_error("No valid Event Trial CSVs matching your Metric/Wavelength/Channel/Event filters could be loaded.");
    }

    // Compute standardized subfolder inside user-selected output_dir:
    // <ParentFolder>_<Metric>_<Event>_<Channel>_<Wavelength>
    if (!cfg.output_dir.empty()) {
        std::string sub_name = build_batch_output_subfolder_name(
            cfg.output_dir,
            cfg,
            std::vector<std::string>(det_events.begin(), det_events.end()),
            std::vector<std::string>(det_channels.begin(), det_channels.end()),
            std::vector<std::string>(det_wls.begin(), det_wls.end()));
        res.output_dir = cfg.output_dir / sub_name;
        res.plot_svg_path = res.output_dir / "plot.svg";
        res.plot_png_path = res.output_dir / "plot.png";
        res.metrics_csv_path = res.output_dir / "metrics.csv";
        res.summary_csv_path = res.output_dir / "aligned_summary.csv";
        res.params_txt_path = res.output_dir / "analysis_parameters.txt";
        if (cfg.write_files && log_cb) log_cb("Output subfolder: " + res.output_dir.string());
    }

    std::vector<double> dts;
    double glo_s = 1e30, ghi_s = -1e30;
    for (const auto& lf : loaded) {
        dts.push_back(lf.dt_s);
        glo_s = std::min(glo_s, lf.time_s.front());
        ghi_s = std::max(ghi_s, lf.time_s.back());
    }
    double med_dt_s = nan_median(dts);
    size_t gn = std::clamp<size_t>(static_cast<size_t>(std::llround((ghi_s - glo_s) / std::max(med_dt_s, 1e-4))) + 1, 2, 20000);
    res.common_time_s.resize(gn);
    res.common_time_unit.resize(gn);
    for (size_t i = 0; i < gn; ++i) {
        res.common_time_s[i] = glo_s + (ghi_s - glo_s) * static_cast<double>(i) / static_cast<double>(gn - 1);
        res.common_time_unit[i] = res.common_time_s[i] / udiv;
    }

    double auc_lo_s = cfg.auc_start * udiv;
    double auc_hi_s = cfg.auc_end * udiv;
    if (auc_hi_s <= auc_lo_s) { auc_lo_s = std::max(0.0, glo_s); auc_hi_s = ghi_s; }
    double mean_c_s = cfg.mean_center * udiv;
    double mean_half_s = std::min(30.0, std::max(0.5, 0.05 * (ghi_s - glo_s)));

    double data_ymin = std::numeric_limits<double>::infinity();
    double data_ymax = -std::numeric_limits<double>::infinity();

    for (const auto& lf : loaded) {
        auto interp = linear_interp(res.common_time_s, lf.time_s, lf.signal, true, 10.0 * lf.dt_s);
        for (double v : interp) {
            if (std::isfinite(v)) { data_ymin = std::min(data_ymin, v); data_ymax = std::max(data_ymax, v); }
        }
        res.aligned_traces.push_back(std::move(interp));
        res.trace_names.push_back(lf.stem);

        FiberBatchFileMetrics fm;
        fm.file_stem = lf.stem;
        fm.source_type = lf.source_type;
        fm.trial_count = lf.trial_count;
        fm.dt_s = lf.dt_s;

        std::vector<double> ax, ay;
        double msum = 0.0; size_t mcnt = 0;
        for (size_t i = 0; i < lf.time_s.size(); ++i) {
            if (!std::isfinite(lf.signal[i])) continue;
            if (lf.time_s[i] >= auc_lo_s && lf.time_s[i] <= auc_hi_s) {
                ax.push_back(lf.time_s[i]);
                ay.push_back(lf.signal[i]);
            }
            if (lf.time_s[i] >= mean_c_s - mean_half_s && lf.time_s[i] <= mean_c_s + mean_half_s) {
                msum += lf.signal[i];
                ++mcnt;
            }
        }
        fm.auc = trapezoid_integral(ax, ay);
        fm.mean_window = mcnt > 0 ? (msum / static_cast<double>(mcnt)) : kNaN;
        res.file_metrics.push_back(std::move(fm));
    }

    res.mean_trace.assign(gn, kNaN); res.sd_trace.assign(gn, kNaN); res.sem_trace.assign(gn, kNaN); res.n_trace.assign(gn, 0);
    std::vector<double> col; col.reserve(loaded.size());
    for (size_t i = 0; i < gn; ++i) {
        col.clear();
        for (const auto& tr : res.aligned_traces) if (std::isfinite(tr[i])) col.push_back(tr[i]);
        res.n_trace[i] = static_cast<int>(col.size());
        if (!col.empty()) {
            res.mean_trace[i] = nan_mean(col);
            if (col.size() >= 2) {
                res.sd_trace[i] = nan_std(col, 1);
                res.sem_trace[i] = res.sd_trace[i] / std::sqrt(static_cast<double>(col.size()));
            }
            if (std::isfinite(res.sem_trace[i])) {
                data_ymin = std::min(data_ymin, res.mean_trace[i] - res.sem_trace[i]);
                data_ymax = std::max(data_ymax, res.mean_trace[i] + res.sem_trace[i]);
            }
        }
    }

    res.auto_x_min = glo_s / udiv;
    res.auto_x_max = ghi_s / udiv;
    res.auto_x_step = nice_axis_step(res.auto_x_max - res.auto_x_min, 5);
    if (std::isfinite(data_ymin) && std::isfinite(data_ymax) && data_ymax > data_ymin) {
        double pad = 0.1 * (data_ymax - data_ymin);
        double ystep = nice_axis_step((data_ymax + pad) - (data_ymin - pad), 5);
        res.auto_y_min = std::floor((data_ymin - pad) / ystep) * ystep;
        res.auto_y_max = std::ceil((data_ymax + pad) / ystep) * ystep;
        res.auto_y_step = ystep;
    }

    if (!cfg.write_files) {
        return res;
    }

    std::filesystem::create_directories(res.output_dir);
    {
        std::ostringstream csv; csv << std::setprecision(10) << "item,source_type,trials,auc,mean_window\n";
        for (const auto& fm : res.file_metrics) {
            csv << csv_escape(fm.file_stem) << "," << csv_escape(fm.source_type) << "," << fm.trial_count << ",";
            if (std::isfinite(fm.auc)) csv << fm.auc; csv << ",";
            if (std::isfinite(fm.mean_window)) csv << fm.mean_window; csv << "\n";
        }
        write_file_atomic(res.metrics_csv_path, csv.str());
    }
    {
        std::ostringstream csv; csv << std::setprecision(8) << "Time_" << cfg.time_unit << ",Mean,SD,SEM,N\n";
        for (size_t i = 0; i < gn; ++i) {
            csv << res.common_time_unit[i] << ",";
            if (std::isfinite(res.mean_trace[i])) csv << res.mean_trace[i]; csv << ",";
            if (std::isfinite(res.sd_trace[i])) csv << res.sd_trace[i]; csv << ",";
            if (std::isfinite(res.sem_trace[i])) csv << res.sem_trace[i]; csv << "," << res.n_trace[i] << "\n";
        }
        write_file_atomic(res.summary_csv_path, csv.str());
    }
    {
        std::ostringstream txt;
        txt << "AAFiberPhotometryAnalysis v1.0 - Event Batch Summary\n"
            << "Run time: " << current_timestamp_str() << "\n"
            << "Signal: " << cfg.signal_preference << " | Wavelength: " << cfg.wavelength_filter << "\n"
            << "Channel filter: " << (cfg.channel_filter.empty() ? "(All)" : cfg.channel_filter) << "\n"
            << "Time unit: " << cfg.time_unit << "\n"
            << "Plot scale: " << cfg.plot_width_in << " x " << cfg.plot_height_in << " in\n"
            << "Processed items: " << res.file_metrics.size() << "\n\nItems:\n";
        for (const auto& fm : res.file_metrics)
            txt << "  " << fm.file_stem << " [" << fm.source_type << ", trials=" << fm.trial_count << "]\n";
        write_file_atomic(res.params_txt_path, txt.str());
    }
    return res;
}

} // namespace aaplot

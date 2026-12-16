#include "core/fiber_pretreatment.hpp"
#include "core/csv_io.hpp"
#include "core/inper_db.hpp"
#include "core/inper_transfer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace aaplot {

namespace {

class Sha256 {
public:
    void update(const uint8_t* data, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            buf_[buf_len_++] = data[i];
            if (buf_len_ == 64) { transform(buf_); bit_len_ += 512; buf_len_ = 0; }
        }
    }
    void update(std::string_view s) { update(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
    std::string hex_digest() {
        uint64_t total_bits = bit_len_ + static_cast<uint64_t>(buf_len_) * 8;
        buf_[buf_len_++] = 0x80;
        if (buf_len_ > 56) { while (buf_len_ < 64) buf_[buf_len_++] = 0; transform(buf_); buf_len_ = 0; }
        while (buf_len_ < 56) buf_[buf_len_++] = 0;
        for (int i = 7; i >= 0; --i) buf_[buf_len_++] = static_cast<uint8_t>((total_bits >> (i * 8)) & 0xFF);
        transform(buf_);
        static const char kHex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 8; ++j)
                out[static_cast<size_t>(i * 8 + j)] = kHex[(state_[i] >> ((7 - j) * 4)) & 0xF];
        return out;
    }
private:
    static inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); }
    void transform(const uint8_t block[64]) {
        static constexpr uint32_t kK[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[i*4])<<24)|(uint32_t(block[i*4+1])<<16)|(uint32_t(block[i*4+2])<<8)|uint32_t(block[i*4+3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i-15],7)^rotr(w[i-15],18)^(w[i-15]>>3);
            uint32_t s1 = rotr(w[i-2],17)^rotr(w[i-2],19)^(w[i-2]>>10);
            w[i] = w[i-16]+s0+w[i-7]+s1;
        }
        uint32_t a=state_[0],b=state_[1],c=state_[2],d=state_[3],e=state_[4],f=state_[5],g=state_[6],h=state_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e,6)^rotr(e,11)^rotr(e,25);
            uint32_t ch = (e&f)^((~e)&g);
            uint32_t t1 = h+S1+ch+kK[i]+w[i];
            uint32_t S0 = rotr(a,2)^rotr(a,13)^rotr(a,22);
            uint32_t maj = (a&b)^(a&c)^(b&c);
            uint32_t t2 = S0+maj;
            h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        state_[0]+=a; state_[1]+=b; state_[2]+=c; state_[3]+=d;
        state_[4]+=e; state_[5]+=f; state_[6]+=g; state_[7]+=h;
    }
    uint32_t state_[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    uint8_t buf_[64]{}; size_t buf_len_ = 0; uint64_t bit_len_ = 0;
};

std::string compute_file_fingerprint(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) return "";
    auto sz = std::filesystem::file_size(path);
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    Sha256 h;
    h.update(std::to_string(sz));
    constexpr size_t kChunk = 1024 * 1024;
    std::vector<char> buf(std::min<size_t>(kChunk, static_cast<size_t>(sz)));
    if (!buf.empty()) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        h.update(reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(in.gcount()));
    }
    if (sz > 2 * kChunk) {
        in.seekg(static_cast<std::streamoff>(sz - kChunk));
        std::vector<char> tail(kChunk);
        in.read(tail.data(), static_cast<std::streamsize>(tail.size()));
        h.update(reinterpret_cast<const uint8_t*>(tail.data()), static_cast<size_t>(in.gcount()));
    }
    return std::to_string(sz) + ":" + h.hex_digest().substr(0, 32);
}

double infer_fs_hz(const std::vector<double>& time_s) {
    std::vector<double> dts;
    dts.reserve(std::min<size_t>(time_s.size(), 5000));
    for (size_t i = 1; i < time_s.size() && dts.size() < 5000; ++i) {
        double d = time_s[i] - time_s[i - 1];
        if (std::isfinite(d) && d > 0.0) dts.push_back(d);
    }
    double med = nan_median(std::move(dts));
    return (std::isfinite(med) && med > 0.0) ? (1.0 / med) : 10.0;
}

std::vector<double> eval_parametric_curve(
    const std::string& model, const std::string& baseline_mode, double f0,
    const Eigen::VectorXd& p, const std::vector<double>& x) {
    std::vector<double> y(x.size(), kNaN);
    for (size_t i = 0; i < x.size(); ++i) {
        if (!std::isfinite(x[i])) continue;
        double xi = x[i];
        if (model == "linear") y[i] = (baseline_mode == "fixed") ? (f0 + p(0) * xi) : (p(0) + p(1) * xi);
        else if (model == "single_exponential") y[i] = (baseline_mode == "fixed") ? (f0 + p(0) * std::exp(-xi / p(1))) : (p(0) + p(1) * std::exp(-xi / p(2)));
        else if (model == "double_exponential") {
            if (baseline_mode == "fixed") y[i] = f0 + p(0) * std::exp(-xi / p(1)) + p(2) * std::exp(-xi / p(3));
            else y[i] = p(0) + p(1) * std::exp(-xi / p(2)) + p(3) * std::exp(-xi / p(4));
        }
    }
    return y;
}

void score_fit(const std::vector<double>& y_obs, const std::vector<double>& y_pred,
               const std::vector<size_t>& sel_indices, int param_k, BleachingFitResult& out, bool is_pls = false) {
    auto sub = uniform_sample_indices(sel_indices.size(), 2000);
    double rss = 0.0; size_t n = 0;
    for (size_t si : sub) {
        size_t idx = sel_indices[si];
        if (std::isfinite(y_obs[idx]) && std::isfinite(y_pred[idx])) { double d = y_obs[idx] - y_pred[idx]; rss += d * d; ++n; }
    }
    if (n == 0) return;
    rss = std::max(rss, 1e-30);
    double dn = static_cast<double>(n), dk = static_cast<double>(param_k);
    out.rmse_selected = std::sqrt(rss / dn);
    out.bic_selected = dn * std::log(rss / dn) + dk * std::log(dn);
    double aic = dn * std::log(rss / dn) + 2.0 * dk;
    out.aicc_selected = (!is_pls && n > static_cast<size_t>(param_k + 1)) ? (aic + (2.0 * dk * (dk + 1.0)) / (dn - dk - 1.0)) : aic;
}

double longest_gap_inside(const std::vector<double>& finite_t, double win_lo, double win_hi) {
    auto it0 = std::lower_bound(finite_t.begin(), finite_t.end(), win_lo);
    auto it1 = std::upper_bound(finite_t.begin(), finite_t.end(), win_hi);
    if (it0 == it1) return win_hi - win_lo;
    double mg = std::max(*it0 - win_lo, win_hi - *(it1 - 1));
    for (auto it = it0 + 1; it != it1; ++it) mg = std::max(mg, *it - *(it - 1));
    return mg;
}

nlohmann::json processing_config_to_json(const RwdProcessingConfig& c) {
    nlohmann::json jp;
    jp["source_channel"] = c.source_channel;
    jp["range_start_min"] = c.range_start_min;
    jp["range_end_min"] = c.range_end_min;
    jp["analysis_wavelength"] = c.analysis_wavelength;
    jp["reference_wavelength"] = c.reference_wavelength;
    jp["combine"] = canonical_combine_mode(c.combine_mode);
    jp["bleach_correction"] = c.bleaching_form;
    jp["offsets"] = c.offsets;
    jp["baselines"] = c.fitting_baselines;
    jp["fit_models"] = c.fit_models;
    jp["fit_baseline_modes"] = c.baseline_modes;
    jp["fit_betas"] = c.fit_betas;
    jp["fit_smoothing"] = c.fit_smoothing_s;
    jp["exclude_marker_windows"] = c.exclude_marker_windows;
    jp["exclude_before_s"] = c.exclude_before_s;
    jp["exclude_after_s"] = c.exclude_after_s;
    nlohmann::json jr = nlohmann::json::object();
    for (const auto& [wl, rv] : c.fit_regions_min) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& [a, b] : rv) arr.push_back({a, b});
        jr[wl] = arr;
    }
    jp["fit_regions"] = jr;
    nlohmann::json je = nlohmann::json::array();
    for (const auto& [a, b] : c.exclusion_windows_min) je.push_back({a, b});
    jp["exclusion_windows"] = je;
    return jp;
}

RwdProcessingConfig processing_config_from_json(const nlohmann::json& jp, const RwdRecording& rec) {
    RwdProcessingConfig cfg;
    cfg.source_channel = jp.value("source_channel", rec.channel_names.empty() ? std::string("CH1") : rec.channel_names.front());
    if (!rec.channel_wavelengths.count(cfg.source_channel) && !rec.channel_names.empty()) {
        cfg.source_channel = rec.channel_names.front();
    }
    std::vector<std::string> avail;
    if (rec.channel_wavelengths.count(cfg.source_channel)) avail = rec.channel_wavelengths.at(cfg.source_channel);
    auto has_wl = [&](const std::string& w) { return std::find(avail.begin(), avail.end(), w) != avail.end(); };

    cfg.range_start_min = jp.value("range_start_min", rec.time_min.empty() ? 0.0 : rec.time_min.front());
    cfg.range_end_min = jp.value("range_end_min", rec.time_min.empty() ? 0.0 : rec.time_min.back());
    cfg.analysis_wavelength = jp.value("analysis_wavelength", avail.empty() ? std::string("470") : avail.front());
    cfg.reference_wavelength = jp.value("reference_wavelength", std::string("None"));
    cfg.combine_mode = canonical_combine_mode(jp.value("combine", jp.value("combine_mode", std::string("Regression"))));
    cfg.bleaching_form = jp.value("bleach_correction", jp.value("bleaching_form", std::string("additive")));
    cfg.exclude_marker_windows = jp.value("exclude_marker_windows", true);
    cfg.exclude_before_s = jp.value("exclude_before_s", 5.0);
    cfg.exclude_after_s = jp.value("exclude_after_s", 60.0);

    if (jp.contains("offsets") && jp["offsets"].is_object())
        for (const auto& [k, v] : jp["offsets"].items()) if (has_wl(k) && v.is_number()) cfg.offsets[k] = v.get<double>();
    const char* bk = jp.contains("baselines") ? "baselines" : "fitting_baselines";
    if (jp.contains(bk) && jp[bk].is_object())
        for (const auto& [k, v] : jp[bk].items()) if (has_wl(k) && v.is_number()) cfg.fitting_baselines[k] = v.get<double>();
    if (jp.contains("fit_models") && jp["fit_models"].is_object())
        for (const auto& [k, v] : jp["fit_models"].items()) if (has_wl(k) && v.is_string()) cfg.fit_models[k] = v.get<std::string>();
    if (jp.contains("fit_baseline_modes") && jp["fit_baseline_modes"].is_object())
        for (const auto& [k, v] : jp["fit_baseline_modes"].items()) if (has_wl(k) && v.is_string()) cfg.baseline_modes[k] = v.get<std::string>();
    if (jp.contains("fit_betas") && jp["fit_betas"].is_object())
        for (const auto& [k, v] : jp["fit_betas"].items()) if (has_wl(k) && v.is_number()) cfg.fit_betas[k] = v.get<double>();
    if (jp.contains("fit_smoothing") && jp["fit_smoothing"].is_object())
        for (const auto& [k, v] : jp["fit_smoothing"].items()) if (has_wl(k) && v.is_number()) cfg.fit_smoothing_s[k] = v.get<double>();
    const char* rk = jp.contains("fit_regions") ? "fit_regions" : "fit_regions_min";
    if (jp.contains(rk) && jp[rk].is_object()) {
        for (const auto& [k, v] : jp[rk].items()) {
            if (has_wl(k) && v.is_array()) {
                for (const auto& pair : v) {
                    if (pair.is_array() && pair.size() == 2 && pair[0].is_number() && pair[1].is_number())
                        cfg.fit_regions_min[k].emplace_back(pair[0].get<double>(), pair[1].get<double>());
                }
            }
        }
    }
    if (jp.contains("exclusion_windows") && jp["exclusion_windows"].is_array()) {
        for (const auto& pair : jp["exclusion_windows"]) {
            if (pair.is_array() && pair.size() == 2 && pair[0].is_number() && pair[1].is_number())
                cfg.exclusion_windows_min.emplace_back(pair[0].get<double>(), pair[1].get<double>());
        }
    }
    return cfg;
}

} // namespace

std::string canonical_combine_mode(const std::string& mode) {
    std::string lo = mode;
    std::transform(lo.begin(), lo.end(), lo.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lo == "ratio") return "Ratio";
    // "rwd", "regression", or deprecated "difference" cleanly normalize to "Regression"
    return "Regression";
}

std::filesystem::path get_analysis_directory(const std::filesystem::path& rec_folder) {
    std::string base = rec_folder.filename().string();
    if (base.empty()) base = "Recording";
    return rec_folder / (base + "-Analysis");
}

std::string make_pretreatment_output_folder_name(
    const std::string& animal_id,
    const std::string& channel,
    const std::string& wavelength) {
    std::string a = sanitize_filename(animal_id.empty() ? "Animal" : animal_id);
    std::string c = sanitize_filename(channel.empty() ? "CH1" : channel);
    std::string w = sanitize_filename(wavelength.empty() ? "470" : wavelength);
    return "output_" + a + "_" + c + "_" + w;
}

AutoOffsetF0Result auto_estimate_offset_and_f0(
    const std::vector<double>& time_min,
    const std::vector<double>& y,
    double sample_rate_hz) {
    AutoOffsetF0Result res;
    if (y.empty()) return res;

    double fs = (std::isfinite(sample_rate_hz) && sample_rate_hz > 0.1) ? sample_rate_hz : 10.0;
    size_t win = std::clamp<size_t>(static_cast<size_t>(std::llround(2.0 * fs)), 5, 100);
    if (y.size() < win) {
        double p05 = nan_percentile(y, 5.0);
        double p50 = nan_median(y);
        res.offset = std::isfinite(p05) ? std::max(0.0, p05) : 0.0;
        res.f0 = (std::isfinite(p50) && p50 > res.offset + 1e-3) ? p50 : (res.offset + 1.0);
        return res;
    }

    size_t step = std::max<size_t>(1, win / 2);
    struct WinStat {
        size_t mid_idx = 0;
        double med = kNaN;
        double mad = kNaN;
    };
    std::vector<WinStat> stats;
    std::vector<double> meds, mads, buf;
    buf.reserve(win);

    for (size_t i = 0; i + win <= y.size(); i += step) {
        buf.clear();
        for (size_t j = i; j < i + win; ++j) {
            if (std::isfinite(y[j])) buf.push_back(y[j]);
        }
        if (buf.size() * 5 < win * 4) continue;
        double med = nan_median(buf);
        double mad = nan_mad(buf, 1.4826);
        if (std::isfinite(med) && std::isfinite(mad)) {
            stats.push_back({i + win / 2, med, mad});
            meds.push_back(med);
            mads.push_back(mad);
        }
    }
    if (stats.empty()) {
        double p05 = nan_percentile(y, 5.0);
        double p50 = nan_median(y);
        res.offset = std::isfinite(p05) ? std::max(0.0, p05) : 0.0;
        res.f0 = (std::isfinite(p50) && p50 > res.offset + 1e-3) ? p50 : (res.offset + 1.0);
        return res;
    }

    // 1. Find global lowest stable fluorescence (Offset)
    double med_mad = nan_median(mads);
    double stable_thr = std::max(1e-9, 2.5 * med_mad);
    size_t best_off_k = 0;
    double best_off_val = std::numeric_limits<double>::infinity();
    for (size_t k = 0; k < stats.size(); ++k) {
        if (stats[k].mad <= stable_thr && stats[k].med >= 0.0 && stats[k].med < best_off_val) {
            best_off_val = stats[k].med;
            best_off_k = k;
        }
    }
    if (!std::isfinite(best_off_val)) {
        for (size_t k = 0; k < stats.size(); ++k) {
            if (stats[k].med < best_off_val) {
                best_off_val = stats[k].med;
                best_off_k = k;
            }
        }
    }
    res.offset = std::isfinite(best_off_val) ? best_off_val : 0.0;
    if (stats[best_off_k].mid_idx < time_min.size()) {
        res.offset_time_min = time_min[stats[best_off_k].mid_idx];
    }

    // 2. Find stable F0 plateau right BEFORE the sharp drop into Offset
    double y_high = nan_percentile(meds, 90.0);
    double span = std::max(0.0, y_high - res.offset);
    double above_thr = res.offset + 0.15 * span;

    bool found_f0 = false;
    if (span > 1e-6 && best_off_k >= 2) {
        // Walk backward from best_off_k out of the low-floor & steep drop edge
        int k = static_cast<int>(best_off_k) - 1;
        while (k > 0 && stats[static_cast<size_t>(k)].med <= above_thr) {
            --k;
        }
        // Skip steep falling edge right before the floor
        while (k > 0 &&
               (std::abs(stats[static_cast<size_t>(k)].med - stats[static_cast<size_t>(k - 1)].med) > 0.04 * span ||
                stats[static_cast<size_t>(k)].mad > 3.0 * med_mad + 1e-9)) {
            --k;
        }
        if (k >= 0 && stats[static_cast<size_t>(k)].med > above_thr) {
            res.found_sharp_drop = true;
            // Search a lookback region (up to ~20% of recording or 60 windows) right before the drop
            int lookback = std::max(8, std::min(60, static_cast<int>(stats.size() / 5)));
            int k_lo = std::max(0, k - lookback);
            size_t best_f0_k = static_cast<size_t>(k);
            double best_mad = std::numeric_limits<double>::infinity();
            std::vector<double> stable_f0_meds;
            for (int j = k; j >= k_lo; --j) {
                const auto& ws = stats[static_cast<size_t>(j)];
                if (ws.med <= above_thr) continue;
                if (ws.mad <= stable_thr) {
                    stable_f0_meds.push_back(ws.med);
                }
                if (ws.mad < best_mad) {
                    best_mad = ws.mad;
                    best_f0_k = static_cast<size_t>(j);
                }
            }
            if (!stable_f0_meds.empty()) {
                // Take median of the stable plateau right before the drop (closest 10 stable windows)
                if (stable_f0_meds.size() > 10) stable_f0_meds.resize(10);
                res.f0 = nan_median(stable_f0_meds);
            } else {
                res.f0 = stats[best_f0_k].med;
            }
            if (stats[best_f0_k].mid_idx < time_min.size()) {
                res.f0_time_min = time_min[stats[best_f0_k].mid_idx];
            }
            found_f0 = std::isfinite(res.f0) && res.f0 > res.offset + 1e-3;
        }
    }

    // Fallback when no drop occurs after active signal (e.g. offset is at start or no laser-off segment)
    if (!found_f0) {
        size_t best_f0_k = stats.size() - 1;
        double best_mad = std::numeric_limits<double>::infinity();
        size_t tail_start = stats.size() > 20 ? (stats.size() * 3 / 4) : 0;
        std::vector<double> tail_meds;
        for (size_t k = tail_start; k < stats.size(); ++k) {
            if (stats[k].med > above_thr) {
                if (stats[k].mad <= stable_thr) tail_meds.push_back(stats[k].med);
                if (stats[k].mad < best_mad) { best_mad = stats[k].mad; best_f0_k = k; }
            }
        }
        if (!tail_meds.empty()) res.f0 = nan_median(tail_meds);
        else {
            double p50 = nan_median(y);
            res.f0 = std::isfinite(p50) ? p50 : (res.offset + 10.0);
        }
        if (stats[best_f0_k].mid_idx < time_min.size()) {
            res.f0_time_min = time_min[stats[best_f0_k].mid_idx];
        }
    }

    if (!(std::isfinite(res.f0) && res.f0 > res.offset + 1e-3)) {
        double p50 = nan_median(y);
        res.f0 = (std::isfinite(p50) && p50 > res.offset + 1e-3) ? p50 : (res.offset + 1.0);
    }
    return res;
}

double find_lowest_stable_fluorescence(const std::vector<double>& y, double sample_rate_hz) {
    return auto_estimate_offset_and_f0({}, y, sample_rate_hz).offset;
}

nlohmann::json BleachingFitResult::to_json() const {
    nlohmann::json j;
    j["wavelength"] = wavelength;
    j["model"] = model;
    j["baseline_mode"] = baseline_mode;
    j["offset"] = json_num(offset);
    j["entered_baseline"] = json_num(entered_baseline);
    j["effective_baseline"] = json_num(effective_baseline);
    j["correction_constant"] = json_num(effective_baseline);
    j["correction_scale"] = json_num(effective_baseline);
    j["converged"] = converged;
    j["fit_reused_from_cache"] = reused_from_cache;
    j["rmse_selected"] = json_num(rmse_selected);
    j["bic_selected"] = json_num(bic_selected);
    j["aicc_selected"] = json_num(aicc_selected);
    j["selected_samples"] = selected_samples;
    if (std::isfinite(constant)) j["constant"] = constant;
    if (std::isfinite(slope)) j["slope"] = slope;
    if (std::isfinite(amp1)) j["amplitude_1"] = amp1;
    if (std::isfinite(tau1)) j["tau_1_s"] = tau1;
    if (std::isfinite(amp2)) j["amplitude_2"] = amp2;
    if (std::isfinite(tau2)) j["tau_2_s"] = tau2;
    if (model == "penalized") {
        j["beta"] = pls_beta;
        j["lambda"] = pls_lambda;
        j["smoothing_seconds"] = (pls_smoothing_s > 0.0) ? nlohmann::json(pls_smoothing_s) : nlohmann::json(nullptr);
        j["cutoff_seconds"] = json_num(pls_cutoff_s);
        j["iterations"] = pls_iterations;
        j["fit_points"] = pls_fit_points;
        j["downsampled"] = pls_downsampled;
        j["curve_knots_t"] = knot_t;
        j["curve_knots_z"] = knot_z;
    }
    j["fit_warnings"] = warnings;
    return j;
}

BleachingFitResult BleachingFitResult::from_json(const std::string& wl, const nlohmann::json& jf) {
    BleachingFitResult fr;
    fr.wavelength = wl;
    fr.model = jf.value("model", std::string(""));
    fr.baseline_mode = jf.value("baseline_mode", std::string("fit_constant"));
    fr.offset = jf.value("offset", 0.0);
    fr.entered_baseline = jf.value("entered_baseline", 0.0);
    fr.effective_baseline = jf.value("effective_baseline", fr.entered_baseline - fr.offset);
    fr.converged = jf.value("converged", true);
    if (jf.contains("rmse_selected") && jf["rmse_selected"].is_number()) fr.rmse_selected = jf["rmse_selected"].get<double>();
    if (jf.contains("bic_selected") && jf["bic_selected"].is_number()) fr.bic_selected = jf["bic_selected"].get<double>();
    if (jf.contains("constant") && jf["constant"].is_number()) fr.constant = jf["constant"].get<double>();
    if (jf.contains("slope") && jf["slope"].is_number()) fr.slope = jf["slope"].get<double>();
    if (jf.contains("amplitude_1") && jf["amplitude_1"].is_number()) fr.amp1 = jf["amplitude_1"].get<double>();
    if (jf.contains("tau_1_s") && jf["tau_1_s"].is_number()) fr.tau1 = jf["tau_1_s"].get<double>();
    if (jf.contains("amplitude_2") && jf["amplitude_2"].is_number()) fr.amp2 = jf["amplitude_2"].get<double>();
    if (jf.contains("tau_2_s") && jf["tau_2_s"].is_number()) fr.tau2 = jf["tau_2_s"].get<double>();
    if (jf.contains("beta") && jf["beta"].is_number()) fr.pls_beta = jf["beta"].get<double>();
    if (jf.contains("smoothing_seconds") && jf["smoothing_seconds"].is_number()) fr.pls_smoothing_s = jf["smoothing_seconds"].get<double>();
    if (jf.contains("curve_knots_t") && jf["curve_knots_t"].is_array() &&
        jf.contains("curve_knots_z") && jf["curve_knots_z"].is_array()) {
        fr.knot_t = jf["curve_knots_t"].get<std::vector<double>>();
        fr.knot_z = jf["curve_knots_z"].get<std::vector<double>>();
    }
    return fr;
}

nlohmann::json ReferencePolarityReport::to_json() const {
    nlohmann::json j;
    j["verdict"] = verdict; j["summary"] = summary;
    j["r_all"] = json_num(r_all); j["r_quiet"] = json_num(r_quiet);
    j["slope_all"] = json_num(slope_all); j["slope_quiet"] = json_num(slope_quiet);
    j["level_matched"] = json_num(level_matched);
    j["ratio_mean"] = json_num(ratio_mean); j["ratio_sd"] = json_num(ratio_sd); j["ratio_cv"] = json_num(ratio_cv);
    j["signal_size_cv"] = json_num(signal_size_cv); j["reference_size_cv"] = json_num(reference_size_cv);
    j["amplitude_correlation"] = json_num(amplitude_correlation); j["in_phase_fraction"] = json_num(in_phase_fraction);
    nlohmann::json evs = nlohmann::json::array();
    for (const auto& e : events) {
        evs.push_back({{"marker_time_min", e.marker_time_min}, {"marker_name", e.marker_name},
                       {"primary_peak_pct", json_num(e.primary_peak_pct)}, {"reference_peak_pct", json_num(e.reference_peak_pct)},
                       {"in_phase", e.in_phase}, {"ratio", json_num(e.ratio)}});
    }
    j["events"] = evs;
    return j;
}

nlohmann::json ReferenceLeakInfo::to_json() const {
    return {{"available", available}, {"removed_fraction", json_num(removed_fraction)},
            {"kept_fraction", json_num(kept_fraction)}, {"weight_used", json_num(weight_used)}, {"warning", warning}};
}

std::string RwdFitCache::make_key(const std::string& fingerprint, const RwdProcessingConfig& cfg, const std::string& wl) const {
    std::ostringstream os;
    os << std::setprecision(12)
       << fingerprint << "|" << cfg.source_channel << "|" << wl
       << "|" << (cfg.fit_models.count(wl) ? cfg.fit_models.at(wl) : "double_exponential")
       << "|" << (cfg.baseline_modes.count(wl) ? cfg.baseline_modes.at(wl) : "fit_constant")
       << "|" << (cfg.offsets.count(wl) ? cfg.offsets.at(wl) : 0.0)
       << "|" << (cfg.fitting_baselines.count(wl) ? cfg.fitting_baselines.at(wl) : 0.0)
       << "|" << cfg.range_start_min << ":" << cfg.range_end_min
       << "|" << (cfg.fit_betas.count(wl) ? cfg.fit_betas.at(wl) : 8.0)
       << "|" << (cfg.fit_smoothing_s.count(wl) ? cfg.fit_smoothing_s.at(wl) : -1.0) << "|R:";
    if (cfg.fit_regions_min.count(wl)) for (const auto& [a, b] : cfg.fit_regions_min.at(wl)) os << a << "," << b << ";";
    os << "|E:" << (cfg.exclude_marker_windows ? "1:" : "0:");
    if (cfg.exclude_marker_windows) for (const auto& [a, b] : cfg.exclusion_windows_min) os << a << "," << b << ";";
    return os.str();
}

std::optional<BleachingFitResult> RwdFitCache::get(const std::string& key) const {
    std::lock_guard<std::mutex> lk(mu_);
    auto it = store_.find(key);
    return it == store_.end() ? std::nullopt : std::optional<BleachingFitResult>(it->second);
}

void RwdFitCache::put(const std::string& key, const BleachingFitResult& result) {
    std::lock_guard<std::mutex> lk(mu_);
    // Cap fit cache size to prevent unbounded memory/session-file bloat across repeated runs
    if (store_.size() >= 12 && !store_.count(key)) {
        store_.erase(store_.begin());
    }
    store_[key] = result;
}

void RwdFitCache::clear() { std::lock_guard<std::mutex> lk(mu_); store_.clear(); }

std::map<std::string, BleachingFitResult> RwdFitCache::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return store_;
}

// ============================================================================
// Raw Loaders: RWD CSV & Direct In-Memory Inper SQLite
// ============================================================================

RwdRecording load_rwd_recording(const std::filesystem::path& folder) {
    auto fluo_path = folder / "Fluorescence.csv";
    if (!std::filesystem::exists(fluo_path)) throw std::runtime_error("Fluorescence.csv not found in: " + folder.string());

    RwdRecording rec;
    rec.folder = folder;
    rec.source_file = fluo_path;
    rec.source_type = "RWD CSV";
    rec.source_fingerprint = compute_file_fingerprint(fluo_path);

    CsvTable tbl = read_csv_table(fluo_path, 1, ',');
    rec.metadata_line = tbl.skipped_meta_line;

    auto ts_col = find_column_alias(tbl.headers, {"TimeStamp", "Timestamp", "Time_ms"});
    if (!ts_col.has_value()) throw std::runtime_error("Fluorescence.csv is missing TimeStamp column.");

    std::regex ch_re("^(CH\\d+)-(410|470|560)$");
    std::map<std::string, size_t> col_idx_map;
    std::map<std::string, std::set<std::string>> ch_wl_sets;
    for (size_t i = 0; i < tbl.headers.size(); ++i) {
        std::smatch m;
        if (std::regex_match(tbl.headers[i], m, ch_re)) {
            col_idx_map[tbl.headers[i]] = i;
            ch_wl_sets[m[1].str()].insert(m[2].str());
        }
    }
    if (col_idx_map.empty()) throw std::runtime_error("No CH<n>-410 / CH<n>-470 / CH<n>-560 columns found.");

    for (const auto& [ch, wls] : ch_wl_sets) {
        rec.channel_names.push_back(ch);
        std::vector<std::string> ordered;
        for (const auto& wl : kSupportedWavelengths) if (wls.count(wl)) ordered.push_back(wl);
        rec.channel_wavelengths[ch] = std::move(ordered);
    }
    std::sort(rec.channel_names.begin(), rec.channel_names.end(), [](const std::string& a, const std::string& b) {
        return std::stoi(a.substr(2)) < std::stoi(b.substr(2));
    });

    std::vector<double> raw_ts;
    std::map<std::string, std::vector<double>> raw_cols;
    raw_ts.reserve(tbl.rows.size());
    for (const auto& [cname, _] : col_idx_map) raw_cols[cname].reserve(tbl.rows.size());
    for (const auto& row : tbl.rows) {
        if (*ts_col >= row.size()) continue;
        auto tv = parse_finite_double(row[*ts_col]);
        if (!tv.has_value()) continue;
        raw_ts.push_back(*tv);
        for (const auto& [cname, ci] : col_idx_map) raw_cols[cname].push_back((ci < row.size()) ? parse_double_or_nan(row[ci]) : kNaN);
    }
    if (raw_ts.size() < 20) throw std::runtime_error("Fluorescence.csv has fewer than 20 valid samples.");

    std::vector<size_t> perm(raw_ts.size());
    std::iota(perm.begin(), perm.end(), 0);
    std::stable_sort(perm.begin(), perm.end(), [&](size_t a, size_t b) { return raw_ts[a] < raw_ts[b]; });

    const size_t n = perm.size();
    rec.time_ms.resize(n); rec.time_s.resize(n); rec.time_min.resize(n);
    for (size_t i = 0; i < n; ++i) {
        double ms = raw_ts[perm[i]];
        rec.time_ms[i] = ms; rec.time_s[i] = ms / 1000.0; rec.time_min[i] = ms / 60000.0;
    }
    rec.sample_rate_hz = infer_fs_hz(rec.time_s);

    for (const auto& [cname, vec] : raw_cols) {
        std::vector<double> sorted_col(n);
        for (size_t i = 0; i < n; ++i) sorted_col[i] = vec[perm[i]];
        auto [bridged, info] = fill_short_gaps(sorted_col, 3, true);
        rec.columns[cname] = std::move(bridged);
        rec.gap_fills[cname] = info;
        if (info.filled > 0) rec.warnings.push_back(std::to_string(info.filled) + " missing cell(s) in " + cname + " bridged.");
        if (info.left > 0) rec.warnings.push_back(std::to_string(info.left) + " cell(s) in " + cname + " left as gap (>3 missing).");
    }

    auto ev_path = folder / "Events.csv";
    if (std::filesystem::exists(ev_path) && std::filesystem::file_size(ev_path) > 0) {
        try {
            CsvTable etbl = read_csv_table(ev_path, 0, ',');
            auto ets = find_column_alias(etbl.headers, {"TimeStamp", "Timestamp"});
            auto ename = find_column_alias(etbl.headers, {"Name", "Event", "Marker"});
            auto estate = find_column_alias(etbl.headers, {"State"});
            auto edur = find_column_alias(etbl.headers, {"Duration", "Duration_s", "Duration(s)"});
            if (ets.has_value()) {
                std::vector<RwdMarker> all_rows, state1_rows;
                for (size_t i = 0; i < etbl.rows.size(); ++i) {
                    const auto& row = etbl.rows[i];
                    if (*ets >= row.size()) continue;
                    auto tv = parse_finite_double(row[*ets]);
                    if (!tv.has_value()) continue;
                    std::string nm = (ename.has_value() && *ename < row.size() && !row[*ename].empty()) ? row[*ename] : "Marker";
                    double dur = (edur.has_value() && *edur < row.size()) ? parse_finite_double(row[*edur]).value_or(0.0) : 0.0;
                    char id_buf[128]; std::snprintf(id_buf, sizeof(id_buf), "orig_%zu_%.3f", i, *tv);
                    RwdMarker m{std::string(id_buf) + "_" + nm, *tv / 60000.0, std::max(0.0, dur), nm, "original"};
                    all_rows.push_back(m);
                    if (estate.has_value() && *estate < row.size()) {
                        auto sv = parse_finite_double(row[*estate]);
                        if (sv.has_value() && std::abs(*sv - 1.0) < 1e-9) state1_rows.push_back(m);
                    }
                }
                rec.original_markers = state1_rows.empty() ? std::move(all_rows) : std::move(state1_rows);
                std::stable_sort(rec.original_markers.begin(), rec.original_markers.end(),
                                 [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
            }
        } catch (const std::exception& e) {
            rec.warnings.push_back(std::string("Could not parse Events.csv: ") + e.what());
        }
    }
    return rec;
}

RwdRecording load_inper_as_recording(
    const std::filesystem::path& folder_or_db,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    auto db_path = std::filesystem::is_directory(folder_or_db) ? (folder_or_db / "data.db") : folder_or_db;
    if (!std::filesystem::exists(db_path)) throw std::runtime_error("data.db not found at: " + db_path.string());

    if (log_cb) log_cb("Reading Inper SQLite database directly into memory...");
    InperRecording inper = load_inper_recording(db_path, log_cb, cancel);
    double fps = compute_measured_fps(inper);

    RwdRecording rec;
    rec.folder = db_path.parent_path();
    rec.source_file = db_path;
    rec.source_type = inper.is_legacy ? "Inper SQLite (Legacy)" : "Inper SQLite";
    rec.metadata_line = build_inper_meta_line(inper, fps);
    rec.source_fingerprint = compute_file_fingerprint(db_path);
    rec.warnings = inper.warnings;

    // Group frames by wavelength and perform exact nearest-frame alignment in memory!
    std::map<int, std::vector<const InperFrame*>> by_wl;
    for (const auto& f : inper.frames) by_wl[f.wavelength].push_back(&f);
    const auto& primary_seq = by_wl[inper.primary_wavelength];
    if (primary_seq.size() < 20) throw std::runtime_error("Inper data.db has fewer than 20 aligned frames.");

    double per_light_hz = fps / static_cast<double>(std::max<size_t>(1, inper.wavelengths.size()));
    const int64_t pair_win = static_cast<int64_t>(std::llround((1e9 / std::max(1.0, per_light_hz)) * 0.55));
    const size_t n = primary_seq.size();

    rec.time_ms.resize(n); rec.time_s.resize(n); rec.time_min.resize(n);
    std::map<std::string, std::vector<double>> raw_cols;
    for (int c = 1; c <= inper.n_channels; ++c) {
        std::string ch = "CH" + std::to_string(c);
        rec.channel_names.push_back(ch);
        std::vector<std::string> wls;
        for (int wl : inper.wavelengths) {
            std::string ws = std::to_string(wl);
            if (ws == "410" || ws == "470" || ws == "560") {
                wls.push_back(ws);
                raw_cols[ch + "-" + ws].assign(n, kNaN);
            }
        }
        rec.channel_wavelengths[ch] = std::move(wls);
    }

    std::map<int, size_t> cursor;
    for (int wl : inper.wavelengths) cursor[wl] = 0;

    for (size_t i = 0; i < n; ++i) {
        const InperFrame* pf = primary_seq[i];
        double ms = static_cast<double>(pf->t_ns - inper.row_t0_ns) / 1e6;
        rec.time_ms[i] = ms; rec.time_s[i] = ms / 1000.0; rec.time_min[i] = ms / 60000.0;

        for (int wl : inper.wavelengths) {
            const InperFrame* mf = nullptr;
            if (wl == inper.primary_wavelength) mf = pf;
            else {
                const auto& seq = by_wl[wl]; size_t& j = cursor[wl];
                while (j < seq.size() && seq[j]->t_ns < pf->t_ns - pair_win) ++j;
                while (j + 1 < seq.size() && std::llabs(seq[j + 1]->t_ns - pf->t_ns) <= std::llabs(seq[j]->t_ns - pf->t_ns)) ++j;
                if (j < seq.size() && std::llabs(seq[j]->t_ns - pf->t_ns) <= pair_win) mf = seq[j++];
            }
            if (!mf) continue;
            std::string ws = std::to_string(wl);
            for (int c = 0; c < inper.n_channels; ++c) {
                if (static_cast<size_t>(c) < mf->values.size()) {
                    auto it = raw_cols.find("CH" + std::to_string(c + 1) + "-" + ws);
                    if (it != raw_cols.end()) it->second[i] = mf->values[static_cast<size_t>(c)];
                }
            }
        }
    }
    rec.sample_rate_hz = infer_fs_hz(rec.time_s);

    // Bridge short gaps <= 3 samples per column
    for (auto& [cname, vec] : raw_cols) {
        auto [bridged, info] = fill_short_gaps(vec, 3, true);
        rec.columns[cname] = std::move(bridged);
        rec.gap_fills[cname] = info;
    }

    // Convert markers (including TTL pulse duration_s!)
    for (size_t i = 0; i < inper.markers.size(); ++i) {
        const auto& m = inper.markers[i];
        double ms = static_cast<double>(m.t_ns - inper.row_t0_ns) / 1e6;
        char id_buf[128]; std::snprintf(id_buf, sizeof(id_buf), "orig_%zu_%.3f", i, ms);
        rec.original_markers.push_back({std::string(id_buf) + "_" + m.name, ms / 60000.0, m.duration_s, m.name, "original"});
    }
    std::stable_sort(rec.original_markers.begin(), rec.original_markers.end(),
                     [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
    return rec;
}

// ============================================================================
// Non-Destructive Atomic Binary Session Cache (AAFiberPhotometry_session.aafpa)
// Format:
//   [8 bytes magic "AAFPA001"]
//   [uint64 header_json_len][header_json_bytes]
//   [uint64 n_samples][double time_ms[n_samples]]
//   [uint32 n_columns] -> repeated: [uint32 name_len][name][double col[n_samples]]
//   [uint32 n_fit_curves] -> repeated: [uint32 wl_len][wl][uint64 len][double curve[len]]
// ============================================================================

void save_session_binary(const std::filesystem::path& session_file, const SessionState& state) {
    nlohmann::json hdr;
    hdr["version"] = 1;
    hdr["saved_at"] = current_timestamp_str();
    hdr["source_type"] = state.recording.source_type;
    hdr["source_file"] = state.recording.source_file.filename().string();
    hdr["source_fingerprint"] = state.recording.source_fingerprint;
    hdr["metadata_line"] = state.recording.metadata_line;
    hdr["sample_rate_hz"] = state.recording.sample_rate_hz;
    hdr["channel_names"] = state.recording.channel_names;
    hdr["channel_wavelengths"] = state.recording.channel_wavelengths;
    hdr["warnings"] = state.recording.warnings;

    nlohmann::json jgaps = nlohmann::json::object();
    for (const auto& [col, g] : state.recording.gap_fills) {
        jgaps[col] = {{"filled", g.filled}, {"filled_runs", g.filled_runs}, {"left", g.left},
                      {"longest_filled_run", g.longest_filled_run}, {"longest_left_run", g.longest_left_run}};
    }
    hdr["gap_fills"] = jgaps;

    auto markers_to_j = [](const std::vector<RwdMarker>& ms) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& m : ms) {
            arr.push_back({{"id", m.id}, {"time_min", m.time_min}, {"duration_s", m.duration_s}, {"name", m.name}, {"source", m.source}});
        }
        return arr;
    };
    hdr["original_markers"] = markers_to_j(state.recording.original_markers);
    hdr["working_markers"] = markers_to_j(state.working_markers);

    nlohmann::json j_art = nlohmann::json::array();
    for (const auto& a : state.qc_config.artifact_removals) {
        j_art.push_back({{"start_min", a.start_min}, {"end_min", a.end_min}, {"note", a.note}});
    }
    nlohmann::json j_jmp = nlohmann::json::array();
    for (const auto& j : state.qc_config.jump_corrections) {
        j_jmp.push_back({
            {"channel", j.channel},
            {"wavelength", j.wavelength},
            {"baseline_start_min", j.baseline_start_min},
            {"baseline_end_min", j.baseline_end_min},
            {"jump_start_min", j.jump_start_min},
            {"jump_end_min", j.jump_end_min},
            {"apply_to_end", j.apply_to_end},
            {"note", j.note}
        });
    }
    hdr["data_qc"] = {{"artifact_removals", j_art}, {"jump_corrections", j_jmp}};

    hdr["has_saved_config"] = state.has_saved_config;
    hdr["processing_config"] = processing_config_to_json(state.processing_config);
    hdr["norm_config"] = {
        {"baseline_start_min", state.norm_config.baseline_start_min},
        {"baseline_end_min", state.norm_config.baseline_end_min},
        {"zero_time_min", state.norm_config.zero_time_min.has_value() ? json_num(*state.norm_config.zero_time_min) : nlohmann::json(nullptr)},
        {"display_smooth_s", state.norm_config.display_smooth_s},
        {"downsample_enabled", state.norm_config.downsample_enabled},
        {"downsample_mode", state.norm_config.downsample_mode},
        {"downsample_value", state.norm_config.downsample_value}
    };
    hdr["event_settings"] = {
        {"pre_s", state.event_pre_s}, {"post_s", state.event_post_s}, {"base_s", state.event_base_s},
        {"trace_baseline", state.event_trace_baseline},
        {"pooled_sd", state.event_pooled_sd}, {"z_mode", state.event_z_mode},
        {"smooth_s", state.event_smooth_s},
        {"downsample_enabled", state.event_downsample_enabled},
        {"downsample_mode", state.event_downsample_mode},
        {"downsample_value", state.event_downsample_value},
        {"has_result", state.event_has_result},
        {"signal_keys", state.event_signal_keys},
        {"marker_names", state.event_marker_names},
        {"heatmap_cmap", state.event_heatmap_cmap}, {"heatmap_auto", state.event_heatmap_auto},
        {"heatmap_vmin", state.event_heatmap_vmin}, {"heatmap_vmax", state.event_heatmap_vmax}
    };

    nlohmann::json jfits = nlohmann::json::object();
    for (const auto& [wl, fr] : state.saved_fits) jfits[wl] = fr.to_json();
    hdr["saved_fits"] = jfits;

    std::string hdr_str = hdr.dump();
    const size_t n = state.recording.time_ms.size();

    // Stream directly to temporary file (atomic rename) instead of allocating a huge contiguous RAM buffer!
    if (!session_file.parent_path().empty()) std::filesystem::create_directories(session_file.parent_path());
    auto tmp = session_file;
    tmp += ".tmp_aafpa";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Cannot open session cache file for writing: " + tmp.string());
        auto write_raw = [&](const void* p, size_t sz) {
            if (sz > 0) out.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(sz));
        };

        write_raw("AAFPA001", 8);
        uint64_t hlen = hdr_str.size(); write_raw(&hlen, sizeof(hlen));
        write_raw(hdr_str.data(), hdr_str.size());

        uint64_t ns = n; write_raw(&ns, sizeof(ns));
        if (n > 0) write_raw(state.recording.time_ms.data(), n * sizeof(double));

        uint32_t ncols = static_cast<uint32_t>(state.recording.columns.size());
        write_raw(&ncols, sizeof(ncols));
        std::vector<double> pad_buf;
        for (const auto& [cname, vec] : state.recording.columns) {
            uint32_t clen = static_cast<uint32_t>(cname.size());
            write_raw(&clen, sizeof(clen));
            write_raw(cname.data(), clen);
            if (vec.size() == n) write_raw(vec.data(), n * sizeof(double));
            else {
                if (pad_buf.size() != n) pad_buf.assign(n, kNaN);
                write_raw(pad_buf.data(), n * sizeof(double));
            }
        }

        uint32_t nfits = static_cast<uint32_t>(state.saved_fits.size());
        write_raw(&nfits, sizeof(nfits));
        for (const auto& [wl, fr] : state.saved_fits) {
            uint32_t wlen = static_cast<uint32_t>(wl.size());
            write_raw(&wlen, sizeof(wlen));
            write_raw(wl.data(), wlen);
            uint64_t flen = fr.fitted_curve.size();
            write_raw(&flen, sizeof(flen));
            if (flen > 0) write_raw(fr.fitted_curve.data(), flen * sizeof(double));
        }

        if (!out.good()) throw std::runtime_error("Failed writing session cache file: " + tmp.string());
    }
    std::error_code ec;
    std::filesystem::rename(tmp, session_file, ec);
    if (ec) {
        std::filesystem::remove(session_file, ec);
        ec.clear();
        std::filesystem::rename(tmp, session_file, ec);
        if (ec) {
            std::filesystem::remove(tmp, ec);
            throw std::runtime_error("Failed finalizing session cache file: " + session_file.string());
        }
    }
}

std::optional<SessionState> load_session_binary(const std::filesystem::path& session_file, const std::string& expected_fingerprint) {
    if (!std::filesystem::exists(session_file)) return std::nullopt;
    std::ifstream in(session_file, std::ios::binary);
    if (!in) return std::nullopt;

    char magic[8] = {};
    in.read(magic, 8);
    if (!in || std::memcmp(magic, "AAFPA001", 8) != 0) return std::nullopt;

    uint64_t hlen = 0;
    in.read(reinterpret_cast<char*>(&hlen), sizeof(hlen));
    if (!in || hlen == 0 || hlen > 64 * 1024 * 1024) return std::nullopt;
    std::string hstr(static_cast<size_t>(hlen), '\0');
    in.read(hstr.data(), static_cast<std::streamsize>(hlen));
    if (!in) return std::nullopt;

    nlohmann::json hdr;
    try { hdr = nlohmann::json::parse(hstr); } catch (...) { return std::nullopt; }

    std::string saved_fp = hdr.value("source_fingerprint", std::string{});
    if (!expected_fingerprint.empty() && !saved_fp.empty() && saved_fp != expected_fingerprint) {
        return std::nullopt; // Source recording changed; caller should re-read raw source!
    }

    SessionState st;
    st.loaded_from_binary_cache = true;
    // Resolve original recording folder (session normally lives inside <rec_folder>/<name>-Analysis/)
    auto sess_dir = session_file.parent_path();
    std::string sname = sess_dir.filename().string();
    auto parent_dir = sess_dir.parent_path();
    if (!parent_dir.empty() && sname == parent_dir.filename().string() + "-Analysis") {
        st.recording.folder = parent_dir;
    } else {
        st.recording.folder = sess_dir;
    }
    st.recording.source_file = st.recording.folder / hdr.value("source_file", std::string{});
    st.recording.source_type = hdr.value("source_type", std::string("RWD CSV"));
    st.recording.source_fingerprint = saved_fp;
    st.recording.metadata_line = hdr.value("metadata_line", std::string{});
    st.recording.sample_rate_hz = hdr.value("sample_rate_hz", 10.0);
    if (hdr.contains("channel_names")) st.recording.channel_names = hdr["channel_names"].get<std::vector<std::string>>();
    if (hdr.contains("channel_wavelengths")) st.recording.channel_wavelengths = hdr["channel_wavelengths"].get<std::map<std::string, std::vector<std::string>>>();
    if (hdr.contains("warnings")) st.recording.warnings = hdr["warnings"].get<std::vector<std::string>>();

    auto j_to_markers = [](const nlohmann::json& arr) {
        std::vector<RwdMarker> out;
        if (!arr.is_array()) return out;
        for (const auto& jm : arr) {
            out.push_back({jm.value("id", std::string{}), jm.value("time_min", 0.0), jm.value("duration_s", 0.0),
                           jm.value("name", std::string("Marker")), jm.value("source", std::string("original"))});
        }
        return out;
    };
    st.recording.original_markers = j_to_markers(hdr["original_markers"]);
    st.working_markers = j_to_markers(hdr["working_markers"]);

    uint64_t ns = 0;
    in.read(reinterpret_cast<char*>(&ns), sizeof(ns));
    if (!in || ns > 50'000'000ULL) return std::nullopt;
    const size_t n = static_cast<size_t>(ns);
    st.recording.time_ms.resize(n);
    st.recording.time_s.resize(n);
    st.recording.time_min.resize(n);
    if (n > 0) {
        in.read(reinterpret_cast<char*>(st.recording.time_ms.data()), static_cast<std::streamsize>(n * sizeof(double)));
        if (!in) return std::nullopt;
        for (size_t i = 0; i < n; ++i) {
            st.recording.time_s[i] = st.recording.time_ms[i] / 1000.0;
            st.recording.time_min[i] = st.recording.time_ms[i] / 60000.0;
        }
    }

    uint32_t ncols = 0;
    in.read(reinterpret_cast<char*>(&ncols), sizeof(ncols));
    if (!in || ncols > 256) return std::nullopt;
    for (uint32_t c = 0; c < ncols; ++c) {
        uint32_t clen = 0;
        in.read(reinterpret_cast<char*>(&clen), sizeof(clen));
        if (!in || clen > 256) return std::nullopt;
        std::string cname(clen, '\0');
        in.read(cname.data(), static_cast<std::streamsize>(clen));
        std::vector<double> vec(n);
        if (n > 0) in.read(reinterpret_cast<char*>(vec.data()), static_cast<std::streamsize>(n * sizeof(double)));
        if (!in) return std::nullopt;
        st.recording.columns[cname] = std::move(vec);
    }

    st.has_saved_config = hdr.value("has_saved_config", false);
    if (hdr.contains("data_qc") && hdr["data_qc"].is_object()) {
        const auto& dq = hdr["data_qc"];
        if (dq.contains("artifact_removals") && dq["artifact_removals"].is_array()) {
            for (const auto& ja : dq["artifact_removals"]) {
                ArtifactRemoveInterval a;
                a.start_min = ja.value("start_min", 0.0);
                a.end_min = ja.value("end_min", 0.0);
                a.note = ja.value("note", std::string{});
                if (std::isfinite(a.start_min) && std::isfinite(a.end_min) && a.end_min > a.start_min) {
                    st.qc_config.artifact_removals.push_back(std::move(a));
                }
            }
        }
        if (dq.contains("jump_corrections") && dq["jump_corrections"].is_array()) {
            for (const auto& jj : dq["jump_corrections"]) {
                SignalJumpCorrection jc;
                jc.channel = jj.value("channel", std::string("All"));
                jc.wavelength = jj.value("wavelength", std::string("All"));
                jc.baseline_start_min = jj.value("baseline_start_min", 0.0);
                jc.baseline_end_min = jj.value("baseline_end_min", 0.0);
                jc.jump_start_min = jj.value("jump_start_min", 0.0);
                jc.jump_end_min = jj.value("jump_end_min", 0.0);
                jc.apply_to_end = jj.value("apply_to_end", false);
                jc.note = jj.value("note", std::string{});
                st.qc_config.jump_corrections.push_back(std::move(jc));
            }
        }
    }
    if (hdr.contains("processing_config") && hdr["processing_config"].is_object()) {
        st.processing_config = processing_config_from_json(hdr["processing_config"], st.recording);
    }
    if (hdr.contains("norm_config") && hdr["norm_config"].is_object()) {
        const auto& nc = hdr["norm_config"];
        st.norm_config.baseline_start_min = nc.value("baseline_start_min", 0.0);
        st.norm_config.baseline_end_min = nc.value("baseline_end_min", 1.0);
        if (nc.contains("zero_time_min") && nc["zero_time_min"].is_number()) st.norm_config.zero_time_min = nc["zero_time_min"].get<double>();
        st.norm_config.display_smooth_s = nc.value("display_smooth_s", 0.0);
        st.norm_config.downsample_enabled = nc.value("downsample_enabled", false);
        st.norm_config.downsample_mode = nc.value("downsample_mode", std::string("points"));
        st.norm_config.downsample_value = nc.value("downsample_value", 1.0);
    }
    if (hdr.contains("event_settings") && hdr["event_settings"].is_object()) {
        const auto& es = hdr["event_settings"];
        st.event_pre_s = es.value("pre_s", 5.0);
        st.event_post_s = es.value("post_s", 30.0);
        st.event_base_s = es.value("base_s", 5.0);
        st.event_trace_baseline = es.value("trace_baseline", false);
        st.event_pooled_sd = es.value("pooled_sd", false);
        st.event_z_mode = es.value("z_mode", std::string("mean_of_trials"));
        st.event_smooth_s = es.value("smooth_s", 0.0);
        st.event_downsample_enabled = es.value("downsample_enabled", false);
        st.event_downsample_mode = es.value("downsample_mode", std::string("points"));
        st.event_downsample_value = es.value("downsample_value", 1.0);
        st.event_has_result = es.value("has_result", false);
        if (es.contains("signal_keys") && es["signal_keys"].is_array()) {
            st.event_signal_keys = es["signal_keys"].get<std::vector<std::string>>();
        }
        if (es.contains("marker_names") && es["marker_names"].is_array()) {
            st.event_marker_names = es["marker_names"].get<std::vector<std::string>>();
        }
        st.event_heatmap_cmap = es.value("heatmap_cmap", std::string("bgy"));
        st.event_heatmap_auto = es.value("heatmap_auto", true);
        st.event_heatmap_vmin = es.value("heatmap_vmin", -5.0);
        st.event_heatmap_vmax = es.value("heatmap_vmax", 5.0);
    }

    if (hdr.contains("saved_fits") && hdr["saved_fits"].is_object()) {
        for (const auto& [wl, jf] : hdr["saved_fits"].items()) {
            st.saved_fits[wl] = BleachingFitResult::from_json(wl, jf);
        }
    }

    uint32_t nfits = 0;
    if (in.read(reinterpret_cast<char*>(&nfits), sizeof(nfits)) && nfits <= 32) {
        for (uint32_t f = 0; f < nfits; ++f) {
            uint32_t wlen = 0; uint64_t flen = 0;
            in.read(reinterpret_cast<char*>(&wlen), sizeof(wlen));
            if (!in || wlen > 64) break;
            std::string wl(wlen, '\0');
            in.read(wl.data(), static_cast<std::streamsize>(wlen));
            in.read(reinterpret_cast<char*>(&flen), sizeof(flen));
            if (!in || flen > 50'000'000ULL) break;
            std::vector<double> curve(static_cast<size_t>(flen));
            if (flen > 0) in.read(reinterpret_cast<char*>(curve.data()), static_cast<std::streamsize>(flen * sizeof(double)));
            if (st.saved_fits.count(wl)) st.saved_fits[wl].fitted_curve = std::move(curve);
        }
    }

    return st;
}

SessionState load_recording_session_auto(
    const std::filesystem::path& folder_or_file,
    bool force_raw_reload,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    auto t_start = std::chrono::steady_clock::now();
    std::filesystem::path folder = std::filesystem::is_directory(folder_or_file) ? folder_or_file : folder_or_file.parent_path();
    std::filesystem::path explicit_file = std::filesystem::is_directory(folder_or_file) ? std::filesystem::path{} : folder_or_file;

    auto fluo_path = folder / "Fluorescence.csv";
    auto db_path = folder / "data.db";
    auto analysis_dir = get_analysis_directory(folder);
    auto session_path = analysis_dir / kSessionBinaryFilename;
    auto legacy_session_path = folder / kSessionBinaryFilename;

    // Determine primary raw source file
    bool prefer_db = (!explicit_file.empty() && explicit_file.extension() == ".db");
    std::filesystem::path raw_src;
    if (prefer_db && std::filesystem::exists(explicit_file)) raw_src = explicit_file;
    else if (std::filesystem::exists(fluo_path)) raw_src = fluo_path;
    else if (std::filesystem::exists(db_path)) raw_src = db_path;

    // 1. Try instant binary session cache in <folder>/<folder_name>-Analysis/ (fallback to legacy location)
    if (!force_raw_reload) {
        std::filesystem::path found_sess;
        if (std::filesystem::exists(session_path)) found_sess = session_path;
        else if (std::filesystem::exists(legacy_session_path)) found_sess = legacy_session_path;
        if (!found_sess.empty()) {
            std::string cur_fp = raw_src.empty() ? "" : compute_file_fingerprint(raw_src);
            if (auto cached = load_session_binary(found_sess, cur_fp)) {
                // If binary cache has no saved analysis yet, check whether any exported analysis_params.json exists!
                if (!cached->has_saved_config) {
                    auto saved_list = discover_saved_analyses(folder);
                    if (!saved_list.empty()) {
                        try {
                            auto loaded_a = load_saved_rwd_analysis(saved_list.front().json_path, cached->recording);
                            apply_saved_analysis_to_session(*cached, loaded_a);
                            if (log_cb) log_cb("Auto-imported saved analysis parameters from " + saved_list.front().folder_name + "/analysis_params.json.");
                        } catch (...) {}
                    }
                }
                auto t_end = std::chrono::steady_clock::now();
                cached->load_elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
                if (log_cb) log_cb("Restored session instantly from " + found_sess.string() +
                                   " (" + std::to_string(static_cast<int>(cached->load_elapsed_ms)) + " ms).");
                return *cached;
            }
        }
    }

    // 2. Otherwise read raw RWD CSV or Inper data.db
    SessionState st;
    if (raw_src.empty()) {
        throw std::runtime_error("No Fluorescence.csv or data.db found in: " + folder.string());
    }
    if (raw_src.extension() == ".db") {
        st.recording = load_inper_as_recording(raw_src, log_cb, cancel);
    } else {
        st.recording = load_rwd_recording(folder);
    }
    st.working_markers = st.recording.original_markers;
    st.loaded_from_binary_cache = false;

    // Initialize sensible default processing config
    st.processing_config.source_channel = st.recording.channel_names.front();
    st.processing_config.range_start_min = st.recording.time_min.front();
    st.processing_config.range_end_min = st.recording.time_min.back();
    st.processing_config.combine_mode = "Regression";
    st.processing_config.bleaching_form = "additive";
    const auto& wls = st.recording.channel_wavelengths.at(st.processing_config.source_channel);
    st.processing_config.analysis_wavelength = (std::find(wls.begin(), wls.end(), "470") != wls.end()) ? "470" : wls.front();
    st.processing_config.reference_wavelength = (std::find(wls.begin(), wls.end(), "410") != wls.end() && st.processing_config.analysis_wavelength != "410") ? "410" : "None";
    for (const auto& wl : wls) {
        const auto& col = st.recording.columns.at(st.processing_config.source_channel + "-" + wl);
        double p02 = nan_percentile(col, 2.0);
        st.processing_config.offsets[wl] = 0.0;
        st.processing_config.fitting_baselines[wl] = std::isfinite(p02) ? std::max(1.0, p02) : 100.0;
        st.processing_config.fit_models[wl] = "double_exponential";
        st.processing_config.baseline_modes[wl] = "fit_constant";
        st.processing_config.fit_betas[wl] = 8.0;
        st.processing_config.fit_smoothing_s[wl] = -1.0;
        st.processing_config.fit_regions_min[wl] = {{st.recording.time_min.front(), st.recording.time_min.back()}};
    }
    st.norm_config.baseline_start_min = st.recording.time_min.front();
    st.norm_config.baseline_end_min = std::min(st.recording.time_min.back(), st.recording.time_min.front() + 1.0);

    // If this folder already contains exported analysis_params.json (e.g. copied from another PC or no .aafpa yet),
    // automatically restore the latest saved analysis parameters!
    if (!force_raw_reload) {
        auto saved_list = discover_saved_analyses(folder);
        if (!saved_list.empty()) {
            try {
                auto loaded_a = load_saved_rwd_analysis(saved_list.front().json_path, st.recording);
                apply_saved_analysis_to_session(st, loaded_a);
                if (log_cb) log_cb("Detected existing analysis in " + saved_list.front().folder_name + " — auto-imported parameters.");
            } catch (...) {}
        }
    }

    // Save binary cache right after first raw load so subsequent opens are instant!
    try { save_session_binary(session_path, st); } catch (...) {}

    auto t_end = std::chrono::steady_clock::now();
    st.load_elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
    return st;
}

// ============================================================================
// Bleaching Suggestion & 5-Model Fitting
// ============================================================================

ModelSuggestion suggest_bleaching_model(const std::vector<double>& x_sec, const std::vector<double>& y_adj, const std::vector<uint8_t>& mask) {
    ModelSuggestion sug;
    std::vector<double> gx, gy;
    const size_t n = std::min(x_sec.size(), y_adj.size());
    for (size_t i = 0; i < n; ++i) {
        if ((mask.empty() || mask[i]) && std::isfinite(x_sec[i]) && std::isfinite(y_adj[i])) {
            gx.push_back(x_sec[i]); gy.push_back(y_adj[i]);
        }
    }
    if (gx.size() < 100) { sug.reason = "Fewer than 100 samples in fitting regions; widen regions first."; return sug; }
    size_t edge = std::max<size_t>(5, gx.size() / 50);
    double head = nan_median(std::vector<double>(gy.begin(), gy.begin() + static_cast<ptrdiff_t>(edge)));
    double tail = nan_median(std::vector<double>(gy.end() - static_cast<ptrdiff_t>(edge), gy.end()));
    if (!(std::isfinite(head) && head > 0.0)) { sug.reason = "Initial fluorescence is non-positive; check offset."; return sug; }
    double fade = (head - tail) / head;
    sug.fade_fraction = fade;
    if (fade < 0.01) { sug.model = "none"; sug.reason = "<1% decay; bleaching correction not needed."; return sug; }
    if (fade < 0.05) { sug.model = "linear"; sug.reason = "Mild 1-5% decay; linear model recommended."; return sug; }
    for (double v : gy) if (v <= 0.0) { sug.model = "penalized"; sug.reason = "Non-positive values present; PLS baseline is safer."; return sug; }

    std::vector<double> ly(gy.size());
    for (size_t i = 0; i < gy.size(); ++i) ly[i] = std::log(gy[i]);
    double mx = nan_mean(gx), my = nan_mean(ly), sxx = 0.0, sxy = 0.0, syy = 0.0;
    for (size_t i = 0; i < gx.size(); ++i) {
        double dx = gx[i] - mx, dy = ly[i] - my;
        sxx += dx * dx; sxy += dx * dy; syy += dy * dy;
    }
    double slope = (sxx > 0.0) ? (sxy / sxx) : 0.0;
    double intercept = my - slope * mx;
    double r2 = (sxx > 0.0 && syy > 0.0) ? ((sxy * sxy) / (sxx * syy)) : 0.0;
    sug.log_r2 = r2;

    std::vector<double> res(gx.size());
    for (size_t i = 0; i < gx.size(); ++i) res[i] = ly[i] - (intercept + slope * gx[i]);
    double rsd = nan_std(res, 1);
    size_t third = gx.size() / 3;
    double m1 = nan_mean(std::vector<double>(res.begin(), res.begin() + static_cast<ptrdiff_t>(third)));
    double m2 = nan_mean(std::vector<double>(res.begin() + static_cast<ptrdiff_t>(third), res.begin() + static_cast<ptrdiff_t>(2 * third)));
    double m3 = nan_mean(std::vector<double>(res.begin() + static_cast<ptrdiff_t>(2 * third), res.end()));
    double bend = (std::isfinite(rsd) && rsd > 1e-12) ? (std::abs(m2 - 0.5 * (m1 + m3)) / rsd) : 0.0;
    double decays = (slope < -1e-12) ? (std::max(gx.back() - gx.front(), 1.0) * (-slope)) : 0.0;
    sug.decays_in_window = decays;

    if (r2 >= 0.995 || bend < 0.5) { sug.model = "single_exponential"; sug.reason = "Log-linear decay; single exponential recommended."; }
    else if (decays < 1.5) { sug.model = "penalized"; sug.reason = "Curved decay with <1.5 time constants; PLS recommended."; }
    else { sug.model = "double_exponential"; sug.reason = "Multi-phase curved decay; double exponential recommended."; }
    return sug;
}

BleachingFitResult fit_bleaching_channel(
    const std::string& wavelength, const std::vector<double>& x_sec, const std::vector<double>& y_adj,
    const std::vector<uint8_t>& fit_mask, const std::string& model, const std::string& baseline_mode,
    double offset, double entered_baseline, double pls_beta, double pls_smoothing_s, const std::atomic<bool>* cancel) {
    const double f0 = entered_baseline - offset;
    if (!(std::isfinite(f0) && f0 > 0.0)) {
        throw std::runtime_error("Fitting baseline for " + wavelength + " (" + std::to_string(entered_baseline) +
                                 ") must exceed offset (" + std::to_string(offset) + ").");
    }
    const size_t total_n = std::min(x_sec.size(), y_adj.size());
    BleachingFitResult out;
    out.wavelength = wavelength; out.model = model; out.baseline_mode = baseline_mode;
    out.offset = offset; out.entered_baseline = entered_baseline; out.effective_baseline = f0;
    out.pls_beta = pls_beta; out.pls_smoothing_s = pls_smoothing_s;

    if (model == "none") {
        out.fitted_curve.assign(total_n, f0);
        for (size_t i = 0; i < total_n; ++i) if (!std::isfinite(y_adj[i])) out.fitted_curve[i] = kNaN;
        out.converged = true; out.constant = f0;
        return out;
    }

    std::vector<size_t> sel_idx;
    for (size_t i = 0; i < total_n; ++i)
        if ((fit_mask.empty() || fit_mask[i]) && std::isfinite(x_sec[i]) && std::isfinite(y_adj[i])) sel_idx.push_back(i);
    out.selected_samples = sel_idx.size();
    if (sel_idx.size() < 20) throw std::runtime_error("At least 20 finite samples required inside fitting regions for " + wavelength + ".");

    double x0_shift = 0.0;
    for (double xv : x_sec) if (std::isfinite(xv)) { x0_shift = xv; break; }
    std::vector<double> x_shifted(total_n, kNaN);
    for (size_t i = 0; i < total_n; ++i) if (std::isfinite(x_sec[i])) x_shifted[i] = x_sec[i] - x0_shift;

    if (model == "penalized") {
        PlsOptions po; po.beta = pls_beta; po.smoothing_seconds = pls_smoothing_s; po.cancel = cancel;
        PlsResult pr = fit_whittaker_pls(x_shifted, y_adj, fit_mask, po);
        if (pr.cancelled) throw std::runtime_error("Fitting cancelled.");
        out.fitted_curve = std::move(pr.curve); out.knot_t = std::move(pr.knot_t); out.knot_z = std::move(pr.knot_z);
        out.pls_beta = pr.beta; out.pls_lambda = pr.lambda; out.pls_cutoff_s = pr.cutoff_seconds;
        out.pls_iterations = pr.iterations; out.pls_fit_points = pr.fit_points; out.pls_downsampled = pr.downsampled;
        out.converged = pr.converged; out.warnings = std::move(pr.warnings);
        score_fit(y_adj, out.fitted_curve, sel_idx, 2, out, true);
        return out;
    }

    auto sub4k = uniform_sample_indices(sel_idx.size(), 4000);
    std::vector<double> xf(sub4k.size()), yf(sub4k.size());
    for (size_t i = 0; i < sub4k.size(); ++i) { xf[i] = x_shifted[sel_idx[sub4k[i]]]; yf[i] = y_adj[sel_idx[sub4k[i]]]; }
    std::vector<double> dyf;
    for (size_t i = 1; i < yf.size(); ++i) dyf.push_back(yf[i] - yf[i - 1]);
    double spread = std::max(nan_percentile(yf, 99.0) - nan_percentile(yf, 1.0), 1e-6);
    double noise = std::max(nan_mad(dyf, 1.4826), 1e-4 * spread);
    if (!(std::isfinite(noise) && noise > 0.0)) noise = 1.0;

    // Cap parametric LM polish to 12,000 uniformly sampled points for fast fitting on multi-hour recordings
    // (2-5 smooth parameters are overdetermined by >2000x at 12k samples; fitted_curve is still evaluated on all total_n points!)
    auto sub_polish = uniform_sample_indices(sel_idx.size(), 12000);
    std::vector<double> x_all(sub_polish.size()), y_all(sub_polish.size());
    for (size_t i = 0; i < sub_polish.size(); ++i) { x_all[i] = x_shifted[sel_idx[sub_polish[i]]]; y_all[i] = y_adj[sel_idx[sub_polish[i]]]; }
    double dur = std::max(x_shifted[sel_idx.back()], 1.0);
    size_t edge = std::max<size_t>(5, yf.size() / 50);
    double y_start = nan_median(std::vector<double>(yf.begin(), yf.begin() + static_cast<ptrdiff_t>(edge)));
    double y_end = nan_median(std::vector<double>(yf.end() - static_cast<ptrdiff_t>(edge), yf.end()));
    double amp0 = y_start - f0;
    if (std::isfinite(y_end) && y_end > 0.0 && std::abs(f0 - y_end) / y_end > 0.05) {
        out.warnings.push_back("Entered fitting baseline differs from trace end plateau by >5%.");
    }

    bool fixed = (baseline_mode == "fixed");
    Eigen::VectorXd best_p;
    bool converged = false;
    int param_k = 1;

    if (model == "linear") {
        param_k = fixed ? 1 : 2;
        if (fixed) {
            double sxx = 0.0, sxy = 0.0;
            for (size_t i = 0; i < xf.size(); ++i) { sxx += xf[i] * xf[i]; sxy += xf[i] * (yf[i] - f0); }
            Eigen::VectorXd p0(1), lb(1), ub(1);
            p0 << (sxx > 0.0 ? sxy / sxx : 0.0);
            lb << -std::numeric_limits<double>::infinity(); ub << std::numeric_limits<double>::infinity();
            auto fn = [&](const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J) {
                for (size_t i = 0; i < x_all.size(); ++i) {
                    r(static_cast<int>(i)) = (f0 + p(0) * x_all[i]) - y_all[i];
                    if (J) (*J)(static_cast<int>(i), 0) = x_all[i];
                }
            };
            LMResult lr = soft_l1_lm(fn, p0, lb, ub, static_cast<int>(x_all.size()), {noise, 1e-6, 1e-6, 1e-6, 1000, cancel});
            if (lr.cancelled) throw std::runtime_error("Fitting cancelled.");
            best_p = lr.params; converged = lr.converged; out.constant = f0; out.slope = best_p(0);
        } else {
            double mx = nan_mean(xf), my = nan_mean(yf), sxx = 0.0, sxy = 0.0;
            for (size_t i = 0; i < xf.size(); ++i) { double dx = xf[i] - mx; sxx += dx * dx; sxy += dx * (yf[i] - my); }
            double sl0 = (sxx > 0.0) ? (sxy / sxx) : 0.0;
            Eigen::VectorXd p0(2), lb(2), ub(2);
            p0 << (my - sl0 * mx), sl0;
            lb << -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity();
            ub << std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity();
            auto fn = [&](const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J) {
                for (size_t i = 0; i < x_all.size(); ++i) {
                    r(static_cast<int>(i)) = (p(0) + p(1) * x_all[i]) - y_all[i];
                    if (J) { (*J)(static_cast<int>(i), 0) = 1.0; (*J)(static_cast<int>(i), 1) = x_all[i]; }
                }
            };
            LMResult lr = soft_l1_lm(fn, p0, lb, ub, static_cast<int>(x_all.size()), {noise, 1e-6, 1e-6, 1e-6, 1000, cancel});
            if (lr.cancelled) throw std::runtime_error("Fitting cancelled.");
            best_p = lr.params; converged = lr.converged; out.constant = best_p(0); out.slope = best_p(1);
        }
    } else if (model == "single_exponential" || model == "double_exponential") {
        double amp_b = std::max({3.0 * spread, 5.0 * std::abs(amp0), 1e-5});
        double t_min = std::max(0.2, dur / 1e5), t_max = std::max(10.0, 20.0 * dur);
        double c_b = std::max({std::abs(f0) + 5.0 * spread, 10.0 * spread, 1e-4});
        bool is_d = (model == "double_exponential");
        param_k = is_d ? (fixed ? 4 : 5) : (fixed ? 2 : 3);
        Eigen::VectorXd lb(param_k), ub(param_k);
        if (!is_d) {
            if (fixed) { lb << -amp_b, t_min; ub << amp_b, t_max; }
            else { lb << -c_b, -amp_b, t_min; ub << c_b, amp_b, t_max; }
        } else {
            if (fixed) { lb << -amp_b, t_min, -amp_b, t_min; ub << amp_b, t_max, amp_b, t_max; }
            else { lb << -c_b, -amp_b, t_min, -amp_b, t_min; ub << c_b, amp_b, t_max, amp_b, t_max; }
        }
        std::vector<Eigen::VectorXd> starts;
        if (!is_d) {
            for (double frac : {0.005, 0.02, 0.08, 0.3, 1.0, 3.0}) {
                double t0 = std::clamp(dur * frac, t_min * 1.01, t_max * 0.99);
                Eigen::VectorXd s(param_k);
                if (fixed) s << amp0, t0; else s << f0, amp0, t0;
                starts.push_back(s);
            }
        } else {
            for (const auto& [f1, f2] : std::vector<std::pair<double,double>>{{0.005,0.08},{0.005,0.3},{0.02,0.3},{0.02,1.0},{0.08,1.0},{0.08,3.0},{0.3,3.0}}) {
                double t1 = std::clamp(dur * f1, t_min * 1.01, t_max * 0.99);
                double t2 = std::clamp(dur * f2, t_min * 1.01, t_max * 0.99);
                for (double sp : {0.35, 0.7}) {
                    Eigen::VectorXd s(param_k);
                    if (fixed) s << amp0 * sp, t1, amp0 * (1.0 - sp), t2;
                    else s << f0, amp0 * sp, t1, amp0 * (1.0 - sp), t2;
                    starts.push_back(s);
                }
            }
        }
        auto make_fn = [&](const std::vector<double>& vx, const std::vector<double>& vy) -> ResidualJacobianFn {
            return [&, is_d, fixed, f0](const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J) {
                for (size_t i = 0; i < vx.size(); ++i) {
                    double xi = vx[i];
                    if (!is_d) {
                        double C = fixed ? f0 : p(0), A = fixed ? p(0) : p(1), tau = fixed ? p(1) : p(2);
                        double it = 1.0 / tau, e = std::exp(-xi * it);
                        r(static_cast<int>(i)) = (C + A * e) - vy[i];
                        if (J) {
                            int col = 0;
                            if (!fixed) (*J)(static_cast<int>(i), col++) = 1.0;
                            (*J)(static_cast<int>(i), col++) = e;
                            (*J)(static_cast<int>(i), col++) = A * e * xi * it * it;
                        }
                    } else {
                        double C = fixed ? f0 : p(0), A1 = fixed ? p(0) : p(1), t1 = fixed ? p(1) : p(2);
                        double A2 = fixed ? p(2) : p(3), t2 = fixed ? p(3) : p(4);
                        double it1 = 1.0 / t1, it2 = 1.0 / t2, e1 = std::exp(-xi * it1), e2 = std::exp(-xi * it2);
                        r(static_cast<int>(i)) = (C + A1 * e1 + A2 * e2) - vy[i];
                        if (J) {
                            int col = 0;
                            if (!fixed) (*J)(static_cast<int>(i), col++) = 1.0;
                            (*J)(static_cast<int>(i), col++) = e1;
                            (*J)(static_cast<int>(i), col++) = A1 * e1 * xi * it1 * it1;
                            (*J)(static_cast<int>(i), col++) = e2;
                            (*J)(static_cast<int>(i), col++) = A2 * e2 * xi * it2 * it2;
                        }
                    }
                }
            };
        };

        auto sub600 = uniform_sample_indices(sel_idx.size(), 600);
        std::vector<double> xs(sub600.size()), ys(sub600.size());
        for (size_t i = 0; i < sub600.size(); ++i) { xs[i] = x_shifted[sel_idx[sub600[i]]]; ys[i] = y_adj[sel_idx[sub600[i]]]; }
        auto fn_scr = make_fn(xs, ys);
        std::vector<std::pair<double, Eigen::VectorXd>> screened;
        for (const auto& s : starts) {
            LMResult lr = soft_l1_lm(fn_scr, s, lb, ub, static_cast<int>(xs.size()), {noise, 1e-6, 1e-6, 1e-6, 300, cancel});
            if (lr.cancelled) throw std::runtime_error("Fitting cancelled.");
            screened.emplace_back(lr.cost, lr.params);
        }
        std::stable_sort(screened.begin(), screened.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

        auto fn_4k = make_fn(xf, yf);
        LMResult best4k; best4k.cost = std::numeric_limits<double>::infinity();
        for (size_t t = 0; t < std::min<size_t>(3, screened.size()); ++t) {
            LMResult lr = soft_l1_lm(fn_4k, screened[t].second, lb, ub, static_cast<int>(xf.size()), {noise, 1e-6, 1e-6, 1e-6, is_d ? 1200 : 800, cancel});
            if (lr.cancelled) throw std::runtime_error("Fitting cancelled.");
            if (lr.params.size() == param_k && std::isfinite(lr.cost) && lr.cost < best4k.cost) best4k = std::move(lr);
        }
        if (best4k.params.size() != param_k) {
            best4k.params = (!screened.empty() && screened[0].second.size() == param_k) ? screened[0].second : starts.front();
        }
        auto fn_all = make_fn(x_all, y_all);
        LMResult fin = soft_l1_lm(fn_all, best4k.params, lb, ub, static_cast<int>(x_all.size()), {noise, 1e-6, 1e-6, 1e-6, is_d ? 2000 : 1200, cancel});
        if (fin.cancelled) throw std::runtime_error("Fitting cancelled.");
        best_p = (fin.params.size() == param_k) ? fin.params : best4k.params;
        converged = fin.converged || best4k.converged;

        if (!is_d) { out.constant = fixed ? f0 : best_p(0); out.amp1 = fixed ? best_p(0) : best_p(1); out.tau1 = fixed ? best_p(1) : best_p(2); }
        else {
            out.constant = fixed ? f0 : best_p(0); out.amp1 = fixed ? best_p(0) : best_p(1); out.tau1 = fixed ? best_p(1) : best_p(2);
            out.amp2 = fixed ? best_p(2) : best_p(3); out.tau2 = fixed ? best_p(3) : best_p(4);
            if (out.tau1 > out.tau2) { std::swap(out.amp1, out.amp2); std::swap(out.tau1, out.tau2); }
            if (out.tau2 / std::max(out.tau1, 1e-9) < 1.25) out.warnings.push_back("Double-exponential taus nearly degenerate (<1.25x).");
        }
    } else throw std::runtime_error("Unsupported fit model: " + model);

    out.converged = converged;
    out.fitted_curve = eval_parametric_curve(model, baseline_mode, f0, best_p, x_shifted);
    for (size_t i = 0; i < total_n; ++i) if (!std::isfinite(y_adj[i])) out.fitted_curve[i] = kNaN;

    double min_f = std::numeric_limits<double>::infinity();
    for (double fv : out.fitted_curve) if (std::isfinite(fv)) min_f = std::min(min_f, fv);
    if (!(std::isfinite(min_f) && min_f > 1e-9)) throw std::runtime_error("Fitted curve dropped <= 0 for " + wavelength + ".");

    score_fit(y_adj, out.fitted_curve, sel_idx, param_k, out, false);
    return out;
}

ReferencePolarityReport check_reference_polarity(
    const std::vector<double>& time_min, const std::vector<double>& primary_corr, const std::vector<double>& ref_corr,
    double f0_primary, double f0_ref, const std::vector<RwdMarker>& markers, double baseline_s, double window_s) {
    ReferencePolarityReport rep;
    const size_t n = std::min({time_min.size(), primary_corr.size(), ref_corr.size()});
    if (n < 20) return rep;

    std::vector<RwdMarker> sorted_m = markers;
    std::stable_sort(sorted_m.begin(), sorted_m.end(), [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
    std::vector<RwdMarker> dedup_m;
    for (const auto& m : sorted_m) {
        if (dedup_m.empty() || (m.time_min - dedup_m.back().time_min) * 60.0 >= window_s) dedup_m.push_back(m);
    }

    std::vector<double> all_p, all_r, quiet_p, quiet_r;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(primary_corr[i]) || !std::isfinite(ref_corr[i])) continue;
        all_p.push_back(primary_corr[i]); all_r.push_back(ref_corr[i]);
        bool in_ev = false;
        for (const auto& m : dedup_m) {
            double dt_s = (time_min[i] - m.time_min) * 60.0;
            if (dt_s >= -baseline_s && dt_s <= window_s + m.duration_s) { in_ev = true; break; }
        }
        if (!in_ev) { quiet_p.push_back(primary_corr[i]); quiet_r.push_back(ref_corr[i]); }
    }
    rep.r_all = pearson_r(all_r, all_p);
    rep.r_quiet = pearson_r(quiet_r, quiet_p);
    if (all_r.size() >= 20) rep.slope_all = robust_linear_fit(all_r, all_p, true).slope;
    if (quiet_r.size() >= 20) rep.slope_quiet = robust_linear_fit(quiet_r, quiet_p, true).slope;
    double mp = nan_median(all_p), mr = nan_median(all_r);
    rep.level_matched = (std::isfinite(mp) && std::isfinite(mr) && std::abs(mr) > 1e-12) ? (mp / mr) : (f0_primary / std::max(f0_ref, 1e-12));

    if (dedup_m.empty()) { rep.verdict = "no_events"; rep.summary = "No markers available for polarity check."; return rep; }

    std::vector<double> grid_s(201);
    for (size_t k = 0; k < 201; ++k) grid_s[k] = window_s * static_cast<double>(k) / 200.0;
    std::vector<double> abs_p, abs_r, ratios;
    size_t in_ph_cnt = 0;

    for (const auto& m : dedup_m) {
        std::vector<double> bp, br, rt, rp, rr;
        for (size_t i = 0; i < n; ++i) {
            double dt_s = (time_min[i] - m.time_min) * 60.0;
            if (!std::isfinite(primary_corr[i]) || !std::isfinite(ref_corr[i])) continue;
            if (dt_s >= -baseline_s && dt_s < 0.0) { bp.push_back(primary_corr[i]); br.push_back(ref_corr[i]); }
            else if (dt_s >= 0.0 && dt_s <= window_s) { rt.push_back(dt_s); rp.push_back(primary_corr[i]); rr.push_back(ref_corr[i]); }
        }
        if (bp.size() < 5 || rt.size() < 5) continue;
        double mbp = nan_mean(bp), mbr = nan_mean(br);
        if (!(std::isfinite(mbp) && std::abs(mbp) > 1e-12 && std::isfinite(mbr) && std::abs(mbr) > 1e-12)) continue;
        auto ip = linear_interp(grid_s, rt, rp, false, -1.0);
        auto ir = linear_interp(grid_s, rt, rr, false, -1.0);
        double pkp = 0.0, pkr = 0.0;
        for (size_t k = 0; k < 201; ++k) {
            double dp = 100.0 * (ip[k] - mbp) / mbp, dr = 100.0 * (ir[k] - mbr) / mbr;
            if (std::abs(dp) > std::abs(pkp)) pkp = dp;
            if (std::abs(dr) > std::abs(pkr)) pkr = dr;
        }
        double ratio = (std::abs(pkp) > 0.1) ? (pkr / pkp) : kNaN;
        bool in_ph = (pkp * pkr > 0.0);
        if (in_ph) ++in_ph_cnt;
        rep.events.push_back({m.time_min, m.name, pkp, pkr, in_ph, ratio});
        abs_p.push_back(std::abs(pkp)); abs_r.push_back(std::abs(pkr));
        if (std::isfinite(ratio)) ratios.push_back(ratio);
    }

    if (rep.events.empty()) { rep.verdict = "no_events"; rep.summary = "No complete marker windows in valid range."; return rep; }
    rep.in_phase_fraction = static_cast<double>(in_ph_cnt) / static_cast<double>(rep.events.size());
    rep.ratio_mean = nan_mean(ratios); rep.ratio_sd = nan_std(ratios, 1);
    rep.ratio_cv = (std::isfinite(rep.ratio_mean) && std::abs(rep.ratio_mean) > 1e-9 && std::isfinite(rep.ratio_sd)) ? (rep.ratio_sd / std::abs(rep.ratio_mean)) : kNaN;
    double map = nan_mean(abs_p), mar = nan_mean(abs_r);
    rep.signal_size_cv = (std::isfinite(map) && map > 1e-9) ? (nan_std(abs_p, 1) / map) : kNaN;
    rep.reference_size_cv = (std::isfinite(mar) && mar > 1e-9) ? (nan_std(abs_r, 1) / mar) : kNaN;
    if (abs_p.size() >= 3) rep.amplitude_correlation = pearson_r(abs_p, abs_r);

    double anti = 1.0 - rep.in_phase_fraction;
    if (rep.in_phase_fraction >= 0.60) {
        rep.verdict = "in_phase";
        rep.summary = "Analysis and reference move in phase during events (consistent with shared motion artifact).";
    } else if (anti >= 0.60 && std::isfinite(rep.amplitude_correlation) && rep.amplitude_correlation >= 0.60 && std::isfinite(rep.ratio_cv) && rep.ratio_cv < 0.50) {
        rep.verdict = "anti_phase_proportional";
        rep.summary = "Reference moves opposite to analysis proportionally to response size; recommend Reference = None.";
    } else if (anti >= 0.60) {
        rep.verdict = "anti_phase_independent";
        rep.summary = "Reference exhibits an anti-phase event-locked excursion; consider analyzing with Reference = None.";
    } else {
        rep.verdict = "mixed";
        rep.summary = "Events show mixed polarity between analysis and reference channels.";
    }
    return rep;
}

// ============================================================================
// Pre-Bleaching Data QC:
//   Step 1: Artifact Removal (Excise & Splice + shift markers)
//   Step 2: Signal Jump Correction (on post-splice timeline: subtract jump - baseline)
// ============================================================================

DataQcApplyResult apply_data_qc(
    const RwdRecording& raw_rec,
    const std::vector<RwdMarker>& raw_markers,
    const RwdDataQcConfig& qc_cfg) {
    DataQcApplyResult res;
    res.recording = raw_rec;
    res.working_markers = raw_markers;
    res.recording.applied_qc = qc_cfg;

    if (qc_cfg.empty() || raw_rec.time_min.empty()) {
        return res;
    }

    const size_t n_raw = raw_rec.time_min.size();

    // Step 1: Artifact Removal (excise specified intervals & seamlessly splice subsequent data)
    std::vector<std::pair<double, double>> merged;
    for (const auto& ar : qc_cfg.artifact_removals) {
        double lo = std::min(ar.start_min, ar.end_min);
        double hi = std::max(ar.start_min, ar.end_min);
        if (std::isfinite(lo) && std::isfinite(hi) && hi > lo) {
            merged.emplace_back(lo, hi);
        }
    }
    if (!merged.empty()) {
        std::sort(merged.begin(), merged.end());
        std::vector<std::pair<double, double>> coalesced;
        for (const auto& iv : merged) {
            if (coalesced.empty() || iv.first > coalesced.back().second) {
                coalesced.push_back(iv);
            } else {
                coalesced.back().second = std::max(coalesced.back().second, iv.second);
            }
        }

        auto is_removed = [&](double tm) {
            for (const auto& [a, b] : coalesced) {
                if (tm >= a && tm <= b) return true;
            }
            return false;
        };

        std::vector<size_t> kept_idx;
        kept_idx.reserve(n_raw);
        for (size_t i = 0; i < n_raw; ++i) {
            if (!is_removed(raw_rec.time_min[i])) kept_idx.push_back(i);
        }
        if (kept_idx.size() < 20) {
            throw std::runtime_error("Artifact removal leaves fewer than 20 samples.");
        }
        res.removed_samples = n_raw - kept_idx.size();

        const double dt_s = 1.0 / std::max(raw_rec.sample_rate_hz, 0.1);
        const size_t nk = kept_idx.size();
        std::vector<double> new_t_s(nk), new_t_ms(nk), new_t_min(nk);
        std::vector<double> orig_kept_t_s(nk);

        new_t_s[0] = raw_rec.time_s[0];
        orig_kept_t_s[0] = raw_rec.time_s[kept_idx[0]];
        for (size_t k = 1; k < nk; ++k) {
            size_t oi = kept_idx[k];
            size_t pi = kept_idx[k - 1];
            orig_kept_t_s[k] = raw_rec.time_s[oi];
            if (oi == pi + 1) {
                double step = raw_rec.time_s[oi] - raw_rec.time_s[pi];
                new_t_s[k] = new_t_s[k - 1] + (step > 0.0 ? step : dt_s);
            } else {
                // Excised gap closed seamlessly with exact 1 nominal sample step
                new_t_s[k] = new_t_s[k - 1] + dt_s;
                res.splice_times_min.push_back(new_t_s[k] / 60.0);
            }
        }
        for (size_t k = 0; k < nk; ++k) {
            new_t_ms[k] = new_t_s[k] * 1000.0;
            new_t_min[k] = new_t_s[k] / 60.0;
        }

        res.recording.time_s = std::move(new_t_s);
        res.recording.time_ms = std::move(new_t_ms);
        res.recording.time_min = std::move(new_t_min);

        for (auto& [cname, vec] : res.recording.columns) {
            if (vec.size() != n_raw) continue;
            std::vector<double> spliced(nk);
            for (size_t k = 0; k < nk; ++k) spliced[k] = vec[kept_idx[k]];
            vec = std::move(spliced);
        }

        // Remap markers: preserve ALL markers!
        // - Markers outside removed intervals shift with their surrounding data points.
        // - Markers covered by a removed interval are relocated to the exact splice point where that interval was excised.
        auto map_time_s = [&](double ts, bool* was_in_removed) -> double {
            double tm = ts / 60.0;
            bool in_rem = is_removed(tm);
            if (was_in_removed) *was_in_removed = in_rem;
            auto it = std::lower_bound(orig_kept_t_s.begin(), orig_kept_t_s.end(), ts);
            if (in_rem) {
                if (it == orig_kept_t_s.begin()) return res.recording.time_s.front();
                if (it == orig_kept_t_s.end()) return res.recording.time_s.back();
                size_t hi = static_cast<size_t>(it - orig_kept_t_s.begin());
                return res.recording.time_s[hi];
            }
            if (it == orig_kept_t_s.begin()) {
                double offset = orig_kept_t_s[0] - res.recording.time_s[0];
                return std::max(0.0, ts - offset);
            }
            if (it == orig_kept_t_s.end()) {
                double offset = orig_kept_t_s.back() - res.recording.time_s.back();
                return std::max(0.0, ts - offset);
            }
            size_t hi = static_cast<size_t>(it - orig_kept_t_s.begin());
            size_t lo = hi - 1;
            if (kept_idx[hi] != kept_idx[lo] + 1) {
                // ts lies strictly outside the removed interval in the tiny boundary margin next to lo or hi
                double d_lo = std::abs(ts - orig_kept_t_s[lo]);
                double d_hi = std::abs(orig_kept_t_s[hi] - ts);
                size_t ref = (d_lo <= d_hi) ? lo : hi;
                double offset = orig_kept_t_s[ref] - res.recording.time_s[ref];
                return std::max(0.0, ts - offset);
            }
            double offset = orig_kept_t_s[lo] - res.recording.time_s[lo];
            return std::max(0.0, ts - offset);
        };

        auto remap_marker_list = [&](const std::vector<RwdMarker>& src, size_t* relocated_cnt) {
            std::vector<RwdMarker> out;
            out.reserve(src.size());
            for (const auto& m : src) {
                bool start_in_rem = false;
                double orig_start_s = m.time_min * 60.0;
                double new_start_s = map_time_s(orig_start_s, &start_in_rem);
                if (start_in_rem && relocated_cnt) ++(*relocated_cnt);

                RwdMarker mc = m;
                mc.time_min = std::max(0.0, new_start_s / 60.0);
                if (m.duration_s > 0.0) {
                    double new_end_s = map_time_s(orig_start_s + m.duration_s, nullptr);
                    mc.duration_s = std::max(0.0, new_end_s - new_start_s);
                }
                out.push_back(std::move(mc));
            }
            return out;
        };

        res.working_markers = remap_marker_list(raw_markers, &res.relocated_markers);
        res.recording.original_markers = remap_marker_list(raw_rec.original_markers, nullptr);

        std::ostringstream os;
        os << "Artifact removal: excised " << res.removed_samples << " sample(s) across "
           << coalesced.size() << " interval(s); relocated " << res.relocated_markers
           << " covered marker(s) to splice point.";
        res.log_notes.push_back(os.str());
    }

    // Step 2: Signal Jump Corrections (evaluated on the post-artifact-removal timeline!)
    // Subtracts (jump_median - baseline_median) from the jumped segment so its stable level aligns with baseline.
    const size_t n_cur = res.recording.time_min.size();
    for (size_t ji = 0; ji < qc_cfg.jump_corrections.size(); ++ji) {
        const auto& jc = qc_cfg.jump_corrections[ji];
        double b_lo = std::min(jc.baseline_start_min, jc.baseline_end_min);
        double b_hi = std::max(jc.baseline_start_min, jc.baseline_end_min);
        double j_lo = std::min(jc.jump_start_min, jc.jump_end_min);
        double j_hi = std::max(jc.jump_start_min, jc.jump_end_min);
        if (!(std::isfinite(b_lo) && std::isfinite(b_hi) && b_hi > b_lo &&
              std::isfinite(j_lo) && std::isfinite(j_hi) && j_hi > j_lo)) {
            res.log_notes.push_back("Jump #" + std::to_string(ji + 1) + ": skipped (invalid window bounds).");
            continue;
        }

        int cols_adjusted = 0;
        for (auto& [col_name, vec] : res.recording.columns) {
            if (vec.size() != n_cur) continue;
            auto dash = col_name.find('-');
            std::string col_ch = (dash == std::string::npos) ? col_name : col_name.substr(0, dash);
            std::string col_wl = (dash == std::string::npos) ? "" : col_name.substr(dash + 1);
            if (!jc.channel.empty() && jc.channel != "All" && col_ch != jc.channel) continue;
            if (!jc.wavelength.empty() && jc.wavelength != "All" && col_wl != jc.wavelength) continue;

            std::vector<double> base_vals, jump_vals;
            for (size_t i = 0; i < n_cur; ++i) {
                double tm = res.recording.time_min[i];
                double y = vec[i];
                if (!std::isfinite(y)) continue;
                if (tm >= b_lo && tm <= b_hi) base_vals.push_back(y);
                if (tm >= j_lo && tm <= j_hi) jump_vals.push_back(y);
            }
            if (base_vals.empty() || jump_vals.empty()) {
                res.log_notes.push_back("Jump #" + std::to_string(ji + 1) + " [" + col_name + "]: skipped (empty baseline or jump window).");
                continue;
            }
            double base_med = nan_median(base_vals);
            double jump_med = nan_median(jump_vals);
            if (!std::isfinite(base_med) || !std::isfinite(jump_med)) continue;
            double jump_diff = jump_med - base_med;
            for (size_t i = 0; i < n_cur; ++i) {
                double tm = res.recording.time_min[i];
                bool in_scope = jc.apply_to_end ? (tm >= j_lo) : (tm >= j_lo && tm <= j_hi);
                if (in_scope && std::isfinite(vec[i])) {
                    vec[i] -= jump_diff;
                }
            }
            ++cols_adjusted;
            std::ostringstream os;
            os << std::fixed << std::setprecision(3)
               << "Jump #" << (ji + 1) << " [" << col_name << "]: baseline=" << base_med
               << ", jump=" << jump_med << ", subtracted=" << (jump_diff >= 0 ? "+" : "") << jump_diff
               << (jc.apply_to_end ? " (to end)" : " (window only)");
            res.log_notes.push_back(os.str());
        }
        if (cols_adjusted == 0) {
            res.log_notes.push_back("Jump #" + std::to_string(ji + 1) + ": no matching channel/wavelength found.");
        }
    }

    // Tag fingerprint with QC signature so RwdFitCache never reuses stale pre-QC fits
    {
        std::ostringstream qsig;
        qsig << std::setprecision(10) << "|QC:A=";
        for (const auto& a : qc_cfg.artifact_removals) qsig << a.start_min << "-" << a.end_min << ";";
        qsig << "|J=";
        for (const auto& j : qc_cfg.jump_corrections) {
            qsig << j.channel << ":" << j.wavelength << ":"
                 << j.baseline_start_min << "-" << j.baseline_end_min << ":"
                 << j.jump_start_min << "-" << j.jump_end_min << ":" << (j.apply_to_end ? 1 : 0) << ";";
        }
        res.recording.source_fingerprint += qsig.str();
    }
    return res;
}

// ============================================================================
// Processing Pipeline (Regression & Ratio only — difference/weight removed!)
// ============================================================================

RwdProcessedData process_rwd_data(
    const RwdRecording& rec, const RwdProcessingConfig& cfg,
    const std::vector<RwdMarker>& working_markers, RwdFitCache* cache, const std::atomic<bool>* cancel) {
    if (!rec.channel_wavelengths.count(cfg.source_channel)) throw std::runtime_error("Channel '" + cfg.source_channel + "' not found.");
    const auto& avail_wls = rec.channel_wavelengths.at(cfg.source_channel);

    double r_start = cfg.range_start_min, r_end = cfg.range_end_min;
    if (!(std::isfinite(r_start) && std::isfinite(r_end) && r_start < r_end)) {
        r_start = rec.time_min.front(); r_end = rec.time_min.back();
    }
    std::vector<size_t> crop_idx;
    for (size_t i = 0; i < rec.time_min.size(); ++i)
        if (rec.time_min[i] >= r_start && rec.time_min[i] <= r_end) crop_idx.push_back(i);
    if (crop_idx.size() < 20) throw std::runtime_error("Valid data range contains fewer than 20 samples.");

    RwdProcessedData out;
    out.applied_config = cfg;
    out.applied_config.combine_mode = canonical_combine_mode(cfg.combine_mode);
    out.applied_config.range_start_min = r_start;
    out.applied_config.range_end_min = r_end;
    out.wavelengths = avail_wls;

    // Resolve marker exclusion windows respecting marker duration_s!
    std::vector<std::pair<double, double>> excl_wins = cfg.exclusion_windows_min;
    if (cfg.exclude_marker_windows && excl_wins.empty() && !working_markers.empty()) {
        for (const auto& m : working_markers) {
            double lo = m.time_min - cfg.exclude_before_s / 60.0;
            double hi = m.time_min + (m.duration_s + cfg.exclude_after_s) / 60.0;
            if (lo > hi) std::swap(lo, hi);
            excl_wins.emplace_back(lo, hi);
        }
    }
    for (auto& [a, b] : excl_wins) if (a > b) std::swap(a, b);
    out.applied_config.exclusion_windows_min = excl_wins;

    const size_t n = crop_idx.size();
    out.original_time_s.resize(n); out.original_time_min.resize(n);
    out.relative_time_s.resize(n); out.relative_time_min.resize(n);
    const double t0_s = rec.time_s[crop_idx.front()];
    const double t0_min = rec.time_min[crop_idx.front()];
    out.zero_time_min = t0_min;
    for (size_t i = 0; i < n; ++i) {
        out.original_time_s[i] = rec.time_s[crop_idx[i]];
        out.original_time_min[i] = rec.time_min[crop_idx[i]];
        // Re-zero valid range time from 0 (e.g. 41-61 min -> 0-20 min)
        out.relative_time_s[i] = out.original_time_s[i] - t0_s;
        out.relative_time_min[i] = out.original_time_min[i] - t0_min;
    }
    out.sample_rate_hz = infer_fs_hz(out.original_time_s);

    std::vector<std::string> reused_list, refitted_list;
    for (const auto& wl : avail_wls) {
        if (cancel && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Processing cancelled.");
        const auto& full_col = rec.columns.at(cfg.source_channel + "-" + wl);
        std::vector<double> raw(n);
        for (size_t i = 0; i < n; ++i) raw[i] = full_col[crop_idx[i]];
        out.raw_traces[wl] = raw;

        double offset = cfg.offsets.count(wl) ? cfg.offsets.at(wl) : 0.0;
        double baseline = cfg.fitting_baselines.count(wl) ? cfg.fitting_baselines.at(wl) : nan_percentile(raw, 5.0);
        double f0 = baseline - offset;
        if (!(std::isfinite(f0) && f0 > 0.0)) throw std::runtime_error("Fitting baseline for " + wl + " must exceed offset.");

        std::vector<double> y_adj(n);
        for (size_t i = 0; i < n; ++i) y_adj[i] = std::isfinite(raw[i]) ? (raw[i] - offset) : kNaN;

        std::string model = cfg.fit_models.count(wl) ? cfg.fit_models.at(wl) : "double_exponential";
        std::string bmode = cfg.baseline_modes.count(wl) ? cfg.baseline_modes.at(wl) : "fit_constant";
        double beta = cfg.fit_betas.count(wl) ? cfg.fit_betas.at(wl) : 8.0;
        double smooth_s = cfg.fit_smoothing_s.count(wl) ? cfg.fit_smoothing_s.at(wl) : -1.0;

        std::vector<uint8_t> mask(n, 0);
        auto rit = cfg.fit_regions_min.find(wl);
        if (rit != cfg.fit_regions_min.end() && !rit->second.empty()) {
            // Fit regions are expressed in recording original_time_min; fall back to relative_time_min for legacy configs
            for (const auto& [ra, rb] : rit->second) {
                double lo = std::min(ra, rb), hi = std::max(ra, rb);
                for (size_t i = 0; i < n; ++i) if (out.original_time_min[i] >= lo && out.original_time_min[i] <= hi) mask[i] = 1;
            }
            if (std::none_of(mask.begin(), mask.end(), [](uint8_t v) { return v != 0; })) {
                for (const auto& [ra, rb] : rit->second) {
                    double lo = std::min(ra, rb), hi = std::max(ra, rb);
                    for (size_t i = 0; i < n; ++i) if (out.relative_time_min[i] >= lo && out.relative_time_min[i] <= hi) mask[i] = 1;
                }
            }
        } else mask.assign(n, 1);

        if (cfg.exclude_marker_windows && !excl_wins.empty() && model != "none") {
            size_t bf = 0, af = 0;
            std::vector<uint8_t> me = mask;
            for (size_t i = 0; i < n; ++i) {
                if (!mask[i] || !std::isfinite(y_adj[i])) continue;
                ++bf;
                bool excl = false;
                for (const auto& [ea, eb] : excl_wins) if (out.original_time_min[i] >= ea && out.original_time_min[i] <= eb) { excl = true; break; }
                if (excl) me[i] = 0; else ++af;
            }
            size_t min_req = std::max<size_t>(200, bf / 4);
            if (af < min_req && bf >= min_req) throw std::runtime_error("Marker exclusion left too few samples for " + wl + ".");
            mask = std::move(me);
        }

        std::string key = cache ? cache->make_key(rec.source_fingerprint, out.applied_config, wl) : "";
        auto cached = cache ? cache->get(key) : std::nullopt;
        BleachingFitResult fit;
        if (cached.has_value() && cached->fitted_curve.size() == n) {
            fit = *cached; fit.reused_from_cache = true; reused_list.push_back(wl);
        } else {
            fit = fit_bleaching_channel(wl, out.original_time_s, y_adj, mask, model, bmode, offset, baseline, beta, smooth_s, cancel);
            fit.reused_from_cache = false;
            if (cache) cache->put(key, fit);
            refitted_list.push_back(wl);
        }

        std::vector<double> corr(n, kNaN);
        bool mult = (cfg.bleaching_form == "multiplicative");
        for (size_t i = 0; i < n; ++i) {
            if (!std::isfinite(y_adj[i]) || !std::isfinite(fit.fitted_curve[i])) continue;
            if (model == "none") corr[i] = y_adj[i];
            else if (mult) corr[i] = f0 * (y_adj[i] / fit.fitted_curve[i]);
            else corr[i] = f0 + (y_adj[i] - fit.fitted_curve[i]);
        }
        out.fitted_curves[wl] = fit.fitted_curve;
        out.corrected_traces[wl] = std::move(corr);
        for (const auto& w : fit.warnings) out.warnings.push_back("[" + wl + "] " + w);
        out.fit_results[wl] = std::move(fit);
    }

    {
        std::ostringstream cs;
        if (!reused_list.empty()) { cs << "Cached: "; for (size_t i = 0; i < reused_list.size(); ++i) cs << (i ? "," : "") << reused_list[i]; }
        if (!refitted_list.empty()) { if (!reused_list.empty()) cs << " | "; cs << "Fitted: "; for (size_t i = 0; i < refitted_list.size(); ++i) cs << (i ? "," : "") << refitted_list[i]; }
        out.cache_split_summary = cs.str();
    }

    recompute_motion_correction_in_place(
        out, kNaN, kNaN,
        cfg.analysis_wavelength, cfg.reference_wavelength, cfg.combine_mode,
        cancel);
    return out;
}

void recompute_motion_correction_in_place(
    RwdProcessedData& proc,
    double fit_start_min,
    double fit_end_min,
    const std::string& analysis_wavelength,
    const std::string& reference_wavelength,
    const std::string& combine_mode,
    const std::atomic<bool>* cancel) {
    const size_t n = proc.original_time_min.size();
    if (n == 0 || proc.wavelengths.empty()) {
        throw std::runtime_error("No processed traces available for motion correction.");
    }

    const std::string canon_mode = canonical_combine_mode(combine_mode);
    proc.applied_config.combine_mode = canon_mode;

    std::string pri_wl = proc.corrected_traces.count(analysis_wavelength)
        ? analysis_wavelength
        : proc.wavelengths.front();
    proc.applied_config.analysis_wavelength = pri_wl;

    std::string ref_wl = reference_wavelength;
    bool has_ref = (!ref_wl.empty() && ref_wl != "None" && ref_wl != pri_wl && proc.corrected_traces.count(ref_wl));
    proc.applied_config.reference_wavelength = has_ref ? ref_wl : "None";
    proc.regression_fit = RegressionFitInfo{};

    const auto& c_pri = proc.corrected_traces.at(pri_wl);
    double f0_pri = proc.fit_results.at(pri_wl).effective_baseline;

    if (!has_ref) {
        proc.combined_signal = c_pri;
        proc.analysis_trace = c_pri;
        proc.analysis_f0_declared = f0_pri;
        proc.weight_used = 0.0;
        proc.analysis_label = "MotionCorrected (" + pri_wl + " nm)";
        return;
    }

    const auto& c_ref = proc.corrected_traces.at(ref_wl);
    double f0_ref = proc.fit_results.at(ref_wl).effective_baseline;
    proc.combined_signal.assign(n, kNaN);

    const bool use_subrange = (std::isfinite(fit_start_min) && std::isfinite(fit_end_min) && fit_start_min < fit_end_min);

    if (canon_mode == "Ratio") {
        for (size_t i = 0; i < n; ++i) {
            bool in_win = !use_subrange || (proc.original_time_min[i] >= fit_start_min && proc.original_time_min[i] <= fit_end_min);
            if (std::isfinite(c_pri[i]) && std::isfinite(c_ref[i])) {
                if (std::abs(c_ref[i]) < 1e-12) {
                    if (in_win) throw std::runtime_error("Reference crossed zero during Ratio mode; use Regression mode.");
                    continue;
                }
                proc.combined_signal[i] = c_pri[i] / c_ref[i];
            }
        }
        proc.analysis_trace = proc.combined_signal;
        proc.analysis_f0_declared = f0_pri / f0_ref;
        proc.weight_used = f0_pri / f0_ref;
        proc.analysis_label = "MotionCorrected (Ratio " + pri_wl + " / " + ref_wl + ")";
    } else {
        // Regression (Soft-L1 Robust Linear Motion Fit)
        std::vector<double> x_fit, y_fit, raw_in_win;
        const auto raw_it = proc.raw_traces.find(pri_wl);
        if (use_subrange) {
            x_fit.reserve(n);
            y_fit.reserve(n);
            for (size_t i = 0; i < n; ++i) {
                if (proc.original_time_min[i] >= fit_start_min && proc.original_time_min[i] <= fit_end_min) {
                    x_fit.push_back(c_ref[i]);
                    y_fit.push_back(c_pri[i]);
                    if (raw_it != proc.raw_traces.end() && i < raw_it->second.size()) {
                        raw_in_win.push_back(raw_it->second[i]);
                    }
                }
            }
        }
        auto rfit = use_subrange
            ? robust_linear_fit(x_fit, y_fit, true, -1.0, cancel)
            : robust_linear_fit(c_ref, c_pri, true, -1.0, cancel);
        if (rfit.n_samples < 50) throw std::runtime_error("At least 50 valid samples required for Regression motion fit.");
        double med_raw = use_subrange
            ? nan_median(raw_in_win)
            : (raw_it != proc.raw_traces.end() ? nan_median(raw_it->second) : kNaN);
        proc.regression_fit = {true, rfit.slope, rfit.intercept, rfit.n_samples, med_raw};
        proc.weight_used = rfit.slope;
        for (size_t i = 0; i < n; ++i) {
            if (std::isfinite(c_pri[i]) && std::isfinite(c_ref[i]))
                proc.combined_signal[i] = c_pri[i] - (rfit.slope * c_ref[i] + rfit.intercept) + f0_pri;
        }
        proc.analysis_trace = proc.combined_signal;
        proc.analysis_f0_declared = f0_pri;
        char lbl[128];
        std::snprintf(lbl, sizeof(lbl), "MotionCorrected (Regression %s vs %s, slope=%.4f)", pri_wl.c_str(), ref_wl.c_str(), rfit.slope);
        proc.analysis_label = lbl;
    }
}

RwdProcessedData crop_processed_data(
    const RwdProcessedData& full,
    double range_start_min,
    double range_end_min) {
    if (full.original_time_min.empty()) {
        throw std::runtime_error("No processed data to crop.");
    }
    double r_start = range_start_min, r_end = range_end_min;
    if (!(std::isfinite(r_start) && std::isfinite(r_end) && r_start < r_end)) {
        r_start = full.original_time_min.front();
        r_end = full.original_time_min.back();
    }

    std::vector<size_t> idx;
    idx.reserve(full.original_time_min.size());
    for (size_t i = 0; i < full.original_time_min.size(); ++i) {
        double tm = full.original_time_min[i];
        if (tm >= r_start && tm <= r_end) idx.push_back(i);
    }
    if (idx.size() < 20) {
        throw std::runtime_error("Valid data range contains fewer than 20 samples.");
    }

    const size_t n_full = full.original_time_min.size();
    const size_t n = idx.size();
    auto slice_vec = [&](const std::vector<double>& src) -> std::vector<double> {
        if (src.size() != n_full) return src;
        std::vector<double> dst(n);
        for (size_t i = 0; i < n; ++i) dst[i] = src[idx[i]];
        return dst;
    };

    RwdProcessedData out;
    out.applied_config = full.applied_config;
    out.applied_config.range_start_min = r_start;
    out.applied_config.range_end_min = r_end;
    out.sample_rate_hz = full.sample_rate_hz;
    out.wavelengths = full.wavelengths;

    out.original_time_s = slice_vec(full.original_time_s);
    out.original_time_min = slice_vec(full.original_time_min);
    out.relative_time_s.resize(n);
    out.relative_time_min.resize(n);
    const double t0_s = out.original_time_s.front();
    const double t0_min = out.original_time_min.front();
    out.zero_time_min = t0_min;
    for (size_t i = 0; i < n; ++i) {
        out.relative_time_s[i] = out.original_time_s[i] - t0_s;
        out.relative_time_min[i] = out.original_time_min[i] - t0_min;
    }

    for (const auto& [wl, v] : full.raw_traces) out.raw_traces[wl] = slice_vec(v);
    for (const auto& [wl, v] : full.fitted_curves) out.fitted_curves[wl] = slice_vec(v);
    for (const auto& [wl, v] : full.corrected_traces) out.corrected_traces[wl] = slice_vec(v);
    for (const auto& [wl, fr] : full.fit_results) {
        BleachingFitResult fr_copy = fr;
        if (fr_copy.fitted_curve.size() == n_full) fr_copy.fitted_curve = slice_vec(fr.fitted_curve);
        out.fit_results[wl] = std::move(fr_copy);
    }

    out.combined_signal = slice_vec(full.combined_signal);
    out.analysis_trace = slice_vec(full.analysis_trace);
    out.analysis_f0_declared = full.analysis_f0_declared;
    out.weight_used = full.weight_used;
    out.analysis_label = full.analysis_label;
    out.regression_fit = full.regression_fit;
    out.reference_leak = full.reference_leak;
    out.reference_check = full.reference_check;
    out.warnings = full.warnings;
    out.cache_split_summary = full.cache_split_summary;
    return out;
}

RwdNormalizedData calculate_rwd_normalization(const RwdProcessedData& proc, const RwdNormConfig& cfg) {
    if (!(std::isfinite(cfg.baseline_start_min) && std::isfinite(cfg.baseline_end_min) && cfg.baseline_start_min < cfg.baseline_end_min)) {
        throw std::runtime_error("Normalization baseline start must be < end.");
    }
    const size_t n = proc.relative_time_min.size();
    RwdNormalizedData out; out.config = cfg;
    // Default time 0 is the start of Valid Range (proc.zero_time_min)
    double zero_min = cfg.zero_time_min.value_or(proc.zero_time_min);
    out.relative_time_min.resize(n); out.relative_time_s.resize(n);
    for (size_t i = 0; i < n; ++i) {
        out.relative_time_min[i] = proc.original_time_min[i] - zero_min;
        out.relative_time_s[i] = out.relative_time_min[i] * 60.0;
    }

    auto norm_one = [&](const std::vector<double>& tr, double& f0_out, double& bm_out, double& sd_out,
                        std::vector<double>& dff, std::vector<double>& zs, const std::string& lbl) {
        std::vector<double> bv;
        // Baseline range is in re-zeroed valid-range coordinates (0 .. valid_duration)
        for (size_t i = 0; i < n; ++i)
            if (proc.relative_time_min[i] >= cfg.baseline_start_min && proc.relative_time_min[i] <= cfg.baseline_end_min && std::isfinite(tr[i]))
                bv.push_back(tr[i]);
        if (bv.size() < 20) throw std::runtime_error("Baseline interval for " + lbl + " has <20 finite samples.");
        double f0 = nan_mean(bv);
        if (!(std::isfinite(f0) && std::abs(f0) > 1e-12)) throw std::runtime_error("Baseline F0 for " + lbl + " is zero.");
        f0_out = f0; dff.assign(n, kNaN);
        std::vector<double> bdff;
        for (size_t i = 0; i < n; ++i) {
            if (std::isfinite(tr[i])) {
                dff[i] = 100.0 * (tr[i] - f0) / f0;
                if (proc.relative_time_min[i] >= cfg.baseline_start_min && proc.relative_time_min[i] <= cfg.baseline_end_min) bdff.push_back(dff[i]);
            }
        }
        bm_out = nan_mean(bdff); sd_out = nan_std(bdff, 1); zs.assign(n, kNaN);
        if (std::isfinite(sd_out) && sd_out > 1e-12)
            for (size_t i = 0; i < n; ++i) if (std::isfinite(dff[i])) zs[i] = (dff[i] - bm_out) / sd_out;
    };

    norm_one(proc.analysis_trace, out.analysis_f0_mean, out.analysis_dff_base_mean, out.analysis_dff_base_sd, out.dff_percent, out.zscore, "MotionCorrected");
    for (const auto& wl : proc.wavelengths) {
        double f0 = kNaN, bm = kNaN, sd = kNaN; std::vector<double> d, z;
        norm_one(proc.corrected_traces.at(wl), f0, bm, sd, d, z, wl);
        out.channel_f0_mean[wl] = f0; out.channel_dff_base_sd[wl] = sd;
        out.dff_by_wl[wl] = std::move(d); out.zscore_by_wl[wl] = std::move(z);
    }
    return out;
}

RwdEventAnalysisResult calculate_rwd_events(const RwdProcessedData& proc, const RwdEventConfig& cfg) {
    if (!(cfg.pre_seconds > 0.0 && cfg.post_seconds > 0.0 && cfg.baseline_seconds > 0.0 && cfg.baseline_seconds <= cfg.pre_seconds))
        throw std::runtime_error("Event pre, post, and baseline durations must be positive (baseline <= pre).");
    if (cfg.signal_keys.empty() || cfg.selected_markers.empty())
        throw std::runtime_error("Select at least one signal and one marker for event analysis.");

    double dt = 1.0 / std::max(proc.sample_rate_hz, 0.1);
    size_t n_pre = std::max<size_t>(2, static_cast<size_t>(std::llround(cfg.pre_seconds / dt)));
    size_t n_post = std::max<size_t>(2, static_cast<size_t>(std::llround(cfg.post_seconds / dt)));

    RwdEventAnalysisResult res; res.config = cfg;
    for (size_t i = 0; i < n_pre; ++i) res.relative_time_s.push_back(-cfg.pre_seconds + cfg.pre_seconds * static_cast<double>(i) / static_cast<double>(n_pre));
    for (size_t i = 0; i <= n_post; ++i) res.relative_time_s.push_back(cfg.post_seconds * static_cast<double>(i) / static_cast<double>(n_post));
    const size_t gn = res.relative_time_s.size();

    std::vector<size_t> base_idx;
    for (size_t i = 0; i < gn; ++i) if (res.relative_time_s[i] >= -cfg.baseline_seconds && res.relative_time_s[i] < 0.0) base_idx.push_back(i);
    if (base_idx.size() < 2) throw std::runtime_error("Event baseline window has <2 grid points.");

    // Effective sampling rate of the uniform aligned grid
    const double grid_fs_hz = (gn >= 2 && (res.relative_time_s.back() - res.relative_time_s.front()) > 1e-9)
        ? (static_cast<double>(gn - 1) / (res.relative_time_s.back() - res.relative_time_s.front()))
        : std::max(proc.sample_rate_hz, 0.1);

    // Precompute post-calculation downsample indices anchored at t = 0 (index n_pre) so t = 0 is always preserved
    // and spacing remains strictly uniform across the entire event window.
    std::vector<size_t> ds_idx;
    size_t ds_step = 1;
    if (cfg.downsample_enabled && std::isfinite(cfg.downsample_value) && cfg.downsample_value > 0.0) {
        ds_step = (cfg.downsample_mode == "seconds")
            ? std::max<size_t>(1, static_cast<size_t>(std::llround(cfg.downsample_value * grid_fs_hz)))
            : std::max<size_t>(1, static_cast<size_t>(std::llround(cfg.downsample_value)));
    }
    if (ds_step > 1 && gn > 2) {
        size_t first_idx = n_pre % ds_step;
        for (size_t i = first_idx; i < gn; i += ds_step) ds_idx.push_back(i);
        if (ds_idx.size() < 2) {
            ds_idx.clear();
            ds_idx.push_back(0);
            if (n_pre > 0 && n_pre < gn - 1) ds_idx.push_back(n_pre);
            ds_idx.push_back(gn - 1);
        }
    }
    const bool do_smooth = (std::isfinite(cfg.smooth_s) && cfg.smooth_s > 0.0);
    const bool do_ds = (!ds_idx.empty() && ds_idx.size() < gn);
    const size_t out_n = do_ds ? ds_idx.size() : gn;
    auto pick_ds = [&](const std::vector<double>& src) -> std::vector<double> {
        if (!do_ds) return src;
        std::vector<double> dst(ds_idx.size());
        for (size_t i = 0; i < ds_idx.size(); ++i) dst[i] = src[ds_idx[i]];
        return dst;
    };

    const double max_gap_s = std::max(1.0, 4.0 * dt);
    const double t_lo = proc.original_time_s.front(), t_hi = proc.original_time_s.back();

    for (const auto& sk : cfg.signal_keys) {
        const std::vector<double>* tp = nullptr; std::string lbl, pfx;
        if (sk == "MotionCorrected" || sk == "analysis") {
            tp = &proc.analysis_trace; lbl = proc.analysis_label;
            pfx = "MotionCorrected";
        } else if (proc.corrected_traces.count(sk)) {
            tp = &proc.corrected_traces.at(sk); lbl = "Corrected " + sk; pfx = sk;
        } else continue;

        std::vector<double> ft, fy;
        for (size_t i = 0; i < proc.original_time_s.size(); ++i) {
            if (std::isfinite(proc.original_time_s[i]) && std::isfinite((*tp)[i])) {
                if (!ft.empty() && proc.original_time_s[i] == ft.back()) fy.back() = (*tp)[i];
                else { ft.push_back(proc.original_time_s[i]); fy.push_back((*tp)[i]); }
            }
        }

        EventSignalResult esr; esr.signal_key = sk; esr.signal_label = lbl; esr.export_prefix = pfx;

        // Whole-trace baseline statistics (baseline window chosen in the Trace tab).
        if (cfg.use_trace_baseline) {
            std::vector<double> braw;
            if (cfg.trace_baseline_end_min > cfg.trace_baseline_start_min) {
                for (size_t i = 0; i < proc.relative_time_min.size(); ++i) {
                    const double tm = proc.relative_time_min[i];
                    if (tm >= cfg.trace_baseline_start_min - 1e-9 && tm <= cfg.trace_baseline_end_min + 1e-9 &&
                        std::isfinite((*tp)[i])) {
                        braw.push_back((*tp)[i]);
                    }
                }
            }
            if (braw.size() >= 20) {
                const double g_f0 = nan_mean(braw);
                if (std::isfinite(g_f0) && std::abs(g_f0) > 1e-12) {
                    std::vector<double> gd;
                    gd.reserve(braw.size());
                    for (double v : braw) gd.push_back(100.0 * (v - g_f0) / g_f0);
                    esr.trace_baseline_f0 = g_f0;
                    esr.trace_baseline_dff_mean = nan_mean(gd);
                    esr.trace_baseline_dff_sd = nan_std(gd, 1);
                }
            }
            if (!(std::isfinite(esr.trace_baseline_f0) && std::isfinite(esr.trace_baseline_dff_sd) &&
                  esr.trace_baseline_dff_sd > 1e-12)) {
                esr.skipped_reasons.push_back(
                    "Trace baseline window has too few samples or zero SD; per-trial baseline was used instead.");
                esr.trace_baseline_f0 = kNaN;
                esr.trace_baseline_dff_mean = kNaN;
                esr.trace_baseline_dff_sd = kNaN;
            }
        }
        const bool use_global_baseline = std::isfinite(esr.trace_baseline_f0);

        int tnum = 0;
        for (size_t mi = 0; mi < cfg.selected_markers.size(); ++mi) {
            const auto& m = cfg.selected_markers[mi];
            double ms = m.time_min * 60.0;
            if (ms - cfg.pre_seconds < t_lo - 1e-6 || ms + cfg.post_seconds > t_hi + 1e-6) continue;
            if (longest_gap_inside(ft, ms - cfg.pre_seconds, ms + cfg.post_seconds) > max_gap_s) continue;
            std::vector<double> qt(gn);
            for (size_t k = 0; k < gn; ++k) qt[k] = ms + res.relative_time_s[k];
            auto ic = linear_interp(qt, ft, fy, false, -1.0);
            std::vector<double> bc; for (size_t bi : base_idx) bc.push_back(ic[bi]);
            double f0 = nan_mean(bc);
            if (use_global_baseline) f0 = esr.trace_baseline_f0;
            if (!(std::isfinite(f0) && std::abs(f0) > 1e-12)) continue;
            std::vector<double> dff(gn), bdff;
            for (size_t k = 0; k < gn; ++k) dff[k] = 100.0 * (ic[k] - f0) / f0;
            for (size_t bi : base_idx) bdff.push_back(dff[bi]);
            double osd = nan_std(bdff, 1);
            esr.trials.push_back({++tnum, mi + 1, m.id, m.name, m.time_min, m.duration_s, f0, osd, osd, bdff.size(), std::move(ic), std::move(dff), {}});
        }

        double num = 0.0, den = 0.0;
        for (const auto& td : esr.trials) {
            if (std::isfinite(td.baseline_dff_sd_own) && td.baseline_dff_n > 1) {
                double df = static_cast<double>(td.baseline_dff_n - 1);
                num += df * td.baseline_dff_sd_own * td.baseline_dff_sd_own; den += df;
            }
        }
        if (den > 0.0) esr.pooled_baseline_sd = std::sqrt(num / den);
        if (use_global_baseline) esr.pooled_baseline_sd = esr.trace_baseline_dff_sd;

        for (auto& td : esr.trials) {
            double sd = cfg.pool_baseline_sd ? esr.pooled_baseline_sd : td.baseline_dff_sd_own;
            if (use_global_baseline) sd = esr.trace_baseline_dff_sd;
            td.baseline_dff_sd = sd; td.zscore.assign(gn, kNaN);
            if (std::isfinite(sd) && sd > 1e-12) {
                double bm = 0.0; for (size_t bi : base_idx) bm += td.dff_percent[bi]; bm /= static_cast<double>(base_idx.size());
                if (use_global_baseline) bm = esr.trace_baseline_dff_mean;
                for (size_t k = 0; k < gn; ++k) td.zscore[k] = (td.dff_percent[k] - bm) / sd;
            }
        }

        // Compute Z-score of average dF/F0 BEFORE post-smoothing/downsampling so baseline SD is never biased
        std::vector<double> full_z_of_avg(gn, kNaN);
        if (!esr.trials.empty()) {
            std::vector<double> full_dff_mean(gn, kNaN), vd(esr.trials.size());
            for (size_t k = 0; k < gn; ++k) {
                for (size_t t = 0; t < esr.trials.size(); ++t) vd[t] = esr.trials[t].dff_percent[k];
                full_dff_mean[k] = nan_mean(vd);
            }
            std::vector<double> ab; for (size_t bi : base_idx) ab.push_back(full_dff_mean[bi]);
            double abm = nan_mean(ab), absd = nan_std(ab, 1);
            if (use_global_baseline) { abm = esr.trace_baseline_dff_mean; absd = esr.trace_baseline_dff_sd; }
            if (std::isfinite(absd) && absd > 1e-12)
                for (size_t k = 0; k < gn; ++k) if (std::isfinite(full_dff_mean[k])) full_z_of_avg[k] = (full_dff_mean[k] - abm) / absd;
        }

        // Apply post-calculation smoothing & downsampling AFTER dF/F0 and Z-score computation
        if (do_smooth || do_ds) {
            for (auto& td : esr.trials) {
                if (do_smooth) {
                    td.corrected = apply_display_smoothing(td.corrected, grid_fs_hz, cfg.smooth_s);
                    td.dff_percent = apply_display_smoothing(td.dff_percent, grid_fs_hz, cfg.smooth_s);
                    td.zscore = apply_display_smoothing(td.zscore, grid_fs_hz, cfg.smooth_s);
                }
                if (do_ds) {
                    td.corrected = pick_ds(td.corrected);
                    td.dff_percent = pick_ds(td.dff_percent);
                    td.zscore = pick_ds(td.zscore);
                }
            }
            if (do_smooth) full_z_of_avg = apply_display_smoothing(full_z_of_avg, grid_fs_hz, cfg.smooth_s);
            if (do_ds) full_z_of_avg = pick_ds(full_z_of_avg);
        }

        esr.corrected_mean.assign(out_n, kNaN); esr.corrected_sem.assign(out_n, kNaN);
        esr.dff_mean.assign(out_n, kNaN); esr.dff_sem.assign(out_n, kNaN);
        esr.zscore_mean.assign(out_n, kNaN); esr.zscore_sem.assign(out_n, kNaN);
        esr.zscore_of_average = std::move(full_z_of_avg);
        if (!esr.trials.empty()) {
            std::vector<double> vc(esr.trials.size()), vd(esr.trials.size()), vz(esr.trials.size());
            for (size_t k = 0; k < out_n; ++k) {
                for (size_t t = 0; t < esr.trials.size(); ++t) { vc[t] = esr.trials[t].corrected[k]; vd[t] = esr.trials[t].dff_percent[k]; vz[t] = esr.trials[t].zscore[k]; }
                esr.corrected_mean[k] = nan_mean(vc); esr.corrected_sem[k] = nan_sem(vc);
                esr.dff_mean[k] = nan_mean(vd); esr.dff_sem[k] = nan_sem(vd);
                esr.zscore_mean[k] = nan_mean(vz); esr.zscore_sem[k] = nan_sem(vz);
            }
        }
        res.signal_order.push_back(sk);
        res.by_signal[sk] = std::move(esr);
    }
    if (do_ds) {
        res.relative_time_s = pick_ds(res.relative_time_s);
    }
    return res;
}

std::vector<size_t> compute_display_stride_indices(size_t n, double fs_hz, const RwdNormConfig& cfg) {
    std::vector<size_t> idx;
    if (n == 0) return idx;
    size_t step = 1;
    if (cfg.downsample_enabled && cfg.downsample_value > 0.0) {
        step = (cfg.downsample_mode == "seconds")
            ? std::max<size_t>(1, static_cast<size_t>(std::llround(cfg.downsample_value * fs_hz)))
            : std::max<size_t>(1, static_cast<size_t>(std::llround(cfg.downsample_value)));
    }
    for (size_t i = 0; i < n; i += step) idx.push_back(i);
    if (idx.back() != n - 1) idx.push_back(n - 1);
    return idx;
}

std::vector<double> apply_display_smoothing(const std::vector<double>& y, double fs_hz, double smooth_s) {
    if (!(std::isfinite(smooth_s) && smooth_s > 0.0) || y.empty()) return y;
    int win = std::max(1, static_cast<int>(std::llround(smooth_s * fs_hz)));
    return win <= 1 ? y : rolling_mean_centered(y, win);
}

std::filesystem::path export_rwd_tables_and_json(
    const RwdRecording& rec, const RwdProcessedData& proc, const RwdNormalizedData* norm,
    const RwdEventAnalysisResult* events, const std::vector<RwdMarker>& working_markers,
    const RwdExportOptions& opts, std::vector<std::string>* out_written_files) {
    auto analysis_root = get_analysis_directory(rec.folder);
    std::filesystem::create_directories(analysis_root);
    std::string animal_id = rec.folder.filename().string();
    if (animal_id.empty()) animal_id = "Animal";
    std::string fixed_name = make_pretreatment_output_folder_name(
        animal_id, proc.applied_config.source_channel, proc.applied_config.analysis_wavelength);
    std::string bname = opts.output_folder_name.empty() ? fixed_name : sanitize_filename(opts.output_folder_name);
    // Write directly to fixed output folder (output_<AnimalID>_<Channel>_<Wavelength>) so re-exports stay clean without _2/_3 duplicates!
    auto out_dir = analysis_root / bname;
    std::filesystem::create_directories(out_dir);
    auto rf = [&](const std::filesystem::path& p) { if (out_written_files) out_written_files->push_back(p.filename().string()); };

    RwdNormConfig dc = norm ? norm->config : RwdNormConfig{};
    auto idx = compute_display_stride_indices(proc.original_time_s.size(), proc.sample_rate_hz, dc);
    bool sm = (dc.display_smooth_s > 0.0);
    const auto& rel_s = norm ? norm->relative_time_s : proc.relative_time_s;
    const auto& rel_min = norm ? norm->relative_time_min : proc.relative_time_min;
    auto wv = [](std::ostringstream& os, double v) { if (std::isfinite(v)) os << v; };

    if (opts.export_corrected_csv) {
        std::map<std::string, std::vector<double>> sc;
        for (const auto& wl : proc.wavelengths) sc[wl] = apply_display_smoothing(proc.corrected_traces.at(wl), proc.sample_rate_hz, dc.display_smooth_s);
        auto sa = apply_display_smoothing(proc.analysis_trace, proc.sample_rate_hz, dc.display_smooth_s);
        std::ostringstream csv; csv << std::setprecision(8) << "relative_time_s,relative_time_min,original_time_s,original_time_min";
        for (const auto& wl : proc.wavelengths) { csv << ",corrected_" << wl; if (sm) csv << ",corrected_" << wl << "_unsmoothed"; }
        csv << ",MotionCorrected" << (sm ? ",MotionCorrected_unsmoothed\n" : "\n");
        for (size_t i : idx) {
            csv << rel_s[i] << "," << rel_min[i] << "," << proc.original_time_s[i] << "," << proc.original_time_min[i];
            for (const auto& wl : proc.wavelengths) { csv << ","; wv(csv, sc[wl][i]); if (sm) { csv << ","; wv(csv, proc.corrected_traces.at(wl)[i]); } }
            csv << ","; wv(csv, sa[i]); if (sm) { csv << ","; wv(csv, proc.analysis_trace[i]); }
            csv << "\n";
        }
        auto p = out_dir / "corrected_fluorescence_trace.csv"; write_file_atomic(p, csv.str()); rf(p);
    }

    if (norm && opts.export_dff_csv) {
        auto sm_m = apply_display_smoothing(norm->dff_percent, proc.sample_rate_hz, dc.display_smooth_s);
        std::map<std::string, std::vector<double>> sm_w;
        for (const auto& wl : proc.wavelengths) sm_w[wl] = apply_display_smoothing(norm->dff_by_wl.at(wl), proc.sample_rate_hz, dc.display_smooth_s);
        std::ostringstream csv; csv << std::setprecision(8) << "relative_time_s,relative_time_min,original_time_s,original_time_min,dff_percent";
        if (sm) csv << ",dff_percent_unsmoothed";
        for (const auto& wl : proc.wavelengths) { csv << ",dff_" << wl << "_percent"; if (sm) csv << ",dff_" << wl << "_percent_unsmoothed"; }
        csv << "\n";
        for (size_t i : idx) {
            csv << rel_s[i] << "," << rel_min[i] << "," << proc.original_time_s[i] << "," << proc.original_time_min[i] << ",";
            wv(csv, sm_m[i]); if (sm) { csv << ","; wv(csv, norm->dff_percent[i]); }
            for (const auto& wl : proc.wavelengths) { csv << ","; wv(csv, sm_w[wl][i]); if (sm) { csv << ","; wv(csv, norm->dff_by_wl.at(wl)[i]); } }
            csv << "\n";
        }
        auto p = out_dir / "dFF0_trace.csv"; write_file_atomic(p, csv.str()); rf(p);
    }

    if (norm && opts.export_zscore_csv) {
        auto sm_m = apply_display_smoothing(norm->zscore, proc.sample_rate_hz, dc.display_smooth_s);
        std::map<std::string, std::vector<double>> sm_w;
        for (const auto& wl : proc.wavelengths) sm_w[wl] = apply_display_smoothing(norm->zscore_by_wl.at(wl), proc.sample_rate_hz, dc.display_smooth_s);
        std::ostringstream csv; csv << std::setprecision(8) << "relative_time_s,relative_time_min,original_time_s,original_time_min,zscore";
        if (sm) csv << ",zscore_unsmoothed";
        for (const auto& wl : proc.wavelengths) { csv << ",zscore_" << wl; if (sm) csv << ",zscore_" << wl << "_unsmoothed"; }
        csv << "\n";
        for (size_t i : idx) {
            csv << rel_s[i] << "," << rel_min[i] << "," << proc.original_time_s[i] << "," << proc.original_time_min[i] << ",";
            wv(csv, sm_m[i]); if (sm) { csv << ","; wv(csv, norm->zscore[i]); }
            for (const auto& wl : proc.wavelengths) { csv << ","; wv(csv, sm_w[wl][i]); if (sm) { csv << ","; wv(csv, norm->zscore_by_wl.at(wl)[i]); } }
            csv << "\n";
        }
        auto p = out_dir / "zscore_trace.csv"; write_file_atomic(p, csv.str()); rf(p);
    }

    if (events && !events->signal_order.empty()) {
        bool msig = events->signal_order.size() > 1;
        if (opts.export_event_avg_csv) {
            std::ostringstream csv; csv << std::setprecision(8) << "relative_time_s";
            for (const auto& sk : events->signal_order) {
                std::string pfx = msig ? (events->by_signal.at(sk).export_prefix + "_") : "";
                csv << "," << pfx << "n_trials," << pfx << "corrected_signal_mean," << pfx << "corrected_signal_sem,"
                    << pfx << "dff_percent_mean," << pfx << "dff_percent_sem," << pfx << "zscore_mean," << pfx << "zscore_sem," << pfx << "zscore_of_average";
            }
            csv << "\n";
            for (size_t k = 0; k < events->relative_time_s.size(); ++k) {
                csv << events->relative_time_s[k];
                for (const auto& sk : events->signal_order) {
                    const auto& e = events->by_signal.at(sk);
                    csv << "," << e.trials.size() << ","; wv(csv, e.corrected_mean[k]); csv << ","; wv(csv, e.corrected_sem[k]);
                    csv << ","; wv(csv, e.dff_mean[k]); csv << ","; wv(csv, e.dff_sem[k]);
                    csv << ","; wv(csv, e.zscore_mean[k]); csv << ","; wv(csv, e.zscore_sem[k]); csv << ","; wv(csv, e.zscore_of_average[k]);
                }
                csv << "\n";
            }
            auto p = out_dir / "event_aligned_average.csv"; write_file_atomic(p, csv.str()); rf(p);
        }
        if (opts.export_event_dff_csv || opts.export_event_zscore_csv) {
            std::set<std::string> mnames;
            for (const auto& sk : events->signal_order) for (const auto& td : events->by_signal.at(sk).trials) mnames.insert(td.marker_name);
            for (const auto& mn : mnames) {
                std::string smn = sanitize_filename(mn);
                struct RT { std::string pfx; const EventTrialData* td; };
                std::vector<RT> matched;
                for (const auto& sk : events->signal_order) {
                    const auto& e = events->by_signal.at(sk);
                    // Always include signal prefix (MotionCorrected_, 470_, 410_, 560_) so Batch Analysis can pick any wavelength unambiguously!
                    std::string pfx = e.export_prefix + "_";
                    for (const auto& td : e.trials) {
                        if (td.marker_name == mn) matched.push_back({pfx, &td});
                    }
                }
                if (opts.export_event_dff_csv) {
                    std::ostringstream csv;
                    csv << std::setprecision(8) << "Time_s";
                    for (const auto& rt : matched) { char c[64]; std::snprintf(c, sizeof(c), "%sdF/F0_trial%02d", rt.pfx.c_str(), rt.td->trial_index); csv << "," << c; }
                    csv << "\n";
                    for (size_t k = 0; k < events->relative_time_s.size(); ++k) {
                        csv << events->relative_time_s[k];
                        for (const auto& rt : matched) { csv << ","; wv(csv, rt.td->dff_percent[k]); }
                        csv << "\n";
                    }
                    auto tp = out_dir / ("event_trials_" + smn + "_dFF0.csv");
                    write_file_atomic(tp, csv.str()); rf(tp);
                }
                if (opts.export_event_zscore_csv) {
                    std::ostringstream csv;
                    csv << std::setprecision(8) << "Time_s";
                    for (const auto& rt : matched) { char c[64]; std::snprintf(c, sizeof(c), "%sZ-score_trial%02d", rt.pfx.c_str(), rt.td->trial_index); csv << "," << c; }
                    csv << "\n";
                    for (size_t k = 0; k < events->relative_time_s.size(); ++k) {
                        csv << events->relative_time_s[k];
                        for (const auto& rt : matched) { csv << ","; wv(csv, rt.td->zscore[k]); }
                        csv << "\n";
                    }
                    auto tp = out_dir / ("event_trials_" + smn + "_zscore.csv");
                    write_file_atomic(tp, csv.str()); rf(tp);
                }
            }
        }
    }

    // Always write analysis_params.json with complete reproducible snapshot so Batch Analysis
    // AND Single-Trace saved-analysis reload/edit both work seamlessly per channel!
    {
        nlohmann::json meta;
        meta["schema_version"] = "1.1";
        meta["export_time"] = current_timestamp_str();
        meta["animal_id"] = animal_id;
        meta["recording_folder"] = rec.folder.string();
        meta["source_type"] = rec.source_type;
        meta["source_fingerprint"] = rec.source_fingerprint;
        meta["channel"] = proc.applied_config.source_channel;
        meta["analysis_wavelength"] = proc.applied_config.analysis_wavelength;
        meta["reference_wavelength"] = proc.applied_config.reference_wavelength;
        meta["wavelengths"] = proc.wavelengths;
        meta["combine_mode"] = proc.applied_config.combine_mode;
        meta["bleaching_form"] = proc.applied_config.bleaching_form;
        meta["valid_range_min"] = {proc.applied_config.range_start_min, proc.applied_config.range_end_min};
        meta["sample_rate_hz"] = proc.sample_rate_hz;
        meta["processing"] = processing_config_to_json(proc.applied_config);

        nlohmann::json j_fits = nlohmann::json::object();
        for (const auto& [wl, fr] : proc.fit_results) j_fits[wl] = fr.to_json();
        meta["fit_parameters"] = j_fits;

        if (!rec.applied_qc.empty()) {
            nlohmann::json j_art = nlohmann::json::array();
            for (const auto& a : rec.applied_qc.artifact_removals) {
                j_art.push_back({{"start_min", a.start_min}, {"end_min", a.end_min}, {"note", a.note}});
            }
            nlohmann::json j_jmp = nlohmann::json::array();
            for (const auto& j : rec.applied_qc.jump_corrections) {
                j_jmp.push_back({
                    {"channel", j.channel},
                    {"wavelength", j.wavelength},
                    {"baseline_start_min", j.baseline_start_min},
                    {"baseline_end_min", j.baseline_end_min},
                    {"jump_start_min", j.jump_start_min},
                    {"jump_end_min", j.jump_end_min},
                    {"apply_to_end", j.apply_to_end},
                    {"note", j.note}
                });
            }
            meta["data_qc"] = {{"artifact_removals", j_art}, {"jump_corrections", j_jmp}};
        }

        if (norm) {
            meta["norm_config"] = {
                {"baseline_start_min", norm->config.baseline_start_min},
                {"baseline_end_min", norm->config.baseline_end_min},
                {"zero_time_min", norm->config.zero_time_min.has_value() ? json_num(*norm->config.zero_time_min) : nlohmann::json(nullptr)},
                {"display_smooth_s", norm->config.display_smooth_s},
                {"downsample_enabled", norm->config.downsample_enabled},
                {"downsample_mode", norm->config.downsample_mode},
                {"downsample_value", norm->config.downsample_value}
            };
        }

        auto markers_to_json = [](const std::vector<RwdMarker>& ms) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& m : ms) {
                arr.push_back({{"id", m.id}, {"time_min", m.time_min}, {"duration_s", m.duration_s}, {"name", m.name}, {"source", m.source}});
            }
            return arr;
        };
        meta["working_markers"] = markers_to_json(working_markers);
        if (!opts.raw_working_markers.empty()) {
            meta["raw_working_markers"] = markers_to_json(opts.raw_working_markers);
        }

        nlohmann::json j_off = nlohmann::json::object();
        for (const auto& [w, v] : proc.applied_config.offsets) j_off[w] = v;
        meta["offsets"] = j_off;
        nlohmann::json j_f0 = nlohmann::json::object();
        for (const auto& [w, v] : proc.applied_config.fitting_baselines) j_f0[w] = v;
        meta["f0"] = j_f0;

        std::set<std::string> ev_names;
        std::map<std::string, std::vector<double>> ev_durs;
        if (events && !events->signal_order.empty()) {
            for (const auto& sk : events->signal_order) {
                for (const auto& td : events->by_signal.at(sk).trials) {
                    if (!td.marker_name.empty()) {
                        ev_names.insert(td.marker_name);
                        if (td.marker_duration_s > 0.0) ev_durs[td.marker_name].push_back(td.marker_duration_s);
                    }
                }
            }
            meta["event_window_s"] = {
                {"pre", events->config.pre_seconds},
                {"post", events->config.post_seconds},
                {"baseline", events->config.baseline_seconds}
            };
            meta["event_post_processing"] = {
                {"smooth_s", events->config.smooth_s},
                {"downsample_enabled", events->config.downsample_enabled},
                {"downsample_mode", events->config.downsample_mode},
                {"downsample_value", events->config.downsample_value},
                {"output_points", events->relative_time_s.size()}
            };
            std::vector<std::string> ev_marker_names_list(ev_names.begin(), ev_names.end());
            meta["event_config"] = {
                {"pre_seconds", events->config.pre_seconds},
                {"post_seconds", events->config.post_seconds},
                {"baseline_seconds", events->config.baseline_seconds},
                {"use_trace_baseline", events->config.use_trace_baseline},
                {"trace_baseline_start_min", events->config.trace_baseline_start_min},
                {"trace_baseline_end_min", events->config.trace_baseline_end_min},
                {"pool_baseline_sd", events->config.pool_baseline_sd},
                {"average_z_mode", events->config.average_z_mode},
                {"smooth_s", events->config.smooth_s},
                {"downsample_enabled", events->config.downsample_enabled},
                {"downsample_mode", events->config.downsample_mode},
                {"downsample_value", events->config.downsample_value},
                {"signal_keys", events->config.signal_keys},
                {"selected_marker_names", ev_marker_names_list},
                {"heatmap_colormap", opts.heatmap_colormap},
                {"heatmap_auto_scale", opts.heatmap_auto_scale},
                {"heatmap_vmin", opts.heatmap_vmin},
                {"heatmap_vmax", opts.heatmap_vmax}
            };
            std::vector<std::string> exp_sigs;
            for (const auto& sk : events->signal_order) {
                exp_sigs.push_back(events->by_signal.at(sk).export_prefix);
            }
            meta["exported_signals"] = exp_sigs;
        }
        if (ev_names.empty()) {
            for (const auto& m : working_markers) {
                if (!m.name.empty()) {
                    ev_names.insert(m.name);
                    if (m.duration_s > 0.0) ev_durs[m.name].push_back(m.duration_s);
                }
            }
        }
        meta["events"] = std::vector<std::string>(ev_names.begin(), ev_names.end());
        nlohmann::json j_edurs = nlohmann::json::object();
        for (auto& [en, ds] : ev_durs) {
            double md = nan_median(ds);
            if (std::isfinite(md) && md > 0.0) j_edurs[en] = md;
        }
        meta["event_durations_s"] = j_edurs;

        std::vector<std::string> exp_metrics;
        if (opts.export_event_dff_csv) exp_metrics.push_back("dFF0");
        if (opts.export_event_zscore_csv) exp_metrics.push_back("zscore");
        meta["exported_metrics"] = exp_metrics;

        auto mp = out_dir / "analysis_params.json";
        write_file_atomic(mp, meta.dump(2));
        rf(mp);
    }

    return out_dir;
}

std::vector<SavedAnalysisSummary> discover_saved_analyses(const std::filesystem::path& rec_folder) {
    std::vector<SavedAnalysisSummary> out;
    if (rec_folder.empty()) return out;
    auto analysis_dir = get_analysis_directory(rec_folder);
    std::error_code ec;
    if (!std::filesystem::exists(analysis_dir, ec) || !std::filesystem::is_directory(analysis_dir, ec)) {
        return out;
    }

    auto try_add_json = [&](const std::filesystem::path& jp) {
        try {
            nlohmann::json j = nlohmann::json::parse(read_text_file_utf8(jp));
            if (!j.is_object()) return;
            SavedAnalysisSummary s;
            s.json_path = jp;
            s.folder_name = jp.parent_path().filename().string();
            s.export_time = j.value("export_time", std::string{});
            s.channel = j.value("channel", std::string{});
            s.analysis_wavelength = j.value("analysis_wavelength", std::string{});
            s.reference_wavelength = j.value("reference_wavelength", std::string("None"));
            s.combine_mode = canonical_combine_mode(j.value("combine_mode", std::string("Regression")));
            if (j.contains("processing") && j["processing"].is_object()) {
                s.has_full_snapshot = true;
                const auto& pr = j["processing"];
                if (s.channel.empty()) s.channel = pr.value("source_channel", std::string{});
                if (s.analysis_wavelength.empty()) s.analysis_wavelength = pr.value("analysis_wavelength", std::string{});
                if (s.reference_wavelength.empty()) s.reference_wavelength = pr.value("reference_wavelength", std::string("None"));
                if (pr.contains("combine_mode")) s.combine_mode = canonical_combine_mode(pr.value("combine_mode", s.combine_mode));
            }
            if (j.contains("events") && j["events"].is_array()) {
                for (const auto& ev : j["events"]) if (ev.is_string()) s.events.push_back(ev.get<std::string>());
            }
            if (j.contains("data_qc") && j["data_qc"].is_object()) {
                const auto& dq = j["data_qc"];
                bool has_a = dq.contains("artifact_removals") && dq["artifact_removals"].is_array() && !dq["artifact_removals"].empty();
                bool has_j = dq.contains("jump_corrections") && dq["jump_corrections"].is_array() && !dq["jump_corrections"].empty();
                s.has_qc = (has_a || has_j);
            }
            out.push_back(std::move(s));
        } catch (...) {}
    };

    for (const auto& entry : std::filesystem::directory_iterator(analysis_dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        auto ap = entry.path() / "analysis_params.json";
        if (std::filesystem::exists(ap, ec)) {
            try_add_json(ap);
            continue;
        }
        auto lp = entry.path() / "parameters_and_marker_edits.json";
        if (std::filesystem::exists(lp, ec)) {
            try_add_json(lp);
        }
    }

    // Sort newest export_time first (fallback to last_write_time)
    std::sort(out.begin(), out.end(), [](const SavedAnalysisSummary& a, const SavedAnalysisSummary& b) {
        if (!a.export_time.empty() && !b.export_time.empty() && a.export_time != b.export_time) {
            return a.export_time > b.export_time;
        }
        std::error_code e1, e2;
        auto ta = std::filesystem::last_write_time(a.json_path, e1);
        auto tb = std::filesystem::last_write_time(b.json_path, e2);
        if (!e1 && !e2 && ta != tb) return ta > tb;
        return a.folder_name < b.folder_name;
    });
    return out;
}

LoadedSavedAnalysis load_saved_rwd_analysis(const std::filesystem::path& json_path, const RwdRecording& current_rec) {
    nlohmann::json j = nlohmann::json::parse(read_text_file_utf8(json_path));
    if (!j.is_object()) throw std::runtime_error("Invalid saved analysis JSON: " + json_path.string());

    LoadedSavedAnalysis out;
    out.json_path = json_path;
    out.raw_json = j;
    out.export_time = j.value("export_time", std::string{});
    out.suggested_output_name = json_path.parent_path().filename().string();

    // 1. Parse Data QC rules if present
    if (j.contains("data_qc") && j["data_qc"].is_object()) {
        const auto& dq = j["data_qc"];
        if (dq.contains("artifact_removals") && dq["artifact_removals"].is_array()) {
            for (const auto& ja : dq["artifact_removals"]) {
                ArtifactRemoveInterval a;
                a.start_min = ja.value("start_min", 0.0);
                a.end_min = ja.value("end_min", 0.0);
                a.note = ja.value("note", std::string{});
                if (std::isfinite(a.start_min) && std::isfinite(a.end_min) && a.end_min > a.start_min) {
                    out.qc_config.artifact_removals.push_back(std::move(a));
                }
            }
        }
        if (dq.contains("jump_corrections") && dq["jump_corrections"].is_array()) {
            for (const auto& jj : dq["jump_corrections"]) {
                SignalJumpCorrection jc;
                jc.channel = jj.value("channel", std::string("All"));
                jc.wavelength = jj.value("wavelength", std::string("All"));
                jc.baseline_start_min = jj.value("baseline_start_min", 0.0);
                jc.baseline_end_min = jj.value("baseline_end_min", 0.0);
                jc.jump_start_min = jj.value("jump_start_min", 0.0);
                jc.jump_end_min = jj.value("jump_end_min", 0.0);
                jc.apply_to_end = jj.value("apply_to_end", false);
                jc.note = jj.value("note", std::string{});
                out.qc_config.jump_corrections.push_back(std::move(jc));
            }
        }
    }

    // 2. Parse processing config (supports v1.1 full "processing", v1.0 flat analysis_params.json, and legacy format)
    if (j.contains("processing") && j["processing"].is_object()) {
        out.config = processing_config_from_json(j["processing"], current_rec);
    } else if (j.contains("channel") || j.contains("analysis_wavelength") || j.contains("offsets")) {
        RwdProcessingConfig cfg;
        cfg.source_channel = j.value("channel", current_rec.channel_names.empty() ? std::string("CH1") : current_rec.channel_names.front());
        if (!current_rec.channel_wavelengths.count(cfg.source_channel) && !current_rec.channel_names.empty()) {
            cfg.source_channel = current_rec.channel_names.front();
        }
        cfg.range_start_min = current_rec.time_min.empty() ? 0.0 : current_rec.time_min.front();
        cfg.range_end_min = current_rec.time_min.empty() ? 0.0 : current_rec.time_min.back();
        if (j.contains("valid_range_min") && j["valid_range_min"].is_array() && j["valid_range_min"].size() == 2) {
            double a = j["valid_range_min"][0].get<double>();
            double b = j["valid_range_min"][1].get<double>();
            if (std::isfinite(a) && std::isfinite(b) && b > a) {
                cfg.range_start_min = a;
                cfg.range_end_min = b;
            }
        }
        cfg.analysis_wavelength = j.value("analysis_wavelength", std::string("470"));
        cfg.reference_wavelength = j.value("reference_wavelength", std::string("410"));
        cfg.combine_mode = canonical_combine_mode(j.value("combine_mode", std::string("Regression")));
        cfg.bleaching_form = j.value("bleaching_form", std::string("additive"));
        if (j.contains("offsets") && j["offsets"].is_object()) {
            for (const auto& [w, v] : j["offsets"].items()) if (v.is_number()) cfg.offsets[w] = v.get<double>();
        }
        if (j.contains("f0") && j["f0"].is_object()) {
            for (const auto& [w, v] : j["f0"].items()) if (v.is_number()) cfg.fitting_baselines[w] = v.get<double>();
        }
        if (current_rec.channel_wavelengths.count(cfg.source_channel)) {
            for (const auto& wl : current_rec.channel_wavelengths.at(cfg.source_channel)) {
                if (!cfg.fit_models.count(wl)) cfg.fit_models[wl] = "double_exponential";
                if (!cfg.baseline_modes.count(wl)) cfg.baseline_modes[wl] = "fit_constant";
                if (!cfg.fit_betas.count(wl)) cfg.fit_betas[wl] = 8.0;
                if (!cfg.fit_smoothing_s.count(wl)) cfg.fit_smoothing_s[wl] = -1.0;
            }
        }
        out.config = std::move(cfg);
    } else {
        throw std::runtime_error("Unrecognized analysis JSON format: " + json_path.string());
    }

    // 3. Parse fingerprint & saved fit parameters
    if (j.contains("source_fingerprint") && j["source_fingerprint"].is_string()) {
        std::string fp = j["source_fingerprint"].get<std::string>();
        if (!fp.empty() && !current_rec.source_fingerprint.empty()) {
            // Compare base raw file fingerprint (strip any |QC: suffix)
            auto base_fp = [](const std::string& s) {
                auto p = s.find("|QC:");
                return (p == std::string::npos) ? s : s.substr(0, p);
            };
            out.fingerprint_matches = (base_fp(fp) == base_fp(current_rec.source_fingerprint));
        }
    }
    if (j.contains("fit_parameters") && j["fit_parameters"].is_object()) {
        for (const auto& [wl, jf] : j["fit_parameters"].items()) {
            if (jf.is_object()) out.saved_fits[wl] = BleachingFitResult::from_json(wl, jf);
        }
    }

    // 4. Parse normalization config (v1.1 "norm_config" or legacy "fit_details.normalization" + "display_processing")
    if (j.contains("norm_config") && j["norm_config"].is_object()) {
        const auto& nc = j["norm_config"];
        out.norm_config.baseline_start_min = nc.value("baseline_start_min", 0.0);
        out.norm_config.baseline_end_min = nc.value("baseline_end_min", 1.0);
        if (nc.contains("zero_time_min") && nc["zero_time_min"].is_number()) out.norm_config.zero_time_min = nc["zero_time_min"].get<double>();
        out.norm_config.display_smooth_s = nc.value("display_smooth_s", 0.0);
        out.norm_config.downsample_enabled = nc.value("downsample_enabled", false);
        out.norm_config.downsample_mode = nc.value("downsample_mode", std::string("points"));
        out.norm_config.downsample_value = nc.value("downsample_value", 1.0);
        out.has_norm_config = true;
    }
    if (j.contains("fit_details") && j["fit_details"].is_object()) {
        const auto& fd = j["fit_details"];
        if (fd.contains("source_fingerprint") && fd["source_fingerprint"].is_string()) {
            std::string fp = fd["source_fingerprint"].get<std::string>();
            if (!fp.empty() && !current_rec.source_fingerprint.empty()) out.fingerprint_matches = (fp == current_rec.source_fingerprint);
        }
        if (!out.has_norm_config && fd.contains("normalization") && fd["normalization"].is_object()) {
            const auto& jn = fd["normalization"];
            out.norm_config.baseline_start_min = jn.value("baseline_start_min", 0.0);
            out.norm_config.baseline_end_min = jn.value("baseline_end_min", 1.0);
            if (jn.contains("zero_time_min") && jn["zero_time_min"].is_number()) out.norm_config.zero_time_min = jn["zero_time_min"].get<double>();
            out.has_norm_config = true;
        }
        if (out.saved_fits.empty() && fd.contains("fit_parameters") && fd["fit_parameters"].is_object()) {
            for (const auto& [wl, jf] : fd["fit_parameters"].items())
                if (jf.is_object()) out.saved_fits[wl] = BleachingFitResult::from_json(wl, jf);
        }
    }
    if (j.contains("display_processing") && j["display_processing"].is_object()) {
        const auto& dp = j["display_processing"];
        out.norm_config.display_smooth_s = dp.value("smooth_seconds", 0.0);
        out.norm_config.downsample_enabled = dp.value("downsample_enabled", false);
        out.norm_config.downsample_mode = dp.value("downsample_mode", std::string("points"));
        out.norm_config.downsample_value = dp.value("downsample_value", 1.0);
    }

    // 5. Parse Event config (v1.1 "event_config" or v1.0 "event_window_s" + "event_post_processing")
    if (j.contains("event_config") && j["event_config"].is_object()) {
        const auto& ec = j["event_config"];
        out.has_event_config = true;
        out.event_pre_s = ec.value("pre_seconds", 5.0);
        out.event_post_s = ec.value("post_seconds", 30.0);
        out.event_base_s = ec.value("baseline_seconds", 5.0);
        out.event_trace_baseline = ec.value("use_trace_baseline", false);
        if (out.event_trace_baseline && ec.contains("trace_baseline_start_min") && ec.contains("trace_baseline_end_min")) {
            out.norm_config.baseline_start_min = ec.value("trace_baseline_start_min", out.norm_config.baseline_start_min);
            out.norm_config.baseline_end_min = ec.value("trace_baseline_end_min", out.norm_config.baseline_end_min);
        }
        out.event_pooled_sd = ec.value("pool_baseline_sd", false);
        out.event_z_mode = ec.value("average_z_mode", std::string("mean_of_trials"));
        out.event_smooth_s = ec.value("smooth_s", 0.0);
        out.event_downsample_enabled = ec.value("downsample_enabled", false);
        out.event_downsample_mode = ec.value("downsample_mode", std::string("points"));
        out.event_downsample_value = ec.value("downsample_value", 1.0);
        if (ec.contains("signal_keys") && ec["signal_keys"].is_array()) {
            out.event_signal_keys = ec["signal_keys"].get<std::vector<std::string>>();
        }
        if (ec.contains("selected_marker_names") && ec["selected_marker_names"].is_array()) {
            out.event_marker_names = ec["selected_marker_names"].get<std::vector<std::string>>();
        }
        out.event_heatmap_cmap = ec.value("heatmap_colormap", std::string("bgy"));
        out.event_heatmap_auto = ec.value("heatmap_auto_scale", true);
        out.event_heatmap_vmin = ec.value("heatmap_vmin", -5.0);
        out.event_heatmap_vmax = ec.value("heatmap_vmax", 5.0);
    } else if (j.contains("event_window_s") && j["event_window_s"].is_object()) {
        const auto& ew = j["event_window_s"];
        out.has_event_config = true;
        out.event_pre_s = ew.value("pre", 5.0);
        out.event_post_s = ew.value("post", 30.0);
        out.event_base_s = ew.value("baseline", 5.0);
        if (j.contains("event_post_processing") && j["event_post_processing"].is_object()) {
            const auto& ep = j["event_post_processing"];
            out.event_smooth_s = ep.value("smooth_s", 0.0);
            out.event_downsample_enabled = ep.value("downsample_enabled", false);
            out.event_downsample_mode = ep.value("downsample_mode", std::string("points"));
            out.event_downsample_value = ep.value("downsample_value", 1.0);
        }
        if (j.contains("events") && j["events"].is_array()) {
            for (const auto& ev : j["events"]) if (ev.is_string()) out.event_marker_names.push_back(ev.get<std::string>());
        }
    }

    // 6. Restore markers (prefer raw_working_markers if QC present, else working_markers, else legacy marker_edits)
    auto parse_marker_arr = [](const nlohmann::json& arr) {
        std::vector<RwdMarker> ms;
        for (const auto& jm : arr) {
            if (!jm.is_object() || !jm.contains("time_min")) continue;
            ms.push_back({
                jm.value("id", std::string{}),
                jm.value("time_min", 0.0),
                jm.value("duration_s", 0.0),
                jm.value("name", std::string("Marker")),
                jm.value("source", std::string("original"))
            });
        }
        std::stable_sort(ms.begin(), ms.end(), [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
        return ms;
    };

    if (j.contains("raw_working_markers") && j["raw_working_markers"].is_array()) {
        out.restored_markers = parse_marker_arr(j["raw_working_markers"]);
        out.has_restored_markers = true;
    } else if (j.contains("working_markers") && j["working_markers"].is_array() && out.qc_config.artifact_removals.empty()) {
        out.restored_markers = parse_marker_arr(j["working_markers"]);
        out.has_restored_markers = true;
    } else if (j.contains("marker_edits") && j["marker_edits"].is_object()) {
        auto restored = current_rec.original_markers;
        const auto& me = j["marker_edits"];
        if (me.contains("deleted_original_markers") && me["deleted_original_markers"].is_array()) {
            for (const auto& dm : me["deleted_original_markers"]) {
                std::string did = dm.value("id", std::string{}), dnm = dm.value("name", std::string{});
                double dt = dm.value("time_min", kNaN);
                restored.erase(std::remove_if(restored.begin(), restored.end(), [&](const RwdMarker& m) {
                    return (!did.empty() && m.id == did) || (std::isfinite(dt) && m.name == dnm && std::abs(m.time_min - dt) < 1e-5);
                }), restored.end());
            }
        }
        if (me.contains("manual_markers") && me["manual_markers"].is_array()) {
            for (const auto& mm : me["manual_markers"]) {
                if (mm.contains("time_min") && mm["time_min"].is_number()) {
                    restored.push_back({mm.value("id", "manual_" + std::to_string(mm["time_min"].get<double>())),
                                        mm["time_min"].get<double>(), mm.value("duration_s", 0.0),
                                        mm.value("name", std::string("Manual")), mm.value("source", std::string("manual"))});
                }
            }
        }
        std::stable_sort(restored.begin(), restored.end(), [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
        out.restored_markers = std::move(restored);
        out.has_restored_markers = true;
    } else {
        out.restored_markers = current_rec.original_markers;
    }
    return out;
}

void apply_saved_analysis_to_session(SessionState& st, const LoadedSavedAnalysis& saved) {
    st.has_saved_config = true;
    st.qc_config = saved.qc_config;
    if (saved.has_restored_markers) {
        st.working_markers = saved.restored_markers;
    }
    st.processing_config = saved.config;
    if (saved.has_norm_config) {
        st.norm_config = saved.norm_config;
    }
    if (saved.has_event_config) {
        st.event_pre_s = saved.event_pre_s;
        st.event_post_s = saved.event_post_s;
        st.event_base_s = saved.event_base_s;
        st.event_pooled_sd = saved.event_pooled_sd;
        st.event_z_mode = saved.event_z_mode;
        st.event_smooth_s = saved.event_smooth_s;
        st.event_downsample_enabled = saved.event_downsample_enabled;
        st.event_downsample_mode = saved.event_downsample_mode;
        st.event_downsample_value = saved.event_downsample_value;
        st.event_has_result = true;
        st.event_signal_keys = saved.event_signal_keys;
        st.event_marker_names = saved.event_marker_names;
        st.event_heatmap_cmap = saved.event_heatmap_cmap;
        st.event_heatmap_auto = saved.event_heatmap_auto;
        st.event_heatmap_vmin = saved.event_heatmap_vmin;
        st.event_heatmap_vmax = saved.event_heatmap_vmax;
    } else {
        st.event_has_result = false;
    }
    st.saved_fits = saved.saved_fits;
    st.restored_analysis_source = saved.suggested_output_name;
}

std::vector<SavedAnalysisDiffRow> compare_rwd_configs(
    const RwdProcessingConfig& saved, const RwdProcessingConfig& current,
    std::vector<std::string>& out_reusable_wls, std::vector<std::string>& out_refit_wls,
    const LoadedSavedAnalysis* saved_meta) {
    std::vector<SavedAnalysisDiffRow> diffs;
    auto fm = [](double v) { char b[64]; std::snprintf(b, sizeof(b), "%.4f", v); return std::string(b); };
    bool gchg = false;
    if (saved.source_channel != current.source_channel) { diffs.push_back({"general", "Channel", saved.source_channel, current.source_channel}); gchg = true; }
    if (std::abs(saved.range_start_min - current.range_start_min) > 1e-3 || std::abs(saved.range_end_min - current.range_end_min) > 1e-3) {
        diffs.push_back({"general", "Valid Range (min)", fm(saved.range_start_min) + "-" + fm(saved.range_end_min), fm(current.range_start_min) + "-" + fm(current.range_end_min)});
        gchg = true;
    }
    if (saved.combine_mode != current.combine_mode) diffs.push_back({"general", "Correction Mode", saved.combine_mode, current.combine_mode});
    if (saved.bleaching_form != current.bleaching_form) diffs.push_back({"general", "Bleaching Model", saved.bleaching_form, current.bleaching_form});
    for (const auto& wl : kSupportedWavelengths) {
        if (!saved.fit_models.count(wl) && !current.fit_models.count(wl)) continue;
        bool wc = gchg;
        auto sm = saved.fit_models.count(wl) ? saved.fit_models.at(wl) : "";
        auto cm = current.fit_models.count(wl) ? current.fit_models.at(wl) : "";
        if (sm != cm) { diffs.push_back({wl, "Model", sm, cm}); wc = true; }
        double so = saved.offsets.count(wl) ? saved.offsets.at(wl) : 0.0, co = current.offsets.count(wl) ? current.offsets.at(wl) : 0.0;
        if (std::abs(so - co) > 1e-6) { diffs.push_back({wl, "Offset", fm(so), fm(co)}); wc = true; }
        double sb = saved.fitting_baselines.count(wl) ? saved.fitting_baselines.at(wl) : 0.0, cb = current.fitting_baselines.count(wl) ? current.fitting_baselines.at(wl) : 0.0;
        if (std::abs(sb - cb) > 1e-6) { diffs.push_back({wl, "Baseline", fm(sb), fm(cb)}); wc = true; }
        if (!wc && saved_meta && saved_meta->fingerprint_matches && saved_meta->saved_fits.count(wl)) out_reusable_wls.push_back(wl);
        else out_refit_wls.push_back(wl);
    }
    return diffs;
}

void seed_cache_from_session_fits(
    const std::map<std::string, BleachingFitResult>& saved_fits,
    const RwdRecording& rec, const RwdProcessingConfig& target_cfg, RwdFitCache& cache) {
    std::vector<double> crop_t_s;
    for (size_t i = 0; i < rec.time_min.size(); ++i)
        if (rec.time_min[i] >= target_cfg.range_start_min && rec.time_min[i] <= target_cfg.range_end_min) crop_t_s.push_back(rec.time_s[i]);
    if (crop_t_s.size() < 20) return;
    double x0 = crop_t_s.front();
    std::vector<double> x_shift(crop_t_s.size());
    for (size_t i = 0; i < crop_t_s.size(); ++i) x_shift[i] = crop_t_s[i] - x0;

    for (const auto& [wl, sfr] : saved_fits) {
        auto it_m = target_cfg.fit_models.find(wl);
        if (it_m == target_cfg.fit_models.end() || it_m->second != sfr.model) continue;
        BleachingFitResult rebuilt = sfr;
        bool ok = (rebuilt.fitted_curve.size() == x_shift.size());
        if (!ok) {
            rebuilt.fitted_curve.assign(x_shift.size(), kNaN);
            if (sfr.model == "none") { rebuilt.fitted_curve.assign(x_shift.size(), sfr.effective_baseline); ok = true; }
            else if (sfr.model == "linear" && std::isfinite(sfr.constant) && std::isfinite(sfr.slope)) {
                for (size_t i = 0; i < x_shift.size(); ++i) rebuilt.fitted_curve[i] = sfr.constant + sfr.slope * x_shift[i]; ok = true;
            } else if (sfr.model == "single_exponential" && std::isfinite(sfr.constant) && std::isfinite(sfr.amp1) && sfr.tau1 > 0.0) {
                for (size_t i = 0; i < x_shift.size(); ++i) rebuilt.fitted_curve[i] = sfr.constant + sfr.amp1 * std::exp(-x_shift[i] / sfr.tau1); ok = true;
            } else if (sfr.model == "double_exponential" && std::isfinite(sfr.constant) && std::isfinite(sfr.amp1) && sfr.tau1 > 0.0 && std::isfinite(sfr.amp2) && sfr.tau2 > 0.0) {
                for (size_t i = 0; i < x_shift.size(); ++i) rebuilt.fitted_curve[i] = sfr.constant + sfr.amp1 * std::exp(-x_shift[i] / sfr.tau1) + sfr.amp2 * std::exp(-x_shift[i] / sfr.tau2); ok = true;
            } else if (sfr.model == "penalized" && sfr.knot_t.size() >= 2 && sfr.knot_t.size() == sfr.knot_z.size()) {
                auto fz = linear_interp(x_shift, sfr.knot_t, sfr.knot_z, false, -1.0);
                for (size_t i = 0; i < x_shift.size(); ++i) rebuilt.fitted_curve[i] = std::exp(fz[i]); ok = true;
            }
        }
        if (ok) cache.put(cache.make_key(rec.source_fingerprint, target_cfg, wl), rebuilt);
    }
}

void seed_cache_from_saved_analysis(
    const LoadedSavedAnalysis& saved, const RwdRecording& rec, const RwdProcessingConfig& target_cfg, RwdFitCache& cache) {
    if (!saved.fingerprint_matches) return;
    seed_cache_from_session_fits(saved.saved_fits, rec, target_cfg, cache);
}

} // namespace aaplot

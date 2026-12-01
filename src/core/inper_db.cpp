#include "core/inper_db.hpp"
#include "core/math_utils.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

#include <nlohmann/json.hpp>
#include <sqlite3.h>

namespace aaplot {

namespace {

constexpr int8_t kB64Lut[256] = {
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
    52,53,54,55,56,57,58,59,60,61,-1,-1,-1, 0,-1,-1,
    -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
    15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
    -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
    41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
    -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
};

bool decode_b64_f64(const char* p, size_t n, double& out) {
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\r' || p[n - 1] == '\n')) --n;
    if (n != 12) {
        uint8_t bytes[16];
        size_t out_len = 0;
        uint32_t acc = 0;
        int bits = 0;
        for (size_t i = 0; i < n; ++i) {
            unsigned char c = static_cast<unsigned char>(p[i]);
            if (c == '=') break;
            int8_t v = kB64Lut[c];
            if (v < 0) return false;
            acc = (acc << 6) | static_cast<uint32_t>(v);
            bits += 6;
            if (bits >= 8) {
                bits -= 8;
                if (out_len < sizeof(bytes)) bytes[out_len++] = static_cast<uint8_t>((acc >> bits) & 0xFFu);
            }
        }
        if (out_len != 8) return false;
        std::memcpy(&out, bytes, 8);
        return true;
    }
    uint8_t b[9];
    for (int g = 0; g < 3; ++g) {
        int8_t v0 = kB64Lut[static_cast<unsigned char>(p[g * 4 + 0])];
        int8_t v1 = kB64Lut[static_cast<unsigned char>(p[g * 4 + 1])];
        int8_t v2 = kB64Lut[static_cast<unsigned char>(p[g * 4 + 2])];
        int8_t v3 = (g == 2 && p[11] == '=') ? 0 : kB64Lut[static_cast<unsigned char>(p[g * 4 + 3])];
        if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return false;
        uint32_t t = (uint32_t(v0) << 18) | (uint32_t(v1) << 12) | (uint32_t(v2) << 6) | uint32_t(v3);
        b[g * 3 + 0] = static_cast<uint8_t>((t >> 16) & 0xFFu);
        b[g * 3 + 1] = static_cast<uint8_t>((t >> 8) & 0xFFu);
        b[g * 3 + 2] = static_cast<uint8_t>(t & 0xFFu);
    }
    std::memcpy(&out, b, 8);
    return true;
}

int normalize_wavelength(int wl) { return wl == 561 ? 560 : wl; }

int wave_from_label(const std::string& label) {
    std::regex re("(\\d{3})");
    std::smatch m;
    return std::regex_search(label, m, re) ? normalize_wavelength(std::stoi(m[1].str())) : 0;
}

struct SqliteGuard { sqlite3* db = nullptr; ~SqliteGuard() { if (db) sqlite3_close(db); } };
struct StmtGuard { sqlite3_stmt* stmt = nullptr; ~StmtGuard() { if (stmt) sqlite3_finalize(stmt); } };

sqlite3* open_readonly(const std::filesystem::path& db_path) {
    sqlite3* db = nullptr;
    auto u8raw = db_path.u8string();
    std::string u8(reinterpret_cast<const char*>(u8raw.data()), u8raw.size());
    int rc = sqlite3_open_v2(u8.c_str(), &db, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK) {
        std::string err = db ? sqlite3_errmsg(db) : "unknown error";
        if (db) sqlite3_close(db);
        throw std::runtime_error("Cannot open SQLite database '" + u8 + "': " + err);
    }
    sqlite3_busy_timeout(db, 5000);
    return db;
}

std::vector<std::string> list_tables(sqlite3* db) {
    std::vector<std::string> names;
    StmtGuard st;
    if (sqlite3_prepare_v2(db, "SELECT name FROM sqlite_master WHERE type='table'", -1, &st.stmt, nullptr) != SQLITE_OK) return names;
    while (sqlite3_step(st.stmt) == SQLITE_ROW) {
        const unsigned char* txt = sqlite3_column_text(st.stmt, 0);
        if (txt) names.emplace_back(reinterpret_cast<const char*>(txt));
    }
    return names;
}

std::optional<int64_t> camera_ns_at(sqlite3* db, const std::string& table, const std::string& create_time) {
    if (create_time.empty()) return std::nullopt;
    int64_t min_id = 0, max_id = 0;
    {
        StmtGuard st;
        std::string sql = "SELECT MIN(Id), MAX(Id) FROM \"" + table + "\"";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) != SQLITE_OK ||
            sqlite3_step(st.stmt) != SQLITE_ROW || sqlite3_column_type(st.stmt, 0) == SQLITE_NULL) return std::nullopt;
        min_id = sqlite3_column_int64(st.stmt, 0);
        max_id = sqlite3_column_int64(st.stmt, 1);
    }
    int64_t lo = min_id, hi = max_id;
    std::optional<int64_t> best_ns;
    StmtGuard probe;
    std::string probe_sql = "SELECT CameraTime, CreateTime FROM \"" + table + "\" WHERE Id >= ? ORDER BY Id LIMIT 1";
    if (sqlite3_prepare_v2(db, probe_sql.c_str(), -1, &probe.stmt, nullptr) != SQLITE_OK) return std::nullopt;
    for (int iter = 0; iter < 64 && lo <= hi; ++iter) {
        int64_t mid = lo + (hi - lo) / 2;
        sqlite3_reset(probe.stmt);
        sqlite3_bind_int64(probe.stmt, 1, mid);
        if (sqlite3_step(probe.stmt) != SQLITE_ROW || sqlite3_column_type(probe.stmt, 0) == SQLITE_NULL ||
            sqlite3_column_type(probe.stmt, 1) == SQLITE_NULL) { hi = mid - 1; continue; }
        int64_t ns = sqlite3_column_int64(probe.stmt, 0);
        const char* ct = reinterpret_cast<const char*>(sqlite3_column_text(probe.stmt, 1));
        if ((ct ? std::string(ct) : "") <= create_time) { best_ns = ns; lo = mid + 1; }
        else hi = mid - 1;
    }
    return best_ns;
}

int64_t infer_scale_from_pair(int64_t cam_ns, int64_t raw_val) {
    if (cam_ns <= 0 || raw_val <= 0) return 1;
    double ratio = static_cast<double>(cam_ns) / static_cast<double>(raw_val);
    if (!(std::isfinite(ratio) && ratio > 0.0)) return 1;
    double lg = std::log10(ratio);
    int exp_i = static_cast<int>(std::llround(lg));
    if (exp_i >= 0 && exp_i <= 3 && std::abs(lg - static_cast<double>(exp_i)) <= 0.35) {
        int64_t s = 1;
        for (int i = 0; i < exp_i; ++i) s *= 10;
        return s;
    }
    return 1;
}

int64_t determine_timer_scale(sqlite3* db, const std::vector<std::string>& cam_tables, const std::vector<std::string>& all_tables) {
    std::string cam_table;
    int64_t cam_min = 0, cam_max = 0;
    for (const auto& ct : cam_tables) {
        StmtGuard st;
        std::string sql = "SELECT MIN(CameraTime), MAX(CameraTime) FROM \"" + ct + "\" WHERE CameraTime IS NOT NULL";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) == SQLITE_OK &&
            sqlite3_step(st.stmt) == SQLITE_ROW && sqlite3_column_type(st.stmt, 0) != SQLITE_NULL) {
            cam_table = ct;
            cam_min = sqlite3_column_int64(st.stmt, 0);
            cam_max = sqlite3_column_int64(st.stmt, 1);
            break;
        }
    }
    if (cam_table.empty()) return 1;

    std::vector<std::string> sources;
    if (std::find(all_tables.begin(), all_tables.end(), "Marker") != all_tables.end()) sources.push_back("Marker");
    std::vector<std::string> inputs;
    std::regex in_re("^Input\\d+$");
    for (const auto& t : all_tables) if (std::regex_match(t, in_re)) inputs.push_back(t);
    std::sort(inputs.begin(), inputs.end());
    sources.insert(sources.end(), inputs.begin(), inputs.end());

    for (const auto& src : sources) {
        StmtGuard st;
        std::string sql = "SELECT CreateTime, CameraTime FROM \"" + src + "\" WHERE CameraTime IS NOT NULL AND CameraTime > 0 LIMIT 5";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) != SQLITE_OK) continue;
        while (sqlite3_step(st.stmt) == SQLITE_ROW) {
            const char* ct = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 0));
            int64_t raw = sqlite3_column_int64(st.stmt, 1);
            if (!ct || raw <= 0) continue;
            auto cam_ns = camera_ns_at(db, cam_table, ct);
            if (cam_ns.has_value()) {
                int64_t sc = infer_scale_from_pair(*cam_ns, raw);
                if (sc != 1) return sc;
            }
        }
    }
    const int64_t margin = 60'000'000'000LL;
    for (const auto& src : sources) {
        StmtGuard st;
        std::string sql = "SELECT MIN(CameraTime), MAX(CameraTime) FROM \"" + src + "\" WHERE CameraTime IS NOT NULL AND CameraTime > 0";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) != SQLITE_OK) continue;
        if (sqlite3_step(st.stmt) != SQLITE_ROW || sqlite3_column_type(st.stmt, 0) == SQLITE_NULL) continue;
        int64_t emin = sqlite3_column_int64(st.stmt, 0), emax = sqlite3_column_int64(st.stmt, 1);
        bool raw_in = (emin >= cam_min - margin && emax <= cam_max + margin);
        bool s100_in = (emin * 100 >= cam_min - margin && emax * 100 <= cam_max + margin);
        if (!raw_in && s100_in) return 100;
    }
    return 1;
}

} // namespace

std::vector<double> decode_inper_values(const char* text, size_t len) {
    if (!text || len == 0) return {};
    if (len == 29 && text[1] == ',' && text[14] == ' ' && text[16] == ',') {
        char c0 = text[0], c1 = text[15];
        if ((c0 == '0' && c1 == '1') || (c0 == '1' && c1 == '0')) {
            double v0 = kNaN, v1 = kNaN;
            if (decode_b64_f64(text + 2, 12, v0) && decode_b64_f64(text + 17, 12, v1)) {
                return (c0 == '0') ? std::vector<double>{v0, v1} : std::vector<double>{v1, v0};
            }
        }
    }
    std::vector<double> out;
    size_t i = 0;
    while (i < len) {
        while (i < len && text[i] == ' ') ++i;
        if (i >= len) break;
        size_t s = i;
        while (i < len && text[i] != ' ') ++i;
        const char* comma = static_cast<const char*>(std::memchr(text + s, ',', i - s));
        if (!comma) continue;
        int idx = -1;
        try { idx = std::stoi(std::string(text + s, static_cast<size_t>(comma - (text + s)))); } catch (...) { continue; }
        if (idx < 0 || idx > 1024) continue;
        double val = kNaN;
        if (!decode_b64_f64(comma + 1, static_cast<size_t>((text + i) - (comma + 1)), val)) continue;
        if (static_cast<size_t>(idx) >= out.size()) out.resize(static_cast<size_t>(idx) + 1, kNaN);
        out[static_cast<size_t>(idx)] = val;
    }
    return out;
}

static void load_current_schema(
    sqlite3* db, const std::vector<std::string>& cam_tables, const std::vector<std::string>& all_tables,
    InperRecording& rec, const std::function<void(const std::string&)>& log_cb, const std::atomic<bool>* cancel) {
    rec.is_legacy = false;
    std::map<int, std::string> input_channel_names;
    if (std::find(all_tables.begin(), all_tables.end(), "Config") != all_tables.end()) {
        StmtGuard st;
        if (sqlite3_prepare_v2(db, "SELECT PropertyName, JsonText FROM Config", -1, &st.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                const char* pn = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 0));
                const char* jt = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 1));
                if (!pn || !jt) continue;
                std::string prop(pn);
                try {
                    auto j = nlohmann::json::parse(jt);
                    if (prop == "CameraSignalSettings") {
                        if (j.contains("Sampling") && j["Sampling"].contains("Rate")) {
                            double rate = j["Sampling"]["Rate"].get<double>();
                            if (std::isfinite(rate) && rate > 0.0) { rec.nominal_sampling_hz = rate; rec.nominal_fps = 2.0 * rate; }
                        }
                        if (j.contains("LightMode") && j["LightMode"].is_array()) {
                            int en_cnt = 0;
                            for (const auto& lm : j["LightMode"]) {
                                int wl = lm.contains("WaveType") && lm["WaveType"].is_string()
                                    ? wave_from_label(lm["WaveType"].get<std::string>())
                                    : (lm.contains("WaveLength") ? normalize_wavelength(lm["WaveLength"].get<int>()) : 0);
                                bool checked = lm.value("IsChecked", false);
                                double power = lm.value("LightPower", 0.0);
                                if (wl > 0) { rec.lights.push_back({wl, checked, power}); if (checked) ++en_cnt; }
                            }
                            if (en_cnt > 0 && rec.nominal_sampling_hz > 0.0) rec.nominal_fps = en_cnt * rec.nominal_sampling_hz;
                        }
                        auto parse_rois = [&](const nlohmann::json& arr) {
                            for (const auto& ch : arr) rec.rois.push_back({ch.value("Left", 0.0), ch.value("Top", 0.0), ch.value("ROI", 0.0)});
                        };
                        if (j.contains("CameraChannels") && j["CameraChannels"].is_array()) {
                            parse_rois(j["CameraChannels"]); rec.n_channels = static_cast<int>(j["CameraChannels"].size());
                        } else if (j.contains("CameraSetting") && j["CameraSetting"].contains("CameraChanel") && j["CameraSetting"]["CameraChanel"].is_array()) {
                            parse_rois(j["CameraSetting"]["CameraChanel"]); rec.n_channels = static_cast<int>(j["CameraSetting"]["CameraChanel"].size());
                        }
                    } else if (prop == "EventSettings" && j.contains("Channels") && j["Channels"].is_array()) {
                        for (const auto& ch : j["Channels"]) {
                            if (ch.value("Type", std::string{}) == "Input") {
                                int cid = ch.value("Id", ch.value("ChannelId", -1));
                                std::string nm = ch.value("Name", std::string{});
                                if (cid >= 0 && !nm.empty()) input_channel_names[cid] = nm;
                            }
                        }
                    }
                } catch (...) {}
            }
        }
    }

    static const std::map<int, int> kTypeToWl = {{0, 410}, {1, 470}, {2, 560}};
    std::set<int> wl_set;
    size_t max_ch = static_cast<size_t>(std::max(0, rec.n_channels));
    size_t total_rows = 0;

    for (const auto& tbl : cam_tables) {
        StmtGuard st;
        std::string sql = "SELECT Type, CameraTime, Value FROM \"" + tbl + "\" ORDER BY Id";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) != SQLITE_OK) continue;
        while (sqlite3_step(st.stmt) == SQLITE_ROW) {
            if (cancel && (total_rows & 8191) == 0 && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Cancelled.");
            if (sqlite3_column_type(st.stmt, 0) == SQLITE_NULL || sqlite3_column_type(st.stmt, 1) == SQLITE_NULL) continue;
            auto it = kTypeToWl.find(sqlite3_column_int(st.stmt, 0));
            if (it == kTypeToWl.end()) continue;
            int64_t t_ns = sqlite3_column_int64(st.stmt, 1);
            const char* val_txt = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 2));
            int val_len = sqlite3_column_bytes(st.stmt, 2);
            auto vals = decode_inper_values(val_txt, static_cast<size_t>(std::max(0, val_len)));
            if (vals.empty()) continue;
            max_ch = std::max(max_ch, vals.size());
            wl_set.insert(it->second);
            rec.frames.push_back(InperFrame{t_ns, it->second, std::move(vals)});
            ++total_rows;
            if (log_cb && (total_rows % 100000 == 0)) log_cb("  Loaded " + std::to_string(total_rows) + " frames...");
        }
    }
    rec.n_channels = static_cast<int>(max_ch);
    rec.wavelengths.assign(wl_set.begin(), wl_set.end());

    rec.timer_scale = determine_timer_scale(db, cam_tables, all_tables);
    if (std::find(all_tables.begin(), all_tables.end(), "Marker") != all_tables.end()) {
        StmtGuard st;
        if (sqlite3_prepare_v2(db, "SELECT Name, CameraTime FROM Marker ORDER BY Id", -1, &st.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                if (sqlite3_column_type(st.stmt, 1) == SQLITE_NULL) continue;
                const char* nm = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 0));
                int64_t raw_t = sqlite3_column_int64(st.stmt, 1);
                rec.markers.push_back({(nm && nm[0]) ? nm : "Marker", raw_t * rec.timer_scale, 0.0});
            }
        }
    }

    // Input<n> TTL pulses: preserve real pulse width in duration_s!
    std::vector<std::pair<int, std::string>> input_tables;
    std::regex in_re("^Input(\\d+)$");
    for (const auto& t : all_tables) {
        std::smatch m;
        if (std::regex_match(t, m, in_re)) input_tables.emplace_back(std::stoi(m[1].str()), t);
    }
    std::sort(input_tables.begin(), input_tables.end());
    const int64_t min_run_ticks = 10'000'000LL / std::max<int64_t>(rec.timer_scale, 1);

    for (const auto& [t_idx, tbl] : input_tables) {
        StmtGuard st;
        std::string sql = "SELECT ChannelId, Value, CameraTime FROM \"" + tbl + "\" ORDER BY Id";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) != SQLITE_OK) continue;
        struct ChanState { int prev = -1; int64_t rise_at = 0; int64_t last_t = 0; };
        std::map<int, ChanState> states;
        while (sqlite3_step(st.stmt) == SQLITE_ROW) {
            if (sqlite3_column_type(st.stmt, 2) == SQLITE_NULL) continue;
            int cid = (sqlite3_column_type(st.stmt, 0) == SQLITE_NULL) ? t_idx : sqlite3_column_int(st.stmt, 0);
            double v = (sqlite3_column_type(st.stmt, 1) == SQLITE_NULL) ? 0.0 : sqlite3_column_double(st.stmt, 1);
            int64_t ct = sqlite3_column_int64(st.stmt, 2);
            int level = (v >= 0.5) ? 1 : 0;
            auto& s = states[cid];
            s.last_t = ct;
            if (s.prev == -1) { s.prev = level; if (level == 1) s.rise_at = ct; }
            else if (level == 1 && s.prev == 0) { s.rise_at = ct; s.prev = 1; }
            else if (level == 0 && s.prev == 1) {
                if (ct - s.rise_at >= min_run_ticks) {
                    std::string nm = input_channel_names.count(cid) ? input_channel_names[cid] : ("Input" + std::to_string(t_idx + 1));
                    double dur_s = static_cast<double>((ct - s.rise_at) * rec.timer_scale) / 1e9;
                    rec.markers.push_back({nm, s.rise_at * rec.timer_scale, dur_s});
                }
                s.prev = 0;
            }
        }
        for (const auto& [cid, s] : states) {
            if (s.prev == 1 && (s.last_t - s.rise_at) >= min_run_ticks) {
                std::string nm = input_channel_names.count(cid) ? input_channel_names[cid] : ("Input" + std::to_string(t_idx + 1));
                double dur_s = static_cast<double>((s.last_t - s.rise_at) * rec.timer_scale) / 1e9;
                rec.markers.push_back({nm, s.rise_at * rec.timer_scale, dur_s});
            }
        }
    }
}

static void load_legacy_schema(
    sqlite3* db, const std::vector<std::pair<int, std::string>>& sig_tables, const std::vector<std::string>& all_tables,
    InperRecording& rec, const std::function<void(const std::string&)>& log_cb, const std::atomic<bool>* cancel) {
    rec.is_legacy = true;
    rec.timer_scale = 1;
    std::map<std::string, std::string> settings;
    if (std::find(all_tables.begin(), all_tables.end(), "experiment_settings") != all_tables.end()) {
        StmtGuard st;
        if (sqlite3_prepare_v2(db, "SELECT section, content FROM experiment_settings", -1, &st.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                const char* sec = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 0));
                const char* cnt = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 1));
                if (!sec) continue;
                std::string k(sec);
                std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                settings[k] = cnt ? cnt : "";
            }
        }
    }
    int declared_ch = 0;
    if (settings.count("channel_count")) try { declared_ch = std::stoi(settings["channel_count"]); } catch (...) {}
    if (settings.count("frame_rate")) {
        try {
            double fr = std::stod(settings["frame_rate"]);
            if (std::isfinite(fr) && fr > 0.0) { rec.nominal_fps = fr; rec.nominal_sampling_hz = fr / std::max<size_t>(1, sig_tables.size()); }
        } catch (...) {}
    }
    std::vector<std::string> ch_cols;
    {
        StmtGuard st;
        std::string sql = "PRAGMA table_info(\"" + sig_tables[0].second + "\")";
        if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st.stmt, nullptr) == SQLITE_OK) {
            std::regex ch_re("^channel_(\\d+)$", std::regex::icase);
            std::vector<std::pair<int, std::string>> found;
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                const char* cn = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 1));
                if (!cn) continue;
                std::string s(cn); std::smatch m;
                if (std::regex_match(s, m, ch_re)) found.emplace_back(std::stoi(m[1].str()), s);
            }
            std::sort(found.begin(), found.end());
            int limit = (declared_ch > 0) ? std::min(declared_ch, static_cast<int>(found.size())) : static_cast<int>(found.size());
            for (int i = 0; i < limit; ++i) ch_cols.push_back(found[static_cast<size_t>(i)].second);
        }
    }
    rec.n_channels = static_cast<int>(ch_cols.size());
    rec.rois.assign(ch_cols.size(), InperRoiConfig{0, 0, 0});

    size_t total_rows = 0;
    for (const auto& [wl, tbl] : sig_tables) {
        rec.wavelengths.push_back(wl);
        std::ostringstream sql;
        sql << "SELECT camera_clock";
        for (const auto& col : ch_cols) sql << ", \"" << col << "\"";
        sql << " FROM \"" << tbl << "\" ORDER BY sn";
        StmtGuard st;
        if (sqlite3_prepare_v2(db, sql.str().c_str(), -1, &st.stmt, nullptr) != SQLITE_OK) continue;
        while (sqlite3_step(st.stmt) == SQLITE_ROW) {
            if (cancel && (total_rows & 8191) == 0 && cancel->load(std::memory_order_relaxed)) throw std::runtime_error("Cancelled.");
            if (sqlite3_column_type(st.stmt, 0) == SQLITE_NULL) continue;
            int64_t t_ns = sqlite3_column_int64(st.stmt, 0);
            std::vector<double> vals(ch_cols.size(), kNaN);
            for (size_t c = 0; c < ch_cols.size(); ++c) {
                if (sqlite3_column_type(st.stmt, static_cast<int>(c + 1)) != SQLITE_NULL) vals[c] = sqlite3_column_double(st.stmt, static_cast<int>(c + 1));
            }
            rec.frames.push_back(InperFrame{t_ns, wl, std::move(vals)});
            ++total_rows;
            if (log_cb && (total_rows % 100000 == 0)) log_cb("  Loaded " + std::to_string(total_rows) + " frames...");
        }
    }

    std::map<int, std::string> iom_names;
    if (std::find(all_tables.begin(), all_tables.end(), "iom_settings") != all_tables.end()) {
        StmtGuard st;
        if (sqlite3_prepare_v2(db, "SELECT id, iom_type FROM iom_settings", -1, &st.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                const char* tp = reinterpret_cast<const char*>(sqlite3_column_text(st.stmt, 1));
                if (tp && tp[0]) iom_names[sqlite3_column_int(st.stmt, 0)] = tp;
            }
        }
    }
    if (std::find(all_tables.begin(), all_tables.end(), "markers") != all_tables.end()) {
        StmtGuard st;
        if (sqlite3_prepare_v2(db, "SELECT sn, marker_type, camera_clock FROM markers ORDER BY sn", -1, &st.stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(st.stmt) == SQLITE_ROW) {
                if (sqlite3_column_type(st.stmt, 2) == SQLITE_NULL) continue;
                int sn = sqlite3_column_int(st.stmt, 0), mt = sqlite3_column_int(st.stmt, 1);
                rec.markers.push_back({iom_names.count(mt) ? iom_names[mt] : ("Marker" + std::to_string(sn)), sqlite3_column_int64(st.stmt, 2), 0.0});
            }
        }
    }
}

InperRecording load_inper_recording(
    const std::filesystem::path& db_path,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    SqliteGuard guard;
    guard.db = open_readonly(db_path);
    InperRecording rec;
    rec.db_path = db_path;
    auto tables = list_tables(guard.db);

    std::vector<std::string> cam_tables;
    std::regex new_re("^AllChannelRecord\\d+$");
    for (const auto& t : tables) if (std::regex_match(t, new_re)) cam_tables.push_back(t);
    std::sort(cam_tables.begin(), cam_tables.end());

    std::vector<std::pair<int, std::string>> sig_tables;
    std::regex leg_re("^sig-(\\d+)nm$", std::regex::icase);
    for (const auto& t : tables) {
        std::smatch m;
        if (std::regex_match(t, m, leg_re)) sig_tables.emplace_back(normalize_wavelength(std::stoi(m[1].str())), t);
    }
    std::sort(sig_tables.begin(), sig_tables.end());

    if (!cam_tables.empty()) load_current_schema(guard.db, cam_tables, tables, rec, log_cb, cancel);
    else if (!sig_tables.empty()) load_legacy_schema(guard.db, sig_tables, tables, rec, log_cb, cancel);
    else throw std::runtime_error("Unrecognized data.db schema: neither AllChannelRecord<n> nor sig-<wl>nm tables found.");

    if (rec.frames.empty()) throw std::runtime_error("No valid fluorescence frames found in " + db_path.string());

    std::stable_sort(rec.frames.begin(), rec.frames.end(), [](const InperFrame& a, const InperFrame& b) { return a.t_ns < b.t_ns; });
    std::sort(rec.wavelengths.begin(), rec.wavelengths.end());
    rec.wavelengths.erase(std::unique(rec.wavelengths.begin(), rec.wavelengths.end()), rec.wavelengths.end());
    std::stable_sort(rec.markers.begin(), rec.markers.end(), [](const InperMarker& a, const InperMarker& b) { return a.t_ns < b.t_ns; });

    rec.t0_ns = rec.frames.front().t_ns;
    rec.t_end_ns = rec.frames.back().t_ns;
    std::map<int, size_t> wl_counts;
    for (const auto& f : rec.frames) wl_counts[f.wavelength]++;
    int best_wl = rec.wavelengths.front();
    size_t best_cnt = 0;
    for (int wl : rec.wavelengths) if (wl_counts[wl] > best_cnt) { best_cnt = wl_counts[wl]; best_wl = wl; }
    rec.primary_wavelength = best_wl;
    rec.row_t0_ns = rec.t0_ns;
    for (const auto& f : rec.frames) if (f.wavelength == best_wl) { rec.row_t0_ns = f.t_ns; break; }
    return rec;
}

} // namespace aaplot

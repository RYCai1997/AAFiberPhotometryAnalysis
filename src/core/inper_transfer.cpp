#include "core/inper_transfer.hpp"
#include "core/csv_io.hpp"
#include "core/math_utils.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#endif

namespace aaplot {

namespace {

struct TempStageGuard {
    std::filesystem::path dir;
    ~TempStageGuard() { if (!dir.empty()) { std::error_code ec; std::filesystem::remove_all(dir, ec); } }
};

std::string fmt3(double v) {
    if (!std::isfinite(v)) return "";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return buf;
}

std::string fmt1_safe(double v, double fallback = 0.0) {
    if (!std::isfinite(v)) v = fallback;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

std::filesystem::path stage_db_locally(const std::filesystem::path& src_db, TempStageGuard& guard,
                                       const std::function<void(const std::string&)>& log_cb) {
    auto tmp_root = std::filesystem::temp_directory_path();
    auto stage_dir = tmp_root / ("inper_stage_" + std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(stage_dir);
    guard.dir = stage_dir;
    auto copy_chunked = [&](const std::filesystem::path& from, const std::filesystem::path& to) {
        std::ifstream in(from, std::ios::binary);
        if (!in) throw std::runtime_error("Cannot open remote file: " + from.string());
        std::ofstream out(to, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("Cannot create local staged file: " + to.string());
        std::vector<char> buf(4 * 1024 * 1024);
        while (in) { in.read(buf.data(), static_cast<std::streamsize>(buf.size())); if (in.gcount() > 0) out.write(buf.data(), in.gcount()); }
    };
    auto dst_db = stage_dir / src_db.filename();
    if (log_cb) log_cb("Staging remote database locally...");
    copy_chunked(src_db, dst_db);
    for (const char* suffix : {"-wal", "-shm"}) {
        auto comp = std::filesystem::path(src_db.string() + suffix);
        std::error_code ec;
        if (std::filesystem::exists(comp, ec)) copy_chunked(comp, std::filesystem::path(dst_db.string() + suffix));
    }
    return dst_db;
}

} // namespace

bool is_remote_drive_path(const std::filesystem::path& path) {
    std::error_code ec;
    std::string s = std::filesystem::absolute(path, ec).string();
    if (s.size() >= 2 && ((s[0] == '\\' && s[1] == '\\') || (s[0] == '/' && s[1] == '/'))) return true;
#ifdef _WIN32
    if (s.size() >= 2 && s[1] == ':') {
        std::wstring root; root.push_back(static_cast<wchar_t>(s[0])); root += L":\\";
        return GetDriveTypeW(root.c_str()) == DRIVE_REMOTE;
    }
#endif
    return false;
}

double compute_measured_fps(const InperRecording& rec) {
    if (rec.frames.size() < 2) return rec.nominal_fps;
    std::vector<double> pri_dt;
    bool has_prev = false;
    int64_t prev_t = 0;
    for (const auto& f : rec.frames) {
        if (f.wavelength == rec.primary_wavelength) {
            if (has_prev && f.t_ns > prev_t) pri_dt.push_back(static_cast<double>(f.t_ns - prev_t));
            prev_t = f.t_ns; has_prev = true;
        }
    }
    double med_ns = nan_median(std::move(pri_dt));
    if (!(std::isfinite(med_ns) && med_ns > 0.0)) return rec.nominal_fps;
    double total_fps = (1e9 / med_ns) * static_cast<double>(std::max<size_t>(1, rec.wavelengths.size()));
    if (rec.nominal_fps > 0.0 && std::abs(total_fps - rec.nominal_fps) / rec.nominal_fps <= 0.02) return rec.nominal_fps;
    return std::round(total_fps * 10.0) / 10.0;
}

std::string build_inper_meta_line(const InperRecording& rec, double measured_fps_val) {
    std::map<int, std::pair<bool, double>> lm = {{410, {false, 4.0}}, {470, {false, 4.0}}, {560, {false, 4.0}}};
    for (int wl : rec.wavelengths) if (lm.count(wl)) lm[wl].first = true;
    for (const auto& lc : rec.lights) {
        int wl = (lc.wavelength == 561) ? 560 : lc.wavelength;
        if (lm.count(wl)) lm[wl] = {lc.enabled || lm[wl].first, std::isfinite(lc.power) ? lc.power : 4.0};
    }
    static const std::vector<std::string> kChCol = {"#FF4757", "#1E90FF", "#2ED573", "#FFA502", "#A55EEA", "#FF6B81"};
    static const std::vector<std::string> kMkCol = {"#FF6B6B", "#4ECDC4", "#45B7D1", "#96CEB4", "#FFEAA7", "#DDA0DD"};
    static const std::vector<std::pair<std::string, std::string>> kIn = {{"Input1","#00BFFF"},{"Input2","#32CD32"},{"Input3","#FFD700"},{"Input4","#FF69B4"}};

    std::ostringstream os;
    os << "{\"Light\":{\"Led410Enable\":" << (lm[410].first ? "true" : "false")
       << ";\"Led470Enable\":" << (lm[470].first ? "true" : "false")
       << ";\"Led560Enable\":" << (lm[560].first ? "true" : "false")
       << ";\"Led410Value\":" << fmt1_safe(lm[410].second, 4.0)
       << ";\"Led470Value\":" << fmt1_safe(lm[470].second, 4.0)
       << ";\"Led560Value\":" << fmt1_safe(lm[560].second, 4.0)
       << "};\"Excitation\":{\"mode\":1;\"discontinuous\":false;\"interval_time\":20;\"continuous_time\":20};\"Channels\":[";
    for (int c = 0; c < rec.n_channels; ++c) {
        if (c > 0) os << ";";
        InperRoiConfig r = (static_cast<size_t>(c) < rec.rois.size()) ? rec.rois[static_cast<size_t>(c)] : InperRoiConfig{};
        std::string rs = fmt1_safe(r.left) + ";" + fmt1_safe(r.top) + ";" + fmt1_safe(r.roi) + ";" + fmt1_safe(r.roi);
        os << "{\"Name\":\"CH" << (c + 1) << "\";\"ChanelColor\":\"" << kChCol[static_cast<size_t>(c) % kChCol.size()]
           << "\";\"Roi1\":\"" << rs << "\";\"Roi2\":\"" << rs << "\"}";
    }
    os << "];\"AllMarking\":[";
    std::set<std::string> seen;
    bool first = true; size_t ci = 0;
    for (const auto& m : rec.markers) {
        if (!seen.insert(m.name).second) continue;
        bool fixed = false; for (const auto& im : kIn) if (im.first == m.name) fixed = true;
        if (fixed) continue;
        if (!first) os << ";"; first = false;
        os << "{\"Name\":\"" << json_escape(m.name) << "\";\"Type\":1;\"Color\":\"" << kMkCol[ci++ % kMkCol.size()] << "\"}";
    }
    for (const auto& [inm, icol] : kIn) {
        if (!first) os << ";"; first = false;
        os << "{\"Name\":\"" << inm << "\";\"Type\":2;\"Color\":\"" << icol << "\"}";
    }
    os << "];\"Fps\":" << fmt1_safe(measured_fps_val, 20.0) << "}";
    return os.str();
}

InperTransferStats run_inper_transfer_single(
    const InperTransferOptions& opts,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    auto db_path = std::filesystem::is_directory(opts.input_path) ? (opts.input_path / "data.db") : opts.input_path;
    if (!std::filesystem::exists(db_path)) throw std::runtime_error("data.db not found: " + db_path.string());
    auto out_dir = opts.output_dir.empty() ? db_path.parent_path() : opts.output_dir;
    std::filesystem::create_directories(out_dir);

    auto fluo_path = out_dir / "Fluorescence.csv";
    auto unaligned_path = out_dir / "Fluorescence-unaligned.csv";
    auto events_path = out_dir / "Events.csv";
    auto outputs_path = out_dir / "Outputs.csv";

    InperTransferStats stats;
    stats.db_path = db_path; stats.output_dir = out_dir;
    if (!opts.overwrite && (std::filesystem::exists(fluo_path) || std::filesystem::exists(events_path))) {
        stats.skipped = true;
        return stats;
    }

    TempStageGuard sg;
    auto read_path = db_path;
    if (!opts.in_place && is_remote_drive_path(db_path)) {
        try { read_path = stage_db_locally(db_path, sg, log_cb); } catch (...) { read_path = db_path; }
    }
    InperRecording rec = load_inper_recording(read_path, log_cb, cancel);
    double fps = compute_measured_fps(rec);
    stats.total_frames = rec.frames.size();
    stats.n_channels = rec.n_channels;
    stats.marker_count = rec.markers.size();
    stats.measured_fps = fps;
    stats.duration_s = static_cast<double>(rec.t_end_ns - rec.t0_ns) / 1e9;

    std::map<int, std::vector<const InperFrame*>> by_wl;
    for (const auto& f : rec.frames) by_wl[f.wavelength].push_back(&f);
    const auto& primary_seq = by_wl[rec.primary_wavelength];
    stats.aligned_rows = primary_seq.size();

    double per_light_hz = fps / std::max<size_t>(1, rec.wavelengths.size());
    const int64_t pair_win = static_cast<int64_t>(std::llround((1e9 / std::max(1.0, per_light_hz)) * 0.55));

    {
        auto tmp = fluo_path; tmp += ".tmp_aafpa";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << build_inper_meta_line(rec, fps) << "\nTimeStamp,Events,";
        for (int c = 1; c <= rec.n_channels; ++c) for (int wl : rec.wavelengths) out << "CH" << c << "-" << wl << ",";
        out << "\n";
        std::map<int, size_t> cursor;
        for (int wl : rec.wavelengths) cursor[wl] = 0;
        std::string buf; buf.reserve(512 * 1024);
        for (size_t i = 0; i < primary_seq.size(); ++i) {
            const InperFrame* pf = primary_seq[i];
            buf += fmt3(static_cast<double>(pf->t_ns - rec.row_t0_ns) / 1e6) + ",,";
            std::map<int, const InperFrame*> matched; matched[rec.primary_wavelength] = pf;
            for (int wl : rec.wavelengths) {
                if (wl == rec.primary_wavelength) continue;
                const auto& seq = by_wl[wl]; size_t& j = cursor[wl];
                while (j < seq.size() && seq[j]->t_ns < pf->t_ns - pair_win) ++j;
                while (j + 1 < seq.size() && std::llabs(seq[j + 1]->t_ns - pf->t_ns) <= std::llabs(seq[j]->t_ns - pf->t_ns)) ++j;
                if (j < seq.size() && std::llabs(seq[j]->t_ns - pf->t_ns) <= pair_win) matched[wl] = seq[j++];
                else matched[wl] = nullptr;
            }
            for (int c = 0; c < rec.n_channels; ++c) {
                for (int wl : rec.wavelengths) {
                    const InperFrame* mf = matched[wl];
                    if (mf && static_cast<size_t>(c) < mf->values.size() && std::isfinite(mf->values[static_cast<size_t>(c)])) {
                        buf += fmt3(mf->values[static_cast<size_t>(c)]);
                    }
                    buf.push_back(',');
                }
            }
            buf.push_back('\n');
            if (buf.size() >= 512 * 1024) { out.write(buf.data(), static_cast<std::streamsize>(buf.size())); buf.clear(); }
        }
        if (!buf.empty()) out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        out.close();
        std::error_code ec; std::filesystem::remove(fluo_path, ec); std::filesystem::rename(tmp, fluo_path);
    }

    if (!opts.skip_unaligned) {
        auto tmp = unaligned_path; tmp += ".tmp_aafpa";
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << "TimeStamp,Lights";
        for (int c = 1; c <= rec.n_channels; ++c) out << ",Channel" << c;
        out << "\n";
        std::string buf; buf.reserve(512 * 1024);
        for (const auto& f : rec.frames) {
            buf += fmt3(static_cast<double>(f.t_ns - rec.t0_ns) / 1e6) + "," + std::to_string(f.wavelength);
            for (int c = 0; c < rec.n_channels; ++c) {
                buf.push_back(',');
                if (static_cast<size_t>(c) < f.values.size() && std::isfinite(f.values[static_cast<size_t>(c)])) buf += fmt3(f.values[static_cast<size_t>(c)]);
            }
            buf.push_back('\n');
            if (buf.size() >= 512 * 1024) { out.write(buf.data(), static_cast<std::streamsize>(buf.size())); buf.clear(); }
        }
        if (!buf.empty()) out.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        out.close();
        std::error_code ec; std::filesystem::remove(unaligned_path, ec); std::filesystem::rename(tmp, unaligned_path);
    }

    {
        std::ostringstream ev; ev << "TimeStamp,Name,State\n";
        for (const auto& m : rec.markers) ev << fmt3(static_cast<double>(m.t_ns - rec.row_t0_ns) / 1e6) << "," << csv_escape(m.name) << ",1\n";
        write_file_atomic(events_path, ev.str());
    }
    write_file_atomic(outputs_path, "TimeStamp,Output1,Output2,Output3,Output4\n");
    return stats;
}

std::vector<InperTransferStats> run_inper_transfer_batch(
    const InperTransferOptions& opts,
    const std::function<void(const std::string&)>& log_cb,
    const std::atomic<bool>* cancel) {
    std::vector<std::filesystem::path> dbs;
    for (const auto& e : std::filesystem::recursive_directory_iterator(opts.input_path)) {
        if (e.is_regular_file() && e.path().filename() == "data.db") dbs.push_back(e.path());
    }
    std::sort(dbs.begin(), dbs.end());
    std::vector<InperTransferStats> out;
    for (const auto& db : dbs) {
        InperTransferOptions sub = opts; sub.batch = false; sub.input_path = db;
        if (!opts.output_dir.empty()) {
            std::error_code ec;
            auto rel = std::filesystem::relative(db.parent_path(), opts.input_path, ec);
            sub.output_dir = (!ec && !rel.empty() && rel != ".") ? (opts.output_dir / rel) : (opts.output_dir / db.parent_path().filename());
        }
        out.push_back(run_inper_transfer_single(sub, log_cb, cancel));
    }
    return out;
}

} // namespace aaplot

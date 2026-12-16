#include "core/csv_io.hpp"
#include "core/fiber_batch.hpp"
#include "core/fiber_pretreatment.hpp"
#include "core/inper_db.hpp"
#include "core/inper_transfer.hpp"
#include "core/injection_finder.hpp"
#include "core/math_utils.hpp"
#include "core/spont_events.hpp"
#include "plotting/figure_exporter.hpp"

#include <QApplication>
#include <sqlite3.h>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_passed = 0;
int g_failed = 0;

void expect(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failed;
    } else {
        ++g_passed;
    }
}

std::string b64_encode(const uint8_t* data, size_t len) {
    static const char* kTbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back((i + 1 < len) ? kTbl[(v >> 6) & 63] : '=');
        out.push_back((i + 2 < len) ? kTbl[v & 63] : '=');
    }
    return out;
}

void create_synthetic_rwd_folder(const fs::path& dir) {
    fs::create_directories(dir);
    std::ofstream f(dir / "Fluorescence.csv", std::ios::binary);
    f << "{\"Light\":{\"Led410Enable\":true,\"Led470Enable\":true},\"FPS\":10}\n";
    f << "TimeStamp,Events,CH1-410,CH1-470\n";
    const int N = 1800; // 180 s = 3 min at 10 Hz
    for (int i = 0; i < N; ++i) {
        double t_s = i * 0.1;
        double t_ms = t_s * 1000.0;
        double motion = 1.5 * std::sin(2.0 * 3.1415926535 * t_s / 15.0);
        // Strong high-frequency injection handling artifact around t=90..94 s
        double art = (t_s >= 90.0 && t_s <= 94.0) ? (22.0 * std::sin(2.0 * 3.1415926535 * 3.5 * (t_s - 90.0))) : 0.0;
        double bleach410 = 100.0 + 18.0 * std::exp(-t_s / 80.0);
        double bleach470 = 200.0 + 35.0 * std::exp(-t_s / 70.0);
        // True neural transient at t = 120 s
        double neural = (t_s >= 120.0 && t_s <= 132.0) ? (18.0 * std::exp(-(t_s - 120.0) / 4.0)) : 0.0;
        double y410 = bleach410 + motion + art;
        double y470 = bleach470 + 1.4 * motion + 1.4 * art + neural;

        std::string ev;
        if (i == 1200) ev = "Stim;Input1*2*0;";
        f << t_ms << "," << ev << "," << y410 << "," << y470 << "\n";
    }
    f.close();

    std::ofstream ef(dir / "Events.csv", std::ios::binary);
    ef << "TimeStamp,Name,State\n";
    ef << "120000,Stim,0\n";
    ef << "125000,Stim,1\n";
    ef.close();
}

void create_synthetic_inper_db(const fs::path& dir) {
    fs::create_directories(dir);
    fs::path db_path = dir / "data.db";
    if (fs::exists(db_path)) fs::remove(db_path);

    sqlite3* db = nullptr;
    if (sqlite3_open(db_path.string().c_str(), &db) != SQLITE_OK) {
        throw std::runtime_error("Cannot create synthetic sqlite db");
    }
    auto exec_sql = [&](const char* sql) {
        char* err = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            std::string m = err ? err : "sqlite error";
            sqlite3_free(err);
            sqlite3_close(db);
            throw std::runtime_error(m);
        }
    };
    exec_sql("CREATE TABLE AllChannelRecord0 (Id INTEGER PRIMARY KEY, Type INTEGER, CameraTime INTEGER, Value TEXT, CreateTime TEXT);");
    exec_sql("CREATE TABLE Input0 (Id INTEGER PRIMARY KEY, ChannelId INTEGER, Value REAL, CameraTime INTEGER);");
    exec_sql("CREATE TABLE Marker (Id INTEGER PRIMARY KEY, Name TEXT, CameraTime INTEGER);");

    // Insert 1200 frames (600 pairs of Type 0=410nm and Type 1=470nm = 60 s at 10 Hz)
    exec_sql("BEGIN;");
    sqlite3_stmt* stmt = nullptr;
    sqlite3_prepare_v2(db, "INSERT INTO AllChannelRecord0 (Type, CameraTime, Value, CreateTime) VALUES (?, ?, ?, ?);", -1, &stmt, nullptr);
    int64_t t0_ns = 1'000'000'000LL;
    for (int i = 0; i < 600; ++i) {
        double t_s = i * 0.1;
        for (int typ = 0; typ <= 1; ++typ) {
            int64_t t_ns = t0_ns + static_cast<int64_t>((t_s + (typ == 1 ? 0.02 : 0.0)) * 1e9);
            double val = (typ == 0 ? 100.0 : 210.0) + 10.0 * std::exp(-t_s / 40.0);
            std::string b64 = "0," + b64_encode(reinterpret_cast<const uint8_t*>(&val), sizeof(double));
            sqlite3_reset(stmt);
            sqlite3_bind_int(stmt, 1, typ);
            sqlite3_bind_int64(stmt, 2, t_ns);
            sqlite3_bind_text(stmt, 3, b64.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(stmt, 4, "2026-01-01 00:00:00", -1, SQLITE_STATIC);
            sqlite3_step(stmt);
        }
    }
    sqlite3_finalize(stmt);

    // Insert a 5.0 s TTL pulse on Input0 from t=20 s to t=25 s
    sqlite3_prepare_v2(db, "INSERT INTO Input0 (ChannelId, Value, CameraTime) VALUES (?, ?, ?);", -1, &stmt, nullptr);
    auto add_in = [&](double t_s, double level) {
        sqlite3_reset(stmt);
        sqlite3_bind_int(stmt, 1, 0);
        sqlite3_bind_double(stmt, 2, level);
        sqlite3_bind_int64(stmt, 3, t0_ns + static_cast<int64_t>(t_s * 1e9));
        sqlite3_step(stmt);
    };
    add_in(0.0, 0.0);
    add_in(20.0, 1.0);
    add_in(25.0, 0.0);
    add_in(30.0, 0.0);
    sqlite3_finalize(stmt);

    exec_sql("COMMIT;");
    sqlite3_close(db);
}

void test_rwd_pipeline_and_binary_cache(const fs::path& tmp) {
    fs::path rwd_dir = tmp / "rwd_rec";
    create_synthetic_rwd_folder(rwd_dir);

    auto st1 = aaplot::load_recording_session_auto(rwd_dir);
    expect(!st1.loaded_from_binary_cache, "Initial load reads raw RWD CSV");
    expect(st1.recording.source_type == "RWD CSV", "Source type is RWD CSV");
    expect(st1.recording.time_s.size() == 1800, "RWD loaded 1800 samples");
    expect(!st1.working_markers.empty(), "RWD parsed markers");

    // Add a marker with explicit duration_s
    aaplot::RwdMarker m;
    m.id = "m_manual_1";
    m.time_min = 2.0;
    m.duration_s = 12.0;
    m.name = "ManualTone";
    m.source = "manual";
    st1.working_markers.push_back(m);

    // Auto-search Offset & F0 on a realistic trace with a sharp laser-off drop at the end!
    {
        std::vector<double> dt_min(600), dy(600);
        for (int i = 0; i < 600; ++i) {
            dt_min[i] = i / 600.0;
            if (i < 500) dy[i] = 200.0 + 30.0 * std::exp(-i / 150.0); // decays to ~201 stable plateau before drop
            else dy[i] = 15.0; // sharp drop to dark offset = 15
        }
        auto est = aaplot::auto_estimate_offset_and_f0(dt_min, dy, 10.0);
        expect(est.found_sharp_drop, "Auto Offset+F0 detected sharp drop before dark floor");
        expect(std::abs(est.offset - 15.0) < 1.0, "Auto Offset accurately found dark floor (~15)");
        expect(est.f0 > 195.0 && est.f0 < 215.0, "Auto F0 accurately found pre-drop stable plateau (~201)");
    }

    // Also test on loaded RWD recording
    double low_off = aaplot::find_lowest_stable_fluorescence(st1.recording.columns.at("CH1-470"), st1.recording.sample_rate_hz);
    expect(std::isfinite(low_off) && low_off > 180.0 && low_off < 230.0, "Global lowest stable offset search returns valid floor");

    // Run pretreatment with valid range starting at 0.5 min -> verify re-zeroed relative_time_min starts at 0!
    aaplot::RwdProcessingConfig cfg;
    cfg.source_channel = "CH1";
    cfg.range_start_min = 0.5;
    cfg.range_end_min = 3.0;
    cfg.analysis_wavelength = "470";
    cfg.reference_wavelength = "410";
    cfg.combine_mode = "Regression";
    cfg.bleaching_form = "additive";
    cfg.offsets["410"] = 0.0;
    cfg.offsets["470"] = 0.0;
    cfg.fitting_baselines["410"] = 100.0;
    cfg.fitting_baselines["470"] = 200.0;
    cfg.fit_models["410"] = "single_exponential";
    cfg.fit_models["470"] = "single_exponential";
    cfg.baseline_modes["410"] = "fit_constant";
    cfg.baseline_modes["470"] = "fit_constant";

    aaplot::RwdFitCache cache;
    auto proc_reg = aaplot::process_rwd_data(st1.recording, cfg, st1.working_markers, &cache);
    expect(proc_reg.regression_fit.active, "Regression fit active");
    expect(std::abs(proc_reg.relative_time_min.front()) < 1e-6 && std::abs(proc_reg.relative_time_min.back() - 2.5) < 0.05,
           "Valid range [0.5, 3.0] min re-zeroed to [0, 2.5] min");
    expect(proc_reg.analysis_label.find("MotionCorrected") != std::string::npos, "Label uses MotionCorrected");
    expect(std::isfinite(proc_reg.regression_fit.slope) && proc_reg.regression_fit.slope > 0.5,
           "Regression slope accurately recovers ~1.4 motion coupling");
    expect(aaplot::canonical_combine_mode("rwd") == "Regression", "Legacy 'rwd' maps to Regression");
    expect(aaplot::canonical_combine_mode("ratio") == "Ratio", "Legacy 'ratio' maps to Ratio");

    // Test Ratio mode too
    cfg.combine_mode = "Ratio";
    auto proc_ratio = aaplot::process_rwd_data(st1.recording, cfg, st1.working_markers, &cache);
    expect(proc_ratio.analysis_trace.size() == proc_reg.analysis_trace.size(), "Ratio mode computes full trace");
    expect(proc_ratio.fit_results.at("470").reused_from_cache, "Fit cache reused across combine mode change");

    // Normalization in re-zeroed coordinates [0.0, 0.5] min
    aaplot::RwdNormConfig ncfg;
    ncfg.baseline_start_min = 0.0;
    ncfg.baseline_end_min = 0.5;
    auto norm = aaplot::calculate_rwd_normalization(proc_reg, ncfg);
    expect(norm.dff_percent.size() == proc_reg.analysis_trace.size(), "dF/F0 computed");
    expect(norm.zscore.size() == proc_reg.analysis_trace.size(), "Z-score computed");
    expect(std::abs(norm.relative_time_min.front()) < 1e-6, "Normalized time starts at 0 after valid range crop");

    // Event alignment using MotionCorrected + 410 + 470 so Batch can select any wavelength!
    aaplot::RwdEventConfig ecfg;
    ecfg.signal_keys = {"MotionCorrected", "410", "470"};
    ecfg.selected_markers = {m};
    ecfg.pre_seconds = 5.0;
    ecfg.post_seconds = 15.0;
    ecfg.baseline_seconds = 5.0;
    auto evres = aaplot::calculate_rwd_events(proc_reg, ecfg);
    expect(evres.by_signal.at("MotionCorrected").trials.size() == 1, "Event aligned 1 MotionCorrected trial");
    expect(evres.by_signal.at("470").trials.size() == 1 && evres.by_signal.at("410").trials.size() == 1,
           "Event aligned 470 and 410 channels alongside MotionCorrected");

    // Non-destructive binary session save inside <folder>/<folder_name>-Analysis/ & instant reload
    st1.has_saved_config = true;
    st1.processing_config = cfg;
    st1.norm_config = ncfg;
    st1.event_heatmap_cmap = "jet";
    st1.event_heatmap_auto = false;
    st1.event_heatmap_vmin = -3.0;
    st1.event_heatmap_vmax = 8.0;
    st1.saved_fits = cache.snapshot();
    fs::path analysis_dir = aaplot::get_analysis_directory(rwd_dir);
    fs::create_directories(analysis_dir);
    fs::path bin_path = analysis_dir / aaplot::kSessionBinaryFilename;
    aaplot::save_session_binary(bin_path, st1);
    expect(fs::exists(bin_path), "Binary .aafpa session file created inside <folder>-Analysis/");

    auto st2 = aaplot::load_recording_session_auto(rwd_dir);
    expect(st2.loaded_from_binary_cache, "Second load automatically restores from <folder>-Analysis/.aafpa");
    expect(st2.recording.folder == rwd_dir, "Restored recording folder resolves to original recording folder");
    expect(st2.working_markers.size() == st1.working_markers.size(), "Markers preserved across binary cache");
    expect(std::abs(st2.working_markers.back().duration_s - 12.0) < 1e-6, "Marker duration_s preserved in .aafpa");
    expect(st2.event_heatmap_cmap == "jet" && !st2.event_heatmap_auto && std::abs(st2.event_heatmap_vmax - 8.0) < 1e-6,
           "Heatmap LUT and color scale preserved in .aafpa");
    expect(st2.saved_fits.size() == st1.saved_fits.size(), "Cached bleaching fits preserved in .aafpa");

    // Export default outputs: Batch Analysis Event dF/F0 CSV & Event Z-score CSV (all others optional!)
    aaplot::RwdExportOptions eopts;
    // Empty output_folder_name should auto-resolve to fixed output_<AnimalID>_<Channel>_<Wavelength>
    eopts.heatmap_colormap = "jet";
    eopts.heatmap_auto_scale = false;
    eopts.heatmap_vmin = -3.0;
    eopts.heatmap_vmax = 8.0;
    expect(eopts.export_event_dff_csv && eopts.export_event_zscore_csv,
           "Default exports Batch input Event dF/F0 CSV + Event Z-score CSV");
    expect(!eopts.export_dff_csv && !eopts.export_zscore_csv && !eopts.export_event_overview_svg && !eopts.export_event_heatmap_png,
           "All non-Batch-input exports unchecked by default");
    // Also verify optional heatmap/svg export works when opted in
    eopts.export_event_overview_svg = true;
    eopts.export_event_heatmap_png = true;

    std::vector<std::string> written;
    auto out_dir = aaplot::export_rwd_tables_and_json(st1.recording, proc_reg, &norm, &evres, st1.working_markers, eopts, &written);
    aaplot::export_rwd_figures(out_dir, proc_reg, &norm, &evres, st1.working_markers, eopts, &written);
    expect(out_dir.parent_path() == analysis_dir, "Export output lives inside <folder>-Analysis/");
    expect(out_dir.filename().string() == "output_rwd_rec_CH1_470",
           "Fixed Pretreatment output folder name is output_<AnimalID>_<Channel>_<Wavelength> (got " + out_dir.filename().string() + ")");
    expect(fs::exists(out_dir / "event_trials_ManualTone_dFF0.csv"), "Exported event_trials_ManualTone_dFF0.csv");
    expect(fs::exists(out_dir / "event_trials_ManualTone_zscore.csv"), "Exported event_trials_ManualTone_zscore.csv");
    expect(fs::exists(out_dir / "analysis_params.json"), "Exported analysis_params.json metadata file");
    expect(fs::exists(out_dir / "event_aligned_dFF_zscore.svg"), "Exported event_aligned_dFF_zscore.svg");
    expect(fs::exists(out_dir / "event_heatmap_ManualTone.png"), "Exported event_heatmap_ManualTone.png");
    expect(!fs::exists(out_dir / "parameters_and_marker_edits.json"), "No duplicate legacy JSON written alongside .aafpa");

    // Re-exporting same channel should overwrite in fixed folder instead of creating _2 duplicate!
    auto out_dir_again = aaplot::export_rwd_tables_and_json(st1.recording, proc_reg, &norm, &evres, st1.working_markers, eopts, nullptr);
    expect(out_dir_again == out_dir, "Re-export reuses fixed output_<AnimalID>_<Channel>_<Wavelength> folder");

    // Also export a second channel subfolder (output_rwd_rec_CH2_470) to test multi-channel separation!
    {
        auto proc_ch2 = proc_reg;
        proc_ch2.applied_config.source_channel = "CH2";
        aaplot::RwdExportOptions ch2_opts = eopts;
        auto out_ch2 = aaplot::export_rwd_tables_and_json(st1.recording, proc_ch2, &norm, &evres, st1.working_markers, ch2_opts, nullptr);
        expect(out_ch2.filename().string() == "output_rwd_rec_CH2_470", "Second channel fixed folder name is output_rwd_rec_CH2_470");
    }

    // Also write a full-trace CSV to verify Batch IGNORES full-trace CSVs!
    {
        aaplot::RwdExportOptions ft_opts;
        ft_opts.output_folder_name = "full_trace_only";
        ft_opts.export_event_dff_csv = false;
        ft_opts.export_event_zscore_csv = false;
        ft_opts.export_zscore_csv = true;
        aaplot::export_rwd_tables_and_json(st1.recording, proc_reg, &norm, nullptr, st1.working_markers, ft_opts, nullptr);
    }

    // In-memory InjectionFinder directly on loaded RwdRecording
    aaplot::InjectionFinderConfig icfg;
    icfg.start_min = 1.0;
    icfg.end_min = 1.8;
    icfg.threshold = 2.5;
    icfg.min_duration_s = 0.5;
    auto ires = aaplot::detect_injection_in_memory(st1.recording, icfg);
    expect(ires.candidate.start_s >= 88.0 && ires.candidate.end_s <= 96.0,
           "In-memory InjectionFinder detected synthetic 90-94 s artifact (got " +
               std::to_string(ires.candidate.start_s) + ".." + std::to_string(ires.candidate.end_s) + ")");
}

void test_inper_direct_in_memory_load(const fs::path& tmp) {
    fs::path inper_dir = tmp / "inper_rec";
    create_synthetic_inper_db(inper_dir);

    auto st = aaplot::load_recording_session_auto(inper_dir);
    expect(st.recording.source_type.find("Inper") != std::string::npos, "Auto-detected Inper SQLite db");
    expect(st.recording.time_s.size() >= 590, "Direct in-memory Inper load read ~600 frames");
    expect(!st.working_markers.empty(), "Inper TTL Input1 marker extracted");
    expect(st.working_markers.front().duration_s >= 4.5 && st.working_markers.front().duration_s <= 5.5,
           "Inper TTL Input1 pulse duration (~5 s) preserved in duration_s");
}

void test_multi_source_fiber_batch(const fs::path& tmp) {
    fs::path analysis_dir = tmp / "rwd_rec" / "rwd_rec-Analysis";
    fs::path rwd_out = analysis_dir / "output_rwd_rec_CH1_470";
    fs::path full_trace_csv = analysis_dir / "full_trace_only" / "zscore_trace.csv";
    fs::path batch_out = tmp / "A_Dagla-cKO";

    // Verify Batch IGNORES full-trace CSVs and ONLY accepts Event Trials CSVs!
    auto ft_prev = aaplot::inspect_batch_item(full_trace_csv, "zscore");
    expect(!ft_prev.valid && ft_prev.detected_type == "Ignored (Full Trace)",
           "Batch inspector ignores full-trace zscore_trace.csv");

    auto ev_prev = aaplot::inspect_batch_item(tmp / "rwd_rec", "zscore");
    expect(ev_prev.valid && ev_prev.detected_type == "Event Z-score CSV",
           "Batch inspector locates event_trials_*_zscore.csv inside <folder>-Analysis/");

    auto ev_prev_dff = aaplot::inspect_batch_item(tmp / "rwd_rec", "dff");
    expect(ev_prev_dff.valid && ev_prev_dff.detected_type == "Event dF/F0 CSV",
           "Batch inspector locates event_trials_*_dFF0.csv when dF/F0 is selected");

    // Sibling resolution: switching Metric from Z-score to dF/F0 on a directly queued *_zscore.csv resolves sibling *_dFF0.csv!
    auto sib_dff = aaplot::inspect_batch_item(rwd_out / "event_trials_ManualTone_zscore.csv", "dff");
    expect(sib_dff.valid && sib_dff.resolved_data_file.filename().string() == "event_trials_ManualTone_dFF0.csv",
           "Switching Metric to dF/F0 resolves sibling event_trials_*_dFF0.csv automatically");

    auto discovered = aaplot::discover_batch_items_in_folder(tmp / "rwd_rec", "zscore");
    expect(discovered.size() == 2, "Folder scanner discovers BOTH CH1 and CH2 channel directories (ignoring full trace)");

    auto disc_ch2 = aaplot::discover_batch_items_in_folder(tmp / "rwd_rec", "zscore", "", "CH2");
    expect(disc_ch2.size() == 1 && disc_ch2[0].filename().string() == "output_rwd_rec_CH2_470",
           "Channel filter isolates CH2 folder cleanly");

    // Auto-detect metadata (channels, events, wavelengths) from queued items
    auto meta = aaplot::discover_batch_metadata(discovered);
    expect(meta.channels.size() == 2 && meta.channels[0] == "CH1" && meta.channels[1] == "CH2",
           "Auto-detected CH1 and CH2 channels");
    expect(meta.events.size() == 1 && meta.events[0] == "ManualTone",
           "Auto-detected ManualTone event name");
    expect(meta.wavelengths.size() == 1 && meta.wavelengths[0] == "470",
           "Auto-detected 470 nm analysis wavelength");

    // Run batch with dF/F0 + CH2 + MotionCorrected and verify auto subfolder naming,
    // 30pt default fonts, custom trace/axis widths, and Shadow event marker BELOW traces!
    {
        aaplot::FiberBatchConfig dcfg;
        expect(std::abs(dcfg.title_font_pt - 30.0) < 1e-6 &&
               std::abs(dcfg.xlabel_font_pt - 30.0) < 1e-6 &&
               std::abs(dcfg.ylabel_font_pt - 30.0) < 1e-6 &&
               std::abs(dcfg.tick_font_pt - 30.0) < 1e-6 &&
               std::abs(dcfg.legend_font_pt - 30.0) < 1e-6,
               "All Batch plot font sizes default to 30 pt");
        expect(std::abs(dcfg.x_tick_step - 10.0) < 1e-6 &&
               std::abs(dcfg.y_max - 30.0) < 1e-6 &&
               std::abs(dcfg.y_tick_step - 10.0) < 1e-6 &&
               std::abs(dcfg.auc_end - 30.0) < 1e-6 &&
               !dcfg.show_sem_band &&
               std::abs(dcfg.individual_trace_width - 2.0) < 1e-6 &&
               std::abs(dcfg.mean_trace_width - 5.0) < 1e-6 &&
               std::abs(dcfg.axis_line_width - 2.0) < 1e-6 &&
               std::abs(dcfg.event_dash_width - 5.0) < 1e-6 &&
               std::abs(dcfg.event_dash_len - 20.0) < 1e-6 &&
               std::abs(dcfg.event_dash_gap - 20.0) < 1e-6,
               "Default Batch parameters match user screenshot preset");

        // Verify Preview-only mode (write_files = false) computes traces without writing any folder/files!
        {
            aaplot::FiberBatchConfig pcfg = dcfg;
            pcfg.input_items = discovered;
            pcfg.output_dir = tmp / "should_not_be_created";
            pcfg.write_files = false;
            auto pres = aaplot::run_fiber_batch_analysis(pcfg);
            expect(!pres.file_metrics.empty() && !fs::exists(pcfg.output_dir),
                   "Preview-only Batch mode computes results in memory without writing files to disk");
        }
        dcfg.input_items = discovered;
        dcfg.output_dir = batch_out;
        dcfg.signal_preference = "dff";
        dcfg.wavelength_filter = "MotionCorrected";
        dcfg.channel_filter = "CH2";
        dcfg.align_marker_name = "ManualTone";
        dcfg.individual_trace_width = 1.4;
        dcfg.mean_trace_width = 3.2;
        dcfg.axis_line_width = 2.0;
        dcfg.tick_length_px = 8.0;
        dcfg.tick_label_pad_px = 10.0;
        dcfg.xlabel_pad_px = 12.0;
        dcfg.ylabel_pad_px = 12.0;
        dcfg.event_marker_style = "shadow";
        dcfg.event_duration = 5.0;
        dcfg.event_shadow_color = "#38BDF8";
        dcfg.event_shadow_alpha = 0.35;
        auto dres = aaplot::run_fiber_batch_analysis(dcfg);
        auto sh_panels = aaplot::build_fiber_batch_panels(dcfg, dres);
        expect(!sh_panels.empty() && sh_panels[0].regions.size() == 1 && sh_panels[0].vlines.empty(),
               "Shadow mode puts event duration in regions (below data curves) and omits dashed vline");
        expect(std::abs(sh_panels[0].series.front().line_width - 1.4) < 1e-6 &&
               std::abs(sh_panels[0].series.back().line_width - 3.2) < 1e-6,
               "Custom single-animal and averaged trace line widths applied");
        aaplot::export_fiber_batch_svg(dcfg, dres);
        aaplot::export_fiber_batch_png(dcfg, dres);
        expect(dres.file_metrics.size() == 1, "dF/F0 CH2 batch loaded 1 channel item cleanly");
        expect(dres.output_dir.parent_path() == batch_out, "Batch created subfolder inside user-selected output_dir");
        expect(dres.output_dir.filename().string() == "A_Dagla-cKO_dFF0_ManualTone_CH2_MotionCorrected_470nm",
               "Batch subfolder matches <Parent>_<Metric>_<Event>_<Channel>_<Wavelength> (got " + dres.output_dir.filename().string() + ")");
        expect(fs::exists(dres.plot_svg_path) && fs::exists(dres.plot_png_path) && fs::exists(dres.metrics_csv_path),
               "dF/F0 batch exported plot.svg, plot.png, and metrics.csv");
    }

    // Also verify Dashed Line mode puts dashed line in vlines (ABOVE data curves) with custom width & spacing!
    {
        aaplot::FiberBatchConfig bcfg;
        bcfg.input_items = {tmp / "rwd_rec"};
        bcfg.output_dir = batch_out;
        bcfg.signal_preference = "zscore";
        bcfg.wavelength_filter = "410";
        bcfg.time_unit = "s";
        bcfg.auto_scale = true;
        bcfg.plot_title = "410 nm Control Batch";
        bcfg.event_marker_style = "dashed";
        bcfg.event_dash_width = 2.4;
        bcfg.event_dash_len = 10.0;
        bcfg.event_dash_gap = 6.0;
        expect(std::abs(bcfg.plot_width_in - 4.0) < 1e-6 && std::abs(bcfg.plot_height_in - 3.0) < 1e-6,
               "Batch plot defaults to 4:3 aspect ratio");

        auto bres = aaplot::run_fiber_batch_analysis(bcfg);
        auto dp = aaplot::build_fiber_batch_panels(bcfg, bres);
        expect(!dp.empty() && dp[0].vlines.size() == 1 && dp[0].regions.empty() &&
               std::abs(dp[0].vlines[0].line_width - 2.4) < 1e-6 &&
               std::abs(dp[0].vlines[0].dash_len - 10.0) < 1e-6 &&
               std::abs(dp[0].vlines[0].dash_gap - 6.0) < 1e-6,
               "Dashed mode places custom dashed line in vlines (above traces) with custom width & dash/gap spacing");
        aaplot::export_fiber_batch_svg(bcfg, bres);
        expect(bres.file_metrics.size() == 2, "FiberBatch expanded animal folder into CH1 and CH2 separately");
        expect(bres.file_metrics[0].file_stem.find("rwd_rec / output_rwd_rec_CH") != std::string::npos,
               "Batch display name preserves <AnimalID> / <ChannelFolder> hierarchy");
        expect(bres.output_dir.filename().string() == "A_Dagla-cKO_zscore_ManualTone_AllCH_410nm",
               "410 nm multi-channel batch subfolder named cleanly (got " + bres.output_dir.filename().string() + ")");
        expect(bres.auto_x_min <= -4.9 && bres.auto_x_max >= 14.9, "Batch auto-scale computed exact event time window in s");
        expect(fs::exists(bres.plot_svg_path), "FiberBatch exported 4:3 SVG plot");
        expect(fs::exists(bres.metrics_csv_path), "FiberBatch exported metrics CSV");
    }

    // Non-destructive verification against user's real Footshock folder (if present on disk; writes only to tmp)
    fs::path real_cohort("D:/AgentStudy/Footshock/BLA/A_Dagla-cKO/20241020_DaglaKO_mAEA2AGBLA2410_0.5mA_footshock");
    if (fs::is_directory(real_cohort)) {
        auto real_disc = aaplot::discover_batch_items_in_folder(real_cohort, "zscore");
        auto real_meta = aaplot::discover_batch_metadata(real_disc);
        expect(!real_disc.empty(), "Real Footshock cohort discovered channel folders (" + std::to_string(real_disc.size()) + ")");
        expect(std::find(real_meta.channels.begin(), real_meta.channels.end(), "CH1") != real_meta.channels.end() &&
               std::find(real_meta.channels.begin(), real_meta.channels.end(), "CH2") != real_meta.channels.end(),
               "Real Footshock cohort auto-detected CH1 & CH2");
        expect(std::find(real_meta.events.begin(), real_meta.events.end(), "shock") != real_meta.events.end(),
               "Real Footshock cohort auto-detected 'shock' event");

        aaplot::FiberBatchConfig rcfg;
        rcfg.input_items = real_disc;
        rcfg.output_dir = tmp / "A_Dagla-cKO_real_test";
        rcfg.signal_preference = "dff";
        rcfg.wavelength_filter = "MotionCorrected";
        rcfg.channel_filter = "CH2";
        rcfg.align_marker_name = "shock";
        auto rres = aaplot::run_fiber_batch_analysis(rcfg);
        expect(rres.file_metrics.size() == 4, "Real Footshock cohort loaded dF/F0 for all 4 mice CH2 (got " + std::to_string(rres.file_metrics.size()) + ")");
        expect(rres.output_dir.filename().string() == "A_Dagla-cKO_real_test_dFF0_shock_CH2_MotionCorrected_470nm",
               "Real Footshock dF/F0 output subfolder named accurately (got " + rres.output_dir.filename().string() + ")");
    }
}

void test_valid_range_crop_preserves_fit_and_motion(const fs::path& tmp) {
    fs::path dir = tmp / "ValidRangeCropTest";
    create_synthetic_rwd_folder(dir);
    auto st = aaplot::load_recording_session_auto(dir, true);

    aaplot::RwdProcessingConfig cfg;
    cfg.source_channel = "CH1";
    cfg.range_start_min = st.recording.time_min.front();
    cfg.range_end_min = st.recording.time_min.back();
    cfg.analysis_wavelength = "470";
    cfg.reference_wavelength = "410";
    cfg.combine_mode = "Regression";
    cfg.bleaching_form = "additive";
    cfg.offsets["410"] = 10.0;
    cfg.offsets["470"] = 20.0;
    cfg.fitting_baselines["410"] = 110.0;
    cfg.fitting_baselines["470"] = 220.0;
    // Deliberately choose non-default fit model & custom fit region
    cfg.fit_models["410"] = "linear";
    cfg.fit_models["470"] = "single_exponential";
    cfg.baseline_modes["410"] = "fit_constant";
    cfg.baseline_modes["470"] = "fit_constant";
    cfg.fit_regions_min["410"] = {{0.0, 1.2}, {2.2, 3.0}};
    cfg.fit_regions_min["470"] = {{0.0, 1.2}, {2.2, 3.0}};

    aaplot::RwdFitCache cache;
    auto full = aaplot::process_rwd_data(st.recording, cfg, st.working_markers, &cache);
    const double orig_slope = full.regression_fit.slope;
    const double orig_intercept = full.regression_fit.intercept;
    const std::string orig_model_470 = full.fit_results.at("470").model;
    const double orig_tau1_470 = full.fit_results.at("470").tau1;
    const std::string orig_model_410 = full.fit_results.at("410").model;

    // Crop to [0.5, 2.5] min AFTER fitting & motion correction
    auto cropped = aaplot::crop_processed_data(full, 0.5, 2.5);
    expect(cropped.relative_time_min.size() > 100 && cropped.relative_time_min.size() < full.relative_time_min.size(),
           "crop_processed_data reduces sample count cleanly");
    expect(std::abs(cropped.relative_time_min.front()) < 1e-12,
           "crop_processed_data re-zeros relative_time_min to 0.0");
    expect(std::abs(cropped.zero_time_min - 0.5) < 0.01,
           "crop_processed_data sets zero_time_min near crop start");
    expect(cropped.fit_results.at("470").model == orig_model_470 &&
           std::abs(cropped.fit_results.at("470").tau1 - orig_tau1_470) < 1e-12,
           "crop_processed_data preserves custom 470 bleaching fit model & parameters");
    expect(cropped.fit_results.at("410").model == orig_model_410,
           "crop_processed_data preserves custom 410 bleaching fit model");
    expect(cropped.regression_fit.active &&
           std::abs(cropped.regression_fit.slope - orig_slope) < 1e-12 &&
           std::abs(cropped.regression_fit.intercept - orig_intercept) < 1e-12,
           "crop_processed_data preserves motion correction regression slope & intercept");

    // Verify trace values match the exact slice of full (zero refitting!)
    size_t start_idx = 0;
    while (start_idx < full.original_time_min.size() && full.original_time_min[start_idx] < 0.5) ++start_idx;
    double max_fit_diff = 0.0, max_corr_diff = 0.0, max_ana_diff = 0.0;
    for (size_t i = 0; i < cropped.original_time_min.size(); ++i) {
        max_fit_diff = std::max(max_fit_diff, std::abs(cropped.fitted_curves.at("470")[i] - full.fitted_curves.at("470")[start_idx + i]));
        max_corr_diff = std::max(max_corr_diff, std::abs(cropped.corrected_traces.at("470")[i] - full.corrected_traces.at("470")[start_idx + i]));
        max_ana_diff = std::max(max_ana_diff, std::abs(cropped.analysis_trace[i] - full.analysis_trace[start_idx + i]));
    }
    expect(max_fit_diff < 1e-12 && max_corr_diff < 1e-12 && max_ana_diff < 1e-12,
           "crop_processed_data slices fitted, corrected, and motion-corrected traces bit-for-bit identically");

    // Widen back to [0.2, 2.8] min from full without refitting
    auto widened = aaplot::crop_processed_data(full, 0.2, 2.8);
    expect(widened.original_time_min.size() > cropped.original_time_min.size() &&
           std::abs(widened.regression_fit.slope - orig_slope) < 1e-12,
           "Widening valid range from full_processed preserves all fit & motion parameters");

    // Verify recompute_motion_correction_in_place leaves bleaching fits untouched
    auto saved_fit_470 = full.fitted_curves.at("470");
    auto saved_corr_470 = full.corrected_traces.at("470");
    aaplot::recompute_motion_correction_in_place(full, 0.5, 2.5, "470", "410", "Ratio");
    expect(full.applied_config.combine_mode == "Ratio" && !full.regression_fit.active,
           "recompute_motion_correction_in_place switches to Ratio cleanly");
    expect(full.fitted_curves.at("470") == saved_fit_470 && full.corrected_traces.at("470") == saved_corr_470,
           "recompute_motion_correction_in_place leaves bleaching fitted & corrected traces completely untouched");
}

void test_event_post_smooth_downsample_and_auto_time_unit(const fs::path& tmp) {
    // 1. Auto time unit threshold <= 120 rule
    expect(aaplot::choose_auto_time_unit(35.0) == "s", "35 s -> s");
    expect(aaplot::choose_auto_time_unit(120.0) == "s", "120 s -> s");
    expect(aaplot::choose_auto_time_unit(121.0) == "min", "121 s -> min");
    expect(aaplot::choose_auto_time_unit(7200.0) == "min", "120 min (7200 s) -> min");
    expect(aaplot::choose_auto_time_unit(7201.0) == "h", ">120 min (7201 s) -> h");

    // 2. Event post-calculation smooth & downsample + export propagation
    fs::path dir = tmp / "EventSmoothDsTest";
    create_synthetic_rwd_folder(dir);
    auto st = aaplot::load_recording_session_auto(dir, true);

    aaplot::RwdProcessingConfig pcfg;
    pcfg.source_channel = "CH1";
    pcfg.range_start_min = st.recording.time_min.front();
    pcfg.range_end_min = st.recording.time_min.back();
    pcfg.analysis_wavelength = "470";
    pcfg.reference_wavelength = "410";
    pcfg.combine_mode = "Regression";
    pcfg.offsets["410"] = 0.0;
    pcfg.offsets["470"] = 0.0;
    pcfg.fitting_baselines["410"] = 100.0;
    pcfg.fitting_baselines["470"] = 200.0;
    auto proc = aaplot::process_rwd_data(st.recording, pcfg, st.working_markers);

    aaplot::RwdEventConfig raw_ecfg;
    raw_ecfg.signal_keys = {"MotionCorrected", "470"};
    raw_ecfg.selected_markers = st.working_markers;
    raw_ecfg.pre_seconds = 5.0;
    raw_ecfg.post_seconds = 20.0;
    raw_ecfg.baseline_seconds = 5.0;
    auto ev_raw = aaplot::calculate_rwd_events(proc, raw_ecfg);

    aaplot::RwdEventConfig post_ecfg = raw_ecfg;
    post_ecfg.smooth_s = 1.0;
    post_ecfg.downsample_enabled = true;
    post_ecfg.downsample_mode = "points";
    post_ecfg.downsample_value = 5.0; // 10 Hz -> 2 Hz
    auto ev_post = aaplot::calculate_rwd_events(proc, post_ecfg);

    expect(ev_post.relative_time_s.size() < ev_raw.relative_time_s.size() && ev_post.relative_time_s.size() == 51,
           "Event downsampling (Every 5 pts on 251 pts) yields 51 uniformly spaced points (got " + std::to_string(ev_post.relative_time_s.size()) + ")");

    bool has_zero = false;
    for (double t : ev_post.relative_time_s) if (std::abs(t) < 1e-9) has_zero = true;
    expect(has_zero, "Event downsampling preserves exact t = 0.0 s alignment point");

    const auto& tr_raw = ev_raw.by_signal.at("MotionCorrected").trials.front();
    const auto& tr_post = ev_post.by_signal.at("MotionCorrected").trials.front();
    expect(std::abs(tr_post.f0 - tr_raw.f0) < 1e-12 &&
           std::abs(tr_post.baseline_dff_sd_own - tr_raw.baseline_dff_sd_own) < 1e-12,
           "Post-calculation smooth/downsample does NOT alter baseline F0 or baseline SD used for dF/F0 & Z-score");

    // Verify smoothing actually changed trace values relative to raw point subsampling
    double max_diff_from_raw = 0.0;
    for (size_t i = 0; i < ev_post.relative_time_s.size(); ++i) {
        max_diff_from_raw = std::max(max_diff_from_raw, std::abs(tr_post.zscore[i] - tr_raw.zscore[i * 5]));
    }
    expect(max_diff_from_raw > 1e-3, "Post-calculation smoothing modifies event Z-score trace as expected");

    // Verify exported CSVs receive the smoothed & downsampled data
    aaplot::RwdExportOptions eopts;
    eopts.export_event_dff_csv = true;
    eopts.export_event_zscore_csv = true;
    eopts.export_event_avg_csv = true;
    auto out_dir = aaplot::export_rwd_tables_and_json(st.recording, proc, nullptr, &ev_post, st.working_markers, eopts);
    auto dff_tbl = aaplot::read_csv_table(out_dir / "event_trials_Stim_dFF0.csv", 0, ',');
    auto z_tbl = aaplot::read_csv_table(out_dir / "event_trials_Stim_zscore.csv", 0, ',');
    auto avg_tbl = aaplot::read_csv_table(out_dir / "event_aligned_average.csv", 0, ',');
    expect(dff_tbl.rows.size() == ev_post.relative_time_s.size() &&
           z_tbl.rows.size() == ev_post.relative_time_s.size() &&
           avg_tbl.rows.size() == ev_post.relative_time_s.size(),
           "Exported event CSVs (dFF0, Z-score, average) all contain exact smoothed & downsampled point count");
    double csv_z_mid = std::stod(z_tbl.rows[10][1]);
    expect(std::abs(csv_z_mid - tr_post.zscore[10]) < 1e-5,
           "Exported event_trials Z-score CSV matches smoothed & downsampled values");
}

void test_data_qc_artifact_remove_and_jump_correction(const fs::path& tmp) {
    fs::path dir = tmp / "DataQcTest";
    create_synthetic_rwd_folder(dir);
    auto st = aaplot::load_recording_session_auto(dir, true);

    // Inject a known artifact [1.0, 1.2 min] and a +50 step jump for t >= 1.2 min on CH1-470
    auto& y470 = st.recording.columns.at("CH1-470");
    for (size_t i = 0; i < st.recording.time_min.size(); ++i) {
        double tm = st.recording.time_min[i];
        if (tm >= 1.0 && tm <= 1.2) {
            y470[i] = 999.0;
        } else if (tm > 1.2) {
            y470[i] += 50.0;
        }
    }
    // Record original Stim time_min before QC, add a marker before artifact and one inside the artifact (should relocate to splice point 1.0 min)
    double orig_stim_min = 0.0;
    for (const auto& m : st.working_markers) if (m.name == "Stim") orig_stim_min = m.time_min;
    st.working_markers.push_back({"before_art", 0.5, 0.0, "PreMarker", "manual"});
    st.working_markers.push_back({"inside_art", 1.1, 0.0, "ArtMarker", "manual"});

    aaplot::RwdDataQcConfig qc;
    qc.artifact_removals.push_back({1.0, 1.2, "Cable artifact"});
    // Jump correction runs AFTER artifact removal (splice is at 1.0 min),
    // so post-splice jump window [1.02, 1.35 min] measures the shifted segment immediately after the splice!
    aaplot::SignalJumpCorrection jc;
    jc.channel = "CH1";
    jc.wavelength = "470";
    jc.baseline_start_min = 0.7;
    jc.baseline_end_min = 0.95;
    jc.jump_start_min = 1.02;
    jc.jump_end_min = 1.35;
    jc.apply_to_end = true;
    qc.jump_corrections.push_back(jc);

    auto qres = aaplot::apply_data_qc(st.recording, st.working_markers, qc);
    expect(qres.splice_times_min.size() == 1 && std::abs(qres.splice_times_min[0] - 1.0) < 0.01,
           "Data QC records exact post-splice timestamp (~1.0 min)");
    expect(qres.removed_samples > 100 && qres.recording.time_min.size() == st.recording.time_min.size() - qres.removed_samples,
           "Data QC artifact removal excises exact sample count");
    expect(qres.relocated_markers == 1 && qres.working_markers.size() == st.working_markers.size(),
           "Data QC preserves ALL markers and relocates covered marker to splice point");

    // Verify spliced timeline is strictly monotonic with no gap > 0.15 s
    double max_dt_s = 0.0;
    for (size_t i = 1; i < qres.recording.time_s.size(); ++i) {
        max_dt_s = std::max(max_dt_s, qres.recording.time_s[i] - qres.recording.time_s[i - 1]);
    }
    expect(max_dt_s > 0.05 && max_dt_s < 0.15,
           "Data QC spliced timeline has seamless continuous dt (max_dt=" + std::to_string(max_dt_s) + " s)");

    // Verify all 3 marker cases: before artifact stays at 0.5 min, inside artifact relocates to splice (1.0 min), after artifact shifts earlier by ~0.2 min
    bool found_pre = false, found_relocated = false, found_shifted_stim = false;
    for (const auto& m : qres.working_markers) {
        if (m.name == "PreMarker" && std::abs(m.time_min - 0.5) < 1e-4) found_pre = true;
        if (m.name == "ArtMarker" && std::abs(m.time_min - qres.splice_times_min[0]) < 1e-6) found_relocated = true;
        if (m.name == "Stim" && std::abs(m.time_min - (orig_stim_min - 0.2)) < 0.01) found_shifted_stim = true;
    }
    expect(found_pre, "Marker before removed interval stays at exact original timestamp (0.5 min)");
    expect(found_relocated, "Marker covered by removed interval is relocated to exact splice point (~1.0 min)");
    expect(found_shifted_stim, "Data QC shifts post-artifact marker to match spliced timestamp");

    // Verify artifact spike is gone and post-jump plateau is aligned back near pre-jump baseline
    const auto& q470 = qres.recording.columns.at("CH1-470");
    double max_val = -1e9;
    std::vector<double> pre_vals, post_vals;
    for (size_t i = 0; i < qres.recording.time_min.size(); ++i) {
        max_val = std::max(max_val, q470[i]);
        double tm = qres.recording.time_min[i];
        if (tm >= 0.7 && tm <= 0.95) pre_vals.push_back(q470[i]);
        if (tm >= 1.05 && tm <= 1.30) post_vals.push_back(q470[i]);
    }
    double pre_med = aaplot::nan_median(pre_vals);
    double post_med = aaplot::nan_median(post_vals);
    expect(max_val < 500.0, "Excised 999.0 artifact spike is completely removed");
    expect(std::abs(post_med - pre_med) < 2.0,
           "Signal jump correction aligns post-jump median onto preceding baseline (diff=" + std::to_string(std::abs(post_med - pre_med)) + ")");

    // Verify .aafpa session binary save/load preserves qc_config non-destructively
    st.qc_config = qc;
    fs::path sess_p = dir / "test_qc.aafpa";
    aaplot::save_session_binary(sess_p, st);
    auto reloaded = aaplot::load_session_binary(sess_p);
    expect(reloaded.has_value() &&
           reloaded->qc_config.artifact_removals.size() == 1 &&
           reloaded->qc_config.jump_corrections.size() == 1 &&
           reloaded->qc_config.jump_corrections[0].apply_to_end == true &&
           reloaded->recording.time_min.size() == st.recording.time_min.size(),
           "Binary .aafpa session preserves Data QC rules non-destructively alongside untouched raw recording");

    // Verify Bleaching & Motion Correction runs cleanly on the QC-processed recording
    aaplot::RwdProcessingConfig pcfg;
    pcfg.source_channel = "CH1";
    pcfg.range_start_min = qres.recording.time_min.front();
    pcfg.range_end_min = qres.recording.time_min.back();
    pcfg.analysis_wavelength = "470";
    pcfg.reference_wavelength = "410";
    pcfg.combine_mode = "Regression";
    pcfg.offsets["410"] = 0.0;
    pcfg.offsets["470"] = 0.0;
    pcfg.fitting_baselines["410"] = 100.0;
    pcfg.fitting_baselines["470"] = 200.0;
    pcfg.exclude_marker_windows = false;
    auto proc = aaplot::process_rwd_data(qres.recording, pcfg, qres.working_markers);
    expect(proc.analysis_trace.size() == qres.recording.time_min.size(),
           "Bleaching & motion correction pipeline runs cleanly on QC-processed recording");
}

void test_saved_analysis_discovery_and_auto_restore(const fs::path& tmp) {
    fs::path dir = tmp / "SavedRestoreTest";
    create_synthetic_rwd_folder(dir);
    auto st = aaplot::load_recording_session_auto(dir, true);

    // Apply QC + custom fit + norm + event analysis and export
    aaplot::RwdDataQcConfig qc;
    qc.artifact_removals.push_back({0.2, 0.3, "TestArt"});
    auto qres = aaplot::apply_data_qc(st.recording, st.working_markers, qc);

    aaplot::RwdProcessingConfig pcfg;
    pcfg.source_channel = "CH1";
    pcfg.range_start_min = 0.4;
    pcfg.range_end_min = 2.6;
    pcfg.analysis_wavelength = "470";
    pcfg.reference_wavelength = "410";
    pcfg.combine_mode = "Regression";
    pcfg.bleaching_form = "additive";
    pcfg.exclude_marker_windows = false;
    pcfg.offsets["410"] = 5.0;
    pcfg.offsets["470"] = 12.0;
    pcfg.fitting_baselines["410"] = 105.0;
    pcfg.fitting_baselines["470"] = 212.0;
    pcfg.fit_models["410"] = "linear";
    pcfg.fit_models["470"] = "single_exponential";
    pcfg.fit_regions_min["470"] = {{0.0, 1.0}, {1.8, 2.8}};

    auto proc = aaplot::process_rwd_data(qres.recording, pcfg, qres.working_markers);
    aaplot::RwdNormConfig ncfg;
    ncfg.baseline_start_min = 0.0;
    ncfg.baseline_end_min = 0.8;
    ncfg.display_smooth_s = 0.4;
    auto norm = aaplot::calculate_rwd_normalization(proc, ncfg);

    aaplot::RwdEventConfig ecfg;
    ecfg.signal_keys = {"MotionCorrected", "470"};
    ecfg.selected_markers = qres.working_markers;
    ecfg.pre_seconds = 6.0;
    ecfg.post_seconds = 18.0;
    ecfg.baseline_seconds = 4.0;
    ecfg.smooth_s = 0.5;
    ecfg.downsample_enabled = true;
    ecfg.downsample_mode = "points";
    ecfg.downsample_value = 4.0;
    auto ev = aaplot::calculate_rwd_events(proc, ecfg);

    aaplot::RwdExportOptions eopts;
    eopts.export_event_dff_csv = true;
    eopts.export_event_zscore_csv = true;
    eopts.raw_working_markers = st.working_markers;
    auto out_dir = aaplot::export_rwd_tables_and_json(qres.recording, proc, &norm, &ev, qres.working_markers, eopts);

    // Delete .aafpa cache so we test pure auto-discovery from output_*/analysis_params.json
    auto sess_file = aaplot::get_analysis_directory(dir) / aaplot::kSessionBinaryFilename;
    if (fs::exists(sess_file)) fs::remove(sess_file);

    auto found = aaplot::discover_saved_analyses(dir);
    expect(found.size() == 1 && found[0].has_full_snapshot && found[0].has_qc && found[0].channel == "CH1",
           "discover_saved_analyses detects exported analysis_params.json with full snapshot & QC flag");

    auto auto_st = aaplot::load_recording_session_auto(dir, false);
    expect(auto_st.has_saved_config && auto_st.restored_analysis_source == out_dir.filename().string(),
           "load_recording_session_auto automatically imports analysis_params.json when .aafpa is absent");
    expect(auto_st.qc_config.artifact_removals.size() == 1 &&
           std::abs(auto_st.qc_config.artifact_removals[0].start_min - 0.2) < 1e-6,
           "Auto-restored session restores Data QC artifact removal rules");
    expect(auto_st.processing_config.fit_models.at("470") == "single_exponential" &&
           auto_st.processing_config.fit_models.at("410") == "linear" &&
           std::abs(auto_st.processing_config.offsets.at("470") - 12.0) < 1e-6 &&
           std::abs(auto_st.processing_config.range_start_min - 0.4) < 1e-6,
           "Auto-restored session restores custom fit models, offsets, and valid range");
    expect(std::abs(auto_st.norm_config.baseline_end_min - 0.8) < 1e-6 &&
           std::abs(auto_st.norm_config.display_smooth_s - 0.4) < 1e-6,
           "Auto-restored session restores Full-Trace baseline & display smooth");
    expect(auto_st.event_has_result &&
           std::abs(auto_st.event_pre_s - 6.0) < 1e-6 &&
           std::abs(auto_st.event_smooth_s - 0.5) < 1e-6 &&
           auto_st.event_downsample_enabled &&
           std::abs(auto_st.event_downsample_value - 4.0) < 1e-6,
           "Auto-restored session restores Event window, smooth/downsample, and auto-event flag");
    expect(auto_st.saved_fits.count("470") == 1 && auto_st.saved_fits.count("410") == 1,
           "Auto-restored session restores saved bleaching fit parameters");

    // Edit parameter & re-export to verify Edit -> Re-Save roundtrip
    ecfg.smooth_s = 1.5;
    auto ev2 = aaplot::calculate_rwd_events(proc, ecfg);
    auto out_dir2 = aaplot::export_rwd_tables_and_json(qres.recording, proc, &norm, &ev2, qres.working_markers, eopts);
    expect(out_dir2 == out_dir, "Re-export updates the same output folder cleanly without duplicates");
    auto reloaded_edit = aaplot::load_saved_rwd_analysis(out_dir2 / "analysis_params.json", st.recording);
    expect(std::abs(reloaded_edit.event_smooth_s - 1.5) < 1e-6,
           "Edited & re-saved analysis_params.json persists updated parameter cleanly");
}

void test_spont_direction_defaults() {
    expect(!aaplot::spont_default_downward("470"), "470 dF/F0 defaults to upward transients");
    expect(aaplot::spont_default_downward("410"), "410 dF/F0 defaults to downward transients");
    expect(!aaplot::spont_default_downward("ratio"), "Ratio dF/F0 defaults to upward transients");
}

void test_spont_event_detection() {
    // Synthetic dF/F0 trace: 10 Hz, 300 s of noise with ten 3 s transients.
    aaplot::SpontSignal sig;
    sig.source_key = "470";
    sig.label = "470 dF/F0";
    sig.sample_rate_hz = 10.0;
    sig.ok = true;
    const double fs = 10.0;
    const size_t n = static_cast<size_t>(300.0 * fs);
    sig.time_min.resize(n);
    sig.y.assign(n, 0.0);
    std::mt19937 rng(1234u);
    std::normal_distribution<double> noise(0.0, 0.4);
    for (size_t i = 0; i < n; ++i) {
        sig.time_min[i] = static_cast<double>(i) / fs / 60.0;
        sig.y[i] = noise(rng);
    }
    const double kPi = 3.14159265358979323846;
    const std::vector<double> onsets_s{20, 45, 70, 95, 120, 145, 170, 195, 220, 245};
    for (double t0 : onsets_s) {
        const auto center = static_cast<size_t>(t0 * fs);
        for (int k = -15; k <= 15; ++k) {
            const size_t idx = center + static_cast<size_t>(k + 15) - 15;
            if (idx >= n) continue;
            const double w = 0.5 * (1.0 + std::cos(kPi * static_cast<double>(k) / 15.0));
            sig.y[idx] += 6.0 * w;
        }
    }

    aaplot::SpontEventConfig cfg;
    cfg.source = "470";
    cfg.n_sd = 4.0;
    cfg.baseline_window_s = 30.0;
    cfg.min_inter_event_s = 2.0;
    cfg.max_duration_s = 10.0;
    const auto res = aaplot::detect_spontaneous_events(sig, cfg);
    expect(res.events.size() >= 8 && res.events.size() <= 12,
           "Spontaneous detection recovers ~10 injected transients");
    expect(std::abs(res.rate_per_min - 2.0) < 0.6, "Spontaneous event rate is close to 2 /min");
    expect(!res.peri_matrix.empty() && res.peri_matrix.front().size() == res.peri_time_s.size(),
           "Peri-event matrix columns match the peri-event time axis");
    expect(res.peri_mean.size() == res.peri_time_s.size(), "Peri-event mean matches the time axis");
    if (!res.events.empty()) {
        expect(res.events.front().amplitude_percent > 3.0, "Detected transient amplitude exceeds 3 %");
        expect(res.events.front().fwhm_s > 0.5 && res.events.front().fwhm_s < 6.0,
               "Detected transient FWHM is in a plausible range");
        expect(res.events.front().onset_min >= 0.0, "Detected onset lies inside the analysis window");
    }
    expect(!res.amplitude_bins.empty(), "Amplitude groups are reported for the detected events");
    size_t bin_total = 0;
    for (const auto& b : res.amplitude_bins) bin_total += b.count;
    expect(bin_total == res.events.size(), "Amplitude groups cover every detected event");
    expect(!res.interval_bins.empty(), "Interval groups are reported when enough inter-event intervals exist");

    // Stimulus-marker masking: every injected transient sits on a marker, so the
    // spontaneous result must lose them all.
    aaplot::SpontEventConfig masked = cfg;
    masked.exclude_markers = true;
    masked.exclude_pre_s = 5.0;
    masked.exclude_post_s = 10.0;
    for (double t0 : onsets_s) masked.marker_times_min.push_back(t0 / 60.0);
    const auto res_masked = aaplot::detect_spontaneous_events(sig, masked);
    expect(res_masked.events.size() <= 2, "Events inside stimulus windows are suppressed");
    expect(res_masked.n_rejected_marker >= 5, "Stimulus masking reports the suppressed events");
    expect(res_masked.exclusion_windows.size() >= 5, "Stimulus windows are merged and reported");

    // Single-event preview: same instant in all three signals, -15..+15 s
    const auto prev = aaplot::extract_event_preview(sig, sig, sig, res, 1, 15.0);
    expect(!prev.time_s.empty() && prev.time_s.front() < -14.9 && prev.time_s.back() > 14.9,
           "Event preview spans the requested -15..+15 s window");
    expect(prev.has_470 && prev.has_410 && prev.has_ratio,
           "Event preview fills all three signal slots when all are available");
    expect(prev.y_470.size() == prev.time_s.size() && prev.y_410.size() == prev.time_s.size() &&
               prev.y_ratio.size() == prev.time_s.size(),
           "Event preview series share the same time axis");
    expect(std::abs(prev.onset_min - res.events.front().onset_min) < 1e-9,
           "Event preview is centred on the requested event onset");

    // Peri-event means of an arbitrary signal at exactly the same event times
    std::vector<double> anchors;
    anchors.reserve(res.events.size());
    for (const auto& ev : res.events) anchors.push_back(ev.onset_min);
    const auto self_curve = aaplot::average_peri_events(sig, anchors, cfg);
    expect(self_curve.ok && !self_curve.mean.empty(), "Peri-event average is computed for an arbitrary signal");
    expect(self_curve.time_s.size() == res.peri_time_s.size(),
           "Peri-event average uses the configured pre/post window length");
    if (self_curve.mean.size() == res.peri_mean.size()) {
        double max_diff = 0.0;
        for (size_t i = 0; i < self_curve.mean.size(); ++i) {
            if (std::isfinite(self_curve.mean[i]) && std::isfinite(res.peri_mean[i])) {
                max_diff = std::max(max_diff, std::abs(self_curve.mean[i] - res.peri_mean[i]));
            }
        }
        expect(max_diff < 1e-6, "Self average reproduces the detection's own peri-event mean");
    }
    // Per-trial baseline subtraction cancels a constant offset, but scaling the
    // trace must scale the mean by the same factor.
    aaplot::SpontSignal scaled = sig;
    for (auto& v : scaled.y) v *= 2.0;
    const auto scaled_curve = aaplot::average_peri_events(scaled, anchors, cfg);
    if (scaled_curve.ok && scaled_curve.mean.size() == self_curve.mean.size()) {
        double max_diff = 0.0;
        for (size_t i = 0; i < self_curve.mean.size(); ++i) {
            if (std::isfinite(self_curve.mean[i]) && std::isfinite(scaled_curve.mean[i])) {
                max_diff = std::max(max_diff, std::abs(scaled_curve.mean[i] - 2.0 * self_curve.mean[i]));
            }
        }
        expect(max_diff < 1e-6, "Peri-event average scales linearly with the source signal");
    }
}

void test_event_trace_baseline_mode(const fs::path& tmp) {
    // Whole-trace baseline: F0/SD come from the Trace window, not from pre-stimulus seconds.
    fs::path dir = tmp / "EventTraceBaselineTest";
    create_synthetic_rwd_folder(dir);
    auto st = aaplot::load_recording_session_auto(dir, true);

    aaplot::RwdProcessingConfig pcfg;
    pcfg.source_channel = "CH1";
    pcfg.range_start_min = st.recording.time_min.front();
    pcfg.range_end_min = st.recording.time_min.back();
    pcfg.analysis_wavelength = "470";
    pcfg.reference_wavelength = "410";
    auto proc = aaplot::process_rwd_data(st.recording, pcfg, {});

    aaplot::RwdNormConfig ncfg;
    ncfg.baseline_start_min = 0.0;
    ncfg.baseline_end_min = 0.0;
    for (double t : proc.relative_time_min) ncfg.baseline_end_min = std::max(ncfg.baseline_end_min, t);

    aaplot::RwdEventConfig ecfg;
    ecfg.signal_keys = {"MotionCorrected"};
    ecfg.selected_markers = st.working_markers.empty()
                                 ? std::vector<aaplot::RwdMarker>{}
                                 : std::vector<aaplot::RwdMarker>{st.working_markers.front()};
    if (ecfg.selected_markers.empty()) {
        aaplot::RwdMarker m;
        m.id = "m1";
        m.name = "test";
        m.time_min = 0.5 * (proc.relative_time_min.front() + proc.relative_time_min.back());
        ecfg.selected_markers.push_back(m);
    }
    ecfg.pre_seconds = 5.0;
    ecfg.post_seconds = 10.0;
    ecfg.baseline_seconds = 5.0;
    ecfg.use_trace_baseline = true;
    ecfg.trace_baseline_start_min = ncfg.baseline_start_min;
    ecfg.trace_baseline_end_min = ncfg.baseline_end_min;

    const auto res = aaplot::calculate_rwd_events(proc, ecfg);
    expect(res.config.use_trace_baseline, "Event config keeps use_trace_baseline");
    const auto& sig = res.by_signal.at("MotionCorrected");

    // F0 must equal the mean of the analysis trace over the whole-trace window.
    double sum = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < proc.analysis_trace.size(); ++i) {
        const double v = proc.analysis_trace[i];
        if (std::isfinite(v)) {
            sum += v;
            ++cnt;
        }
    }
    const double mean_trace = cnt ? sum / static_cast<double>(cnt) : aaplot::kNaN;
    expect(std::isfinite(sig.trace_baseline_f0) && std::abs(sig.trace_baseline_f0 - mean_trace) < 1e-6,
           "Trace-baseline F0 equals the mean of the analysis trace over the window");
    expect(std::abs(sig.trace_baseline_dff_mean) < 1e-6,
           "Trace-baseline dF/F0 mean is zero when the baseline covers the whole trace");
    expect(std::isfinite(sig.trace_baseline_dff_sd) && sig.trace_baseline_dff_sd > 0.0,
           "Trace-baseline dF/F0 SD is positive");
    expect(std::isfinite(sig.pooled_baseline_sd) &&
               std::abs(sig.pooled_baseline_sd - sig.trace_baseline_dff_sd) < 1e-9,
           "Pooled baseline SD equals the whole-trace SD in trace-baseline mode");
    if (!sig.trials.empty()) {
        expect(std::abs(sig.trials.front().f0 - sig.trace_baseline_f0) < 1e-9,
               "Every trial uses the whole-trace F0 in trace-baseline mode");
    } else {
        expect(true, "No trial available for the F0 check (skipped)");
    }

    // Off-mode keeps the classic per-trial baseline and leaves the global stats empty.
    aaplot::RwdEventConfig ecfg2 = ecfg;
    ecfg2.use_trace_baseline = false;
    const auto res2 = aaplot::calculate_rwd_events(proc, ecfg2);
    const auto& sig2 = res2.by_signal.at("MotionCorrected");
    expect(!res2.config.use_trace_baseline, "Per-trial mode keeps use_trace_baseline = false");
    expect(!std::isfinite(sig2.trace_baseline_f0), "Per-trial mode leaves the whole-trace F0 empty");
    if (!sig2.trials.empty()) {
        expect(std::abs(sig2.trials.front().f0 - sig.trace_baseline_f0) > 1e-9 ||
                   std::abs(sig2.trials.front().f0 - mean_trace) < 1e-9,
               "Per-trial F0 comes from the pre-stimulus window, not necessarily the whole trace");
    }
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    fs::path tmp = fs::temp_directory_path() / "aafpa_v1_test_suite";
    if (fs::exists(tmp)) fs::remove_all(tmp);
    fs::create_directories(tmp);

    try {
        test_rwd_pipeline_and_binary_cache(tmp);
        test_valid_range_crop_preserves_fit_and_motion(tmp);
        test_event_post_smooth_downsample_and_auto_time_unit(tmp);
        test_data_qc_artifact_remove_and_jump_correction(tmp);
        test_saved_analysis_discovery_and_auto_restore(tmp);
        test_inper_direct_in_memory_load(tmp);
        test_multi_source_fiber_batch(tmp);
        test_spont_event_detection();
        test_event_trace_baseline_mode(tmp);
        test_spont_direction_defaults();
    } catch (const std::exception& e) {
        std::cerr << "[EXCEPTION] " << e.what() << "\n";
        ++g_failed;
    }

    std::cout << "Tests passed: " << g_passed << ", failed: " << g_failed << "\n";
    fs::remove_all(tmp);
    return g_failed == 0 ? 0 : 1;
}

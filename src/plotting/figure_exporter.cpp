#include "plotting/figure_exporter.hpp"
#include "core/csv_io.hpp"
#include "core/math_utils.hpp"

#include <QImage>
#include <QPainter>
#include <QSvgGenerator>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace aaplot {

void export_panels_to_png(
    const std::filesystem::path& path, const std::vector<PlotPanelSpec>& panels,
    int width_px, int height_px, const PlotRenderStyle& style) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    width_px = std::clamp(width_px, 400, 12000);
    height_px = std::clamp(height_px, 300, 12000);
    QImage img(width_px, height_px, QImage::Format_ARGB32);
    img.fill(style.transparent_bg ? Qt::transparent : Qt::white);
    QPainter painter(&img);
    render_plot_panels(painter, QRectF(0, 0, width_px, height_px), panels, style);
    painter.end();
    if (!img.save(QString::fromStdString(path.string()), "PNG")) {
        throw std::runtime_error("Failed to save PNG image: " + path.string());
    }
}

void export_panels_to_svg(
    const std::filesystem::path& path, const std::vector<PlotPanelSpec>& panels,
    int width_px, int height_px, const PlotRenderStyle& style) {
    if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
    QSvgGenerator gen;
    gen.setFileName(QString::fromStdString(path.string()));
    gen.setSize(QSize(width_px, height_px));
    gen.setViewBox(QRect(0, 0, width_px, height_px));
    gen.setTitle("AAFiberPhotometryAnalysis v1.0 Vector Figure");
    gen.setResolution(96);
    QPainter painter(&gen);
    render_plot_panels(painter, QRectF(0, 0, width_px, height_px), panels, style);
    painter.end();
}

std::vector<PlotPanelSpec> build_injection_finder_panels(const InjectionFinderResult& res) {
    std::vector<PlotPanelSpec> panels;
    if (res.uniform_t_s.empty()) return panels;

    {
        PlotPanelSpec pa;
        pa.title = QString("A. Artifact Index (Search Window: %1 - %2 min)")
            .arg(res.search_start_min, 0, 'f', 1).arg(res.search_end_min, 0, 'f', 1);
        pa.y_label = "log10(Index)"; pa.x_label = "Time (min)";
        const size_t bp = 100, nb = std::max<size_t>(1, res.uniform_t_s.size() / bp);
        PlotSeries s; s.label = "Artifact Index"; s.color = QColor(15, 118, 110); s.line_width = 1.5;
        for (size_t b = 0; b < nb; ++b) {
            size_t lo = b * bp, hi = std::min(res.uniform_t_s.size(), lo + bp), cnt = 0;
            double sum = 0.0;
            for (size_t i = lo; i < hi; ++i) if (std::isfinite(res.artifact_index[i])) { sum += res.artifact_index[i]; ++cnt; }
            if (cnt > 0) { s.x.push_back(res.uniform_t_s[lo] / 60.0); s.y.push_back(std::log10(std::max(1.0, sum / cnt))); }
        }
        pa.series.push_back(std::move(s));
        pa.regions.push_back({res.search_start_min, res.search_end_min, QColor(250, 204, 21, 55), QColor(202, 138, 4, 160),
                              QString("Search %1-%2 min").arg(res.search_start_min, 0, 'f', 0).arg(res.search_end_min, 0, 'f', 0)});
        PlotVLine vl; vl.x = res.candidate.peak_t_s / 60.0; vl.color = QColor(220, 38, 38); vl.line_width = 1.6;
        vl.label = QString("Peak %1x @ %2 min").arg(res.candidate.peak, 0, 'f', 1).arg(vl.x, 0, 'f', 2);
        pa.vlines.push_back(vl);
        pa.min_height_px = 190;
        panels.push_back(std::move(pa));
    }

    double mid_s = 0.5 * (res.candidate.start_s + res.candidate.end_s);
    double half_s = std::max(180.0, (res.candidate.end_s - res.candidate.start_s) * 3.0);
    double z0_s = std::max(res.uniform_t_s.front(), mid_s - half_s), z1_s = std::min(res.uniform_t_s.back(), mid_s + half_s);
    {
        PlotPanelSpec pb;
        pb.title = QString("B. Candidate Window (%1 - %2 min, dur=%3 s)")
            .arg(res.candidate.start_s / 60.0, 0, 'f', 2).arg(res.candidate.end_s / 60.0, 0, 'f', 2)
            .arg(res.candidate.end_s - res.candidate.start_s, 0, 'f', 1);
        pb.y_label = "Detrended"; pb.x_label = "Time (min)";
        pb.x_min = z0_s / 60.0; pb.x_max = z1_s / 60.0;
        static const std::vector<QColor> kPal = {QColor(124,58,237), QColor(5,150,105), QColor(37,99,235), QColor(225,29,72), QColor(217,119,6)};
        size_t i0 = static_cast<size_t>(std::lower_bound(res.uniform_t_s.begin(), res.uniform_t_s.end(), z0_s) - res.uniform_t_s.begin());
        size_t i1 = static_cast<size_t>(std::upper_bound(res.uniform_t_s.begin(), res.uniform_t_s.end(), z1_s) - res.uniform_t_s.begin());
        for (size_t c = 0; c < res.detrended_channels.size(); ++c) {
            PlotSeries s; s.label = QString::fromStdString(c < res.channel_names.size() ? res.channel_names[c] : ("Ch" + std::to_string(c + 1)));
            s.color = kPal[c % kPal.size()]; s.line_width = 1.3;
            for (size_t i = i0; i < i1; ++i) { s.x.push_back(res.uniform_t_s[i] / 60.0); s.y.push_back(res.detrended_channels[c][i]); }
            pb.series.push_back(std::move(s));
        }
        pb.regions.push_back({res.candidate.start_s / 60.0, res.candidate.end_s / 60.0, QColor(249, 115, 22, 55), QColor(234, 88, 12, 210), "Detected Window"});
        pb.min_height_px = 200;
        panels.push_back(std::move(pb));
    }

    if (!res.motion_t_s.empty() && res.motion_t_s.size() == res.motion_val.size()) {
        PlotPanelSpec pc;
        pc.title = "C. Behavior Video Motion"; pc.y_label = "Motion"; pc.x_label = "Time (min)";
        pc.x_min = z0_s / 60.0; pc.x_max = z1_s / 60.0;
        PlotSeries sm; sm.label = "Motion"; sm.color = QColor(30, 64, 175); sm.line_width = 1.5;
        for (size_t i = 0; i < res.motion_t_s.size(); ++i)
            if (res.motion_t_s[i] >= z0_s && res.motion_t_s[i] <= z1_s) { sm.x.push_back(res.motion_t_s[i] / 60.0); sm.y.push_back(res.motion_val[i]); }
        pc.series.push_back(std::move(sm));
        pc.regions.push_back({res.candidate.start_s / 60.0, res.candidate.end_s / 60.0, QColor(249, 115, 22, 55), QColor(234, 88, 12, 210), ""});
        pc.min_height_px = 175;
        panels.push_back(std::move(pc));
    }
    return panels;
}

void export_injection_finder_figure(const InjectionFinderResult& res) {
    auto panels = build_injection_finder_panels(res);
    PlotRenderStyle st; st.font_scale = 1.15;
    export_panels_to_png(res.out_figure_path, panels, 1560, panels.size() >= 3 ? 980 : 720, st);
}

PlotRenderStyle build_fiber_batch_render_style(const FiberBatchConfig& cfg, bool /*dark_mode*/, bool /*for_export*/) {
    PlotRenderStyle st;
    // Always render Batch plots with white background & pure black axes/text (even in Dark Mode!)
    st.dark_mode = false;
    st.transparent_bg = false;
    st.x_unit_suffix = QString::fromStdString(cfg.time_unit.empty() ? "s" : cfg.time_unit);
    st.font_scale = 1.0;
    st.show_shared_legend = cfg.show_legend;
    st.axis_line_width = cfg.axis_line_width;
    st.tick_length_px = cfg.tick_length_px;
    st.tick_label_pad_px = cfg.tick_label_pad_px;
    st.xlabel_pad_px = cfg.xlabel_pad_px;
    st.ylabel_pad_px = cfg.ylabel_pad_px;
    st.title_font_family = QString::fromStdString(cfg.title_font_family);
    st.title_font_pt = cfg.title_font_pt;
    st.xlabel_font_family = QString::fromStdString(cfg.xlabel_font_family);
    st.xlabel_font_pt = cfg.xlabel_font_pt;
    st.ylabel_font_family = QString::fromStdString(cfg.ylabel_font_family);
    st.ylabel_font_pt = cfg.ylabel_font_pt;
    st.tick_font_family = QString::fromStdString(cfg.tick_font_family);
    st.tick_font_pt = cfg.tick_font_pt;
    st.legend_font_family = QString::fromStdString(cfg.legend_font_family);
    st.legend_font_pt = cfg.legend_font_pt;
    return st;
}

std::vector<PlotPanelSpec> build_fiber_batch_panels(const FiberBatchConfig& cfg, const FiberBatchResult& res) {
    PlotPanelSpec p;
    QString tu = QString::fromStdString(cfg.time_unit.empty() ? "s" : cfg.time_unit);
    p.title = QString::fromStdString(cfg.plot_title);
    p.x_label = QString("Time (%1)").arg(tu);
    p.y_label = (cfg.signal_preference == "dff") ? "dF/F0 (%)" : "Z-score";
    p.x_min = cfg.auto_scale ? res.auto_x_min : cfg.x_min;
    p.x_max = cfg.auto_scale ? res.auto_x_max : cfg.x_max;
    p.x_tick_step = cfg.auto_scale ? res.auto_x_step : cfg.x_tick_step;
    p.x_zero_centered_ticks = true;
    p.y_min = cfg.auto_scale ? res.auto_y_min : cfg.y_min;
    p.y_max = cfg.auto_scale ? res.auto_y_max : cfg.y_max;
    p.y_tick_step = cfg.auto_scale ? res.auto_y_step : cfg.y_tick_step;
    p.despine = true;
    p.transparent_bg = false;
    p.min_height_px = 520;
    if (cfg.plot_width_in > 0.1 && cfg.plot_height_in > 0.1) {
        p.aspect_ratio = cfg.plot_width_in / cfg.plot_height_in;
    }

    // Event shadow goes into p.regions (rendered BELOW all data traces!)
    if (cfg.event_marker_style == "shadow" && cfg.event_duration > 0.0) {
        QColor scol(QString::fromStdString(cfg.event_shadow_color.empty() ? "#94A3B8" : cfg.event_shadow_color));
        if (!scol.isValid()) scol = QColor(148, 163, 184);
        scol.setAlphaF(static_cast<float>(std::clamp(cfg.event_shadow_alpha, 0.0, 1.0)));
        PlotShadedRegion reg;
        reg.x0 = 0.0;
        reg.x1 = cfg.event_duration;
        reg.color = scol;
        reg.border_color = Qt::transparent;
        p.regions.push_back(std::move(reg));
    }

    const auto& tx = res.common_time_unit.empty() ? res.common_time_s : res.common_time_unit;
    for (size_t i = 0; i < res.aligned_traces.size(); ++i) {
        PlotSeries s; s.label = QString::fromStdString(res.trace_names[i]);
        s.x = tx; s.y = res.aligned_traces[i];
        s.color = QColor(148, 163, 184, 150);
        s.line_width = std::max(0.1, cfg.individual_trace_width);
        s.show_in_legend = false;
        p.series.push_back(std::move(s));
    }
    PlotSeries ms;
    ms.label = QString("Mean (n=%1)").arg(res.aligned_traces.size());
    ms.x = tx; ms.y = res.mean_trace;
    if (cfg.show_sem_band) ms.sem = res.sem_trace;
    ms.color = (cfg.color_scheme == "Blue") ? QColor(70, 130, 180) : QColor(184, 134, 11);
    ms.line_width = std::max(0.2, cfg.mean_trace_width);
    p.series.push_back(std::move(ms));

    // Event dashed line goes into p.vlines (rendered ABOVE all data traces!)
    if (cfg.event_marker_style == "dashed" || cfg.event_marker_style.empty()) {
        PlotVLine v0;
        v0.x = 0.0;
        QColor dcol(QString::fromStdString(cfg.event_dash_color.empty() ? "#000000" : cfg.event_dash_color));
        if (!dcol.isValid()) dcol = Qt::black;
        v0.color = dcol;
        v0.pen_style = Qt::DashLine;
        v0.line_width = std::max(0.2, cfg.event_dash_width);
        v0.dash_len = std::max(0.5, cfg.event_dash_len);
        v0.dash_gap = std::max(0.5, cfg.event_dash_gap);
        p.vlines.push_back(v0);
    }
    return {p};
}

std::pair<int, int> compute_fiber_batch_canvas_size(const FiberBatchConfig& cfg) {
    int w = std::max(720, static_cast<int>(std::lround(std::max(1.0, cfg.plot_width_in) * 240.0)));
    int h = std::max(540, static_cast<int>(std::lround(std::max(1.0, cfg.plot_height_in) * 240.0)));
    return {w, h};
}

void export_fiber_batch_svg(const FiberBatchConfig& cfg, const FiberBatchResult& res) {
    auto panels = build_fiber_batch_panels(cfg, res);
    if (!panels.empty()) panels[0].aspect_ratio = 0.0; // SVG canvas itself has exact W:H
    PlotRenderStyle st = build_fiber_batch_render_style(cfg, false, true);
    auto [w, h] = compute_fiber_batch_canvas_size(cfg);
    export_panels_to_svg(res.plot_svg_path, panels, w, h, st);
}

void export_fiber_batch_png(const FiberBatchConfig& cfg, const FiberBatchResult& res) {
    auto panels = build_fiber_batch_panels(cfg, res);
    if (!panels.empty()) panels[0].aspect_ratio = 0.0;
    PlotRenderStyle st = build_fiber_batch_render_style(cfg, false, true);
    auto [w, h] = compute_fiber_batch_canvas_size(cfg);
    auto out_path = res.plot_png_path.empty() ? (res.output_dir / "plot.png") : res.plot_png_path;
    if (!out_path.parent_path().empty()) std::filesystem::create_directories(out_path.parent_path());
    // 2x supersampled white-background PNG (exact visual match to SVG at crisp high DPI!)
    constexpr double kScale = 2.0;
    int pw = std::clamp(static_cast<int>(std::lround(w * kScale)), 400, 12000);
    int ph = std::clamp(static_cast<int>(std::lround(h * kScale)), 300, 12000);
    QImage img(pw, ph, QImage::Format_ARGB32);
    img.fill(Qt::white);
    QPainter painter(&img);
    painter.scale(static_cast<double>(pw) / w, static_cast<double>(ph) / h);
    render_plot_panels(painter, QRectF(0, 0, w, h), panels, st);
    painter.end();
    if (!img.save(QString::fromStdString(out_path.string()), "PNG")) {
        throw std::runtime_error("Failed to save Batch PNG image: " + out_path.string());
    }
}

static QColor wl_color(const std::string& wl) {
    if (wl == "410") return QColor(124, 58, 237);
    if (wl == "470") return QColor(5, 150, 105);
    if (wl == "560") return QColor(225, 29, 72);
    return QColor(15, 23, 42);
}

void export_rwd_figures(
    const std::filesystem::path& out_dir, const RwdProcessedData& proc,
    const RwdNormalizedData* norm, const RwdEventAnalysisResult* events,
    const std::vector<RwdMarker>& working_markers, const RwdExportOptions& opts,
    std::vector<std::string>* out_written_files) {
    auto rf = [&](const std::filesystem::path& p) { if (out_written_files) out_written_files->push_back(p.filename().string()); };
    const auto& tx = norm ? norm->relative_time_min : proc.relative_time_min;
    const double sm_s = norm ? norm->config.display_smooth_s : 0.0;
    PlotRenderStyle st; st.font_scale = 1.1;

    auto add_m = [&](PlotPanelSpec& p) {
        double zmin = (norm && norm->config.zero_time_min.has_value()) ? *norm->config.zero_time_min : proc.zero_time_min;
        for (const auto& m : working_markers) {
            PlotVLine vl; vl.x = m.time_min - zmin;
            vl.x_end = (m.duration_s > 0.0) ? (vl.x + m.duration_s / 60.0) : vl.x;
            vl.color = QColor(239, 68, 68, 150); vl.line_width = 1.0;
            p.vlines.push_back(vl);
        }
        if (norm && opts.export_annotation == "baseline") {
            p.regions.push_back({norm->config.baseline_start_min, norm->config.baseline_end_min,
                                 QColor(14, 165, 233, 35), QColor(14, 165, 233, 140), "Baseline"});
        }
    };

    if (opts.export_corrected_png) {
        std::vector<PlotPanelSpec> ps;
        for (const auto& wl : proc.wavelengths) {
            PlotPanelSpec p; p.title = QString("Corrected %1 nm").arg(QString::fromStdString(wl));
            p.y_label = "Fluorescence"; p.x_label = "Time (min)";
            p.series.push_back({QString("Corrected %1").arg(QString::fromStdString(wl)), tx,
                                apply_display_smoothing(proc.corrected_traces.at(wl), proc.sample_rate_hz, sm_s), {}, wl_color(wl), 1.4});
            add_m(p); ps.push_back(std::move(p));
        }
        PlotPanelSpec pa; pa.title = QString::fromStdString(proc.analysis_label); pa.y_label = "MotionCorrected"; pa.x_label = "Time (min)";
        pa.series.push_back({"MotionCorrected", tx, apply_display_smoothing(proc.analysis_trace, proc.sample_rate_hz, sm_s), {}, QColor(15, 23, 42), 1.5});
        add_m(pa); ps.push_back(std::move(pa));
        auto fp = out_dir / "corrected_fluorescence_trace.png";
        export_panels_to_png(fp, ps, 1500, static_cast<int>(ps.size() * 280 + 80), st); rf(fp);
    }

    if (norm && (opts.export_dff_png || opts.export_dff_svg)) {
        std::vector<PlotPanelSpec> ps;
        {
            PlotPanelSpec p;
            p.title = QString("%1 dF/F0 (%) | F0 = %2").arg(QString::fromStdString(proc.analysis_label)).arg(norm->analysis_f0_mean, 0, 'f', 2);
            p.y_label = "dF/F0 (%)"; p.x_label = "Time (min)";
            p.series.push_back({"MotionCorrected dF/F0", tx, apply_display_smoothing(norm->dff_percent, proc.sample_rate_hz, sm_s), {}, QColor(15, 23, 42), 1.5});
            add_m(p); ps.push_back(std::move(p));
        }
        for (const auto& wl : proc.wavelengths) {
            PlotPanelSpec p;
            p.title = QString("%1 nm dF/F0 (%) | F0 = %2").arg(QString::fromStdString(wl)).arg(norm->channel_f0_mean.at(wl), 0, 'f', 2);
            p.y_label = "dF/F0 (%)"; p.x_label = "Time (min)";
            p.series.push_back({QString("%1 dF/F0").arg(QString::fromStdString(wl)), tx, apply_display_smoothing(norm->dff_by_wl.at(wl), proc.sample_rate_hz, sm_s), {}, wl_color(wl), 1.4});
            add_m(p); ps.push_back(std::move(p));
        }
        if (opts.export_dff_png) { auto fp = out_dir / "dFF0_trace.png"; export_panels_to_png(fp, ps, 1500, static_cast<int>(ps.size() * 270 + 80), st); rf(fp); }
        if (opts.export_dff_svg) { auto fp = out_dir / "dFF0_trace.svg"; export_panels_to_svg(fp, ps, 1100, static_cast<int>(ps.size() * 210 + 60), st); rf(fp); }
    }

    if (norm && (opts.export_zscore_png || opts.export_zscore_svg)) {
        std::vector<PlotPanelSpec> ps;
        {
            PlotPanelSpec p; p.title = QString("%1 Z-score").arg(QString::fromStdString(proc.analysis_label));
            p.y_label = "Z-score"; p.x_label = "Time (min)";
            p.series.push_back({"MotionCorrected Z-score", tx, apply_display_smoothing(norm->zscore, proc.sample_rate_hz, sm_s), {}, QColor(15, 23, 42), 1.5});
            add_m(p); ps.push_back(std::move(p));
        }
        for (const auto& wl : proc.wavelengths) {
            PlotPanelSpec p; p.title = QString("%1 nm Z-score").arg(QString::fromStdString(wl));
            p.y_label = "Z-score"; p.x_label = "Time (min)";
            p.series.push_back({QString("%1 Z-score").arg(QString::fromStdString(wl)), tx, apply_display_smoothing(norm->zscore_by_wl.at(wl), proc.sample_rate_hz, sm_s), {}, wl_color(wl), 1.4});
            add_m(p); ps.push_back(std::move(p));
        }
        if (opts.export_zscore_png) { auto fp = out_dir / "zscore_trace.png"; export_panels_to_png(fp, ps, 1500, static_cast<int>(ps.size() * 270 + 80), st); rf(fp); }
        if (opts.export_zscore_svg) { auto fp = out_dir / "zscore_trace.svg"; export_panels_to_svg(fp, ps, 1100, static_cast<int>(ps.size() * 210 + 60), st); rf(fp); }
    }

    if (events && !events->signal_order.empty()) {
        static const std::vector<QColor> kSC = {QColor(15,118,110), QColor(124,58,237), QColor(225,29,72), QColor(37,99,235)};
        const double xl = -events->config.pre_seconds, xr = events->config.post_seconds;
        const bool az = (events->config.average_z_mode == "average_trace" || events->config.average_z_mode == "z_of_mean_dff");

        if (opts.export_event_overview_png || opts.export_event_overview_svg) {
            PlotPanelSpec p1, p2, p3, p4;
            p1.title = "Event Trials: dF/F0 (%)"; p1.y_label = "dF/F0 (%)"; p1.x_min = xl; p1.x_max = xr;
            p2.title = "Event Average: dF/F0 (Mean +/- SEM)"; p2.y_label = "dF/F0 (%)"; p2.x_min = xl; p2.x_max = xr;
            p3.title = "Event Trials: Z-score"; p3.y_label = "Z-score"; p3.x_min = xl; p3.x_max = xr;
            p4.title = az ? "Event Average: Z-score of Average" : "Event Average: Z-score (Mean +/- SEM)";
            p4.y_label = "Z-score"; p4.x_label = "Time from Marker (s)"; p4.x_min = xl; p4.x_max = xr;
            for (auto* p : {&p1, &p2, &p3, &p4}) {
                p->regions.push_back({-events->config.baseline_seconds, 0.0, QColor(14, 165, 233, 30), QColor(14, 165, 233, 120), "Base"});
                p->vlines.push_back({0.0, 0.0, QColor(220, 38, 38), Qt::DashLine, 1.4, "", -1, false});
            }
            for (size_t si = 0; si < events->signal_order.size(); ++si) {
                const auto& e = events->by_signal.at(events->signal_order[si]);
                QColor c = kSC[si % kSC.size()], tc = c; tc.setAlpha(75);
                for (const auto& td : e.trials) {
                    p1.series.push_back({"", events->relative_time_s, td.dff_percent, {}, tc, 0.9, Qt::SolidLine, false, 2.0, false});
                    p3.series.push_back({"", events->relative_time_s, td.zscore, {}, tc, 0.9, Qt::SolidLine, false, 2.0, false});
                }
                QString lbl = QString::fromStdString(e.signal_label) + QString(" (n=%1)").arg(e.trials.size());
                p2.series.push_back({lbl, events->relative_time_s, e.dff_mean, e.dff_sem, c, 2.2});
                p4.series.push_back({lbl, events->relative_time_s, az ? e.zscore_of_average : e.zscore_mean, az ? std::vector<double>{} : e.zscore_sem, c, 2.2});
            }
            std::vector<PlotPanelSpec> ov = {p1, p2, p3, p4};
            if (opts.export_event_overview_png) { auto fp = out_dir / "event_aligned_dFF_zscore.png"; export_panels_to_png(fp, ov, 1450, 1150, st); rf(fp); }
            if (opts.export_event_overview_svg) { auto fp = out_dir / "event_aligned_dFF_zscore.svg"; export_panels_to_svg(fp, ov, 1050, 860, st); rf(fp); }
        }

        std::set<std::string> mnames;
        for (const auto& sk : events->signal_order) for (const auto& td : events->by_signal.at(sk).trials) mnames.insert(td.marker_name);
        for (const auto& mn : mnames) {
            std::string smn = sanitize_filename(mn);
            if (opts.export_event_trials_png) {
                PlotPanelSpec pd, pz;
                pd.title = QString("Marker '%1' Trials: dF/F0 (%)").arg(QString::fromStdString(mn)); pd.y_label = "dF/F0 (%)"; pd.x_min = xl; pd.x_max = xr;
                pz.title = QString("Marker '%1' Trials: Z-score").arg(QString::fromStdString(mn)); pz.y_label = "Z-score"; pz.x_label = "Time from Marker (s)"; pz.x_min = xl; pz.x_max = xr;
                pd.vlines.push_back({0.0, 0.0, QColor(220, 38, 38), Qt::DashLine, 1.3, "", -1, false});
                pz.vlines.push_back({0.0, 0.0, QColor(220, 38, 38), Qt::DashLine, 1.3, "", -1, false});
                for (size_t si = 0; si < events->signal_order.size(); ++si) {
                    const auto& e = events->by_signal.at(events->signal_order[si]);
                    QColor c = kSC[si % kSC.size()];
                    for (const auto& td : e.trials) if (td.marker_name == mn) {
                        pd.series.push_back({"", events->relative_time_s, td.dff_percent, {}, c, 1.1, Qt::SolidLine, false, 2.0, false});
                        pz.series.push_back({"", events->relative_time_s, td.zscore, {}, c, 1.1, Qt::SolidLine, false, 2.0, false});
                    }
                }
                auto fp = out_dir / ("event_trials_" + smn + ".png"); export_panels_to_png(fp, {pd, pz}, 1350, 760, st); rf(fp);
            }
            if (opts.export_event_heatmap_png) {
                PlotPanelSpec hd, hz;
                hd.title = QString("Heatmap '%1': dF/F0 (%)").arg(QString::fromStdString(mn)); hd.x_min = xl; hd.x_max = xr;
                hz.title = QString("Heatmap '%1': Z-score").arg(QString::fromStdString(mn)); hz.x_label = "Time (s)"; hz.x_min = xl; hz.x_max = xr;
                hd.heatmap.enabled = true; hd.heatmap.x_axis = events->relative_time_s;
                hz.heatmap.enabled = true; hz.heatmap.x_axis = events->relative_time_s;
                std::vector<double> ad, azv;
                for (const auto& sk : events->signal_order) {
                    const auto& e = events->by_signal.at(sk);
                    for (const auto& td : e.trials) if (td.marker_name == mn) {
                        QString rl = QString("%1 T%2").arg(QString::fromStdString(e.export_prefix)).arg(td.trial_index);
                        hd.heatmap.row_labels.push_back(rl); hd.heatmap.matrix.push_back(td.dff_percent);
                        hz.heatmap.row_labels.push_back(rl); hz.heatmap.matrix.push_back(td.zscore);
                        for (double v : td.dff_percent) if (std::isfinite(v)) ad.push_back(std::abs(v));
                        for (double v : td.zscore) if (std::isfinite(v)) azv.push_back(std::abs(v));
                    }
                }
                if (!hd.heatmap.matrix.empty()) {
                    QString cmap = QString::fromStdString(opts.heatmap_colormap.empty() ? "bgy" : opts.heatmap_colormap);
                    hd.heatmap.colormap = cmap;
                    hz.heatmap.colormap = cmap;
                    if (!opts.heatmap_auto_scale && opts.heatmap_vmax > opts.heatmap_vmin) {
                        double ld = std::max(1.0, nan_percentile(ad, 98.0));
                        hd.heatmap.vmin = -ld; hd.heatmap.vmax = ld;
                        hz.heatmap.vmin = opts.heatmap_vmin; hz.heatmap.vmax = opts.heatmap_vmax;
                    } else {
                        double ld = std::max(1.0, nan_percentile(ad, 98.0)), lz = std::max(1.0, nan_percentile(azv, 98.0));
                        hd.heatmap.vmin = -ld; hd.heatmap.vmax = ld; hz.heatmap.vmin = -lz; hz.heatmap.vmax = lz;
                    }
                    hd.vlines.push_back({0.0, 0.0, Qt::black, Qt::DashLine, 1.4, "", -1, false});
                    hz.vlines.push_back({0.0, 0.0, Qt::black, Qt::DashLine, 1.4, "", -1, false});
                    int hp = std::clamp(static_cast<int>(hd.heatmap.matrix.size() * 44 + 260), 620, 4800);
                    auto fp = out_dir / ("event_heatmap_" + smn + ".png"); export_panels_to_png(fp, {hd, hz}, 1350, hp, st); rf(fp);
                }
            }
        }
    }
}

} // namespace aaplot

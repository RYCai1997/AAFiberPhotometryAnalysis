#include "plotting/sci_plot_widget.hpp"
#include "core/math_utils.hpp"

#include <QContextMenuEvent>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace aaplot {

namespace {

double nice_step(double span, int target_ticks = 6) {
    if (!(std::isfinite(span) && span > 0.0)) return 1.0;
    double raw = span / std::max(1, target_ticks);
    double mag = std::pow(10.0, std::floor(std::log10(raw)));
    double norm = raw / mag;
    double nice = (norm <= 1.5) ? 1.0 : (norm <= 3.0 ? 2.0 : (norm <= 7.0 ? 5.0 : 10.0));
    return nice * mag;
}

std::vector<double> build_ticks(double lo, double hi, std::optional<double> step_opt, bool zero_centered) {
    std::vector<double> ticks;
    if (!(std::isfinite(lo) && std::isfinite(hi) && hi > lo)) return ticks;
    double step = (step_opt.has_value() && std::isfinite(*step_opt) && *step_opt > 0.0) ? *step_opt : nice_step(hi - lo, 6);
    if ((hi - lo) / step > 200.0) step = nice_step(hi - lo, 6);
    if (zero_centered && lo <= 0.0 && hi >= 0.0) {
        int k0 = static_cast<int>(std::ceil((lo - 1e-9 * step) / step));
        int k1 = static_cast<int>(std::floor((hi + 1e-9 * step) / step));
        for (int k = k0; k <= k1; ++k) {
            double v = static_cast<double>(k) * step;
            ticks.push_back(std::abs(v) < 1e-12 * step ? 0.0 : v);
        }
    } else {
        for (double v = std::ceil((lo - 1e-9 * step) / step) * step; v <= hi + 1e-9 * step; v += step) {
            ticks.push_back(std::abs(v) < 1e-12 * step ? 0.0 : v);
        }
    }
    return ticks;
}

QString format_tick(double v) {
    if (std::abs(v) < 1e-12) return "0";
    if (std::abs(v) >= 1e5 || (std::abs(v) > 0.0 && std::abs(v) < 1e-3)) return QString::number(v, 'g', 4);
    return QString::number(v, 'g', 5);
}

struct ColorStop { double p; int r, g, b; };

QColor sample_stops(const ColorStop* stops, int n_stops, double t) {
    t = std::clamp(t, 0.0, 1.0);
    for (int i = 0; i < n_stops - 1; ++i) {
        if (t <= stops[i + 1].p) {
            double f = (t - stops[i].p) / std::max(1e-9, stops[i + 1].p - stops[i].p);
            return QColor(static_cast<int>(std::lround(stops[i].r + f * (stops[i + 1].r - stops[i].r))),
                          static_cast<int>(std::lround(stops[i].g + f * (stops[i + 1].g - stops[i].g))),
                          static_cast<int>(std::lround(stops[i].b + f * (stops[i + 1].b - stops[i].b))));
        }
    }
    return QColor(stops[n_stops - 1].r, stops[n_stops - 1].g, stops[n_stops - 1].b);
}

QColor eval_heatmap_lut(const QString& cmap, double t) {
    QString lo = cmap.toLower();
    if (lo == "jet") {
        static constexpr ColorStop kJet[7] = {
            {0.00, 0, 0, 128}, {0.15, 0, 0, 255}, {0.38, 0, 255, 255},
            {0.55, 0, 220, 60}, {0.72, 255, 255, 0}, {0.88, 255, 64, 0}, {1.00, 128, 0, 0}
        };
        return sample_stops(kJet, 7, t);
    }
    if (lo == "rdbu_r") {
        static constexpr ColorStop kRdBu[5] = {
            {0.0, 5, 48, 97}, {0.25, 67, 147, 195}, {0.5, 247, 247, 247},
            {0.75, 214, 96, 77}, {1.0, 103, 0, 31}
        };
        return sample_stops(kRdBu, 5, t);
    }
    if (lo == "parula") {
        static constexpr ColorStop kParula[6] = {
            {0.0, 53, 42, 135}, {0.25, 20, 133, 212}, {0.5, 56, 185, 158},
            {0.75, 196, 190, 61}, {0.9, 250, 215, 42}, {1.0, 249, 251, 14}
        };
        return sample_stops(kParula, 6, t);
    }
    if (lo == "plasma") {
        static constexpr ColorStop kPlasma[5] = {
            {0.0, 13, 8, 135}, {0.25, 126, 3, 168}, {0.5, 204, 71, 120},
            {0.75, 248, 149, 64}, {1.0, 240, 249, 33}
        };
        return sample_stops(kPlasma, 5, t);
    }
    // Default "bgy" / "viridis" (Blue -> Green -> Yellow)
    static constexpr ColorStop kBgy[5] = {
        {0.0, 18, 35, 120}, {0.25, 28, 105, 168}, {0.5, 33, 168, 132},
        {0.75, 132, 212, 75}, {1.0, 253, 231, 37}
    };
    return sample_stops(kBgy, 5, t);
}

void infer_panel_bounds(const PlotPanelSpec& p, double& x0, double& x1, double& y0, double& y1) {
    x0 = std::numeric_limits<double>::infinity(); x1 = -std::numeric_limits<double>::infinity();
    y0 = std::numeric_limits<double>::infinity(); y1 = -std::numeric_limits<double>::infinity();
    if (p.heatmap.enabled && !p.heatmap.x_axis.empty()) {
        x0 = p.heatmap.x_axis.front(); x1 = p.heatmap.x_axis.back();
        y0 = 0.0; y1 = static_cast<double>(std::max<size_t>(1, p.heatmap.matrix.size()));
    } else {
        for (const auto& s : p.series) {
            size_t n = std::min(s.x.size(), s.y.size());
            for (size_t i = 0; i < n; ++i) {
                if (std::isfinite(s.x[i]) && std::isfinite(s.y[i])) {
                    x0 = std::min(x0, s.x[i]); x1 = std::max(x1, s.x[i]);
                    double ly = s.y[i], hy = s.y[i];
                    if (i < s.sem.size() && std::isfinite(s.sem[i])) { ly -= s.sem[i]; hy += s.sem[i]; }
                    y0 = std::min(y0, ly); y1 = std::max(y1, hy);
                }
            }
        }
        for (const auto& hl : p.hlines) {
            if (std::isfinite(hl.y)) { y0 = std::min(y0, hl.y); y1 = std::max(y1, hl.y); }
        }
        if (std::isfinite(y0) && std::isfinite(y1)) {
            double pad = (y1 > y0) ? 0.07 * (y1 - y0) : (std::abs(y0) * 0.1 + 1.0);
            y0 -= pad; y1 += pad;
        }
    }
    if (p.x_min.has_value() && std::isfinite(*p.x_min)) x0 = *p.x_min;
    if (p.x_max.has_value() && std::isfinite(*p.x_max)) x1 = *p.x_max;
    if (p.y_min.has_value() && std::isfinite(*p.y_min)) y0 = *p.y_min;
    if (p.y_max.has_value() && std::isfinite(*p.y_max)) y1 = *p.y_max;
    if (!std::isfinite(x0) || !std::isfinite(x1) || x1 <= x0) { x0 = 0.0; x1 = 1.0; }
    if (!std::isfinite(y0) || !std::isfinite(y1) || y1 <= y0) { y0 = -1.0; y1 = 1.0; }
}

} // namespace

void render_plot_panels(
    QPainter& painter, const QRectF& total_rect,
    const std::vector<PlotPanelSpec>& panels, const PlotRenderStyle& style,
    std::vector<QRectF>* out_plot_rects) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const bool any_transparent = style.transparent_bg || (!panels.empty() && panels[0].transparent_bg);
    const QColor bg_col = style.dark_mode ? QColor(11, 17, 32) : QColor(255, 255, 255);
    const QColor card_bg = style.dark_mode ? QColor(15, 23, 42) : QColor(255, 255, 255);
    const QColor text_col = style.dark_mode ? QColor(241, 245, 249) : QColor(0, 0, 0);
    const QColor sub_col = style.dark_mode ? QColor(226, 232, 240) : QColor(0, 0, 0);
    const QColor grid_col = style.dark_mode ? QColor(30, 41, 59, 180) : QColor(226, 232, 240, 190);
    const QColor axis_col = style.dark_mode ? QColor(226, 232, 240) : QColor(0, 0, 0);

    if (!any_transparent) painter.fillRect(total_rect, bg_col);
    if (out_plot_rects) out_plot_rects->clear();
    if (panels.empty()) {
        painter.setFont(QFont("Segoe UI", static_cast<int>(std::lround(11 * style.font_scale))));
        painter.setPen(sub_col);
        painter.drawText(total_rect, Qt::AlignCenter, "No recording loaded yet.");
        painter.restore();
        return;
    }

    struct LegEntry { QString label; QColor color; Qt::PenStyle pen; bool scatter; };
    std::vector<LegEntry> legend;
    if (style.show_shared_legend) {
        std::set<QString> seen;
        for (const auto& p : panels)
            for (const auto& s : p.series)
                if (s.show_in_legend && !s.label.isEmpty() && seen.insert(s.label).second)
                    legend.push_back({s.label, s.color, s.pen_style, s.is_scatter});
    }

    const double fs = style.font_scale;
    auto make_font = [&](const QString& fam, double pt, int weight = QFont::Normal) {
        QFont f(fam.isEmpty() ? QString("Arial") : fam);
        f.setPointSizeF(std::clamp(pt * fs, 5.0, 120.0));
        f.setWeight(static_cast<QFont::Weight>(weight));
        return f;
    };
    QFont title_font = make_font(style.title_font_family, style.title_font_pt, QFont::DemiBold);
    QFont xlabel_font = make_font(style.xlabel_font_family, style.xlabel_font_pt, QFont::Normal);
    QFont ylabel_font = make_font(style.ylabel_font_family, style.ylabel_font_pt, QFont::Normal);
    QFont tick_font = make_font(style.tick_font_family, style.tick_font_pt, QFont::Normal);
    QFont legend_font = make_font(style.legend_font_family, style.legend_font_pt, QFont::Normal);
    QFontMetricsF fm_title(title_font, painter.device());
    QFontMetricsF fm_xl(xlabel_font, painter.device());
    QFontMetricsF fm_yl(ylabel_font, painter.device());
    QFontMetricsF fm_tick(tick_font, painter.device());

    const double axis_lw = std::max(0.2, style.axis_line_width) * fs;
    const double tick_len = std::max(0.0, style.tick_length_px) * fs;
    const double tick_pad = std::max(0.0, style.tick_label_pad_px) * fs;
    const double xl_pad = std::max(0.0, style.xlabel_pad_px) * fs;
    const double yl_pad = std::max(0.0, style.ylabel_pad_px) * fs;
    const double tick_h = std::max(14.0 * fs, fm_tick.height() + 4.0 * fs);

    auto measure_tick_w = [&](const QString& s) {
        return std::max(fm_tick.horizontalAdvance(s), fm_tick.boundingRect(s).width());
    };

    // Precompute actual max X/Y-tick widths across panels so margins never clip even at 30-96pt fonts!
    double max_ytick_w = measure_tick_w("-99");
    double max_xtick_w = measure_tick_w("30");
    bool any_y_label = false;
    for (const auto& p : panels) {
        if (!p.y_label.isEmpty()) any_y_label = true;
        double bx0, bx1, by0, by1;
        infer_panel_bounds(p, bx0, bx1, by0, by1);
        for (double yt : build_ticks(by0, by1, p.y_tick_step, false)) {
            max_ytick_w = std::max(max_ytick_w, measure_tick_w(format_tick(yt)));
        }
        for (double xt : build_ticks(bx0, bx1, p.x_tick_step, p.x_zero_centered_ticks)) {
            max_xtick_w = std::max(max_xtick_w, measure_tick_w(format_tick(xt)));
        }
    }
    const double yl_band = any_y_label ? (fm_yl.height() + 6.0 * fs) : 0.0;
    const double left_margin = std::max(
        56.0 * fs,
        (any_y_label ? (yl_band + yl_pad + 12.0 * fs) : (14.0 * fs)) + max_ytick_w + tick_pad + tick_len + 8.0 * fs);

    double top_cursor = total_rect.top() + 10.0 * fs;
    if (!legend.empty()) {
        painter.setFont(legend_font);
        QFontMetricsF fm(legend_font, painter.device());
        double lx = total_rect.left() + left_margin, max_x = total_rect.right() - 20.0 * fs;
        double row_h = fm.height() + 6.0 * fs;
        for (const auto& item : legend) {
            double iw = 24.0 * fs + fm.horizontalAdvance(item.label) + 18.0 * fs;
            if (lx + iw > max_x && lx > total_rect.left() + left_margin + 1.0) { lx = total_rect.left() + left_margin; top_cursor += row_h; }
            double cy = top_cursor + row_h * 0.5;
            if (item.scatter) { painter.setPen(Qt::NoPen); painter.setBrush(item.color); painter.drawEllipse(QPointF(lx + 9.0 * fs, cy), 3.5 * fs, 3.5 * fs); }
            else { painter.setPen(QPen(item.color, 2.2 * fs, item.pen, Qt::RoundCap)); painter.drawLine(QPointF(lx, cy), QPointF(lx + 18.0 * fs, cy)); }
            painter.setPen(text_col);
            painter.drawText(QRectF(lx + 22.0 * fs, top_cursor, iw, row_h), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextDontClip, item.label);
            lx += iw;
        }
        top_cursor += row_h + 4.0 * fs;
    }

    const size_t n_panels = panels.size();
    const double bottom_outer_pad = std::max(14.0 * fs, fm_xl.descent() + 8.0 * fs);
    const double avail_h = std::max(80.0, total_rect.bottom() - bottom_outer_pad - top_cursor);
    const double panel_gap = 12.0 * fs;
    const double slot_h = (avail_h - panel_gap * static_cast<double>(n_panels - 1)) / static_cast<double>(n_panels);
    if (out_plot_rects) out_plot_rects->resize(n_panels);

    for (size_t pi = 0; pi < n_panels; ++pi) {
        const auto& p = panels[pi];
        const double slot_top = top_cursor + static_cast<double>(pi) * (slot_h + panel_gap);
        // Reserve top overhang for the topmost Y-tick number so large fonts (30pt+) never clip at the top!
        const double top_tick_overhang = 0.55 * tick_h + 6.0 * fs;
        const double title_h = p.title.isEmpty()
            ? top_tick_overhang
            : std::max(std::max(20.0 * fs, fm_title.height() + 12.0 * fs), top_tick_overhang);
        const bool show_xl = !p.x_label.isEmpty() || (pi + 1 == n_panels);
        const double x_axis_h = show_xl
            ? (tick_len + tick_pad + tick_h + xl_pad + fm_xl.height() + 6.0 * fs)
            : (tick_len + tick_pad + tick_h + 6.0 * fs);
        const double right_margin = p.heatmap.enabled
            ? (64.0 * fs)
            : std::max(24.0 * fs, 0.55 * max_xtick_w + 14.0 * fs);

        QRectF pr(total_rect.left() + left_margin, slot_top + title_h,
                  std::max(40.0, total_rect.width() - left_margin - right_margin),
                  std::max(32.0, slot_h - title_h - x_axis_h));
        if (p.aspect_ratio > 0.05 && n_panels == 1) {
            double avail_w = pr.width();
            double avail_ph = pr.height();
            double target_w = avail_w;
            double target_h = target_w / p.aspect_ratio;
            if (target_h > avail_ph) {
                target_h = avail_ph;
                target_w = target_h * p.aspect_ratio;
            }
            double dx = 0.5 * (avail_w - target_w);
            double dy = 0.5 * (avail_ph - target_h);
            pr = QRectF(pr.left() + dx, pr.top() + dy, std::max(40.0, target_w), std::max(32.0, target_h));
        }
        if (out_plot_rects) (*out_plot_rects)[pi] = pr;

        double x0, x1, y0, y1;
        infer_panel_bounds(p, x0, x1, y0, y1);
        auto map_x = [&](double xv) { return pr.left() + (xv - x0) / (x1 - x0) * pr.width(); };
        auto map_y = [&](double yv) { return pr.bottom() - (yv - y0) / (y1 - y0) * pr.height(); };

        if (!any_transparent && !p.transparent_bg) painter.fillRect(pr, card_bg);
        if (!p.title.isEmpty()) {
            painter.setFont(title_font); painter.setPen(text_col);
            painter.drawText(QRectF(pr.left(), slot_top, pr.width(), title_h), Qt::AlignVCenter | Qt::AlignLeft, p.title);
        }

        auto xticks = build_ticks(x0, x1, p.x_tick_step, p.x_zero_centered_ticks);
        auto yticks = build_ticks(y0, y1, p.y_tick_step, false);

        if (!p.heatmap.enabled && !p.despine) {
            painter.setPen(QPen(grid_col, 1.0));
            for (double xt : xticks) { double sx = map_x(xt); if (sx >= pr.left() && sx <= pr.right()) painter.drawLine(QPointF(sx, pr.top()), QPointF(sx, pr.bottom())); }
            for (double yt : yticks) { double sy = map_y(yt); if (sy >= pr.top() && sy <= pr.bottom()) painter.drawLine(QPointF(pr.left(), sy), QPointF(pr.right(), sy)); }
        }

        painter.save();
        painter.setClipRect(pr);

        for (const auto& reg : p.regions) {
            double rx0 = map_x(std::min(reg.x0, reg.x1)), rx1 = map_x(std::max(reg.x0, reg.x1));
            QRectF rr(rx0, pr.top(), std::max(1.0, rx1 - rx0), pr.height());
            painter.fillRect(rr, reg.color);
            if (reg.border_color.alpha() > 0) {
                painter.setPen(QPen(reg.border_color, 1.2 * fs));
                painter.drawLine(QPointF(rx0, pr.top()), QPointF(rx0, pr.bottom()));
                painter.drawLine(QPointF(rx1, pr.top()), QPointF(rx1, pr.bottom()));
            }
            if (!reg.label.isEmpty()) {
                painter.setFont(tick_font); painter.setPen(sub_col);
                painter.drawText(rr.adjusted(4, 2, -4, -2), Qt::AlignTop | Qt::AlignLeft, reg.label);
            }
        }

        if (p.heatmap.enabled && !p.heatmap.matrix.empty() && p.heatmap.x_axis.size() >= 2) {
            const size_t nr = p.heatmap.matrix.size(), nc = p.heatmap.x_axis.size();
            QImage hm(static_cast<int>(nc), static_cast<int>(nr), QImage::Format_RGB32);
            double den = std::max(1e-9, p.heatmap.vmax - p.heatmap.vmin);
            for (size_t r = 0; r < nr; ++r)
                for (size_t c = 0; c < nc; ++c) {
                    double v = (c < p.heatmap.matrix[r].size()) ? p.heatmap.matrix[r][c] : kNaN;
                    hm.setPixelColor(static_cast<int>(c), static_cast<int>(r),
                                     std::isfinite(v) ? eval_heatmap_lut(p.heatmap.colormap, (v - p.heatmap.vmin) / den)
                                                      : QColor(120, 120, 120));
                }
            painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
            // Map heatmap onto data X coordinates so zooming/panning X updates heatmap in exact sync!
            double hx0 = map_x(p.heatmap.x_axis.front());
            double hx1 = map_x(p.heatmap.x_axis.back());
            QRectF target_rect(hx0, pr.top(), std::max(1.0, hx1 - hx0), pr.height());
            painter.drawImage(target_rect, hm);
        }

        for (const auto& s : p.series) {
            const size_t n = std::min(s.x.size(), s.y.size());
            if (n == 0) continue;
            size_t si0 = 0, si1 = n;
            if (n >= 2 && s.x.front() <= s.x.back()) {
                auto it0 = std::lower_bound(s.x.begin(), s.x.end(), x0);
                auto it1 = std::upper_bound(s.x.begin(), s.x.end(), x1);
                si0 = (it0 == s.x.begin()) ? 0 : static_cast<size_t>(it0 - s.x.begin()) - 1;
                si1 = std::min(n, static_cast<size_t>(it1 - s.x.begin()) + 1);
            }
            auto didx = envelope_downsample_indices(s.y, si0, si1, 4500);
            if (s.sem.size() >= n && !s.is_scatter) {
                QColor bc = s.color; bc.setAlpha(48);
                painter.setPen(Qt::NoPen); painter.setBrush(bc);
                for (size_t k = 0; k < didx.size();) {
                    size_t i = didx[k];
                    if (!(std::isfinite(s.x[i]) && std::isfinite(s.y[i]) && std::isfinite(s.sem[i]))) { ++k; continue; }
                    QPolygonF poly; std::vector<QPointF> lo_pts;
                    while (k < didx.size()) {
                        size_t j = didx[k];
                        if (!(std::isfinite(s.x[j]) && std::isfinite(s.y[j]) && std::isfinite(s.sem[j]))) break;
                        double sx = map_x(s.x[j]);
                        poly.append(QPointF(sx, map_y(s.y[j] + s.sem[j])));
                        lo_pts.emplace_back(sx, map_y(s.y[j] - s.sem[j]));
                        ++k;
                    }
                    if (poly.size() >= 2) {
                        for (auto it = lo_pts.rbegin(); it != lo_pts.rend(); ++it) poly.append(*it);
                        painter.drawPolygon(poly);
                    }
                }
            }
            if (s.is_scatter) {
                painter.setPen(Qt::NoPen); painter.setBrush(s.color);
                for (size_t idx : didx) if (std::isfinite(s.x[idx]) && std::isfinite(s.y[idx]))
                    painter.drawEllipse(QPointF(map_x(s.x[idx]), map_y(s.y[idx])), s.scatter_radius * fs, s.scatter_radius * fs);
            } else {
                painter.setPen(QPen(s.color, s.line_width * fs, s.pen_style, Qt::RoundCap, Qt::RoundJoin));
                painter.setBrush(Qt::NoBrush);
                QPainterPath path; bool down = false;
                for (size_t idx : didx) {
                    if (std::isfinite(s.x[idx]) && std::isfinite(s.y[idx])) {
                        QPointF pt(map_x(s.x[idx]), map_y(s.y[idx]));
                        if (!down) { path.moveTo(pt); down = true; } else path.lineTo(pt);
                    } else down = false;
                }
                painter.drawPath(path);
            }
        }

        // Draw Markers (point vertical line + optional duration epoch bar + selected highlight!)
        for (const auto& vl : p.vlines) {
            double end_x = (vl.x_end > vl.x) ? vl.x_end : vl.x;
            if (end_x < x0 || vl.x > x1) continue;
            double sx0 = map_x(vl.x);
            QColor col = vl.selected ? QColor(245, 158, 11) : vl.color;
            double lw = (vl.selected ? std::max(2.4, vl.line_width * 1.8) : vl.line_width) * fs;

            if (vl.x_end > vl.x) {
                double sx1 = map_x(vl.x_end);
                QColor fill = col; fill.setAlpha(vl.selected ? 95 : 42);
                painter.fillRect(QRectF(sx0, pr.top(), std::max(2.0, sx1 - sx0), pr.height()), fill);
            }
            QPen vpen(col, lw, vl.selected ? Qt::SolidLine : vl.pen_style);
            if (!vl.selected && vl.pen_style == Qt::DashLine && vl.dash_len > 0.0 && vl.dash_gap > 0.0) {
                double denom = std::max(0.5, lw);
                vpen.setDashPattern({std::max(0.5, (vl.dash_len * fs) / denom),
                                     std::max(0.5, (vl.dash_gap * fs) / denom)});
            }
            painter.setPen(vpen);
            painter.drawLine(QPointF(sx0, pr.top()), QPointF(sx0, pr.bottom()));

            if (!vl.label.isEmpty()) {
                painter.setFont(tick_font);
                painter.setPen(vl.selected ? QColor(245, 158, 11) : (style.dark_mode ? col.lighter(130) : col.darker(115)));
                painter.drawText(QRectF(sx0 + 3.0 * fs, pr.top() + 2.0 * fs, 150.0 * fs, 16.0 * fs), Qt::AlignLeft | Qt::AlignTop, vl.label);
            }
        }

        // Draw Horizontal Reference Lines (e.g. Auto-searched Offset & F0 with numeric labels)
        for (const auto& hl : p.hlines) {
            if (!std::isfinite(hl.y) || hl.y < y0 || hl.y > y1) continue;
            double sy = map_y(hl.y);
            painter.setPen(QPen(hl.color, hl.line_width * fs, hl.pen_style));
            painter.drawLine(QPointF(pr.left(), sy), QPointF(pr.right(), sy));
            if (!hl.label.isEmpty()) {
                painter.setFont(tick_font);
                QFontMetricsF fm(tick_font);
                double tw = fm.horizontalAdvance(hl.label) + 10.0 * fs;
                double th = fm.height() + 4.0 * fs;
                double ly = std::clamp(sy - th - 2.0 * fs, pr.top() + 2.0 * fs, pr.bottom() - th - 2.0 * fs);
                QRectF pill(pr.right() - tw - 6.0 * fs, ly, tw, th);
                QColor pill_bg = style.dark_mode ? QColor(15, 23, 42, 225) : QColor(255, 255, 255, 230);
                painter.setPen(QPen(hl.color, 1.0 * fs));
                painter.setBrush(pill_bg);
                painter.drawRoundedRect(pill, 4.0 * fs, 4.0 * fs);
                painter.setPen(style.dark_mode ? hl.color.lighter(135) : hl.color.darker(125));
                painter.drawText(pill, Qt::AlignCenter, hl.label);
            }
        }

        painter.restore();

        if (p.heatmap.enabled) {
            QRectF cb(pr.right() + 10.0 * fs, pr.top(), 12.0 * fs, pr.height());
            for (int k = 0; k < 64; ++k) {
                double t = 1.0 - static_cast<double>(k) / 63.0;
                painter.fillRect(QRectF(cb.left(), cb.top() + cb.height() * k / 64.0, cb.width(), cb.height() / 64.0 + 0.8),
                                 eval_heatmap_lut(p.heatmap.colormap, t));
            }
            painter.setPen(QPen(axis_col, 0.9 * fs)); painter.drawRect(cb);
            painter.setFont(tick_font); painter.setPen(sub_col);
            painter.drawText(QRectF(cb.right() + 4.0 * fs, cb.top() - 4.0, 44.0 * fs, 14.0 * fs), Qt::AlignLeft, format_tick(p.heatmap.vmax));
            painter.drawText(QRectF(cb.right() + 4.0 * fs, cb.center().y() - 7.0, 44.0 * fs, 14.0 * fs), Qt::AlignLeft, format_tick(0.5 * (p.heatmap.vmin + p.heatmap.vmax)));
            painter.drawText(QRectF(cb.right() + 4.0 * fs, cb.bottom() - 10.0, 44.0 * fs, 14.0 * fs), Qt::AlignLeft, format_tick(p.heatmap.vmin));
        }

        painter.setPen(QPen(axis_col, axis_lw, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        if (p.despine) { painter.drawLine(pr.bottomLeft(), pr.bottomRight()); painter.drawLine(pr.topLeft(), pr.bottomLeft()); }
        else painter.drawRect(pr);

        painter.setFont(tick_font);
        const double xtick_box_w = std::max(88.0 * fs, max_xtick_w + 18.0 * fs);
        const double xtick_text_top = pr.bottom() + tick_len + tick_pad;
        for (double xt : xticks) {
            double sx = map_x(xt);
            if (sx < pr.left() - 0.5 || sx > pr.right() + 0.5) continue;
            if (tick_len > 0.0) {
                painter.setPen(QPen(axis_col, axis_lw));
                painter.drawLine(QPointF(sx, pr.bottom()), QPointF(sx, pr.bottom() + tick_len));
            }
            painter.setPen(sub_col);
            painter.drawText(QRectF(sx - 0.5 * xtick_box_w, xtick_text_top, xtick_box_w, tick_h),
                             Qt::AlignHCenter | Qt::AlignTop | Qt::TextDontClip, format_tick(xt));
        }
        if (!p.x_label.isEmpty()) {
            painter.setFont(xlabel_font); painter.setPen(text_col);
            double xlw = std::max(pr.width(), fm_xl.horizontalAdvance(p.x_label) + 16.0);
            painter.drawText(QRectF(pr.center().x() - 0.5 * xlw, xtick_text_top + tick_h + xl_pad, xlw, fm_xl.height() + 6.0),
                             Qt::AlignHCenter | Qt::AlignTop | Qt::TextDontClip, p.x_label);
        }

        painter.setFont(tick_font);
        const double ytick_right = pr.left() - tick_len - tick_pad;
        if (p.heatmap.enabled && !p.heatmap.row_labels.empty()) {
            size_t nr = p.heatmap.row_labels.size(), step = std::max<size_t>(1, nr / 12);
            double label_left = pr.left() - left_margin;
            for (size_t r = 0; r < nr; r += step) {
                double sy = pr.top() + (static_cast<double>(r) + 0.5) / static_cast<double>(nr) * pr.height();
                painter.setPen(sub_col);
                painter.drawText(QRectF(label_left + 4.0, sy - 0.5 * tick_h, std::max(10.0, ytick_right - label_left - 4.0), tick_h),
                                 Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, p.heatmap.row_labels[r]);
            }
        } else {
            double ytick_box_left = ytick_right - max_ytick_w - 8.0 * fs;
            for (double yt : yticks) {
                double sy = map_y(yt);
                if (sy < pr.top() - 0.5 || sy > pr.bottom() + 0.5) continue;
                if (tick_len > 0.0) {
                    painter.setPen(QPen(axis_col, axis_lw));
                    painter.drawLine(QPointF(pr.left() - tick_len, sy), QPointF(pr.left(), sy));
                }
                painter.setPen(sub_col);
                painter.drawText(QRectF(ytick_box_left, sy - 0.5 * tick_h, max_ytick_w + 8.0 * fs, tick_h),
                                 Qt::AlignRight | Qt::AlignVCenter | Qt::TextDontClip, format_tick(yt));
            }
        }
        if (!p.y_label.isEmpty()) {
            painter.save(); painter.setFont(ylabel_font); painter.setPen(text_col);
            double yl_center_x = ytick_right - max_ytick_w - yl_pad - 0.5 * fm_yl.height();
            double ylw = std::max(pr.height(), fm_yl.horizontalAdvance(p.y_label) + 16.0);
            painter.translate(yl_center_x, pr.center().y()); painter.rotate(-90.0);
            painter.drawText(QRectF(-ylw * 0.5, -0.5 * (fm_yl.height() + 6.0 * fs), ylw, fm_yl.height() + 6.0 * fs),
                             Qt::AlignCenter | Qt::TextDontClip, p.y_label);
            painter.restore();
        }
    }
    painter.restore();
}

// ============================================================================
// SciPlotCanvas
// ============================================================================

SciPlotCanvas::SciPlotCanvas(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    setMinimumSize(420, 260);
}

void SciPlotCanvas::invalidateBaseCache() {
    base_cache_dirty_ = true;
    update();
}

void SciPlotCanvas::ensureBaseCache() {
    const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
    const QSize lsz = size();
    if (lsz.width() <= 0 || lsz.height() <= 0) return;
    if (!base_cache_dirty_ && !base_cache_.isNull() &&
        base_cache_logical_size_ == lsz && std::abs(base_cache_dpr_ - dpr) < 1e-3) {
        return;
    }

    QSize phys(std::max(1, static_cast<int>(std::ceil(lsz.width() * dpr))),
               std::max(1, static_cast<int>(std::ceil(lsz.height() * dpr))));
    base_cache_ = QPixmap(phys);
    base_cache_.setDevicePixelRatio(dpr);
    base_cache_.fill(Qt::transparent);

    QPainter cp(&base_cache_);
    const std::vector<PlotPanelSpec>* draw_panels = &panels_;
    std::vector<PlotPanelSpec> scaled_storage;
    if (std::abs(line_width_scale_ - 1.0) > 1e-3) {
        scaled_storage = panels_;
        for (auto& p : scaled_storage) for (auto& s : p.series) s.line_width *= line_width_scale_;
        draw_panels = &scaled_storage;
    }

    if (fixed_figure_mode_) {
        cp.save();
        cp.scale(fig_zoom_, fig_zoom_);
        render_plot_panels(cp, QRectF(0, 0, fixed_fig_w_, fixed_fig_h_), *draw_panels, style_, &panel_rects_);
        cp.restore();

        // Crisp subtle frame around the fixed-size figure canvas
        cp.setRenderHint(QPainter::Antialiasing, true);
        cp.setPen(QPen(QColor(203, 213, 225), 1.0));
        cp.setBrush(Qt::NoBrush);
        cp.drawRect(QRectF(0.5, 0.5, lsz.width() - 1.0, lsz.height() - 1.0));

        // On-screen zoom badge in top-right corner (never included in exported SVG/PNG)
        QFont bf("Segoe UI", 8);
        bf.setBold(true);
        cp.setFont(bf);
        QFontMetrics fm(bf);
        QString ztxt = QString("Zoom: %1% (Ctrl+Wheel)").arg(static_cast<int>(std::lround(fig_zoom_ * 100.0)));
        int bw = fm.horizontalAdvance(ztxt) + 14;
        int bh = fm.height() + 6;
        QRectF pill(std::max(6.0, lsz.width() - bw - 8.0), 8.0, bw, bh);
        cp.setPen(Qt::NoPen);
        cp.setBrush(QColor(15, 23, 42, 195));
        cp.drawRoundedRect(pill, 5.0, 5.0);
        cp.setPen(QColor(248, 250, 252));
        cp.drawText(pill, Qt::AlignCenter, ztxt);
    } else {
        render_plot_panels(cp, QRectF(0, 0, lsz.width(), lsz.height()), *draw_panels, style_, &panel_rects_);
    }

    cp.end();
    base_cache_logical_size_ = lsz;
    base_cache_dpr_ = dpr;
    base_cache_dirty_ = false;
}

void SciPlotCanvas::setPanels(const std::vector<PlotPanelSpec>& panels, bool preserve_zoom) {
    std::map<int, std::pair<double, double>> prev_group_x;
    for (const auto& p : panels_) {
        if (!prev_group_x.count(p.x_group) && p.x_min.has_value() && p.x_max.has_value() && *p.x_max > *p.x_min) {
            prev_group_x[p.x_group] = {*p.x_min, *p.x_max};
        }
    }
    bool had_panels = !panels_.empty();
    panels_ = panels;
    computeAutoBounds(!preserve_zoom || !had_panels);
    if (preserve_zoom && had_panels) {
        for (auto& p : panels_) {
            auto it = prev_group_x.find(p.x_group);
            if (it != prev_group_x.end() && it->second.second > it->second.first) {
                p.x_min = it->second.first;
                p.x_max = it->second.second;
            }
        }
    }
    applyMarkerSelectionFlags();
    updateCanvasMinSize();
    invalidateBaseCache();
}

void SciPlotCanvas::setDarkMode(bool dark) { style_.dark_mode = dark; invalidateBaseCache(); }
void SciPlotCanvas::setXUnit(const QString& unit) { style_.x_unit_suffix = unit; invalidateBaseCache(); }
void SciPlotCanvas::setRenderStyle(const PlotRenderStyle& style) { style_ = style; invalidateBaseCache(); }
void SciPlotCanvas::setLineWidthScale(double scale) { line_width_scale_ = std::clamp(scale, 0.4, 3.0); invalidateBaseCache(); }

void SciPlotCanvas::computeAutoBounds(bool reset_initial) {
    if (panels_.empty()) return;
    std::map<int, std::pair<double, double>> grp_bounds;
    init_x_.resize(panels_.size());
    init_y_.resize(panels_.size());
    for (size_t i = 0; i < panels_.size(); ++i) {
        double x0, x1, y0, y1;
        infer_panel_bounds(panels_[i], x0, x1, y0, y1);
        int g = panels_[i].x_group;
        auto it = grp_bounds.find(g);
        if (it == grp_bounds.end()) grp_bounds[g] = {x0, x1};
        else {
            it->second.first = std::min(it->second.first, x0);
            it->second.second = std::max(it->second.second, x1);
        }
        if (!panels_[i].y_min.has_value()) panels_[i].y_min = y0;
        if (!panels_[i].y_max.has_value()) panels_[i].y_max = y1;
        if (reset_initial) init_y_[i] = {*panels_[i].y_min, *panels_[i].y_max};
    }
    for (auto& [g, b] : grp_bounds) {
        if (!std::isfinite(b.first) || !std::isfinite(b.second) || b.second <= b.first) {
            b = {0.0, 1.0};
        }
    }
    for (size_t i = 0; i < panels_.size(); ++i) {
        auto b = grp_bounds[panels_[i].x_group];
        if (!panels_[i].x_min.has_value()) panels_[i].x_min = b.first;
        if (!panels_[i].x_max.has_value()) panels_[i].x_max = b.second;
        if (reset_initial) init_x_[i] = {*panels_[i].x_min, *panels_[i].x_max};
    }
    if (reset_initial) { init_xmin_ = *panels_[0].x_min; init_xmax_ = *panels_[0].x_max; }
}

void SciPlotCanvas::updateCanvasMinSize() {
    if (fixed_figure_mode_) {
        int sw = std::max(120, static_cast<int>(std::lround(fixed_fig_w_ * fig_zoom_)));
        int sh = std::max(90, static_cast<int>(std::lround(fixed_fig_h_ * fig_zoom_)));
        setFixedSize(sw, sh);
        updateGeometry();
        return;
    }
    int total_h = 46;
    for (const auto& p : panels_) total_h += std::max(150, p.min_height_px) + 14;
    setMinimumHeight(std::max(260, total_h));
    updateGeometry();
}

void SciPlotCanvas::setFixedFigurePreviewMode(bool enabled, int logical_w, int logical_h, double default_zoom) {
    fixed_figure_mode_ = enabled;
    fixed_fig_w_ = std::max(200, logical_w);
    fixed_fig_h_ = std::max(150, logical_h);
    fig_zoom_ = std::clamp(default_zoom, 0.20, 4.00);
    if (enabled) {
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        setMouseTracking(false);
        hover_active_ = false;
        hover_panel_ = -1;
        drag_mode_ = DragMode::None;
    } else {
        setMinimumSize(420, 260);
        setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
        setMouseTracking(true);
    }
    updateCanvasMinSize();
    invalidateBaseCache();
}

void SciPlotCanvas::setFixedFigureSize(int logical_w, int logical_h) {
    fixed_fig_w_ = std::max(200, logical_w);
    fixed_fig_h_ = std::max(150, logical_h);
    if (fixed_figure_mode_) {
        updateCanvasMinSize();
        invalidateBaseCache();
    }
}

void SciPlotCanvas::setFigureZoom(double zoom) {
    fig_zoom_ = std::clamp(zoom, 0.20, 4.00);
    if (fixed_figure_mode_) {
        updateCanvasMinSize();
        invalidateBaseCache();
    }
}

void SciPlotCanvas::handleCtrlZoomWheel(QWheelEvent* event) {
    if (!fixed_figure_mode_ || event->angleDelta().y() == 0) return;
    double step = (event->angleDelta().y() > 0) ? 1.10 : (1.0 / 1.10);
    setFigureZoom(fig_zoom_ * step);
    event->accept();
}

void SciPlotCanvas::setGroupXRange(int x_group, double xmin, double xmax) {
    if (!(std::isfinite(xmin) && std::isfinite(xmax) && xmax > xmin)) return;
    bool touched_primary = false;
    for (size_t i = 0; i < panels_.size(); ++i) {
        if (panels_[i].x_group == x_group) {
            panels_[i].x_min = xmin;
            panels_[i].x_max = xmax;
            if (i == 0) touched_primary = true;
        }
    }
    if (touched_primary) emit viewLimitsChanged(xmin, xmax);
    invalidateBaseCache();
}

void SciPlotCanvas::setSharedXRange(double xmin, double xmax) {
    int primary_grp = panels_.empty() ? 0 : panels_[0].x_group;
    setGroupXRange(primary_grp, xmin, xmax);
}

void SciPlotCanvas::setPanelYRange(int pi, double ymin, double ymax) {
    if (pi < 0 || pi >= static_cast<int>(panels_.size()) || !(ymax > ymin)) return;
    panels_[static_cast<size_t>(pi)].y_min = ymin;
    panels_[static_cast<size_t>(pi)].y_max = ymax;
    emit panelYChanged(pi, ymin, ymax);
    invalidateBaseCache();
}

void SciPlotCanvas::autoScaleAllY() {
    for (size_t i = 0; i < panels_.size(); ++i) {
        auto copy = panels_[i]; copy.y_min.reset(); copy.y_max.reset();
        double x0, x1, y0, y1; infer_panel_bounds(copy, x0, x1, y0, y1);
        panels_[i].y_min = y0; panels_[i].y_max = y1;
        emit panelYChanged(static_cast<int>(i), y0, y1);
    }
    invalidateBaseCache();
}

void SciPlotCanvas::restoreInitialView() {
    for (size_t i = 0; i < panels_.size(); ++i) {
        if (i < init_x_.size()) { panels_[i].x_min = init_x_[i].first; panels_[i].x_max = init_x_[i].second; }
        else { panels_[i].x_min = init_xmin_; panels_[i].x_max = init_xmax_; }
        if (i < init_y_.size()) { panels_[i].y_min = init_y_[i].first; panels_[i].y_max = init_y_[i].second; emit panelYChanged(static_cast<int>(i), init_y_[i].first, init_y_[i].second); }
    }
    emit viewLimitsChanged(init_xmin_, init_xmax_);
    invalidateBaseCache();
}

QString SciPlotCanvas::panelXUnit(int panel_idx) const {
    if (panel_idx >= 0 && panel_idx < static_cast<int>(panels_.size())) {
        const auto& u = panels_[static_cast<size_t>(panel_idx)].x_unit_override;
        if (!u.isEmpty()) return u;
    }
    return style_.x_unit_suffix;
}

void SciPlotCanvas::setRegionEditEnabled(bool enabled) { region_edit_enabled_ = enabled; invalidateBaseCache(); }

void SciPlotCanvas::setEditableRegions(const std::vector<std::pair<double, double>>& regions, int sel) {
    edit_regions_ = regions; selected_region_ = sel;
    if (!panels_.empty()) {
        panels_[0].regions.clear();
        for (size_t i = 0; i < edit_regions_.size(); ++i) {
            bool is_s = (static_cast<int>(i) == selected_region_);
            panels_[0].regions.push_back({edit_regions_[i].first, edit_regions_[i].second,
                is_s ? QColor(14, 165, 233, 72) : QColor(20, 184, 166, 42),
                is_s ? QColor(2, 132, 199, 240) : QColor(13, 148, 136, 190), QString("R%1").arg(i + 1)});
        }
    }
    invalidateBaseCache();
}

void SciPlotCanvas::setMarkerInteractionEnabled(bool enabled) { marker_interaction_enabled_ = enabled; invalidateBaseCache(); }

void SciPlotCanvas::setSelectedMarkerIndices(const std::set<int>& indices) {
    selected_markers_ = indices;
    applyMarkerSelectionFlags();
    invalidateBaseCache();
}

void SciPlotCanvas::applyMarkerSelectionFlags() {
    for (auto& p : panels_) {
        for (auto& vl : p.vlines) {
            if (vl.marker_index >= 0) vl.selected = selected_markers_.count(vl.marker_index) > 0;
        }
    }
}

std::pair<double, double> SciPlotCanvas::currentXRange() const {
    if (panels_.empty()) return {0.0, 1.0};
    return {panels_[0].x_min.value_or(0.0), panels_[0].x_max.value_or(1.0)};
}

std::pair<double, double> SciPlotCanvas::panelYRange(int pi) const {
    if (pi < 0 || pi >= static_cast<int>(panels_.size())) return {0.0, 1.0};
    return {panels_[static_cast<size_t>(pi)].y_min.value_or(0.0), panels_[static_cast<size_t>(pi)].y_max.value_or(1.0)};
}

int SciPlotCanvas::hitPanel(const QPointF& pos) const {
    for (size_t i = 0; i < panel_rects_.size(); ++i) if (panel_rects_[i].contains(pos)) return static_cast<int>(i);
    return -1;
}

int SciPlotCanvas::hitMarker(int p, double sx) const {
    if (p < 0 || p >= static_cast<int>(panels_.size())) return -1;
    int best_idx = -1; double best_px = 7.5;
    for (const auto& vl : panels_[static_cast<size_t>(p)].vlines) {
        if (vl.marker_index < 0) continue;
        double mx0 = dataToScreenX(p, vl.x);
        double mx1 = (vl.x_end > vl.x) ? dataToScreenX(p, vl.x_end) : mx0;
        if (sx >= mx0 - 6.0 && sx <= mx1 + 6.0) {
            double dist = (sx >= mx0 && sx <= mx1) ? 0.0 : std::min(std::abs(sx - mx0), std::abs(sx - mx1));
            if (dist <= best_px) { best_px = dist; best_idx = vl.marker_index; }
        }
    }
    return best_idx;
}

double SciPlotCanvas::screenToDataX(int p, double sx) const {
    const auto& r = panel_rects_[static_cast<size_t>(p)];
    double x0 = panels_[static_cast<size_t>(p)].x_min.value_or(0.0), x1 = panels_[static_cast<size_t>(p)].x_max.value_or(1.0);
    return x0 + (sx - r.left()) / std::max(1.0, r.width()) * (x1 - x0);
}

double SciPlotCanvas::screenToDataY(int p, double sy) const {
    const auto& r = panel_rects_[static_cast<size_t>(p)];
    double y0 = panels_[static_cast<size_t>(p)].y_min.value_or(0.0), y1 = panels_[static_cast<size_t>(p)].y_max.value_or(1.0);
    return y0 + (r.bottom() - sy) / std::max(1.0, r.height()) * (y1 - y0);
}

double SciPlotCanvas::dataToScreenX(int p, double dx) const {
    const auto& r = panel_rects_[static_cast<size_t>(p)];
    double x0 = panels_[static_cast<size_t>(p)].x_min.value_or(0.0), x1 = panels_[static_cast<size_t>(p)].x_max.value_or(1.0);
    return r.left() + (dx - x0) / std::max(1e-12, x1 - x0) * r.width();
}

void SciPlotCanvas::paintEvent(QPaintEvent*) {
    ensureBaseCache();
    QPainter painter(this);
    if (!base_cache_.isNull()) {
        painter.drawPixmap(0, 0, base_cache_);
    }
    if (fixed_figure_mode_) return;

    if ((drag_mode_ == DragMode::BoxZoom || drag_mode_ == DragMode::MarkerBoxSelect) &&
        drag_panel_ >= 0 && drag_panel_ < static_cast<int>(panel_rects_.size())) {
        QRectF pr = panel_rects_[static_cast<size_t>(drag_panel_)];
        QRectF sel = (drag_mode_ == DragMode::MarkerBoxSelect)
            ? QRectF(std::min(drag_start_pos_.x(), drag_cur_pos_.x()), pr.top(), std::abs(drag_cur_pos_.x() - drag_start_pos_.x()), pr.height()).intersected(pr)
            : QRectF(drag_start_pos_, drag_cur_pos_).normalized().intersected(pr);
        QColor c = (drag_mode_ == DragMode::MarkerBoxSelect) ? QColor(245, 158, 11, 55) : QColor(14, 165, 233, 45);
        QColor b = (drag_mode_ == DragMode::MarkerBoxSelect) ? QColor(245, 158, 11) : QColor(2, 132, 199);
        painter.fillRect(sel, c);
        painter.setPen(QPen(b, 1.4, Qt::DashLine));
        painter.drawRect(sel);
    }

    if (hover_active_ && hover_panel_ >= 0 && hover_panel_ < static_cast<int>(panel_rects_.size()) && drag_mode_ == DragMode::None) {
        const QRectF& pr = panel_rects_[static_cast<size_t>(hover_panel_)];
        if (pr.contains(hover_pos_)) {
            painter.setPen(QPen(style_.dark_mode ? QColor(148, 163, 184, 160) : QColor(71, 85, 105, 160), 1.0, Qt::DotLine));
            painter.drawLine(QPointF(hover_pos_.x(), pr.top()), QPointF(hover_pos_.x(), pr.bottom()));
            painter.drawLine(QPointF(pr.left(), hover_pos_.y()), QPointF(pr.right(), hover_pos_.y()));
            double dx = screenToDataX(hover_panel_, hover_pos_.x()), dy = screenToDataY(hover_panel_, hover_pos_.y());
            QFont pf("Segoe UI", 8); painter.setFont(pf);
            QString xtxt = QString("%1 %2").arg(dx, 0, 'f', 3).arg(panelXUnit(hover_panel_));
            QString ytxt = QString::number(dy, 'g', 5);
            QFontMetrics fm(pf);
            QRectF xpill(hover_pos_.x() - fm.horizontalAdvance(xtxt) * 0.5 - 6, pr.bottom() + 2, fm.horizontalAdvance(xtxt) + 12, fm.height() + 4);
            QRectF ypill(pr.left() - fm.horizontalAdvance(ytxt) - 14, hover_pos_.y() - fm.height() * 0.5 - 2, fm.horizontalAdvance(ytxt) + 10, fm.height() + 4);
            painter.setPen(Qt::NoPen); painter.setBrush(QColor(15, 23, 42, 230));
            painter.drawRoundedRect(xpill, 4, 4); painter.drawRoundedRect(ypill, 4, 4);
            painter.setPen(Qt::white);
            painter.drawText(xpill, Qt::AlignCenter, xtxt); painter.drawText(ypill, Qt::AlignCenter, ytxt);
        }
    }
}

void SciPlotCanvas::mousePressEvent(QMouseEvent* event) {
    if (fixed_figure_mode_) return;
    if (event->button() != Qt::LeftButton || panels_.empty() || panel_rects_.empty()) return;
    QPointF pos = event->position();
    drag_start_pos_ = pos; drag_cur_pos_ = pos;

    for (size_t i = 0; i < panel_rects_.size(); ++i) {
        const auto& r = panel_rects_[i];
        if (pos.x() >= r.left() - 74 && pos.x() < r.left() && pos.y() >= r.top() && pos.y() <= r.bottom()) {
            drag_mode_ = DragMode::PanY; drag_panel_ = static_cast<int>(i);
            drag_init_ymin_ = panels_[i].y_min.value_or(0.0); drag_init_ymax_ = panels_[i].y_max.value_or(1.0);
            setCursor(Qt::SizeVerCursor); return;
        }
    }
    for (size_t i = 0; i < panel_rects_.size(); ++i) {
        const auto& r = panel_rects_[i];
        if (pos.y() > r.bottom() && pos.y() <= r.bottom() + 36 && pos.x() >= r.left() && pos.x() <= r.right()) {
            drag_mode_ = DragMode::PanX; drag_panel_ = static_cast<int>(i);
            drag_init_xmin_ = panels_[i].x_min.value_or(0.0); drag_init_xmax_ = panels_[i].x_max.value_or(1.0);
            setCursor(Qt::SizeHorCursor); return;
        }
    }

    int p = hitPanel(pos);
    if (p < 0) return;

    if (marker_interaction_enabled_) {
        if (event->modifiers() & Qt::ShiftModifier) {
            emit timePicked(screenToDataX(p, pos.x()));
            return;
        }
        if (event->modifiers() & Qt::AltModifier) {
            drag_mode_ = DragMode::MarkerBoxSelect;
            drag_panel_ = p;
            return;
        }
        int mid = hitMarker(p, pos.x());
        if (mid >= 0) {
            if (event->modifiers() & Qt::ControlModifier) {
                if (selected_markers_.count(mid)) selected_markers_.erase(mid);
                else selected_markers_.insert(mid);
            } else {
                selected_markers_ = {mid};
            }
            applyMarkerSelectionFlags();
            invalidateBaseCache();
            emit markerSelectionChanged(std::vector<int>(selected_markers_.begin(), selected_markers_.end()));
            return;
        }
    }

    if (region_edit_enabled_ && p == 0) {
        double dx = screenToDataX(0, pos.x());
        double tol = 0.018 * std::max(1e-9, panels_[0].x_max.value_or(1.0) - panels_[0].x_min.value_or(0.0));
        for (size_t i = 0; i < edit_regions_.size(); ++i) {
            double a = edit_regions_[i].first, b = edit_regions_[i].second;
            if (std::abs(dx - a) <= tol) { selected_region_ = static_cast<int>(i); drag_mode_ = DragMode::RegionLeft; drag_panel_ = 0; drag_reg_orig_a_ = a; drag_reg_orig_b_ = b; drag_reg_anchor_x_ = dx; setEditableRegions(edit_regions_, selected_region_); return; }
            if (std::abs(dx - b) <= tol) { selected_region_ = static_cast<int>(i); drag_mode_ = DragMode::RegionRight; drag_panel_ = 0; drag_reg_orig_a_ = a; drag_reg_orig_b_ = b; drag_reg_anchor_x_ = dx; setEditableRegions(edit_regions_, selected_region_); return; }
            if (dx > a && dx < b && !region_create_enabled_) { selected_region_ = static_cast<int>(i); drag_mode_ = DragMode::RegionMove; drag_panel_ = 0; drag_reg_orig_a_ = a; drag_reg_orig_b_ = b; drag_reg_anchor_x_ = dx; setEditableRegions(edit_regions_, selected_region_); return; }
        }
        if (region_create_enabled_) {
            drag_mode_ = DragMode::RegionCreate;
            drag_panel_ = 0;
            drag_reg_orig_a_ = dx;
            drag_reg_orig_b_ = dx;
            drag_reg_anchor_x_ = dx;
            edit_regions_.assign(1, std::make_pair(dx, dx));
            selected_region_ = 0;
            setEditableRegions(edit_regions_, selected_region_);
            return;
        }
    }

    drag_mode_ = DragMode::BoxZoom;
    drag_panel_ = p;
}

void SciPlotCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (fixed_figure_mode_) return;
    QPointF pos = event->position(); drag_cur_pos_ = pos;
    if (drag_mode_ == DragMode::PanX && drag_panel_ >= 0 && drag_panel_ < static_cast<int>(panels_.size())) {
        double shift = -(pos.x() - drag_start_pos_.x()) / std::max(1.0, panel_rects_[static_cast<size_t>(drag_panel_)].width()) * (drag_init_xmax_ - drag_init_xmin_);
        setGroupXRange(panels_[static_cast<size_t>(drag_panel_)].x_group, drag_init_xmin_ + shift, drag_init_xmax_ + shift); return;
    }
    if (drag_mode_ == DragMode::PanY && drag_panel_ >= 0) {
        double shift = (pos.y() - drag_start_pos_.y()) / std::max(1.0, panel_rects_[static_cast<size_t>(drag_panel_)].height()) * (drag_init_ymax_ - drag_init_ymin_);
        setPanelYRange(drag_panel_, drag_init_ymin_ + shift, drag_init_ymax_ + shift); return;
    }
    if ((drag_mode_ == DragMode::RegionLeft || drag_mode_ == DragMode::RegionRight || drag_mode_ == DragMode::RegionMove) &&
        selected_region_ >= 0 && selected_region_ < static_cast<int>(edit_regions_.size())) {
        double dx = std::clamp(screenToDataX(0, pos.x()), init_xmin_, init_xmax_);
        auto& reg = edit_regions_[static_cast<size_t>(selected_region_)];
        if (drag_mode_ == DragMode::RegionLeft) reg.first = std::min(dx, reg.second - 1e-4);
        else if (drag_mode_ == DragMode::RegionRight) reg.second = std::max(dx, reg.first + 1e-4);
        else { double w = drag_reg_orig_b_ - drag_reg_orig_a_; double na = std::clamp(drag_reg_orig_a_ + (dx - drag_reg_anchor_x_), init_xmin_, init_xmax_ - w); reg.first = na; reg.second = na + w; }
        setEditableRegions(edit_regions_, selected_region_);
        emit regionsModified(edit_regions_, selected_region_);
        return;
    }
    if (drag_mode_ == DragMode::RegionCreate && selected_region_ >= 0 &&
        selected_region_ < static_cast<int>(edit_regions_.size())) {
        double dx = std::clamp(screenToDataX(0, pos.x()), init_xmin_, init_xmax_);
        auto& reg = edit_regions_[static_cast<size_t>(selected_region_)];
        reg.first = std::min(drag_reg_anchor_x_, dx);
        reg.second = std::max(drag_reg_anchor_x_, dx);
        setEditableRegions(edit_regions_, selected_region_);
        return;
    }
    if (drag_mode_ == DragMode::BoxZoom || drag_mode_ == DragMode::MarkerBoxSelect) { update(); return; }

    int p = hitPanel(pos);
    bool was_active = hover_active_;
    hover_panel_ = p; hover_active_ = (p >= 0); hover_pos_ = pos;
    if (p >= 0) emit hoverCoordinates(p, screenToDataX(p, pos.x()), screenToDataY(p, pos.y()));
    if (hover_active_ || was_active) update(); // Blits cached base_cache_ (<0.2 ms) + crosshair only!
}

void SciPlotCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (fixed_figure_mode_) return;
    if (event->button() != Qt::LeftButton) return;
    if (drag_mode_ == DragMode::MarkerBoxSelect && drag_panel_ >= 0) {
        double x0 = screenToDataX(drag_panel_, std::min(drag_start_pos_.x(), drag_cur_pos_.x()));
        double x1 = screenToDataX(drag_panel_, std::max(drag_start_pos_.x(), drag_cur_pos_.x()));
        if (!(event->modifiers() & Qt::ControlModifier)) selected_markers_.clear();
        for (const auto& vl : panels_[static_cast<size_t>(drag_panel_)].vlines) {
            if (vl.marker_index >= 0 && vl.x <= x1 && std::max(vl.x, vl.x_end) >= x0) {
                selected_markers_.insert(vl.marker_index);
            }
        }
        applyMarkerSelectionFlags();
        invalidateBaseCache();
        emit markerSelectionChanged(std::vector<int>(selected_markers_.begin(), selected_markers_.end()));
    } else if (drag_mode_ == DragMode::BoxZoom && drag_panel_ >= 0) {
        QRectF sel = QRectF(drag_start_pos_, drag_cur_pos_).normalized();
        if (sel.width() > 8.0 && sel.height() > 8.0) {
            double nx0 = screenToDataX(drag_panel_, sel.left()), nx1 = screenToDataX(drag_panel_, sel.right());
            double ny0 = screenToDataY(drag_panel_, sel.bottom()), ny1 = screenToDataY(drag_panel_, sel.top());
            if (nx1 > nx0 && ny1 > ny0) {
                setGroupXRange(panels_[static_cast<size_t>(drag_panel_)].x_group, nx0, nx1);
                setPanelYRange(drag_panel_, ny0, ny1);
            }
        }
    } else if (drag_mode_ == DragMode::RegionCreate && selected_region_ >= 0 &&
               selected_region_ < static_cast<int>(edit_regions_.size())) {
        const auto& reg = edit_regions_[static_cast<size_t>(selected_region_)];
        if (reg.second - reg.first > 1e-6) {
            emit regionsModified(edit_regions_, selected_region_);
        }
    }
    drag_mode_ = DragMode::None; drag_panel_ = -1; unsetCursor(); update();
}

void SciPlotCanvas::contextMenuEvent(QContextMenuEvent* event) {
    if (!marker_interaction_enabled_ || panels_.empty() || panel_rects_.empty()) return;
    int p = hitPanel(event->pos());
    if (p < 0) return;
    int mid = hitMarker(p, event->pos().x());
    if (mid >= 0 && !selected_markers_.count(mid)) {
        selected_markers_ = {mid};
        applyMarkerSelectionFlags();
        invalidateBaseCache();
        emit markerSelectionChanged(std::vector<int>(selected_markers_.begin(), selected_markers_.end()));
    }
    if (!selected_markers_.empty()) {
        emit markerContextMenuRequested(event->globalPos(), std::vector<int>(selected_markers_.begin(), selected_markers_.end()));
    }
}

void SciPlotCanvas::mouseDoubleClickEvent(QMouseEvent*) {
    if (fixed_figure_mode_) return;
    restoreInitialView();
}

void SciPlotCanvas::wheelEvent(QWheelEvent* event) {
    if (fixed_figure_mode_) {
        if (event->modifiers() & Qt::ControlModifier) {
            handleCtrlZoomWheel(event);
            return;
        }
        // Without Ctrl: ignore so ScrollArea scrolls normally; NO axis shifting or data zooming!
        event->ignore();
        return;
    }
    // Shift+Wheel lets the parent ScrollArea scroll vertically; plain wheel over a plot zooms!
    if (event->modifiers() & Qt::ShiftModifier) {
        event->ignore();
        return;
    }
    int p = hitPanel(event->position());
    if (p >= 0 && event->angleDelta().y() != 0) {
        double factor = (event->angleDelta().y() > 0) ? 0.8 : 1.25;
        if (event->modifiers() & Qt::AltModifier) {
            double cy = screenToDataY(p, event->position().y());
            auto [y0, y1] = panelYRange(p);
            setPanelYRange(p, cy - (cy - y0) * factor, cy + (y1 - cy) * factor);
        } else {
            double cx = screenToDataX(p, event->position().x());
            double x0 = panels_[static_cast<size_t>(p)].x_min.value_or(0.0);
            double x1 = panels_[static_cast<size_t>(p)].x_max.value_or(1.0);
            setGroupXRange(panels_[static_cast<size_t>(p)].x_group, cx - (cx - x0) * factor, cx + (x1 - cx) * factor);
        }
        event->accept();
        return;
    }
    event->ignore();
}

void SciPlotCanvas::leaveEvent(QEvent*) { hover_active_ = false; hover_panel_ = -1; update(); }

ScrollablePlotView::ScrollablePlotView(QWidget* parent) : QScrollArea(parent) {
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    canvas_ = new SciPlotCanvas(this);
    setWidget(canvas_);
}

void ScrollablePlotView::setDarkMode(bool dark) {
    if (fixed_preview_) {
        setPreviewBackdropDark(dark);
        return;
    }
    canvas_->setDarkMode(dark);
    viewport()->setStyleSheet(dark ? "background-color: #0B1120;" : "background-color: #FFFFFF;");
}

void ScrollablePlotView::setFixedFigurePreviewMode(bool enabled, int logical_w, int logical_h, double default_zoom) {
    fixed_preview_ = enabled;
    setWidgetResizable(!enabled);
    setAlignment(enabled ? Qt::AlignCenter : (Qt::AlignLeft | Qt::AlignTop));
    canvas_->setFixedFigurePreviewMode(enabled, logical_w, logical_h, default_zoom);
    if (enabled) {
        canvas_->setDarkMode(false);
        viewport()->setStyleSheet("background-color: #E2E8F0;");
    }
}

void ScrollablePlotView::setPreviewBackdropDark(bool dark) {
    canvas_->setDarkMode(false); // Always keep figure itself white-background!
    viewport()->setStyleSheet(dark ? "background-color: #1E293B;" : "background-color: #E2E8F0;");
}

void ScrollablePlotView::wheelEvent(QWheelEvent* event) {
    if (fixed_preview_ && (event->modifiers() & Qt::ControlModifier)) {
        canvas_->handleCtrlZoomWheel(event);
        return;
    }
    QScrollArea::wheelEvent(event);
}

} // namespace aaplot

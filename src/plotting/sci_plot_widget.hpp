#pragma once

#include <QColor>
#include <QScrollArea>
#include <QString>
#include <QWidget>

#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace aaplot {

struct PlotSeries {
    QString label;
    std::vector<double> x;
    std::vector<double> y;
    std::vector<double> sem;
    QColor color = QColor(30, 41, 59);
    double line_width = 1.6;
    Qt::PenStyle pen_style = Qt::SolidLine;
    bool is_scatter = false;
    double scatter_radius = 2.5;
    bool show_in_legend = true;
};

struct PlotVLine {
    double x = 0.0;
    double x_end = 0.0; // If x_end > x, draws a duration shaded epoch bar [x, x_end]!
    QColor color = QColor(239, 68, 68, 170);
    Qt::PenStyle pen_style = Qt::DashLine;
    double line_width = 1.2;
    QString label;
    int marker_index = -1; // >= 0 for selectable markers in Marker Check
    bool selected = false;
    double dash_len = 0.0; // Custom dash segment length in px (if > 0 & dash_gap > 0)
    double dash_gap = 0.0; // Custom dash gap length in px
};

struct PlotHLine {
    double y = 0.0;
    QColor color = QColor(14, 165, 233, 210);
    Qt::PenStyle pen_style = Qt::DashLine;
    double line_width = 1.5;
    QString label;
};

struct PlotShadedRegion {
    double x0 = 0.0;
    double x1 = 0.0;
    QColor color = QColor(14, 165, 233, 45);
    QColor border_color = QColor(14, 165, 233, 180);
    QString label;
};

struct PlotHeatmap {
    bool enabled = false;
    std::vector<double> x_axis;
    std::vector<QString> row_labels;
    std::vector<std::vector<double>> matrix;
    double vmin = -5.0;
    double vmax = 5.0;
    QString colormap = "bgy"; // "bgy" (Blue-Green-Yellow), "jet", "rdbu_r", "parula", "plasma"
    QString colorbar_label;
};

struct PlotPanelSpec {
    QString title;
    QString y_label;
    QString x_label;
    std::vector<PlotSeries> series;
    std::vector<PlotVLine> vlines;
    std::vector<PlotHLine> hlines;
    std::vector<PlotShadedRegion> regions;
    PlotHeatmap heatmap;

    std::optional<double> x_min;
    std::optional<double> x_max;
    std::optional<double> y_min;
    std::optional<double> y_max;
    std::optional<double> x_tick_step;
    std::optional<double> y_tick_step;
    bool x_zero_centered_ticks = false;
    bool despine = false;
    bool transparent_bg = false;
    int min_height_px = 175;
    double aspect_ratio = 0.0; // If > 0 (e.g. 4.0/3.0), centers plot area with this W/H aspect ratio
};

struct PlotRenderStyle {
    bool dark_mode = false;
    bool transparent_bg = false;
    QString x_unit_suffix = "min";
    double font_scale = 1.0;
    bool show_shared_legend = true;

    // Axis spine, tick, and label spacing geometry
    double axis_line_width = 1.1;
    double tick_length_px = 4.0;
    double tick_label_pad_px = 4.0;
    double xlabel_pad_px = 6.0;
    double ylabel_pad_px = 8.0;

    // Per-element custom font family & point size
    QString title_font_family = "Arial";
    double title_font_pt = 10.5;
    QString xlabel_font_family = "Arial";
    double xlabel_font_pt = 9.5;
    QString ylabel_font_family = "Arial";
    double ylabel_font_pt = 9.5;
    QString tick_font_family = "Arial";
    double tick_font_pt = 8.5;
    QString legend_font_family = "Arial";
    double legend_font_pt = 8.8;
};

void render_plot_panels(
    QPainter& painter,
    const QRectF& total_rect,
    const std::vector<PlotPanelSpec>& panels,
    const PlotRenderStyle& style,
    std::vector<QRectF>* out_plot_rects = nullptr);

class SciPlotCanvas : public QWidget {
    Q_OBJECT
public:
    explicit SciPlotCanvas(QWidget* parent = nullptr);

    void setPanels(const std::vector<PlotPanelSpec>& panels, bool preserve_zoom = false);
    const std::vector<PlotPanelSpec>& panels() const { return panels_; }

    void setDarkMode(bool dark);
    void setXUnit(const QString& unit);
    void setRenderStyle(const PlotRenderStyle& style);
    const PlotRenderStyle& renderStyle() const { return style_; }
    void setLineWidthScale(double scale);
    void setSharedXRange(double xmin, double xmax);
    void setPanelYRange(int panel_idx, double ymin, double ymax);
    void autoScaleAllY();
    void restoreInitialView();

    // Interactive region selection (FitDialog)
    void setRegionEditEnabled(bool enabled);
    void setEditableRegions(const std::vector<std::pair<double, double>>& regions, int selected_idx = -1);
    const std::vector<std::pair<double, double>>& editableRegions() const { return edit_regions_; }
    int selectedRegionIndex() const { return selected_region_; }

    // Interactive marker selection + right-click editing (Marker Check)
    void setMarkerInteractionEnabled(bool enabled);
    void setSelectedMarkerIndices(const std::set<int>& indices);
    const std::set<int>& selectedMarkerIndices() const { return selected_markers_; }

    // Fixed-ratio WYSIWYG figure preview mode (no window resize stretching, no data zoom/pan; Ctrl+Wheel zooms preview!)
    void setFixedFigurePreviewMode(bool enabled, int logical_w = 960, int logical_h = 720, double default_zoom = 0.60);
    void setFixedFigureSize(int logical_w, int logical_h);
    void setFigureZoom(double zoom);
    double figureZoom() const { return fig_zoom_; }
    bool isFixedFigurePreviewMode() const { return fixed_figure_mode_; }
    void handleCtrlZoomWheel(QWheelEvent* event);

    std::pair<double, double> currentXRange() const;
    std::pair<double, double> panelYRange(int panel_idx) const;

signals:
    void viewLimitsChanged(double xmin, double xmax);
    void panelYChanged(int panel_idx, double ymin, double ymax);
    void regionsModified(const std::vector<std::pair<double, double>>& regions, int selected_idx);
    void hoverCoordinates(int panel_idx, double x, double y);
    void markerSelectionChanged(const std::vector<int>& selected_indices);
    void markerContextMenuRequested(const QPoint& global_pos, const std::vector<int>& selected_indices);
    void timePicked(double x_value);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void computeAutoBounds(bool reset_initial);
    void updateCanvasMinSize();
    int hitPanel(const QPointF& pos) const;
    int hitMarker(int panel_idx, double sx) const;
    double screenToDataX(int p, double sx) const;
    double screenToDataY(int p, double sy) const;
    double dataToScreenX(int p, double dx) const;
    void applyMarkerSelectionFlags();

    std::vector<PlotPanelSpec> panels_;
    std::vector<QRectF> panel_rects_;
    PlotRenderStyle style_;
    double line_width_scale_ = 1.0;

    double init_xmin_ = 0.0, init_xmax_ = 1.0;
    std::vector<std::pair<double, double>> init_y_;

    enum class DragMode { None, BoxZoom, MarkerBoxSelect, PanX, PanY, RegionMove, RegionLeft, RegionRight };
    DragMode drag_mode_ = DragMode::None;
    int drag_panel_ = -1;
    QPointF drag_start_pos_;
    QPointF drag_cur_pos_;
    double drag_init_xmin_ = 0.0, drag_init_xmax_ = 1.0;
    double drag_init_ymin_ = 0.0, drag_init_ymax_ = 1.0;

    bool hover_active_ = false;
    int hover_panel_ = -1;
    QPointF hover_pos_;

    bool region_edit_enabled_ = false;
    std::vector<std::pair<double, double>> edit_regions_;
    int selected_region_ = -1;
    double drag_reg_orig_a_ = 0.0, drag_reg_orig_b_ = 0.0;
    double drag_reg_anchor_x_ = 0.0;

    bool marker_interaction_enabled_ = false;
    std::set<int> selected_markers_;

    bool fixed_figure_mode_ = false;
    int fixed_fig_w_ = 960;
    int fixed_fig_h_ = 720;
    double fig_zoom_ = 0.60;
};

class ScrollablePlotView : public QScrollArea {
    Q_OBJECT
public:
    explicit ScrollablePlotView(QWidget* parent = nullptr);
    SciPlotCanvas* canvas() const { return canvas_; }
    void setDarkMode(bool dark);
    void setFixedFigurePreviewMode(bool enabled, int logical_w = 960, int logical_h = 720, double default_zoom = 0.60);
    void setPreviewBackdropDark(bool dark);

protected:
    void wheelEvent(QWheelEvent* event) override;

private:
    SciPlotCanvas* canvas_ = nullptr;
    bool fixed_preview_ = false;
};

} // namespace aaplot

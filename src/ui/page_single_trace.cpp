#include "ui/page_single_trace.hpp"

#include "core/csv_io.hpp"
#include "plotting/figure_exporter.hpp"

#include <QAbstractItemView>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QSettings>
#include <QSplitter>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace aaplot {

namespace {

QColor wavelength_color(const std::string& wl) {
    if (wl == "410") return QColor(124, 58, 237);
    if (wl == "470") return QColor(16, 185, 129);
    if (wl == "560") return QColor(239, 68, 68);
    return QColor(37, 99, 235);
}

QScrollArea* wrap_tab_scroll(QWidget* inner) {
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setWidget(inner);
    return scroll;
}

// ============================================================================
// Interactive Bleaching Fit Configuration Dialog
// ============================================================================
class BleachingFitDialog : public QDialog {
public:
    BleachingFitDialog(
        const QString& wl,
        const std::vector<double>& time_min,
        const std::vector<double>& y_raw,
        const std::vector<std::pair<double, double>>& excl_windows_min,
        double offset,
        double baseline,
        const std::string& init_model,
        const std::string& init_base_mode,
        const std::vector<std::pair<double, double>>& init_regions,
        double init_beta,
        double init_smooth_s,
        bool dark_mode,
        QWidget* parent = nullptr)
        : QDialog(parent),
          wl_(wl),
          time_min_(time_min),
          y_raw_(y_raw),
          excl_windows_(excl_windows_min),
          offset_(offset),
          baseline_(baseline),
          regions_(init_regions),
          dark_mode_(dark_mode) {
        setWindowTitle(QString("Configure %1 nm Bleaching Fit").arg(wl));
        resize(1020, 680);

        y_adj_.resize(y_raw_.size());
        x_sec_.resize(time_min_.size());
        double t0 = time_min_.empty() ? 0.0 : time_min_.front();
        for (size_t i = 0; i < y_raw_.size(); ++i) {
            y_adj_[i] = y_raw_[i] - offset_;
            x_sec_[i] = (time_min_[i] - t0) * 60.0;
        }
        if (regions_.empty() && !time_min_.empty()) {
            regions_.emplace_back(time_min_.front(), time_min_.back());
        }

        auto* root = new QVBoxLayout(this);
        auto* top_split = new QSplitter(Qt::Horizontal, this);

        // Left controls
        auto* left = new QWidget(this);
        left->setMinimumWidth(330);
        left->setMaximumWidth(380);
        auto* lv = new QVBoxLayout(left);
        lv->setContentsMargins(6, 6, 6, 6);
        lv->setSpacing(8);

        auto* model_grp = new QGroupBox("Fit Model && Parameters", left);
        auto* mf = new QFormLayout(model_grp);
        mf->setSpacing(6);

        model_combo_ = new QComboBox(model_grp);
        model_combo_->addItem("Double Exponential", "double_exponential");
        model_combo_->addItem("Single Exponential", "single_exponential");
        model_combo_->addItem("Linear", "linear");
        model_combo_->addItem("Penalized Least Squares (airPLS)", "penalized");
        model_combo_->addItem("None (No Bleaching Fit)", "none");
        int mi = model_combo_->findData(QString::fromStdString(init_model));
        if (mi >= 0) model_combo_->setCurrentIndex(mi);
        mf->addRow("Model:", model_combo_);

        base_mode_combo_ = new QComboBox(model_grp);
        base_mode_combo_->addItem("Fit Constant Asymptote", "fit_constant");
        base_mode_combo_->addItem("Fixed Entered Baseline", "fixed");
        int bi = base_mode_combo_->findData(QString::fromStdString(init_base_mode));
        if (bi >= 0) base_mode_combo_->setCurrentIndex(bi);
        mf->addRow("Baseline:", base_mode_combo_);

        beta_spin_ = new QDoubleSpinBox(model_grp);
        beta_spin_->setRange(1.0, 20.0);
        beta_spin_->setDecimals(1);
        beta_spin_->setSingleStep(0.5);
        beta_spin_->setValue(init_beta > 0.0 ? init_beta : 8.0);
        mf->addRow("PLS Beta (log10 λ):", beta_spin_);

        smooth_spin_ = new QDoubleSpinBox(model_grp);
        smooth_spin_->setRange(0.0, 3600.0);
        smooth_spin_->setDecimals(1);
        smooth_spin_->setSpecialValueText("Auto (from Beta)");
        smooth_spin_->setValue(init_smooth_s > 0.0 ? init_smooth_s : 0.0);
        mf->addRow("PLS Smooth (s):", smooth_spin_);

        auto* suggest_btn = new QPushButton("Suggest Best Model", model_grp);
        mf->addRow(suggest_btn);

        suggest_lbl_ = new QLabel("Click 'Preview Fit' or 'Suggest Best Model'.", model_grp);
        suggest_lbl_->setWordWrap(true);
        suggest_lbl_->setProperty("pageDesc", true);
        mf->addRow(suggest_lbl_);
        lv->addWidget(model_grp);

        auto* reg_grp = new QGroupBox("Fit Regions (min) — Drag on Plot", left);
        auto* rv = new QVBoxLayout(reg_grp);
        reg_tbl_ = new QTableWidget(0, 2, reg_grp);
        reg_tbl_->setHorizontalHeaderLabels({"Start (min)", "End (min)"});
        reg_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        reg_tbl_->setSelectionBehavior(QAbstractItemView::SelectRows);
        reg_tbl_->setMinimumHeight(130);
        rv->addWidget(reg_tbl_);

        auto* rbtn = new QHBoxLayout();
        auto* add_reg_btn = new QPushButton("+ Add", reg_grp);
        auto* del_reg_btn = new QPushButton("Remove", reg_grp);
        auto* full_reg_btn = new QPushButton("Full Range", reg_grp);
        rbtn->addWidget(add_reg_btn);
        rbtn->addWidget(del_reg_btn);
        rbtn->addWidget(full_reg_btn);
        rv->addLayout(rbtn);
        lv->addWidget(reg_grp);

        auto* preview_btn = new QPushButton("Preview Fit Now", left);
        preview_btn->setProperty("primary", true);
        lv->addWidget(preview_btn);

        fit_info_lbl_ = new QLabel("", left);
        fit_info_lbl_->setWordWrap(true);
        fit_info_lbl_->setProperty("pageDesc", true);
        lv->addWidget(fit_info_lbl_);
        lv->addStretch(1);

        // Right plot
        plot_view_ = new ScrollablePlotView(this);
        plot_view_->setDarkMode(dark_mode_);
        plot_view_->canvas()->setRegionEditEnabled(true);
        plot_view_->canvas()->setXUnit("min");

        top_split->addWidget(left);
        top_split->addWidget(plot_view_);
        top_split->setStretchFactor(0, 0);
        top_split->setStretchFactor(1, 1);
        root->addWidget(top_split, 1);

        auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        root->addWidget(btns);

        connect(btns, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(preview_btn, &QPushButton::clicked, this, [this]() { runPreviewFit(); });
        connect(suggest_btn, &QPushButton::clicked, this, [this]() { runSuggest(); });
        connect(add_reg_btn, &QPushButton::clicked, this, [this]() {
            if (time_min_.empty()) return;
            double a = time_min_.front(), b = time_min_.back();
            double mid = 0.5 * (a + b);
            double span = std::max(0.5, 0.2 * (b - a));
            regions_.emplace_back(std::max(a, mid - 0.5 * span), std::min(b, mid + 0.5 * span));
            syncRegionsToUiAndPlot();
        });
        connect(del_reg_btn, &QPushButton::clicked, this, [this]() {
            int r = reg_tbl_->currentRow();
            if (r >= 0 && r < static_cast<int>(regions_.size()) && regions_.size() > 1) {
                regions_.erase(regions_.begin() + r);
                syncRegionsToUiAndPlot();
            }
        });
        connect(full_reg_btn, &QPushButton::clicked, this, [this]() {
            if (time_min_.empty()) return;
            regions_.clear();
            regions_.emplace_back(time_min_.front(), time_min_.back());
            syncRegionsToUiAndPlot();
        });
        connect(plot_view_->canvas(), &SciPlotCanvas::regionsModified, this,
                [this](const std::vector<std::pair<double, double>>& regs, int /*sel*/) {
                    regions_ = regs;
                    refreshRegionTable();
                });
        connect(reg_tbl_, &QTableWidget::cellChanged, this, [this](int row, int col) {
            if (syncing_tbl_ || row < 0 || row >= static_cast<int>(regions_.size())) return;
            bool ok = false;
            double v = reg_tbl_->item(row, col)->text().toDouble(&ok);
            if (!ok) return;
            if (col == 0) regions_[row].first = v;
            else regions_[row].second = v;
            if (regions_[row].first > regions_[row].second)
                std::swap(regions_[row].first, regions_[row].second);
            plot_view_->canvas()->setEditableRegions(regions_, row);
        });

        syncRegionsToUiAndPlot();
        runPreviewFit();
    }

    std::string chosenModel() const { return model_combo_->currentData().toString().toStdString(); }
    std::string chosenBaseMode() const { return base_mode_combo_->currentData().toString().toStdString(); }
    std::vector<std::pair<double, double>> chosenRegions() const { return regions_; }
    double chosenBeta() const { return beta_spin_->value(); }
    double chosenSmoothingS() const { return smooth_spin_->value() > 0.0 ? smooth_spin_->value() : -1.0; }

private:
    std::vector<uint8_t> buildFitMask() const {
        std::vector<uint8_t> m(time_min_.size(), 0);
        for (size_t i = 0; i < time_min_.size(); ++i) {
            double t = time_min_[i];
            bool in_reg = regions_.empty();
            for (const auto& [a, b] : regions_) {
                if (t >= std::min(a, b) && t <= std::max(a, b)) {
                    in_reg = true;
                    break;
                }
            }
            if (!in_reg) continue;
            bool excl = false;
            for (const auto& [ea, eb] : excl_windows_) {
                if (t >= ea && t <= eb) {
                    excl = true;
                    break;
                }
            }
            if (!excl && std::isfinite(y_adj_[i])) m[i] = 1;
        }
        return m;
    }

    void refreshRegionTable() {
        syncing_tbl_ = true;
        reg_tbl_->setRowCount(static_cast<int>(regions_.size()));
        for (int i = 0; i < static_cast<int>(regions_.size()); ++i) {
            reg_tbl_->setItem(i, 0, new QTableWidgetItem(QString::number(regions_[i].first, 'f', 3)));
            reg_tbl_->setItem(i, 1, new QTableWidgetItem(QString::number(regions_[i].second, 'f', 3)));
        }
        syncing_tbl_ = false;
    }

    void syncRegionsToUiAndPlot() {
        refreshRegionTable();
        updatePlot(nullptr);
        plot_view_->canvas()->setEditableRegions(regions_, regions_.empty() ? -1 : 0);
    }

    void runSuggest() {
        try {
            auto mask = buildFitMask();
            auto sug = suggest_bleaching_model(x_sec_, y_adj_, mask);
            suggest_lbl_->setText(QString("Suggested: %1 — %2")
                                      .arg(QString::fromStdString(sug.model),
                                           QString::fromStdString(sug.reason)));
            int idx = model_combo_->findData(QString::fromStdString(sug.model));
            if (idx >= 0) model_combo_->setCurrentIndex(idx);
            runPreviewFit();
        } catch (const std::exception& e) {
            suggest_lbl_->setText(QString("Suggestion note: %1").arg(e.what()));
        }
    }

    void runPreviewFit() {
        try {
            auto mask = buildFitMask();
            auto res = fit_bleaching_channel(
                wl_.toStdString(), x_sec_, y_adj_, mask,
                chosenModel(), chosenBaseMode(), offset_, baseline_,
                chosenBeta(), chosenSmoothingS(), nullptr);
            fit_info_lbl_->setText(
                QString("Model: %1 | Converged: %2 | RMSE: %3 | Selected pts: %4")
                    .arg(QString::fromStdString(res.model))
                    .arg(res.converged ? "Yes" : "Fallback")
                    .arg(std::isfinite(res.rmse_selected) ? QString::number(res.rmse_selected, 'g', 4) : "N/A")
                    .arg(res.selected_samples));
            updatePlot(&res);
            plot_view_->canvas()->setEditableRegions(regions_, regions_.empty() ? -1 : 0);
        } catch (const std::exception& e) {
            fit_info_lbl_->setText(QString("Preview fit error: %1").arg(e.what()));
            updatePlot(nullptr);
            plot_view_->canvas()->setEditableRegions(regions_, regions_.empty() ? -1 : 0);
        }
    }

    void updatePlot(const BleachingFitResult* fit) {
        PlotPanelSpec p;
        p.title = QString("%1 nm Offset-Adjusted Signal & Bleaching Fit (Blue = Fit Regions, Amber = Marker Exclusions)").arg(wl_);
        p.x_label = "Time (min)";
        p.y_label = "Fluorescence (Offset-Adj)";
        p.min_height_px = 420;

        PlotSeries raw;
        raw.label = QString("%1 nm Raw-Offset").arg(wl_);
        raw.x = time_min_;
        raw.y = y_adj_;
        raw.color = wavelength_color(wl_.toStdString());
        raw.line_width = 1.4;
        p.series.push_back(std::move(raw));

        if (fit && fit->fitted_curve.size() == time_min_.size()) {
            PlotSeries fc;
            fc.label = QString("Fit (%1)").arg(QString::fromStdString(fit->model));
            fc.x = time_min_;
            fc.y = fit->fitted_curve;
            fc.color = QColor(245, 158, 11);
            fc.line_width = 2.2;
            p.series.push_back(std::move(fc));
        }

        for (const auto& [ea, eb] : excl_windows_) {
            PlotShadedRegion ex;
            ex.x0 = ea;
            ex.x1 = eb;
            ex.color = QColor(245, 158, 11, 45);
            ex.border_color = QColor(245, 158, 11, 140);
            p.regions.push_back(ex);
        }

        plot_view_->canvas()->setPanels({p}, false);
    }

    QString wl_;
    std::vector<double> time_min_;
    std::vector<double> x_sec_;
    std::vector<double> y_raw_;
    std::vector<double> y_adj_;
    std::vector<std::pair<double, double>> excl_windows_;
    double offset_ = 0.0;
    double baseline_ = 0.0;
    std::vector<std::pair<double, double>> regions_;
    bool dark_mode_ = false;
    bool syncing_tbl_ = false;

    QComboBox* model_combo_ = nullptr;
    QComboBox* base_mode_combo_ = nullptr;
    QDoubleSpinBox* beta_spin_ = nullptr;
    QDoubleSpinBox* smooth_spin_ = nullptr;
    QLabel* suggest_lbl_ = nullptr;
    QLabel* fit_info_lbl_ = nullptr;
    QTableWidget* reg_tbl_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;
};

struct AsyncProcessedOutcome {
    std::optional<RwdProcessedData> data;
    std::string error;
};

} // namespace

// ============================================================================
// PageSingleTrace
// ============================================================================
PageSingleTrace::PageSingleTrace(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    auto* top_bar = new QHBoxLayout();
    top_bar->setSpacing(8);
    rec_banner_lbl_ = new QLabel("No recording loaded. Go to Step 1 (Data Input) to load a recording folder.", this);
    rec_banner_lbl_->setProperty("pageDesc", true);
    load_saved_btn_ = new QPushButton("Load Saved Analysis...", this);
    load_saved_btn_->setToolTip("Inspect, edit, and re-save previously analyzed channels/exports (analysis_params.json)");
    load_saved_btn_->setEnabled(false);
    connect(load_saved_btn_, &QPushButton::clicked, this, &PageSingleTrace::openLoadSavedAnalysisDialog);
    reset_raw_btn_ = new QPushButton("Reset Trace to Raw", this);
    reset_raw_btn_->setToolTip("Revert the current trace back to raw data so you can re-analyze from scratch");
    reset_raw_btn_->setEnabled(false);
    connect(reset_raw_btn_, &QPushButton::clicked, this, &PageSingleTrace::resetToRawData);
    top_bar->addWidget(rec_banner_lbl_, 1);
    top_bar->addWidget(load_saved_btn_, 0);
    top_bar->addWidget(reset_raw_btn_, 0);
    root->addLayout(top_bar);

    auto* main_split = new QSplitter(Qt::Horizontal, this);

    // Left 4-tab control panel (wide enough so ZERO horizontal clipping occurs)
    tabs_ = new QTabWidget(this);
    tabs_->setMinimumWidth(465);
    tabs_->setMaximumWidth(560);
    tabs_->setUsesScrollButtons(false);
    tabs_->addTab(wrap_tab_scroll(buildFitTab()), "1. Fit");
    tabs_->addTab(wrap_tab_scroll(buildTraceTab()), "2. Trace");
    tabs_->addTab(wrap_tab_scroll(buildEventsTab()), "3. Events");
    tabs_->addTab(wrap_tab_scroll(buildExportTab()), "4. Export");
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        refreshPlotsForCurrentTab(false);
    });
    main_split->addWidget(tabs_);

    // Right plot workstation: PlotView + collapsible Y-range sidebar + X footer
    auto* right = new QWidget(this);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(6);

    auto* plot_row = new QHBoxLayout();
    plot_row->setSpacing(6);

    plot_view_ = new ScrollablePlotView(right);
    plot_row->addWidget(plot_view_, 1);

    y_sidebar_ = new QWidget(right);
    y_sidebar_->setFixedWidth(215);
    y_sidebar_->setVisible(false);
    auto* ysv = new QVBoxLayout(y_sidebar_);
    ysv->setContentsMargins(6, 6, 6, 6);
    ysv->setSpacing(6);
    auto* y_hdr = new QLabel("Panel Y-Axis Ranges", y_sidebar_);
    y_hdr->setStyleSheet("font-weight: 600;");
    ysv->addWidget(y_hdr);
    auto* y_auto_btn = new QPushButton("Auto-Scale All Y", y_sidebar_);
    connect(y_auto_btn, &QPushButton::clicked, this, [this]() {
        plot_view_->canvas()->autoScaleAllY();
        updateYSidebarPanels();
    });
    ysv->addWidget(y_auto_btn);
    auto* y_scroll = new QScrollArea(y_sidebar_);
    y_scroll->setWidgetResizable(true);
    y_scroll->setFrameShape(QFrame::NoFrame);
    y_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    y_sidebar_host_ = new QWidget(y_scroll);
    new QVBoxLayout(y_sidebar_host_);
    y_scroll->setWidget(y_sidebar_host_);
    ysv->addWidget(y_scroll, 1);
    plot_row->addWidget(y_sidebar_, 0);
    rv->addLayout(plot_row, 1);

    // X-axis footer bar
    auto* footer = new QHBoxLayout();
    footer->setSpacing(6);
    footer->addWidget(new QLabel("X Left:", right));
    x_left_spin_ = new QDoubleSpinBox(right);
    x_left_spin_->setRange(-1e9, 1e9);
    x_left_spin_->setDecimals(3);
    x_left_spin_->setFixedWidth(88);
    footer->addWidget(x_left_spin_);

    footer->addWidget(new QLabel("Span:", right));
    x_span_spin_ = new QDoubleSpinBox(right);
    x_span_spin_->setRange(0.001, 1e9);
    x_span_spin_->setDecimals(3);
    x_span_spin_->setFixedWidth(84);
    footer->addWidget(x_span_spin_);

    footer->addWidget(new QLabel("Right:", right));
    x_right_spin_ = new QDoubleSpinBox(right);
    x_right_spin_->setRange(-1e9, 1e9);
    x_right_spin_->setDecimals(3);
    x_right_spin_->setFixedWidth(88);
    footer->addWidget(x_right_spin_);

    x_unit_combo_ = new QComboBox(right);
    x_unit_combo_->addItem("Auto", "auto");
    x_unit_combo_->addItem("s", "s");
    x_unit_combo_->addItem("min", "min");
    x_unit_combo_->addItem("h", "h");
    x_unit_combo_->setFixedWidth(112);
    connect(x_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (updating_ui_) return;
        refreshPlotsForCurrentTab(true);
    });
    footer->addWidget(x_unit_combo_);

    auto* reset_btn = new QPushButton("Reset View", right);
    connect(reset_btn, &QPushButton::clicked, this, &PageSingleTrace::resetPlotView);
    footer->addWidget(reset_btn);

    y_toggle_btn_ = new QPushButton("Y Ranges", right);
    y_toggle_btn_->setCheckable(true);
    connect(y_toggle_btn_, &QPushButton::clicked, this, &PageSingleTrace::toggleYSidebar);
    footer->addWidget(y_toggle_btn_);

    footer->addStretch(1);
    hover_lbl_ = new QLabel("Hover plot to inspect coordinates", right);
    hover_lbl_->setProperty("pageDesc", true);
    footer->addWidget(hover_lbl_);
    rv->addLayout(footer);

    connect(x_left_spin_, &QDoubleSpinBox::editingFinished, this, &PageSingleTrace::onXFooterEdited);
    connect(x_right_spin_, &QDoubleSpinBox::editingFinished, this, &PageSingleTrace::onXFooterEdited);
    connect(x_span_spin_, &QDoubleSpinBox::editingFinished, this, [this]() {
        if (syncing_x_footer_) return;
        syncing_x_footer_ = true;
        x_right_spin_->setValue(x_left_spin_->value() + x_span_spin_->value());
        syncing_x_footer_ = false;
        onXFooterEdited();
    });
    connect(plot_view_->canvas(), &SciPlotCanvas::viewLimitsChanged,
            this, &PageSingleTrace::onPlotViewLimitsChanged);
    connect(plot_view_->canvas(), &SciPlotCanvas::hoverCoordinates, this,
            [this](int panel_idx, double x, double y) {
                QString u = plot_view_->canvas()->panelXUnit(panel_idx);
                hover_lbl_->setText(QString("Panel %1 | X: %2 %3, Y: %4")
                                        .arg(panel_idx + 1)
                                        .arg(x, 0, 'f', 3)
                                        .arg(u)
                                        .arg(y, 0, 'f', 3));
            });

    main_split->addWidget(right);
    main_split->setStretchFactor(0, 0);
    main_split->setStretchFactor(1, 1);
    root->addWidget(main_split, 1);

    loadExportPrefs();
}

QWidget* PageSingleTrace::buildFitTab() {
    auto* w = new QWidget();
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    // Step 1: Channel, Offset, F0 & Bleaching Correction
    auto* wl_grp = new QGroupBox("1. Channel, Offset, F0 && Bleaching Correction", w);
    auto* wlv = new QVBoxLayout(wl_grp);
    wlv->setContentsMargins(6, 8, 6, 6);
    wlv->setSpacing(6);

    auto* ch_row = new QHBoxLayout();
    ch_row->addWidget(new QLabel("Channel:", wl_grp));
    ch_combo_ = new QComboBox(wl_grp);
    connect(ch_combo_, &QComboBox::currentIndexChanged, this, &PageSingleTrace::onChannelChanged);
    ch_row->addWidget(ch_combo_, 1);
    wlv->addLayout(ch_row);

    auto* auto_off_btn = new QPushButton("Auto-Search Offset && F0 (Full Recording)", wl_grp);
    connect(auto_off_btn, &QPushButton::clicked, this, &PageSingleTrace::autoSearchOffsets);
    wlv->addWidget(auto_off_btn);

    wl_rows_host_ = new QWidget(wl_grp);
    new QVBoxLayout(wl_rows_host_);
    wlv->addWidget(wl_rows_host_);

    auto* bf_form = new QFormLayout();
    bf_form->setSpacing(6);
    bleach_form_combo_ = new QComboBox(wl_grp);
    bleach_form_combo_->addItem("Additive (F - fit + F0)", "additive");
    bleach_form_combo_->addItem("Multiplicative (F / fit * F0)", "multiplicative");
    bf_form->addRow("Bleaching Form:", bleach_form_combo_);

    excl_markers_chk_ = new QCheckBox("Exclude marker windows from fit", wl_grp);
    excl_markers_chk_->setChecked(true);
    bf_form->addRow(excl_markers_chk_);

    auto* ex_row = new QHBoxLayout();
    ex_row->setSpacing(4);
    excl_before_spin_ = new QDoubleSpinBox(wl_grp);
    excl_before_spin_->setRange(0.0, 1e9);
    excl_before_spin_->setDecimals(2);
    excl_before_spin_->setValue(5.0);
    excl_after_spin_ = new QDoubleSpinBox(wl_grp);
    excl_after_spin_->setRange(0.0, 1e9);
    excl_after_spin_->setDecimals(2);
    excl_after_spin_->setValue(60.0);
    excl_unit_combo_ = new QComboBox(wl_grp);
    excl_unit_combo_->addItems({"s", "min"});
    excl_unit_combo_->setFixedWidth(66);
    connect(excl_unit_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ui_) return;
        double factor = (excl_unit_combo_->currentText() == "min") ? (1.0 / 60.0) : 60.0;
        excl_before_spin_->setValue(excl_before_spin_->value() * factor);
        excl_after_spin_->setValue(excl_after_spin_->value() * factor);
    });
    ex_row->addWidget(new QLabel("Pre:", wl_grp));
    ex_row->addWidget(excl_before_spin_, 1);
    ex_row->addWidget(new QLabel("Post:", wl_grp));
    ex_row->addWidget(excl_after_spin_, 1);
    ex_row->addWidget(excl_unit_combo_);
    bf_form->addRow("Exclude Win:", ex_row);
    wlv->addLayout(bf_form);

    apply_bleach_btn_ = new QPushButton("Apply Bleaching Correction", wl_grp);
    apply_bleach_btn_->setProperty("primary", true);
    connect(apply_bleach_btn_, &QPushButton::clicked, this, &PageSingleTrace::applyBleachingCorrection);
    wlv->addWidget(apply_bleach_btn_);
    v->addWidget(wl_grp);

    // Step 2: Valid Data Range (crop & re-zero time)
    auto* rng_grp = new QGroupBox("2. Valid Data Range", w);
    auto* rf = new QFormLayout(rng_grp);
    rf->setSpacing(6);

    auto* rng_row = new QHBoxLayout();
    rng_row->setSpacing(5);
    range_start_spin_ = new QDoubleSpinBox(rng_grp);
    range_start_spin_->setRange(0.0, 1e9);
    range_start_spin_->setDecimals(2);
    range_start_spin_->setMinimumWidth(72);
    range_end_spin_ = new QDoubleSpinBox(rng_grp);
    range_end_spin_->setRange(0.0, 1e9);
    range_end_spin_->setDecimals(2);
    range_end_spin_->setMinimumWidth(72);
    range_unit_combo_ = new QComboBox(rng_grp);
    range_unit_combo_->addItems({"min", "s"});
    range_unit_combo_->setFixedWidth(66);
    connect(range_unit_combo_, &QComboBox::currentIndexChanged, this, &PageSingleTrace::onRangeUnitChanged);
    rng_row->addWidget(range_start_spin_, 1);
    rng_row->addWidget(new QLabel("to", rng_grp));
    rng_row->addWidget(range_end_spin_, 1);
    rng_row->addWidget(range_unit_combo_);
    rf->addRow("Valid Range:", rng_row);

    auto* apply_rng_btn = new QPushButton("Apply Valid Range (Crop && Zero Time)", rng_grp);
    connect(apply_rng_btn, &QPushButton::clicked, this, &PageSingleTrace::applyValidRange);
    rf->addRow("", apply_rng_btn);
    v->addWidget(rng_grp);

    // Step 3: Motion Correction (Regression / Ratio)
    auto* cor_grp = new QGroupBox("3. Motion Correction", w);
    auto* corf = new QFormLayout(cor_grp);
    corf->setSpacing(6);

    analysis_wl_combo_ = new QComboBox(cor_grp);
    connect(analysis_wl_combo_, &QComboBox::currentIndexChanged, this, [this](int) { updateExportFolderName(); });
    corf->addRow("Analysis Signal:", analysis_wl_combo_);

    ref_wl_combo_ = new QComboBox(cor_grp);
    corf->addRow("Reference Signal:", ref_wl_combo_);

    combine_mode_combo_ = new QComboBox(cor_grp);
    combine_mode_combo_->addItem("Regression (Robust Soft-L1 Motion Fit)", "Regression");
    combine_mode_combo_->addItem("Ratio (Signal / Reference)", "Ratio");
    corf->addRow("Correction Mode:", combine_mode_combo_);

    auto* act_row1 = new QHBoxLayout();
    apply_btn_ = new QPushButton("Apply Motion Correction", cor_grp);
    apply_btn_->setProperty("primary", true);
    cancel_btn_ = new QPushButton("Cancel", cor_grp);
    cancel_btn_->setEnabled(false);
    act_row1->addWidget(apply_btn_, 2);
    act_row1->addWidget(cancel_btn_, 1);
    corf->addRow(act_row1);
    v->addWidget(cor_grp);

    fit_progress_ = new QProgressBar(w);
    fit_progress_->setRange(0, 0);
    fit_progress_->setVisible(false);
    v->addWidget(fit_progress_);

    status_log_ = new QPlainTextEdit(w);
    status_log_->setReadOnly(true);
    status_log_->setMinimumHeight(90);
    status_log_->setMaximumHeight(135);
    v->addWidget(status_log_);
    v->addStretch(1);

    connect(apply_btn_, &QPushButton::clicked, this, &PageSingleTrace::applyCorrection);
    connect(cancel_btn_, &QPushButton::clicked, this, &PageSingleTrace::cancelFit);

    return w;
}

QWidget* PageSingleTrace::buildTraceTab() {
    auto* w = new QWidget();
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    auto* disp_grp = new QGroupBox("Display && Smoothing", w);
    auto* df = new QFormLayout(disp_grp);
    df->setSpacing(6);

    trace_view_combo_ = new QComboBox(disp_grp);
    trace_view_combo_->addItem("Raw + Corrected", "both");
    trace_view_combo_->addItem("Corrected Only", "corrected");
    trace_view_combo_->addItem("Raw Only", "raw");
    connect(trace_view_combo_, &QComboBox::currentIndexChanged, this, &PageSingleTrace::updateTracePlots);
    df->addRow("Trace View:", trace_view_combo_);

    show_fitted_chk_ = new QCheckBox("Show fitted bleaching curves", disp_grp);
    show_fitted_chk_->setChecked(true);
    connect(show_fitted_chk_, &QCheckBox::toggled, this, &PageSingleTrace::updateTracePlots);
    df->addRow(show_fitted_chk_);

    smooth_s_spin_ = new QDoubleSpinBox(disp_grp);
    smooth_s_spin_->setRange(0.0, 120.0);
    smooth_s_spin_->setDecimals(2);
    smooth_s_spin_->setSuffix(" s");
    smooth_s_spin_->setValue(0.0);
    connect(smooth_s_spin_, &QDoubleSpinBox::editingFinished, this, &PageSingleTrace::updateTracePlots);
    df->addRow("Display Smooth:", smooth_s_spin_);

    ds_enable_chk_ = new QCheckBox("Enable display/export downsampling", disp_grp);
    connect(ds_enable_chk_, &QCheckBox::toggled, this, &PageSingleTrace::updateTracePlots);
    df->addRow(ds_enable_chk_);

    auto* ds_row = new QHBoxLayout();
    ds_mode_combo_ = new QComboBox(disp_grp);
    ds_mode_combo_->addItem("Every N pts", "points");
    ds_mode_combo_->addItem("Every T sec", "seconds");
    ds_val_spin_ = new QDoubleSpinBox(disp_grp);
    ds_val_spin_->setRange(1.0, 10000.0);
    ds_val_spin_->setDecimals(2);
    ds_val_spin_->setValue(1.0);
    ds_row->addWidget(ds_mode_combo_, 1);
    ds_row->addWidget(ds_val_spin_, 1);
    df->addRow("Downsample:", ds_row);
    v->addWidget(disp_grp);

    auto* norm_grp = new QGroupBox("Full-Trace dF/F0 && Z-score Baseline", w);
    auto* nf = new QFormLayout(norm_grp);
    nf->setSpacing(6);

    base_mode_combo_ = new QComboBox(norm_grp);
    base_mode_combo_->addItem("Manual Time Range", "manual");
    base_mode_combo_->addItem("Pre-Marker Window", "pre_marker");
    nf->addRow("Baseline Mode:", base_mode_combo_);

    auto* br_row = new QHBoxLayout();
    br_row->setSpacing(4);
    base_start_spin_ = new QDoubleSpinBox(norm_grp);
    base_start_spin_->setRange(0.0, 1e9);
    base_start_spin_->setDecimals(3);
    base_start_spin_->setValue(0.0);
    base_end_spin_ = new QDoubleSpinBox(norm_grp);
    base_end_spin_->setRange(0.0, 1e9);
    base_end_spin_->setDecimals(3);
    base_end_spin_->setValue(1.0);
    base_manual_unit_combo_ = new QComboBox(norm_grp);
    base_manual_unit_combo_->addItems({"min", "s"});
    base_manual_unit_combo_->setFixedWidth(66);
    connect(base_manual_unit_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ui_) return;
        double factor = (base_manual_unit_combo_->currentText() == "s") ? 60.0 : (1.0 / 60.0);
        base_start_spin_->setValue(base_start_spin_->value() * factor);
        base_end_spin_->setValue(base_end_spin_->value() * factor);
    });
    br_row->addWidget(base_start_spin_, 1);
    br_row->addWidget(new QLabel("to", norm_grp));
    br_row->addWidget(base_end_spin_, 1);
    br_row->addWidget(base_manual_unit_combo_);
    nf->addRow("Manual Range:", br_row);

    base_marker_combo_ = new QComboBox(norm_grp);
    nf->addRow("Pre-Marker:", base_marker_combo_);

    auto* bp_row = new QHBoxLayout();
    bp_row->setSpacing(4);
    base_pre_s_spin_ = new QDoubleSpinBox(norm_grp);
    base_pre_s_spin_->setRange(0.001, 1e9);
    base_pre_s_spin_->setDecimals(2);
    base_pre_s_spin_->setValue(60.0);
    base_pre_unit_combo_ = new QComboBox(norm_grp);
    base_pre_unit_combo_->addItems({"s", "min"});
    base_pre_unit_combo_->setFixedWidth(66);
    connect(base_pre_unit_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ui_) return;
        double factor = (base_pre_unit_combo_->currentText() == "min") ? (1.0 / 60.0) : 60.0;
        base_pre_s_spin_->setValue(base_pre_s_spin_->value() * factor);
    });
    bp_row->addWidget(base_pre_s_spin_, 1);
    bp_row->addWidget(base_pre_unit_combo_);
    nf->addRow("Pre Duration:", bp_row);

    zero_ref_combo_ = new QComboBox(norm_grp);
    nf->addRow("Relative Time 0:", zero_ref_combo_);

    auto update_base_visibility = [this]() {
        bool pre = (base_mode_combo_->currentData().toString() == "pre_marker");
        base_start_spin_->setEnabled(!pre);
        base_end_spin_->setEnabled(!pre);
        base_manual_unit_combo_->setEnabled(!pre);
        base_marker_combo_->setEnabled(pre);
        base_pre_s_spin_->setEnabled(pre);
        base_pre_unit_combo_->setEnabled(pre);
    };
    connect(base_mode_combo_, &QComboBox::currentIndexChanged, this, update_base_visibility);
    update_base_visibility();

    // Keep the Events baseline hint in sync with the Trace baseline window.
    auto refresh_event_base_hint = [this]() {
        if (ev_trace_baseline_chk_ && ev_trace_baseline_chk_->isChecked()) updateEventBaselineMode();
    };
    connect(base_start_spin_, &QDoubleSpinBox::editingFinished, this, refresh_event_base_hint);
    connect(base_end_spin_, &QDoubleSpinBox::editingFinished, this, refresh_event_base_hint);
    connect(base_pre_s_spin_, &QDoubleSpinBox::editingFinished, this, refresh_event_base_hint);
    connect(base_manual_unit_combo_, &QComboBox::currentIndexChanged, this,
            [refresh_event_base_hint](int) { refresh_event_base_hint(); });
    connect(base_mode_combo_, &QComboBox::currentIndexChanged, this,
            [refresh_event_base_hint](int) { refresh_event_base_hint(); });

    calc_norm_btn_ = new QPushButton("Calculate dF/F0 && Z-score", norm_grp);
    calc_norm_btn_->setProperty("primary", true);
    connect(calc_norm_btn_, &QPushButton::clicked, this, &PageSingleTrace::calculateNormalization);
    nf->addRow(calc_norm_btn_);

    norm_summary_lbl_ = new QLabel("Run 'Apply Correction' first, then calculate dF/F0 & Z-score.", norm_grp);
    norm_summary_lbl_->setWordWrap(true);
    norm_summary_lbl_->setProperty("pageDesc", true);
    nf->addRow(norm_summary_lbl_);

    v->addWidget(norm_grp);
    v->addStretch(1);
    return w;
}

QWidget* PageSingleTrace::buildEventsTab() {
    auto* w = new QWidget();
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    auto* sig_grp = new QGroupBox("Signals to Align", w);
    auto* sv = new QVBoxLayout(sig_grp);
    ev_signal_list_ = new QListWidget(sig_grp);
    ev_signal_list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ev_signal_list_->setMaximumHeight(95);
    sv->addWidget(ev_signal_list_);
    v->addWidget(sig_grp);

    auto* mk_grp = new QGroupBox("Select Markers", w);
    auto* mv = new QVBoxLayout(mk_grp);
    auto* frow = new QHBoxLayout();
    frow->addWidget(new QLabel("Filter:", mk_grp));
    ev_filter_combo_ = new QComboBox(mk_grp);
    ev_filter_combo_->addItem("All Markers");
    connect(ev_filter_combo_, &QComboBox::currentIndexChanged, this, &PageSingleTrace::onEventFilterChanged);
    frow->addWidget(ev_filter_combo_, 1);
    auto* sel_all = new QPushButton("All", mk_grp);
    sel_all->setFixedWidth(54);
    connect(sel_all, &QPushButton::clicked, this, [this]() { ev_marker_list_->selectAll(); });
    frow->addWidget(sel_all);
    mv->addLayout(frow);

    ev_marker_list_ = new QListWidget(mk_grp);
    ev_marker_list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ev_marker_list_->setMinimumHeight(110);
    ev_marker_list_->setMaximumHeight(155);
    mv->addWidget(ev_marker_list_);
    v->addWidget(mk_grp);

    auto* p_grp = new QGroupBox("Event Window && Z-score Settings", w);
    auto* pf = new QFormLayout(p_grp);
    pf->setSpacing(6);

    auto* wrow = new QHBoxLayout();
    wrow->setSpacing(4);
    ev_pre_spin_ = new QDoubleSpinBox(p_grp);
    ev_pre_spin_->setRange(0.001, 1e9);
    ev_pre_spin_->setDecimals(2);
    ev_pre_spin_->setValue(5.0);
    ev_post_spin_ = new QDoubleSpinBox(p_grp);
    ev_post_spin_->setRange(0.001, 1e9);
    ev_post_spin_->setDecimals(2);
    ev_post_spin_->setValue(30.0);
    ev_win_unit_combo_ = new QComboBox(p_grp);
    ev_win_unit_combo_->addItems({"s", "min"});
    ev_win_unit_combo_->setFixedWidth(66);
    connect(ev_win_unit_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ui_) return;
        double factor = (ev_win_unit_combo_->currentText() == "min") ? (1.0 / 60.0) : 60.0;
        ev_pre_spin_->setValue(ev_pre_spin_->value() * factor);
        ev_post_spin_->setValue(ev_post_spin_->value() * factor);
    });
    wrow->addWidget(new QLabel("Pre:", p_grp));
    wrow->addWidget(ev_pre_spin_, 1);
    wrow->addWidget(new QLabel("Post:", p_grp));
    wrow->addWidget(ev_post_spin_, 1);
    wrow->addWidget(ev_win_unit_combo_);
    pf->addRow("Window:", wrow);

    auto* eb_row = new QHBoxLayout();
    eb_row->setSpacing(4);
    ev_base_spin_ = new QDoubleSpinBox(p_grp);
    ev_base_spin_->setRange(0.001, 1e9);
    ev_base_spin_->setDecimals(2);
    ev_base_spin_->setValue(5.0);
    ev_base_unit_combo_ = new QComboBox(p_grp);
    ev_base_unit_combo_->addItems({"s", "min"});
    ev_base_unit_combo_->setFixedWidth(66);
    connect(ev_base_unit_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        if (updating_ui_) return;
        double factor = (ev_base_unit_combo_->currentText() == "min") ? (1.0 / 60.0) : 60.0;
        ev_base_spin_->setValue(ev_base_spin_->value() * factor);
    });
    eb_row->addWidget(ev_base_spin_, 1);
    eb_row->addWidget(ev_base_unit_combo_);
    pf->addRow("Baseline:", eb_row);

    ev_trace_baseline_chk_ = new QCheckBox("Use 2. Trace baseline window instead", p_grp);
    ev_trace_baseline_chk_->setToolTip(
        "Checked: F0 and the Z-score baseline mean/SD come from the baseline window set in 2. Trace "
        "(e.g. 0-20 min of the trace).\nUnchecked: the classic per-trial pre-stimulus window above.");
    pf->addRow(ev_trace_baseline_chk_);
    ev_trace_baseline_lbl_ = new QLabel(p_grp);
    ev_trace_baseline_lbl_->setWordWrap(true);
    ev_trace_baseline_lbl_->setEnabled(false);
    pf->addRow(ev_trace_baseline_lbl_);
    connect(ev_trace_baseline_chk_, &QCheckBox::toggled, this, [this](bool) {
        if (updating_ui_) return;
        updateEventBaselineMode();
    });

    ev_zmode_combo_ = new QComboBox(p_grp);
    ev_zmode_combo_->addItem("Mean of Trial Z-scores", "mean_of_trials");
    ev_zmode_combo_->addItem("Z-score of Mean dF/F0", "z_of_mean_dff");
    pf->addRow("Average Z:", ev_zmode_combo_);

    ev_pooled_chk_ = new QCheckBox("Use pooled baseline SD across trials", p_grp);
    pf->addRow(ev_pooled_chk_);

    ev_smooth_s_spin_ = new QDoubleSpinBox(p_grp);
    ev_smooth_s_spin_->setRange(0.0, 1e9);
    ev_smooth_s_spin_->setDecimals(2);
    ev_smooth_s_spin_->setSuffix(" s");
    ev_smooth_s_spin_->setValue(0.0);
    ev_smooth_s_spin_->setToolTip("Centered moving average applied AFTER dF/F0 & Z-score calculation (0 = off); exported to CSV & plots");
    pf->addRow("Post Smooth:", ev_smooth_s_spin_);

    ev_ds_enable_chk_ = new QCheckBox("Enable post-calc event downsampling", p_grp);
    ev_ds_enable_chk_->setToolTip("Downsample aligned event traces AFTER dF/F0 & Z-score calculation (and smoothing); exported to CSV & plots");
    pf->addRow(ev_ds_enable_chk_);

    auto* ev_ds_row = new QHBoxLayout();
    ev_ds_row->setSpacing(4);
    ev_ds_mode_combo_ = new QComboBox(p_grp);
    ev_ds_mode_combo_->addItem("Every N pts", "points");
    ev_ds_mode_combo_->addItem("Every T sec", "seconds");
    ev_ds_val_spin_ = new QDoubleSpinBox(p_grp);
    ev_ds_val_spin_->setRange(0.001, 1e9);
    ev_ds_val_spin_->setDecimals(2);
    ev_ds_val_spin_->setValue(1.0);
    ev_ds_mode_combo_->setEnabled(false);
    ev_ds_val_spin_->setEnabled(false);
    ev_ds_row->addWidget(ev_ds_mode_combo_, 1);
    ev_ds_row->addWidget(ev_ds_val_spin_, 1);
    pf->addRow("Downsample:", ev_ds_row);

    auto recalc_events_if_ready = [this]() {
        if (updating_ui_) return;
        if (processed_ && event_result_) calculateEvents();
    };
    connect(ev_ds_enable_chk_, &QCheckBox::toggled, this, [this, recalc_events_if_ready](bool on) {
        ev_ds_mode_combo_->setEnabled(on);
        ev_ds_val_spin_->setEnabled(on);
        recalc_events_if_ready();
    });
    connect(ev_smooth_s_spin_, &QDoubleSpinBox::editingFinished, this, recalc_events_if_ready);
    connect(ev_ds_mode_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [recalc_events_if_ready](int) { recalc_events_if_ready(); });
    connect(ev_ds_val_spin_, &QDoubleSpinBox::editingFinished, this, recalc_events_if_ready);

    calc_ev_btn_ = new QPushButton("Calculate Event dF/F0 && Z-score", p_grp);
    calc_ev_btn_->setProperty("primary", true);
    connect(calc_ev_btn_, &QPushButton::clicked, this, &PageSingleTrace::calculateEvents);
    pf->addRow(calc_ev_btn_);

    ev_summary_lbl_ = new QLabel("Select one or more markers and click Calculate.", p_grp);
    ev_summary_lbl_->setWordWrap(true);
    ev_summary_lbl_->setProperty("pageDesc", true);
    pf->addRow(ev_summary_lbl_);
    v->addWidget(p_grp);

    // Heatmap Colormap (LUT) & Color Scale Controls
    auto* hm_grp = new QGroupBox("Heatmap Colormap (LUT) && Color Scale", w);
    auto* hf = new QFormLayout(hm_grp);
    hf->setSpacing(6);

    ev_cmap_combo_ = new QComboBox(hm_grp);
    ev_cmap_combo_->addItem("Blue-Green-Yellow (Viridis)", "bgy");
    ev_cmap_combo_->addItem("Jet (Blue-Cyan-Green-Yellow-Red)", "jet");
    ev_cmap_combo_->addItem("RdBu_r (Blue-White-Red)", "rdbu_r");
    ev_cmap_combo_->addItem("Parula (Blue-Cyan-Yellow)", "parula");
    ev_cmap_combo_->addItem("Plasma (Purple-Orange-Yellow)", "plasma");
    hf->addRow("Colormap:", ev_cmap_combo_);

    ev_cscale_auto_chk_ = new QCheckBox("Auto color scale (symmetric)", hm_grp);
    ev_cscale_auto_chk_->setChecked(true);
    hf->addRow(ev_cscale_auto_chk_);

    auto* cs_row = new QHBoxLayout();
    ev_cmin_spin_ = new QDoubleSpinBox(hm_grp);
    ev_cmin_spin_->setRange(-1000.0, 1000.0);
    ev_cmin_spin_->setDecimals(2);
    ev_cmin_spin_->setValue(-5.0);
    ev_cmin_spin_->setEnabled(false);
    ev_cmax_spin_ = new QDoubleSpinBox(hm_grp);
    ev_cmax_spin_->setRange(-1000.0, 1000.0);
    ev_cmax_spin_->setDecimals(2);
    ev_cmax_spin_->setValue(5.0);
    ev_cmax_spin_->setEnabled(false);
    cs_row->addWidget(new QLabel("Min:", hm_grp));
    cs_row->addWidget(ev_cmin_spin_, 1);
    cs_row->addWidget(new QLabel("Max:", hm_grp));
    cs_row->addWidget(ev_cmax_spin_, 1);
    hf->addRow("Color Scale:", cs_row);
    v->addWidget(hm_grp);

    connect(ev_cmap_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PageSingleTrace::onHeatmapStyleChanged);
    connect(ev_cscale_auto_chk_, &QCheckBox::toggled, this, [this](bool on) {
        ev_cmin_spin_->setEnabled(!on);
        ev_cmax_spin_->setEnabled(!on);
        onHeatmapStyleChanged();
    });
    connect(ev_cmin_spin_, &QDoubleSpinBox::editingFinished, this, &PageSingleTrace::onHeatmapStyleChanged);
    connect(ev_cmax_spin_, &QDoubleSpinBox::editingFinished, this, &PageSingleTrace::onHeatmapStyleChanged);

    v->addStretch(1);
    return w;
}

QWidget* PageSingleTrace::buildExportTab() {
    auto* w = new QWidget();
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(8, 8, 8, 8);
    v->setSpacing(8);

    auto* out_grp = new QGroupBox("Output Subfolder (Inside <Folder>-Analysis/)", w);
    auto* of = new QFormLayout(out_grp);
    export_name_edit_ = new QLineEdit("output_Animal_CH1_470", out_grp);
    export_name_edit_->setReadOnly(true);
    export_name_edit_->setToolTip("Fixed naming convention: output_<AnimalID>_<Channel>_<Wavelength>");
    of->addRow("Folder Name:", export_name_edit_);
    exp_annot_combo_ = new QComboBox(out_grp);
    exp_annot_combo_->addItem("None", "none");
    exp_annot_combo_->addItem("Baseline Region Box", "baseline");
    of->addRow("Figure Note:", exp_annot_combo_);
    v->addWidget(out_grp);

    // Primary Group: Batch Analysis Input Data (Default Checked!)
    auto* batch_grp = new QGroupBox("Batch Analysis Input Data (Default — Required for Batch Plot)", w);
    auto* bg = new QGridLayout(batch_grp);
    bg->setSpacing(6);

    exp_ev_dff_csv_ = new QCheckBox("Event dF/F0 CSV (Batch Input)", batch_grp);
    exp_ev_zscore_csv_ = new QCheckBox("Event Z-score CSV (Batch Input)", batch_grp);
    bg->addWidget(exp_ev_dff_csv_, 0, 0);
    bg->addWidget(exp_ev_zscore_csv_, 0, 1);
    v->addWidget(batch_grp);

    // Optional Event Figures & Tables (Unchecked by default)
    auto* ev_grp = new QGroupBox("Optional Event Figures && Tables", w);
    auto* eg = new QGridLayout(ev_grp);
    eg->setSpacing(6);

    exp_ev_over_svg_ = new QCheckBox("Event Overview SVG", ev_grp);
    exp_ev_heat_png_ = new QCheckBox("Event Heatmap PNG", ev_grp);
    exp_ev_avg_csv_ = new QCheckBox("Event Average CSV", ev_grp);
    exp_ev_over_png_ = new QCheckBox("Event Overview PNG", ev_grp);
    exp_ev_trials_png_ = new QCheckBox("Event Trials PNG", ev_grp);

    eg->addWidget(exp_ev_over_svg_, 0, 0);
    eg->addWidget(exp_ev_heat_png_, 0, 1);
    eg->addWidget(exp_ev_avg_csv_, 1, 0);
    eg->addWidget(exp_ev_over_png_, 1, 1);
    eg->addWidget(exp_ev_trials_png_, 2, 0);
    v->addWidget(ev_grp);

    // Secondary Group: Optional Full-Trace Exports (Unchecked by default; NO AAPlot options!)
    auto* tr_grp = new QGroupBox("Optional Full-Trace Exports", w);
    auto* tg = new QGridLayout(tr_grp);
    tg->setSpacing(6);

    exp_dff_csv_ = new QCheckBox("dF/F0 CSV", tr_grp);
    exp_dff_png_ = new QCheckBox("dF/F0 PNG", tr_grp);
    exp_dff_svg_ = new QCheckBox("dF/F0 SVG", tr_grp);
    exp_z_csv_ = new QCheckBox("Z-score CSV", tr_grp);
    exp_z_png_ = new QCheckBox("Z-score PNG", tr_grp);
    exp_z_svg_ = new QCheckBox("Z-score SVG", tr_grp);
    exp_corr_csv_ = new QCheckBox("Corrected CSV", tr_grp);
    exp_corr_png_ = new QCheckBox("Corrected PNG", tr_grp);

    tg->addWidget(exp_dff_csv_, 0, 0);
    tg->addWidget(exp_dff_png_, 0, 1);
    tg->addWidget(exp_dff_svg_, 0, 2);
    tg->addWidget(exp_z_csv_, 1, 0);
    tg->addWidget(exp_z_png_, 1, 1);
    tg->addWidget(exp_z_svg_, 1, 2);
    tg->addWidget(exp_corr_csv_, 2, 0);
    tg->addWidget(exp_corr_png_, 2, 1);
    v->addWidget(tr_grp);

    // Warn user in English if they manually uncheck either default Batch Analysis input CSV!
    auto warn_batch_uncheck = [this](bool checked) {
        if (!checked) {
            QMessageBox::warning(
                this,
                "Batch Analysis Input Warning",
                "You have unchecked a default Batch Analysis input file (Event dF/F0 or Z-score CSV).\n"
                "Without exporting these CSV files, this recording cannot be analyzed in Fiber Trace Batch.\n"
                "Keep both checked if you plan to run Batch Analysis later.");
        }
    };
    connect(exp_ev_dff_csv_, &QCheckBox::clicked, this, warn_batch_uncheck);
    connect(exp_ev_zscore_csv_, &QCheckBox::clicked, this, warn_batch_uncheck);

    // Connect all checkboxes to auto-persist preferences
    for (QCheckBox* cb : {exp_corr_csv_, exp_corr_png_, exp_dff_csv_, exp_dff_png_, exp_dff_svg_,
                          exp_z_csv_, exp_z_png_, exp_z_svg_,
                          exp_ev_dff_csv_, exp_ev_zscore_csv_, exp_ev_avg_csv_, exp_ev_over_png_, exp_ev_over_svg_,
                          exp_ev_trials_png_, exp_ev_heat_png_}) {
        connect(cb, &QCheckBox::toggled, this, [this](bool) { saveExportPrefs(); });
    }
    connect(exp_annot_combo_, &QComboBox::currentIndexChanged, this, [this](int) { saveExportPrefs(); });

    auto* brow = new QHBoxLayout();
    export_btn_ = new QPushButton("Export Selected Outputs", w);
    export_btn_->setProperty("primary", true);
    open_exp_btn_ = new QPushButton("Open Folder", w);
    open_exp_btn_->setEnabled(false);
    brow->addWidget(export_btn_, 2);
    brow->addWidget(open_exp_btn_, 1);
    v->addLayout(brow);

    export_log_ = new QPlainTextEdit(w);
    export_log_->setReadOnly(true);
    export_log_->setMinimumHeight(110);
    v->addWidget(export_log_, 1);

    connect(export_btn_, &QPushButton::clicked, this, &PageSingleTrace::exportSelected);
    connect(open_exp_btn_, &QPushButton::clicked, this, &PageSingleTrace::openLastExportFolder);
    return w;
}

void PageSingleTrace::loadExportPrefs() {
    updating_ui_ = true;
    QSettings s("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    s.beginGroup("ExportPrefsV4");
    // Defaults: BOTH Batch Analysis inputs (Event dF/F0 CSV & Event Z-score CSV) checked!
    exp_ev_dff_csv_->setChecked(s.value("ev_dff_csv", true).toBool());
    exp_ev_zscore_csv_->setChecked(s.value("ev_zscore_csv", true).toBool());
    exp_ev_over_svg_->setChecked(s.value("ev_over_svg", false).toBool());
    exp_ev_heat_png_->setChecked(s.value("ev_heat_png", false).toBool());
    exp_ev_avg_csv_->setChecked(s.value("ev_avg_csv", false).toBool());
    exp_ev_over_png_->setChecked(s.value("ev_over_png", false).toBool());
    exp_ev_trials_png_->setChecked(s.value("ev_trials_png", false).toBool());

    exp_corr_csv_->setChecked(s.value("corr_csv", false).toBool());
    exp_corr_png_->setChecked(s.value("corr_png", false).toBool());
    exp_dff_csv_->setChecked(s.value("dff_csv", false).toBool());
    exp_dff_png_->setChecked(s.value("dff_png", false).toBool());
    exp_dff_svg_->setChecked(s.value("dff_svg", false).toBool());
    exp_z_csv_->setChecked(s.value("z_csv", false).toBool());
    exp_z_png_->setChecked(s.value("z_png", false).toBool());
    exp_z_svg_->setChecked(s.value("z_svg", false).toBool());

    QString ann = s.value("annotation", "none").toString();
    int idx = exp_annot_combo_->findData(ann);
    if (idx >= 0) exp_annot_combo_->setCurrentIndex(idx);
    s.endGroup();
    updating_ui_ = false;
}

void PageSingleTrace::saveExportPrefs() const {
    if (updating_ui_) return;
    QSettings s("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    s.beginGroup("ExportPrefsV4");
    s.setValue("ev_dff_csv", exp_ev_dff_csv_->isChecked());
    s.setValue("ev_zscore_csv", exp_ev_zscore_csv_->isChecked());
    s.setValue("ev_over_svg", exp_ev_over_svg_->isChecked());
    s.setValue("ev_heat_png", exp_ev_heat_png_->isChecked());
    s.setValue("ev_avg_csv", exp_ev_avg_csv_->isChecked());
    s.setValue("ev_over_png", exp_ev_over_png_->isChecked());
    s.setValue("ev_trials_png", exp_ev_trials_png_->isChecked());
    s.setValue("corr_csv", exp_corr_csv_->isChecked());
    s.setValue("corr_png", exp_corr_png_->isChecked());
    s.setValue("dff_csv", exp_dff_csv_->isChecked());
    s.setValue("dff_png", exp_dff_png_->isChecked());
    s.setValue("dff_svg", exp_dff_svg_->isChecked());
    s.setValue("z_csv", exp_z_csv_->isChecked());
    s.setValue("z_png", exp_z_png_->isChecked());
    s.setValue("z_svg", exp_z_svg_->isChecked());
    s.setValue("annotation", exp_annot_combo_->currentData().toString());
    s.endGroup();
}

void PageSingleTrace::setDarkMode(bool dark) {
    dark_mode_ = dark;
    if (plot_view_) plot_view_->setDarkMode(dark);
}

void PageSingleTrace::clearSession() {
    ++async_gen_;
    cancel_flag_.store(true);
    setFitBusy(false);
    recording_.reset();
    working_markers_.clear();
    full_processed_.reset();
    processed_.reset();
    normalized_.reset();
    event_result_.reset();
    pending_auto_events_ = false;
    pending_event_signals_.clear();
    pending_event_markers_.clear();
    pending_export_folder_name_.clear();
    fit_cache_.clear();
    valid_range_applied_ = false;
    bleaching_applied_ = false;
    motion_applied_ = false;
    show_offset_f0_guides_ = false;
    auto_offset_f0_.clear();
    if (load_saved_btn_) {
        load_saved_btn_->setEnabled(false);
        load_saved_btn_->setText("Load Saved Analysis...");
    }
    if (plot_view_) plot_view_->canvas()->setPanels({});
}

void PageSingleTrace::setSession(const SessionState& st) {
    updating_ui_ = true;
    clearSession();
    recording_ = st.recording;
    working_markers_ = st.working_markers;
    if (raw_working_markers_.empty()) raw_working_markers_ = st.working_markers;
    if (reset_raw_btn_) reset_raw_btn_->setEnabled(true);
    if (load_saved_btn_) load_saved_btn_->setEnabled(true);

    fit_models_.clear();
    baseline_modes_.clear();
    fit_regions_min_.clear();
    fit_betas_.clear();
    fit_smoothing_s_.clear();

    double dur_min = recording_->time_min.empty() ? 0.0 : recording_->time_min.back();
    QString restore_badge;
    if (!st.restored_analysis_source.empty()) {
        restore_badge = QString(" | Restored: %1").arg(QString::fromStdString(st.restored_analysis_source));
    } else if (st.loaded_from_binary_cache) {
        restore_badge = " | Restored from .aafpa cache";
    }
    rec_banner_lbl_->setText(
        QString("Recording: %1 (%2) | %3 min @ %4 Hz | %5 markers%6")
            .arg(QString::fromStdString(recording_->folder.filename().string()))
            .arg(QString::fromStdString(recording_->source_type))
            .arg(dur_min, 0, 'f', 2)
            .arg(recording_->sample_rate_hz, 0, 'f', 1)
            .arg(working_markers_.size())
            .arg(restore_badge));

    ch_combo_->blockSignals(true);
    ch_combo_->clear();
    for (const auto& ch : recording_->channel_names) {
        ch_combo_->addItem(QString::fromStdString(ch));
    }
    ch_combo_->blockSignals(false);

    range_unit_combo_->blockSignals(true);
    range_unit_combo_->setCurrentText("min");
    range_unit_combo_->blockSignals(false);
    range_start_spin_->setValue(recording_->time_min.empty() ? 0.0 : recording_->time_min.front());
    range_end_spin_->setValue(dur_min);

    rebuildChannelControls();
    populateMarkerSelectors();

    if (st.has_saved_config) {
        applyProcessingConfigToUi(st.processing_config);
        applyNormConfigToUi(st.norm_config);
        ev_win_unit_combo_->setCurrentText("s");
        ev_base_unit_combo_->setCurrentText("s");
        ev_pre_spin_->setValue(st.event_pre_s);
        ev_post_spin_->setValue(st.event_post_s);
        ev_base_spin_->setValue(st.event_base_s);
        ev_trace_baseline_chk_->setChecked(st.event_trace_baseline);
        updateEventBaselineMode();
        ev_pooled_chk_->setChecked(st.event_pooled_sd);
        int zmi = ev_zmode_combo_->findData(QString::fromStdString(st.event_z_mode));
        if (zmi >= 0) ev_zmode_combo_->setCurrentIndex(zmi);
        ev_smooth_s_spin_->setValue(st.event_smooth_s);
        ev_ds_enable_chk_->setChecked(st.event_downsample_enabled);
        int edmi = ev_ds_mode_combo_->findData(QString::fromStdString(st.event_downsample_mode));
        if (edmi >= 0) ev_ds_mode_combo_->setCurrentIndex(edmi);
        ev_ds_val_spin_->setValue(st.event_downsample_value);
        ev_ds_mode_combo_->setEnabled(st.event_downsample_enabled);
        ev_ds_val_spin_->setEnabled(st.event_downsample_enabled);
        int cmi = ev_cmap_combo_->findData(QString::fromStdString(st.event_heatmap_cmap));
        if (cmi >= 0) ev_cmap_combo_->setCurrentIndex(cmi);
        ev_cscale_auto_chk_->setChecked(st.event_heatmap_auto);
        ev_cmin_spin_->setEnabled(!st.event_heatmap_auto);
        ev_cmax_spin_->setEnabled(!st.event_heatmap_auto);
        ev_cmin_spin_->setValue(st.event_heatmap_vmin);
        ev_cmax_spin_->setValue(st.event_heatmap_vmax);

        double rec_t0 = recording_->time_min.empty() ? 0.0 : recording_->time_min.front();
        double rec_t1 = recording_->time_min.empty() ? 0.0 : recording_->time_min.back();
        if (st.processing_config.range_start_min > rec_t0 + 1e-4 ||
            st.processing_config.range_end_min < rec_t1 - 1e-4) {
            valid_range_applied_ = true;
            applied_range_start_min_ = st.processing_config.range_start_min;
            applied_range_end_min_ = st.processing_config.range_end_min;
        }

        if (!st.saved_fits.empty()) {
            RwdProcessingConfig full_cfg = st.processing_config;
            full_cfg.range_start_min = rec_t0;
            full_cfg.range_end_min = rec_t1;
            seed_cache_from_session_fits(st.saved_fits, *recording_, full_cfg, fit_cache_);
        }
        pending_auto_events_ = st.event_has_result && !working_markers_.empty();
        pending_event_signals_ = st.event_signal_keys;
        pending_event_markers_ = st.event_marker_names;
        pending_export_folder_name_ = st.restored_analysis_source;
    }
    updating_ui_ = false;
    refreshSavedAnalysesButton();

    status_log_->clear();
    if (!st.restored_analysis_source.empty()) {
        appendStatus(QString("Restored saved analysis parameters from %1 (editable & ready to re-export).")
                         .arg(QString::fromStdString(st.restored_analysis_source)));
    } else if (st.loaded_from_binary_cache) {
        appendStatus("Restored previous parameters & cached bleaching fits from AAFiberPhotometry_session.aafpa.");
    } else {
        appendStatus("Loaded recording. Configure parameters and click 'Apply Correction'.");
    }

    if (st.has_saved_config) {
        // Restoring from existing .aafpa cache does not need to immediately rewrite the identical cache file
        suppress_next_persist_ = st.loaded_from_binary_cache && st.restored_analysis_source.empty();
        applyCorrection();
    } else {
        refreshPlotsForCurrentTab(false);
    }
}

void PageSingleTrace::refreshSavedAnalysesButton() {
    if (!load_saved_btn_) return;
    if (!recording_ || recording_->folder.empty()) {
        load_saved_btn_->setEnabled(false);
        load_saved_btn_->setText("Load Saved Analysis...");
        return;
    }
    load_saved_btn_->setEnabled(true);
    auto list = discover_saved_analyses(recording_->folder);
    if (!list.empty()) {
        load_saved_btn_->setText(QString("Load Saved Analysis (%1)...").arg(list.size()));
    } else {
        load_saved_btn_->setText("Load Saved Analysis...");
    }
}

void PageSingleTrace::openLoadSavedAnalysisDialog() {
    if (!recording_) {
        QMessageBox::information(this, "No Recording", "Load a recording in Step 1 (Data Input) first.");
        return;
    }

    auto summaries = discover_saved_analyses(recording_->folder);

    QDialog dlg(this);
    dlg.setWindowTitle("Load Saved Analysis — View, Edit & Re-Save");
    dlg.resize(840, 500);
    auto* root = new QVBoxLayout(&dlg);
    root->setSpacing(8);

    auto* desc = new QLabel(
        QString("Saved analyses found in: %1\nSelect a record below (or browse any analysis_params.json) to restore all Data QC, Markers, Fit, Valid Range, Motion Correction, Full-Trace, and Event parameters.")
            .arg(QString::fromStdString(get_analysis_directory(recording_->folder).string())),
        &dlg);
    desc->setWordWrap(true);
    desc->setProperty("pageDesc", true);
    root->addWidget(desc);

    auto* tbl = new QTableWidget(static_cast<int>(summaries.size()), 6, &dlg);
    tbl->setHorizontalHeaderLabels({"Output Folder", "Channel", "Signal / Mode", "Events", "Data QC", "Saved Time"});
    tbl->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setColumnWidth(0, 240);
    tbl->setColumnWidth(1, 70);
    tbl->setColumnWidth(2, 165);
    tbl->setColumnWidth(3, 120);
    tbl->setColumnWidth(4, 68);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setSelectionMode(QAbstractItemView::SingleSelection);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setAlternatingRowColors(true);

    for (size_t i = 0; i < summaries.size(); ++i) {
        const auto& s = summaries[i];
        QString sig_txt = QString("%1 nm / %2 (%3)")
                              .arg(QString::fromStdString(s.analysis_wavelength.empty() ? "?" : s.analysis_wavelength),
                                   QString::fromStdString(s.reference_wavelength.empty() ? "None" : s.reference_wavelength),
                                   QString::fromStdString(s.combine_mode));
        QStringList evl;
        for (const auto& e : s.events) evl << QString::fromStdString(e);
        tbl->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::fromStdString(s.folder_name)));
        tbl->setItem(static_cast<int>(i), 1, new QTableWidgetItem(QString::fromStdString(s.channel.empty() ? "-" : s.channel)));
        tbl->setItem(static_cast<int>(i), 2, new QTableWidgetItem(sig_txt));
        tbl->setItem(static_cast<int>(i), 3, new QTableWidgetItem(evl.isEmpty() ? "-" : evl.join(", ")));
        tbl->setItem(static_cast<int>(i), 4, new QTableWidgetItem(s.has_qc ? "Yes" : "No"));
        tbl->setItem(static_cast<int>(i), 5, new QTableWidgetItem(QString::fromStdString(s.export_time)));
    }
    if (!summaries.empty()) tbl->selectRow(0);
    root->addWidget(tbl, 1);

    auto* detail_lbl = new QLabel(
        summaries.empty()
            ? "No exported analysis_params.json detected in this recording's -Analysis folder yet. Use 'Browse JSON...' to pick one manually."
            : "Double-click a row or click 'Load Selected Analysis' to restore and display its results.",
        &dlg);
    detail_lbl->setWordWrap(true);
    detail_lbl->setProperty("pageDesc", true);
    root->addWidget(detail_lbl);

    std::filesystem::path chosen_json;
    auto* brow = new QHBoxLayout();
    auto* browse_btn = new QPushButton("Browse analysis_params.json...", &dlg);
    auto* load_btn = new QPushButton("Load Selected Analysis", &dlg);
    load_btn->setProperty("primary", true);
    load_btn->setEnabled(!summaries.empty());
    auto* cancel_btn = new QPushButton("Cancel", &dlg);
    brow->addWidget(browse_btn);
    brow->addStretch(1);
    brow->addWidget(load_btn);
    brow->addWidget(cancel_btn);
    root->addLayout(brow);

    connect(tbl, &QTableWidget::itemSelectionChanged, &dlg, [&]() {
        auto rows = tbl->selectionModel()->selectedRows();
        load_btn->setEnabled(!rows.isEmpty());
        if (!rows.isEmpty()) {
            int r = rows.first().row();
            if (r >= 0 && r < static_cast<int>(summaries.size())) {
                const auto& s = summaries[static_cast<size_t>(r)];
                detail_lbl->setText(
                    QString("File: %1  |  Snapshot: %2")
                        .arg(QString::fromStdString(s.json_path.string()),
                             s.has_full_snapshot ? "Full parameters (Fit + QC + Trace + Events)" : "Basic v1.0 metadata (Channel, Offsets, F0, Valid Range, Events)"));
            }
        }
    });
    connect(tbl, &QTableWidget::doubleClicked, &dlg, [&](const QModelIndex& idx) {
        if (idx.row() >= 0 && idx.row() < static_cast<int>(summaries.size())) {
            chosen_json = summaries[static_cast<size_t>(idx.row())].json_path;
            dlg.accept();
        }
    });
    connect(load_btn, &QPushButton::clicked, &dlg, [&]() {
        auto rows = tbl->selectionModel()->selectedRows();
        if (!rows.isEmpty()) {
            int r = rows.first().row();
            if (r >= 0 && r < static_cast<int>(summaries.size())) {
                chosen_json = summaries[static_cast<size_t>(r)].json_path;
                dlg.accept();
            }
        }
    });
    connect(browse_btn, &QPushButton::clicked, &dlg, [&]() {
        QString start_dir = QString::fromStdString(get_analysis_directory(recording_->folder).string());
        QString fp = QFileDialog::getOpenFileName(&dlg, "Select Saved Analysis JSON", start_dir,
                                                  "Analysis JSON (analysis_params.json parameters_and_marker_edits.json *.json)");
        if (!fp.isEmpty()) {
            chosen_json = std::filesystem::path(fp.toStdString());
            dlg.accept();
        }
    });
    connect(cancel_btn, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() != QDialog::Accepted || chosen_json.empty()) return;

    try {
        auto loaded = load_saved_rwd_analysis(chosen_json, *recording_);
        emit savedAnalysisLoaded(loaded);
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Failed to Load Saved Analysis", e.what());
    }
}

void PageSingleTrace::setWorkingMarkers(const std::vector<RwdMarker>& markers) {
    working_markers_ = markers;
    populateMarkerSelectors();
    if (recording_) {
        double dur_min = recording_->time_min.empty() ? 0.0 : recording_->time_min.back();
        rec_banner_lbl_->setText(
            QString("Recording: %1 (%2) | %3 min @ %4 Hz | %5 markers")
                .arg(QString::fromStdString(recording_->folder.filename().string()))
                .arg(QString::fromStdString(recording_->source_type))
                .arg(dur_min, 0, 'f', 2)
                .arg(recording_->sample_rate_hz, 0, 'f', 1)
                .arg(working_markers_.size()));
    }
    refreshPlotsForCurrentTab(true);
}

void PageSingleTrace::rebuildChannelControls() {
    if (!recording_ || ch_combo_->count() == 0) return;
    std::string ch = ch_combo_->currentText().toStdString();
    auto it = recording_->channel_wavelengths.find(ch);
    std::vector<std::string> wls = (it != recording_->channel_wavelengths.end()) ? it->second : std::vector<std::string>{};

    // Clear old wavelength rows safely (block signals so focus-out editingFinished never fires mid-teardown)
    wl_rows_.clear();
    auto* lay = qobject_cast<QVBoxLayout*>(wl_rows_host_->layout());
    while (lay->count() > 0) {
        QLayoutItem* item = lay->takeAt(0);
        if (item->widget()) {
            for (auto* sb : item->widget()->findChildren<QDoubleSpinBox*>()) sb->blockSignals(true);
            delete item->widget();
        }
        delete item;
    }

    for (const auto& wl : wls) {
        auto* row_w = new QWidget(wl_rows_host_);
        auto* g = new QGridLayout(row_w);
        g->setContentsMargins(2, 2, 2, 2);
        g->setSpacing(4);

        auto* wl_lbl = new QLabel(QString("<b>%1 nm</b>").arg(QString::fromStdString(wl)), row_w);
        wl_lbl->setFixedWidth(50);
        g->addWidget(wl_lbl, 0, 0);

        auto* off_lbl = new QLabel("Offset:", row_w);
        g->addWidget(off_lbl, 0, 1);

        auto* off_spin = new QDoubleSpinBox(row_w);
        off_spin->setRange(-100000.0, 100000.0);
        off_spin->setDecimals(2);
        off_spin->setMinimumWidth(68);
        off_spin->setValue(0.0);
        g->addWidget(off_spin, 0, 2);

        auto* f0_lbl = new QLabel("F0:", row_w);
        g->addWidget(f0_lbl, 0, 3);

        auto* base_spin = new QDoubleSpinBox(row_w);
        base_spin->setRange(-100000.0, 100000.0);
        base_spin->setDecimals(2);
        base_spin->setMinimumWidth(68);
        std::string col = ch + "-" + wl;
        double def_f0 = 100.0;
        if (auto cit = recording_->columns.find(col); cit != recording_->columns.end()) {
            double med = nan_median(cit->second);
            if (std::isfinite(med)) def_f0 = med;
        }
        base_spin->setValue(def_f0);
        g->addWidget(base_spin, 0, 4);

        auto update_guide = [this, wl, off_spin, base_spin]() {
            if (updating_ui_ || !wl_rows_.count(wl)) return;
            if (show_offset_f0_guides_) {
                auto_offset_f0_[wl].offset = off_spin->value();
                auto_offset_f0_[wl].f0 = base_spin->value();
                refreshPlotsForCurrentTab(true);
            }
        };
        connect(off_spin, &QDoubleSpinBox::editingFinished, this, update_guide);
        connect(base_spin, &QDoubleSpinBox::editingFinished, this, update_guide);

        auto* fit_btn = new QPushButton("Fit...", row_w);
        fit_btn->setFixedWidth(60);
        QString qwl = QString::fromStdString(wl);
        connect(fit_btn, &QPushButton::clicked, this, [this, qwl]() { openFitDialog(qwl); });
        g->addWidget(fit_btn, 0, 5);

        auto* st_lbl = new QLabel("double_exponential | fit_constant", row_w);
        st_lbl->setProperty("pageDesc", true);
        g->addWidget(st_lbl, 1, 1, 1, 5);

        g->setColumnStretch(2, 1);
        g->setColumnStretch(4, 1);

        lay->addWidget(row_w);
        wl_rows_[wl] = WlRowWidgets{off_spin, base_spin, fit_btn, st_lbl};
        if (!fit_models_.count(wl)) fit_models_[wl] = "double_exponential";
        if (!baseline_modes_.count(wl)) baseline_modes_[wl] = "fit_constant";
        if (!fit_betas_.count(wl)) fit_betas_[wl] = 8.0;
        if (!fit_smoothing_s_.count(wl)) fit_smoothing_s_[wl] = -1.0;
    }

    // Update Analysis & Reference wavelength combos
    analysis_wl_combo_->blockSignals(true);
    ref_wl_combo_->blockSignals(true);
    analysis_wl_combo_->clear();
    ref_wl_combo_->clear();
    ref_wl_combo_->addItem("None (Single-Wavelength)", "None");
    for (const auto& wl : wls) {
        analysis_wl_combo_->addItem(QString::fromStdString(wl + " nm"), QString::fromStdString(wl));
        ref_wl_combo_->addItem(QString::fromStdString(wl + " nm"), QString::fromStdString(wl));
    }
    int a470 = analysis_wl_combo_->findData("470");
    if (a470 >= 0) analysis_wl_combo_->setCurrentIndex(a470);
    int r410 = ref_wl_combo_->findData("410");
    if (r410 >= 0) ref_wl_combo_->setCurrentIndex(r410);
    analysis_wl_combo_->blockSignals(false);
    ref_wl_combo_->blockSignals(false);

    updateExportFolderName();
}

void PageSingleTrace::updateExportFolderName() {
    if (!export_name_edit_) return;
    std::string animal = (recording_ && !recording_->folder.filename().empty())
        ? recording_->folder.filename().string()
        : "Animal";
    std::string ch = processed_
        ? processed_->applied_config.source_channel
        : (ch_combo_ ? ch_combo_->currentText().toStdString() : "CH1");
    std::string wl = processed_
        ? processed_->applied_config.analysis_wavelength
        : (analysis_wl_combo_ ? analysis_wl_combo_->currentData().toString().toStdString() : "470");
    if (ch.empty()) ch = "CH1";
    if (wl.empty()) wl = "470";
    export_name_edit_->setText(QString::fromStdString(make_pretreatment_output_folder_name(animal, ch, wl)));
}

void PageSingleTrace::populateMarkerSelectors() {
    base_marker_combo_->clear();
    zero_ref_combo_->clear();
    zero_ref_combo_->addItem("Start of Valid Range (t = 0)", QVariant());

    double z0 = processed_ ? processed_->zero_time_min : 0.0;
    std::vector<std::string> unique_names;
    for (size_t i = 0; i < working_markers_.size(); ++i) {
        const auto& m = working_markers_[i];
        double rel_m = m.time_min - z0;
        QString lbl = QString("#%1 %2 (%3 min)")
                          .arg(i + 1)
                          .arg(QString::fromStdString(m.name))
                          .arg(rel_m, 0, 'f', 2);
        base_marker_combo_->addItem(lbl, rel_m);
        zero_ref_combo_->addItem(QString("Marker: %1").arg(lbl), m.time_min);
        if (std::find(unique_names.begin(), unique_names.end(), m.name) == unique_names.end()) {
            unique_names.push_back(m.name);
        }
    }

    ev_filter_combo_->blockSignals(true);
    QString prev_f = ev_filter_combo_->currentText();
    ev_filter_combo_->clear();
    ev_filter_combo_->addItem("All Markers");
    for (const auto& n : unique_names) {
        ev_filter_combo_->addItem(QString::fromStdString(n));
    }
    int fi = ev_filter_combo_->findText(prev_f);
    ev_filter_combo_->setCurrentIndex(fi >= 0 ? fi : 0);
    ev_filter_combo_->blockSignals(false);
    onEventFilterChanged();
}

void PageSingleTrace::populateSignalSelector() {
    ev_signal_list_->clear();
    if (!processed_) return;
    auto* a_item = new QListWidgetItem(
        QString::fromStdString(processed_->analysis_label), ev_signal_list_);
    a_item->setData(Qt::UserRole, "MotionCorrected");
    a_item->setSelected(true);
    for (const auto& wl : processed_->wavelengths) {
        auto* item = new QListWidgetItem(QString("%1 nm Corrected").arg(QString::fromStdString(wl)), ev_signal_list_);
        item->setData(Qt::UserRole, QString::fromStdString(wl));
        item->setSelected(true); // Include 410/470/560 by default so Batch Analysis can analyze any wavelength!
    }
}

void PageSingleTrace::applyBleachingCorrection() {
    if (!recording_ || wl_rows_.empty()) {
        QMessageBox::information(this, "No Recording", "Load a recording in Step 1 (Data Input) first.");
        return;
    }
    for (const auto& [wl, row] : wl_rows_) {
        double off = row.offset_spin->value();
        double f0 = row.baseline_spin->value();
        if (f0 <= off + 1e-6) {
            QMessageBox::warning(
                this, "Invalid Offset / F0",
                QString("For %1 nm, F0 (%2) must be greater than Offset (%3).")
                    .arg(QString::fromStdString(wl))
                    .arg(f0, 0, 'f', 2)
                    .arg(off, 0, 'f', 2));
            return;
        }
        auto_offset_f0_[wl].offset = off;
        auto_offset_f0_[wl].f0 = f0;
    }

    auto cfg = readProcessingConfigFromUi();
    if (cfg.range_end_min <= cfg.range_start_min) {
        QMessageBox::warning(this, "Invalid Range", "Valid Range End must be greater than Start.");
        return;
    }

    // Fit bleaching on the full recording so subsequent Valid Range changes only crop & re-zero
    // without refitting or altering any bleaching parameters.
    RwdProcessingConfig full_cfg = cfg;
    if (!recording_->time_min.empty()) {
        full_cfg.range_start_min = recording_->time_min.front();
        full_cfg.range_end_min = recording_->time_min.back();
    }
    full_cfg.reference_wavelength = "None";

    cancel_flag_.store(false);
    const uint64_t gen = ++async_gen_;
    setFitBusy(true);
    appendStatus("Applying bleaching correction to 410/470/560 channels...");

    RwdRecording rec_copy = *recording_;
    auto markers_copy = working_markers_;

    auto* watcher = new QFutureWatcher<AsyncProcessedOutcome>(this);
    connect(watcher, &QFutureWatcher<AsyncProcessedOutcome>::finished, this, [this, watcher, gen]() {
        if (gen != async_gen_) {
            watcher->deleteLater();
            return;
        }
        setFitBusy(false);
        try {
            auto outcome = watcher->result();
            if (!outcome.error.empty() || !outcome.data.has_value()) {
                throw std::runtime_error(outcome.error.empty() ? "Bleaching correction failed." : outcome.error);
            }
            full_processed_ = std::move(*outcome.data);
            if (valid_range_applied_) {
                processed_ = crop_processed_data(*full_processed_, applied_range_start_min_, applied_range_end_min_);
            } else {
                processed_ = *full_processed_;
            }
            normalized_.reset();
            event_result_.reset();
            bleaching_applied_ = true;
            motion_applied_ = false;
            show_offset_f0_guides_ = false; // Show clean corrected 470 & 410 traces on right!

            appendStatus(QString("Bleaching correction applied! %1")
                             .arg(QString::fromStdString(processed_->cache_split_summary)));
            for (const auto& w : processed_->warnings) {
                appendStatus("Warning: " + QString::fromStdString(w));
            }
            populateSignalSelector();
            populateMarkerSelectors();
            refreshPlotsForCurrentTab(false);
        } catch (const std::exception& e) {
            appendStatus(QString("ERROR: %1").arg(e.what()));
            QMessageBox::critical(this, "Bleaching Correction Failed", e.what());
        }
        watcher->deleteLater();
    });

    watcher->setFuture(QtConcurrent::run([this, rec_copy, full_cfg, markers_copy]() -> AsyncProcessedOutcome {
        AsyncProcessedOutcome out;
        try {
            out.data = process_rwd_data(rec_copy, full_cfg, markers_copy, &fit_cache_, &cancel_flag_);
        } catch (const std::exception& e) {
            out.error = e.what();
        } catch (...) {
            out.error = "Unknown error during bleaching correction.";
        }
        return out;
    }));
}

void PageSingleTrace::applyValidRange() {
    if (!recording_) {
        QMessageBox::information(this, "No Recording", "Load a recording in Step 1 (Data Input) first.");
        return;
    }
    double scale = (range_unit_combo_->currentText() == "s") ? (1.0 / 60.0) : 1.0;
    double r_start = range_start_spin_->value() * scale;
    double r_end = range_end_spin_->value() * scale;
    if (!(std::isfinite(r_start) && std::isfinite(r_end) && r_end > r_start)) {
        QMessageBox::warning(this, "Invalid Range", "Valid Range End must be greater than Start.");
        return;
    }
    size_t cnt = 0;
    for (double tm : recording_->time_min) {
        if (tm >= r_start && tm <= r_end) ++cnt;
    }
    if (cnt < 20) {
        QMessageBox::warning(this, "Range Too Small", "Selected Valid Range has fewer than 20 samples.");
        return;
    }

    valid_range_applied_ = true;
    applied_range_start_min_ = r_start;
    applied_range_end_min_ = r_end;

    double dur = r_end - r_start;
    // Only crop & re-zero displayed/analyzed traces — NEVER overwrite fit_regions_min_ or refit bleaching/motion!
    if (full_processed_) {
        try {
            processed_ = crop_processed_data(*full_processed_, r_start, r_end);
        } catch (const std::exception& e) {
            QMessageBox::warning(this, "Valid Range Error", e.what());
            return;
        }
        event_result_.reset();

        if (motion_applied_) {
            try {
                auto ncfg = readNormConfigFromUi();
                if (ncfg.baseline_end_min <= ncfg.baseline_start_min ||
                    ncfg.baseline_start_min < 0.0 || ncfg.baseline_end_min > dur + 1e-6) {
                    ncfg.baseline_start_min = 0.0;
                    ncfg.baseline_end_min = std::min(dur, 1.0);
                    double bm_scale = (base_manual_unit_combo_->currentText() == "s") ? 60.0 : 1.0;
                    base_start_spin_->setValue(ncfg.baseline_start_min * bm_scale);
                    base_end_spin_->setValue(ncfg.baseline_end_min * bm_scale);
                }
                normalized_ = calculate_rwd_normalization(*processed_, ncfg);
                norm_summary_lbl_->setText(
                    QString("Baseline F0=%1, dF/F0 SD=%2%")
                        .arg(normalized_->analysis_f0_mean, 0, 'f', 3)
                        .arg(normalized_->analysis_dff_base_sd, 0, 'f', 3));
            } catch (const std::exception& ne) {
                normalized_.reset();
                norm_summary_lbl_->setText(QString("Normalization note: %1").arg(ne.what()));
            }
            appendStatus(QString("Applied Valid Range (crop only, fit & motion parameters preserved): %1 - %2 min (displaying 0.00 - %3 min, %4 samples).")
                             .arg(r_start, 0, 'f', 2)
                             .arg(r_end, 0, 'f', 2)
                             .arg(dur, 0, 'f', 2)
                             .arg(cnt));
            populateMarkerSelectors();
            refreshPlotsForCurrentTab(false);
            emitSessionChanged();
        } else {
            normalized_.reset();
            double bm_scale = (base_manual_unit_combo_->currentText() == "s") ? 60.0 : 1.0;
            double bs_min = base_start_spin_->value() / bm_scale;
            double be_min = base_end_spin_->value() / bm_scale;
            if (be_min <= bs_min || bs_min < 0.0 || be_min > dur + 1e-6) {
                base_start_spin_->setValue(0.0);
                base_end_spin_->setValue(std::min(dur, 1.0) * bm_scale);
            }
            appendStatus(QString("Applied Valid Range (crop only, bleaching fit preserved): %1 - %2 min (displaying 0.00 - %3 min, %4 samples).")
                             .arg(r_start, 0, 'f', 2)
                             .arg(r_end, 0, 'f', 2)
                             .arg(dur, 0, 'f', 2)
                             .arg(cnt));
            populateMarkerSelectors();
            refreshPlotsForCurrentTab(false);
        }
    } else {
        double bm_scale = (base_manual_unit_combo_->currentText() == "s") ? 60.0 : 1.0;
        base_start_spin_->setValue(0.0);
        base_end_spin_->setValue(std::min(dur, 1.0) * bm_scale);

        appendStatus(QString("Applied Valid Range: %1 - %2 min (displaying 0.00 - %3 min, %4 samples).")
                         .arg(r_start, 0, 'f', 2)
                         .arg(r_end, 0, 'f', 2)
                         .arg(dur, 0, 'f', 2)
                         .arg(cnt));
        processed_.reset();
        normalized_.reset();
        event_result_.reset();
        populateMarkerSelectors();
        refreshPlotsForCurrentTab(false);
    }
}

void PageSingleTrace::autoSearchOffsets() {
    if (!recording_ || ch_combo_->count() == 0) return;
    std::string ch = ch_combo_->currentText().toStdString();
    QStringList msgs;
    auto_offset_f0_.clear();
    for (auto& [wl, row] : wl_rows_) {
        std::string col = ch + "-" + wl;
        auto it = recording_->columns.find(col);
        if (it == recording_->columns.end()) continue;
        auto est = auto_estimate_offset_and_f0(recording_->time_min, it->second, recording_->sample_rate_hz);
        row.offset_spin->setValue(est.offset);
        row.baseline_spin->setValue(est.f0);
        auto_offset_f0_[wl] = est;
        msgs << QString("%1 nm: Offset=%2, F0=%3%4")
                    .arg(QString::fromStdString(wl))
                    .arg(est.offset, 0, 'f', 2)
                    .arg(est.f0, 0, 'f', 2)
                    .arg(est.found_sharp_drop ? " (pre-drop)" : "");
    }
    show_offset_f0_guides_ = true;
    if (!msgs.isEmpty()) {
        appendStatus("Auto-searched Offset & F0: " + msgs.join(" | "));
    }
    refreshPlotsForCurrentTab(false);
}

void PageSingleTrace::onChannelChanged() {
    if (updating_ui_ || !recording_) return;
    // Clear previous channel's processed state so the plot immediately refreshes to the newly selected channel!
    full_processed_.reset();
    processed_.reset();
    normalized_.reset();
    event_result_.reset();
    bleaching_applied_ = false;
    motion_applied_ = false;
    show_offset_f0_guides_ = false;
    auto_offset_f0_.clear();

    rebuildChannelControls();
    populateSignalSelector();
    populateMarkerSelectors();
    refreshPlotsForCurrentTab(false);
    appendStatus(QString("Switched to channel %1 (showing raw traces).").arg(ch_combo_->currentText()));
}

void PageSingleTrace::resetToRawData() {
    if (!recording_) return;
    full_processed_.reset();
    processed_.reset();
    normalized_.reset();
    event_result_.reset();
    fit_cache_.clear();
    valid_range_applied_ = false;
    bleaching_applied_ = false;
    motion_applied_ = false;
    show_offset_f0_guides_ = false;
    auto_offset_f0_.clear();

    fit_models_.clear();
    baseline_modes_.clear();
    fit_regions_min_.clear();
    fit_betas_.clear();
    fit_smoothing_s_.clear();

    updating_ui_ = true;
    double t0 = recording_->time_min.empty() ? 0.0 : recording_->time_min.front();
    double t1 = recording_->time_min.empty() ? 0.0 : recording_->time_min.back();
    range_unit_combo_->setCurrentText("min");
    range_start_spin_->setValue(t0);
    range_end_spin_->setValue(t1);
    base_manual_unit_combo_->setCurrentText("min");
    base_start_spin_->setValue(0.0);
    base_end_spin_->setValue(std::min(std::max(0.0, t1 - t0), 1.0));
    rebuildChannelControls();
    populateSignalSelector();
    populateMarkerSelectors();
    updating_ui_ = false;

    norm_summary_lbl_->setText("Run bleaching & motion correction first, then calculate dF/F0 & Z-score.");
    ev_summary_lbl_->setText("Select one or more markers and click Calculate.");
    tabs_->setCurrentIndex(0);
    refreshPlotsForCurrentTab(false);
    appendStatus(QString("Reset channel %1 back to full raw data (%2 - %3 min). Ready for re-analysis.")
                     .arg(ch_combo_->currentText())
                     .arg(t0, 0, 'f', 2)
                     .arg(t1, 0, 'f', 2));
}

void PageSingleTrace::onRangeUnitChanged() {
    if (updating_ui_) return;
    bool to_sec = (range_unit_combo_->currentText() == "s");
    double factor = to_sec ? 60.0 : (1.0 / 60.0);
    range_start_spin_->setValue(range_start_spin_->value() * factor);
    range_end_spin_->setValue(range_end_spin_->value() * factor);
}

void PageSingleTrace::openFitDialog(const QString& wl) {
    if (!recording_) return;
    std::string wls = wl.toStdString();
    std::string ch = ch_combo_->currentText().toStdString();
    std::string col = ch + "-" + wls;
    auto cit = recording_->columns.find(col);
    if (cit == recording_->columns.end()) return;

    auto cfg = readProcessingConfigFromUi();
    if (cfg.fitting_baselines[wls] <= cfg.offsets[wls] + 1e-6) {
        QMessageBox::warning(
            this, "Invalid Offset / F0",
            QString("For %1 nm, F0 (%2) must be greater than Offset (%3) before opening Fit configuration.")
                .arg(wl)
                .arg(cfg.fitting_baselines[wls], 0, 'f', 2)
                .arg(cfg.offsets[wls], 0, 'f', 2));
        return;
    }
    // Always show the full recording in original recording time coordinates so
    // bleaching fit regions remain invariant to subsequent Valid Range cropping.
    const std::vector<double>& t_full = recording_->time_min;
    const std::vector<double>& y_full = cit->second;
    if (t_full.size() < 10) {
        QMessageBox::warning(this, "Recording Too Short", "Recording has fewer than 10 samples.");
        return;
    }

    std::vector<std::pair<double, double>> excl;
    if (cfg.exclude_marker_windows) {
        for (const auto& m : working_markers_) {
            double dur_min = std::max(0.0, m.duration_s) / 60.0;
            excl.emplace_back(m.time_min - cfg.exclude_before_s / 60.0,
                              m.time_min + dur_min + cfg.exclude_after_s / 60.0);
        }
    }

    BleachingFitDialog dlg(
        wl, t_full, y_full, excl,
        cfg.offsets[wls], cfg.fitting_baselines[wls],
        fit_models_[wls], baseline_modes_[wls],
        fit_regions_min_[wls], fit_betas_[wls], fit_smoothing_s_[wls],
        dark_mode_, this);
    if (dlg.exec() == QDialog::Accepted) {
        fit_models_[wls] = dlg.chosenModel();
        baseline_modes_[wls] = dlg.chosenBaseMode();
        fit_regions_min_[wls] = dlg.chosenRegions();
        fit_betas_[wls] = dlg.chosenBeta();
        fit_smoothing_s_[wls] = dlg.chosenSmoothingS();
        if (wl_rows_.count(wls)) {
            wl_rows_[wls].status_lbl->setText(
                QString("%1 | %2 | %3 region(s)")
                    .arg(QString::fromStdString(fit_models_[wls]),
                         QString::fromStdString(baseline_modes_[wls]))
                    .arg(fit_regions_min_[wls].size()));
        }
    }
}

RwdProcessingConfig PageSingleTrace::readProcessingConfigFromUi() const {
    RwdProcessingConfig cfg;
    cfg.source_channel = ch_combo_->currentText().toStdString();
    double scale = (range_unit_combo_->currentText() == "s") ? (1.0 / 60.0) : 1.0;
    cfg.range_start_min = range_start_spin_->value() * scale;
    cfg.range_end_min = range_end_spin_->value() * scale;
    cfg.analysis_wavelength = analysis_wl_combo_->currentData().toString().toStdString();
    cfg.reference_wavelength = ref_wl_combo_->currentData().toString().toStdString();
    cfg.combine_mode = canonical_combine_mode(combine_mode_combo_->currentData().toString().toStdString());
    cfg.bleaching_form = bleach_form_combo_->currentData().toString().toStdString();
    cfg.exclude_marker_windows = excl_markers_chk_->isChecked();
    double excl_to_s = (excl_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
    cfg.exclude_before_s = excl_before_spin_->value() * excl_to_s;
    cfg.exclude_after_s = excl_after_spin_->value() * excl_to_s;

    for (const auto& [wl, row] : wl_rows_) {
        cfg.offsets[wl] = row.offset_spin->value();
        cfg.fitting_baselines[wl] = row.baseline_spin->value();
        cfg.fit_models[wl] = fit_models_.count(wl) ? fit_models_.at(wl) : "double_exponential";
        cfg.baseline_modes[wl] = baseline_modes_.count(wl) ? baseline_modes_.at(wl) : "fit_constant";
        if (fit_regions_min_.count(wl)) cfg.fit_regions_min[wl] = fit_regions_min_.at(wl);
        cfg.fit_betas[wl] = fit_betas_.count(wl) ? fit_betas_.at(wl) : 8.0;
        cfg.fit_smoothing_s[wl] = fit_smoothing_s_.count(wl) ? fit_smoothing_s_.at(wl) : -1.0;
    }
    return cfg;
}

void PageSingleTrace::updateEventBaselineMode() {
    if (!ev_trace_baseline_chk_) return;
    const bool on = ev_trace_baseline_chk_->isChecked();
    if (ev_base_spin_) ev_base_spin_->setEnabled(!on);
    if (ev_base_unit_combo_) ev_base_unit_combo_->setEnabled(!on);
    if (ev_trace_baseline_lbl_) {
        if (on) {
            const RwdNormConfig ncfg = readNormConfigFromUi();
            ev_trace_baseline_lbl_->setText(
                QString("Trace baseline: %1 - %2 min (from 2. Trace); the pre-stimulus seconds above are ignored.")
                    .arg(ncfg.baseline_start_min, 0, 'f', 3)
                    .arg(ncfg.baseline_end_min, 0, 'f', 3));
        } else {
            ev_trace_baseline_lbl_->setText("Per-trial baseline: the pre-stimulus window above.");
        }
    }
    if (event_result_) refreshPlotsForCurrentTab(false);
}

RwdNormConfig PageSingleTrace::readNormConfigFromUi() const {
    RwdNormConfig cfg;
    if (base_mode_combo_->currentData().toString() == "pre_marker" && base_marker_combo_->count() > 0) {
        double mt = base_marker_combo_->currentData().toDouble();
        double pre_to_min = (base_pre_unit_combo_->currentText() == "min") ? 1.0 : (1.0 / 60.0);
        cfg.baseline_end_min = mt;
        cfg.baseline_start_min = mt - base_pre_s_spin_->value() * pre_to_min;
    } else {
        double bm_to_min = (base_manual_unit_combo_->currentText() == "s") ? (1.0 / 60.0) : 1.0;
        cfg.baseline_start_min = base_start_spin_->value() * bm_to_min;
        cfg.baseline_end_min = base_end_spin_->value() * bm_to_min;
    }
    QVariant zv = zero_ref_combo_->currentData();
    if (zv.isValid()) {
        cfg.zero_time_min = zv.toDouble();
    }
    cfg.display_smooth_s = smooth_s_spin_->value();
    cfg.downsample_enabled = ds_enable_chk_->isChecked();
    cfg.downsample_mode = ds_mode_combo_->currentData().toString().toStdString();
    cfg.downsample_value = ds_val_spin_->value();
    return cfg;
}

void PageSingleTrace::applyProcessingConfigToUi(const RwdProcessingConfig& cfg) {
    int ci = ch_combo_->findText(QString::fromStdString(cfg.source_channel));
    if (ci >= 0) ch_combo_->setCurrentIndex(ci);
    rebuildChannelControls();

    range_unit_combo_->setCurrentText("min");
    range_start_spin_->setValue(cfg.range_start_min);
    range_end_spin_->setValue(cfg.range_end_min);

    int bi = bleach_form_combo_->findData(QString::fromStdString(cfg.bleaching_form));
    if (bi >= 0) bleach_form_combo_->setCurrentIndex(bi);
    int ai = analysis_wl_combo_->findData(QString::fromStdString(cfg.analysis_wavelength));
    if (ai >= 0) analysis_wl_combo_->setCurrentIndex(ai);
    int ri = ref_wl_combo_->findData(QString::fromStdString(cfg.reference_wavelength));
    if (ri >= 0) ref_wl_combo_->setCurrentIndex(ri);
    int cmi = combine_mode_combo_->findData(QString::fromStdString(canonical_combine_mode(cfg.combine_mode)));
    if (cmi >= 0) combine_mode_combo_->setCurrentIndex(cmi);

    excl_markers_chk_->setChecked(cfg.exclude_marker_windows);
    excl_unit_combo_->setCurrentText("s");
    excl_before_spin_->setValue(cfg.exclude_before_s);
    excl_after_spin_->setValue(cfg.exclude_after_s);

    for (auto& [wl, row] : wl_rows_) {
        if (cfg.offsets.count(wl)) row.offset_spin->setValue(cfg.offsets.at(wl));
        if (cfg.fitting_baselines.count(wl)) row.baseline_spin->setValue(cfg.fitting_baselines.at(wl));
        if (cfg.fit_models.count(wl)) fit_models_[wl] = cfg.fit_models.at(wl);
        if (cfg.baseline_modes.count(wl)) baseline_modes_[wl] = cfg.baseline_modes.at(wl);
        if (cfg.fit_regions_min.count(wl)) fit_regions_min_[wl] = cfg.fit_regions_min.at(wl);
        if (cfg.fit_betas.count(wl)) fit_betas_[wl] = cfg.fit_betas.at(wl);
        if (cfg.fit_smoothing_s.count(wl)) fit_smoothing_s_[wl] = cfg.fit_smoothing_s.at(wl);
        row.status_lbl->setText(
            QString("%1 | %2 | %3 region(s)")
                .arg(QString::fromStdString(fit_models_[wl]),
                     QString::fromStdString(baseline_modes_[wl]))
                .arg(fit_regions_min_[wl].size()));
    }
}

void PageSingleTrace::applyNormConfigToUi(const RwdNormConfig& cfg) {
    base_mode_combo_->setCurrentIndex(0);
    base_manual_unit_combo_->setCurrentText("min");
    base_start_spin_->setValue(cfg.baseline_start_min);
    base_end_spin_->setValue(cfg.baseline_end_min);
    smooth_s_spin_->setValue(cfg.display_smooth_s);
    ds_enable_chk_->setChecked(cfg.downsample_enabled);
    int di = ds_mode_combo_->findData(QString::fromStdString(cfg.downsample_mode));
    if (di >= 0) ds_mode_combo_->setCurrentIndex(di);
    ds_val_spin_->setValue(cfg.downsample_value);
}

void PageSingleTrace::setFitBusy(bool busy) {
    if (apply_bleach_btn_) apply_bleach_btn_->setEnabled(!busy);
    apply_btn_->setEnabled(!busy);
    cancel_btn_->setEnabled(busy);
    fit_progress_->setVisible(busy);
}

void PageSingleTrace::appendStatus(const QString& msg) {
    status_log_->appendPlainText(msg);
}

void PageSingleTrace::applyCorrection() {
    if (!recording_) {
        QMessageBox::information(this, "No Recording", "Load a recording in Step 1 (Data Input) first.");
        return;
    }
    for (const auto& [wl, row] : wl_rows_) {
        double off = row.offset_spin->value();
        double f0 = row.baseline_spin->value();
        if (f0 <= off + 1e-6) {
            QMessageBox::warning(
                this, "Invalid Offset / F0",
                QString("For %1 nm, F0 (%2) must be greater than Offset (%3).")
                    .arg(QString::fromStdString(wl))
                    .arg(f0, 0, 'f', 2)
                    .arg(off, 0, 'f', 2));
            return;
        }
    }
    auto cfg = readProcessingConfigFromUi();
    if (cfg.range_end_min <= cfg.range_start_min) {
        QMessageBox::warning(this, "Invalid Range", "Valid Range End must be greater than Start.");
        return;
    }

    double rec_t0 = recording_->time_min.empty() ? 0.0 : recording_->time_min.front();
    double rec_t1 = recording_->time_min.empty() ? 0.0 : recording_->time_min.back();
    const double crop_start = valid_range_applied_ ? applied_range_start_min_ : cfg.range_start_min;
    const double crop_end = valid_range_applied_ ? applied_range_end_min_ : cfg.range_end_min;
    const bool do_crop = valid_range_applied_ || (crop_start > rec_t0 + 1e-4 || crop_end < rec_t1 - 1e-4);

    // Run bleaching fit (or reuse cached fit) on the full recording, then apply motion
    // correction (fitted on valid range if cropped) across the full recording, and crop for display.
    RwdProcessingConfig full_cfg = cfg;
    full_cfg.range_start_min = rec_t0;
    full_cfg.range_end_min = rec_t1;
    full_cfg.reference_wavelength = "None";

    cancel_flag_.store(false);
    const uint64_t gen = ++async_gen_;
    setFitBusy(true);
    appendStatus(QString("Running bleaching fit & %1 correction...").arg(QString::fromStdString(cfg.combine_mode)));

    RwdRecording rec_copy = *recording_;
    auto markers_copy = working_markers_;

    auto* watcher = new QFutureWatcher<AsyncProcessedOutcome>(this);
    connect(watcher, &QFutureWatcher<AsyncProcessedOutcome>::finished, this, [this, watcher, gen, do_crop, crop_start, crop_end]() {
        if (gen != async_gen_) {
            watcher->deleteLater();
            return;
        }
        setFitBusy(false);
        try {
            auto outcome = watcher->result();
            if (!outcome.error.empty() || !outcome.data.has_value()) {
                throw std::runtime_error(outcome.error.empty() ? "Correction failed." : outcome.error);
            }
            full_processed_ = std::move(*outcome.data);
            if (do_crop) {
                valid_range_applied_ = true;
                applied_range_start_min_ = crop_start;
                applied_range_end_min_ = crop_end;
                processed_ = crop_processed_data(*full_processed_, crop_start, crop_end);
            } else {
                processed_ = *full_processed_;
            }
            normalized_.reset();
            event_result_.reset();
            bleaching_applied_ = true;
            motion_applied_ = true;
            show_offset_f0_guides_ = false;

            appendStatus(QString("Done! %1 | %2")
                             .arg(QString::fromStdString(processed_->analysis_label),
                                  QString::fromStdString(processed_->cache_split_summary)));
            if (processed_->regression_fit.active) {
                appendStatus(QString("Regression fit: slope=%1, intercept=%2 (n=%3)")
                                 .arg(processed_->regression_fit.slope, 0, 'f', 4)
                                 .arg(processed_->regression_fit.intercept, 0, 'f', 4)
                                 .arg(processed_->regression_fit.n_samples));
            }
            for (const auto& w : processed_->warnings) {
                appendStatus("Warning: " + QString::fromStdString(w));
            }

            updateExportFolderName();
            if (!pending_export_folder_name_.empty()) {
                export_name_edit_->setText(QString::fromStdString(pending_export_folder_name_));
                pending_export_folder_name_.clear();
            }
            populateSignalSelector();
            populateMarkerSelectors();

            // Auto-calculate dF/F0 & Z-score in re-zeroed valid-range coordinates [0 .. dur_min]!
            try {
                auto ncfg = readNormConfigFromUi();
                double dur_min = processed_->relative_time_min.empty() ? 0.0 : processed_->relative_time_min.back();
                if (ncfg.baseline_end_min <= ncfg.baseline_start_min ||
                    ncfg.baseline_start_min < 0.0 || ncfg.baseline_end_min > dur_min + 1e-6) {
                    ncfg.baseline_start_min = 0.0;
                    ncfg.baseline_end_min = std::min(dur_min, 1.0);
                    double bm_scale = (base_manual_unit_combo_->currentText() == "s") ? 60.0 : 1.0;
                    base_start_spin_->setValue(ncfg.baseline_start_min * bm_scale);
                    base_end_spin_->setValue(ncfg.baseline_end_min * bm_scale);
                }
                normalized_ = calculate_rwd_normalization(*processed_, ncfg);
                norm_summary_lbl_->setText(
                    QString("Baseline F0=%1, dF/F0 SD=%2%")
                        .arg(normalized_->analysis_f0_mean, 0, 'f', 3)
                        .arg(normalized_->analysis_dff_base_sd, 0, 'f', 3));
            } catch (const std::exception& ne) {
                norm_summary_lbl_->setText(QString("Normalization note: %1").arg(ne.what()));
            }

            // If restoring a saved analysis that included Event Analysis, restore Event selections & compute automatically!
            if (pending_auto_events_) {
                pending_auto_events_ = false;
                if (!pending_event_signals_.empty()) {
                    for (int i = 0; i < ev_signal_list_->count(); ++i) {
                        auto* it = ev_signal_list_->item(i);
                        std::string k = it->data(Qt::UserRole).toString().toStdString();
                        bool want = std::find(pending_event_signals_.begin(), pending_event_signals_.end(), k) != pending_event_signals_.end();
                        it->setSelected(want);
                    }
                }
                if (!pending_event_markers_.empty()) {
                    for (int i = 0; i < ev_marker_list_->count(); ++i) {
                        auto* it = ev_marker_list_->item(i);
                        int midx = it->data(Qt::UserRole).toInt();
                        bool want = (midx >= 0 && midx < static_cast<int>(working_markers_.size()) &&
                                     std::find(pending_event_markers_.begin(), pending_event_markers_.end(),
                                               working_markers_[static_cast<size_t>(midx)].name) != pending_event_markers_.end());
                        it->setSelected(want);
                    }
                }
                pending_event_signals_.clear();
                pending_event_markers_.clear();

                // Compute events quietly without triggering redundant modal errors or double persist
                bool saved_suppress = suppress_next_persist_;
                suppress_next_persist_ = true;
                if (!ev_marker_list_->selectedItems().isEmpty()) {
                    try {
                        RwdEventConfig ecfg;
                        for (auto* item : ev_signal_list_->selectedItems()) {
                            ecfg.signal_keys.push_back(item->data(Qt::UserRole).toString().toStdString());
                        }
                        if (ecfg.signal_keys.empty()) ecfg.signal_keys.push_back("MotionCorrected");
                        for (auto* item : ev_marker_list_->selectedItems()) {
                            int idx = item->data(Qt::UserRole).toInt();
                            if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) {
                                ecfg.selected_markers.push_back(working_markers_[static_cast<size_t>(idx)]);
                            }
                        }
                        double win_to_s = (ev_win_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
                        double base_to_s = (ev_base_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
                        ecfg.pre_seconds = ev_pre_spin_->value() * win_to_s;
                        ecfg.post_seconds = ev_post_spin_->value() * win_to_s;
                        ecfg.baseline_seconds = ev_base_spin_->value() * base_to_s;
                        ecfg.pool_baseline_sd = ev_pooled_chk_->isChecked();
                        ecfg.average_z_mode = ev_zmode_combo_->currentData().toString().toStdString();
                        ecfg.smooth_s = ev_smooth_s_spin_->value();
                        ecfg.downsample_enabled = ev_ds_enable_chk_->isChecked();
                        ecfg.downsample_mode = ev_ds_mode_combo_->currentData().toString().toStdString();
                        ecfg.downsample_value = ev_ds_val_spin_->value();
                        event_result_ = calculate_rwd_events(*processed_, ecfg);
                        size_t n_trials = event_result_->signal_order.empty() ? 0 : event_result_->by_signal.at(event_result_->signal_order.front()).trials.size();
                        ev_summary_lbl_->setText(
                            QString("Restored %1 trial(s) across %2 signal(s) [-%3 s, +%4 s] (%5 pts).")
                                .arg(n_trials)
                                .arg(event_result_->signal_order.size())
                                .arg(ecfg.pre_seconds, 0, 'f', 1)
                                .arg(ecfg.post_seconds, 0, 'f', 1)
                                .arg(event_result_->relative_time_s.size()));
                        appendStatus("Auto-restored Event Analysis results in Tab 3 (Events).");
                    } catch (const std::exception& ee) {
                        appendStatus(QString("Event auto-restore note: %1").arg(ee.what()));
                    }
                }
                suppress_next_persist_ = saved_suppress;
            }

            refreshPlotsForCurrentTab(false);
            if (suppress_next_persist_) {
                suppress_next_persist_ = false;
            } else {
                emitSessionChanged();
            }
        } catch (const std::exception& e) {
            appendStatus(QString("ERROR: %1").arg(e.what()));
            QMessageBox::critical(this, "Correction Failed", e.what());
        }
        watcher->deleteLater();
    });

    watcher->setFuture(QtConcurrent::run([this, rec_copy, full_cfg, cfg, markers_copy, do_crop, crop_start, crop_end]() -> AsyncProcessedOutcome {
        AsyncProcessedOutcome out;
        try {
            auto full_res = process_rwd_data(rec_copy, full_cfg, markers_copy, &fit_cache_, &cancel_flag_);
            recompute_motion_correction_in_place(
                full_res,
                do_crop ? crop_start : kNaN,
                do_crop ? crop_end : kNaN,
                cfg.analysis_wavelength,
                cfg.reference_wavelength,
                cfg.combine_mode,
                &cancel_flag_);
            out.data = std::move(full_res);
        } catch (const std::exception& e) {
            out.error = e.what();
        } catch (...) {
            out.error = "Unknown error during bleaching & motion correction.";
        }
        return out;
    }));
}

void PageSingleTrace::cancelFit() {
    cancel_flag_.store(true);
    appendStatus("Cancellation requested...");
}

void PageSingleTrace::onHeatmapStyleChanged() {
    if (updating_ui_) return;
    if (event_result_) {
        refreshPlotsForCurrentTab(true);
    }
}

void PageSingleTrace::calculateNormalization() {
    if (!processed_) {
        QMessageBox::information(this, "Apply Correction First", "Run 'Apply Correction' in Tab 1 first.");
        return;
    }
    try {
        auto ncfg = readNormConfigFromUi();
        normalized_ = calculate_rwd_normalization(*processed_, ncfg);
        norm_summary_lbl_->setText(
            QString("Baseline F0=%1 | Mean dF/F0=%2% | Baseline SD=%3%")
                .arg(normalized_->analysis_f0_mean, 0, 'f', 3)
                .arg(normalized_->analysis_dff_base_mean, 0, 'f', 3)
                .arg(normalized_->analysis_dff_base_sd, 0, 'f', 3));
        refreshPlotsForCurrentTab(false);
    } catch (const std::exception& e) {
        QMessageBox::warning(this, "Normalization Error", e.what());
    }
}

void PageSingleTrace::updateTracePlots() {
    if (updating_ui_) return;
    refreshPlotsForCurrentTab(true);
}

void PageSingleTrace::onEventFilterChanged() {
    ev_marker_list_->clear();
    QString filt = ev_filter_combo_->currentText();
    double z0 = processed_ ? processed_->zero_time_min : 0.0;
    for (size_t i = 0; i < working_markers_.size(); ++i) {
        const auto& m = working_markers_[i];
        QString mn = QString::fromStdString(m.name);
        if (filt != "All Markers" && mn != filt) continue;
        QString lbl = QString("#%1 %2 | %3 min%4")
                          .arg(i + 1)
                          .arg(mn)
                          .arg(m.time_min - z0, 0, 'f', 2)
                          .arg(m.duration_s > 0.0 ? QString(" (dur %1 s)").arg(m.duration_s, 0, 'f', 1) : "");
        auto* item = new QListWidgetItem(lbl, ev_marker_list_);
        item->setData(Qt::UserRole, static_cast<int>(i));
        item->setSelected(true);
    }
}

void PageSingleTrace::calculateEvents() {
    if (!processed_) {
        QMessageBox::information(this, "Apply Correction First", "Run 'Apply Correction' in Tab 1 first.");
        return;
    }
    RwdEventConfig ecfg;
    for (auto* item : ev_signal_list_->selectedItems()) {
        ecfg.signal_keys.push_back(item->data(Qt::UserRole).toString().toStdString());
    }
    if (ecfg.signal_keys.empty()) ecfg.signal_keys.push_back("MotionCorrected");

    for (auto* item : ev_marker_list_->selectedItems()) {
        int idx = item->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) {
            ecfg.selected_markers.push_back(working_markers_[idx]);
        }
    }
    if (ecfg.selected_markers.empty()) {
        QMessageBox::warning(this, "No Markers Selected", "Select at least one marker in the list.");
        return;
    }
    double win_to_s = (ev_win_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
    double base_to_s = (ev_base_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
    ecfg.pre_seconds = ev_pre_spin_->value() * win_to_s;
    ecfg.post_seconds = ev_post_spin_->value() * win_to_s;
    ecfg.baseline_seconds = ev_base_spin_->value() * base_to_s;
    ecfg.use_trace_baseline = ev_trace_baseline_chk_->isChecked();
    if (ecfg.use_trace_baseline) {
        const RwdNormConfig nb = readNormConfigFromUi();
        ecfg.trace_baseline_start_min = nb.baseline_start_min;
        ecfg.trace_baseline_end_min = nb.baseline_end_min;
    }
    ecfg.pool_baseline_sd = ev_pooled_chk_->isChecked();
    ecfg.average_z_mode = ev_zmode_combo_->currentData().toString().toStdString();
    ecfg.smooth_s = ev_smooth_s_spin_->value();
    ecfg.downsample_enabled = ev_ds_enable_chk_->isChecked();
    ecfg.downsample_mode = ev_ds_mode_combo_->currentData().toString().toStdString();
    ecfg.downsample_value = ev_ds_val_spin_->value();

    try {
        event_result_ = calculate_rwd_events(*processed_, ecfg);
        size_t n_trials = 0;
        if (!event_result_->signal_order.empty()) {
            n_trials = event_result_->by_signal.at(event_result_->signal_order.front()).trials.size();
        }
        QString post_note;
        if (ecfg.smooth_s > 0.0) post_note += QString(" | Smooth %1 s").arg(ecfg.smooth_s, 0, 'f', 2);
        if (ecfg.downsample_enabled) {
            post_note += QString(" | DS %1 %2")
                             .arg(ecfg.downsample_value, 0, 'f', 2)
                             .arg(ecfg.downsample_mode == "seconds" ? "s" : "pts");
        }
        ev_summary_lbl_->setText(
            QString("Aligned %1 trial(s) across %2 signal(s) [-%3 s, +%4 s] (%5 pts%6).")
                .arg(n_trials)
                .arg(event_result_->signal_order.size())
                .arg(ecfg.pre_seconds, 0, 'f', 1)
                .arg(ecfg.post_seconds, 0, 'f', 1)
                .arg(event_result_->relative_time_s.size())
                .arg(post_note));
        refreshPlotsForCurrentTab(false);
        emitSessionChanged();
    } catch (const std::exception& e) {
        QMessageBox::warning(this, "Event Calculation Error", e.what());
    }
}

void PageSingleTrace::exportSelected() {
    if (!recording_ || !processed_) {
        QMessageBox::information(this, "Not Ready", "Run 'Apply Correction' before exporting.");
        return;
    }
    RwdExportOptions opts;
    opts.output_folder_name = export_name_edit_->text().trimmed().toStdString();
    opts.export_corrected_csv = exp_corr_csv_->isChecked();
    opts.export_corrected_png = exp_corr_png_->isChecked();
    opts.export_dff_csv = exp_dff_csv_->isChecked();
    opts.export_dff_png = exp_dff_png_->isChecked();
    opts.export_dff_svg = exp_dff_svg_->isChecked();
    opts.export_zscore_csv = exp_z_csv_->isChecked();
    opts.export_zscore_png = exp_z_png_->isChecked();
    opts.export_zscore_svg = exp_z_svg_->isChecked();
    opts.export_event_dff_csv = exp_ev_dff_csv_->isChecked();
    opts.export_event_zscore_csv = exp_ev_zscore_csv_->isChecked();
    opts.export_event_avg_csv = exp_ev_avg_csv_->isChecked();
    opts.export_event_overview_png = exp_ev_over_png_->isChecked();
    opts.export_event_overview_svg = exp_ev_over_svg_->isChecked();
    opts.export_event_trials_png = exp_ev_trials_png_->isChecked();
    opts.export_event_heatmap_png = exp_ev_heat_png_->isChecked();
    opts.heatmap_colormap = ev_cmap_combo_->currentData().toString().toStdString();
    opts.heatmap_auto_scale = ev_cscale_auto_chk_->isChecked();
    opts.heatmap_vmin = ev_cmin_spin_->value();
    opts.heatmap_vmax = ev_cmax_spin_->value();
    opts.export_annotation = exp_annot_combo_->currentData().toString().toStdString();
    opts.raw_working_markers = raw_working_markers_;

    saveExportPrefs();

    try {
        std::vector<std::string> written;
        auto out_dir = export_rwd_tables_and_json(
            *recording_, *processed_,
            normalized_ ? &(*normalized_) : nullptr,
            event_result_ ? &(*event_result_) : nullptr,
            working_markers_, opts, &written);
        export_rwd_figures(
            out_dir, *processed_,
            normalized_ ? &(*normalized_) : nullptr,
            event_result_ ? &(*event_result_) : nullptr,
            working_markers_, opts, &written);

        last_export_dir_ = out_dir;
        open_exp_btn_->setEnabled(true);
        export_log_->clear();
        export_log_->appendPlainText(QString("Exported %1 file(s) to:\n%2\n")
                                         .arg(written.size())
                                         .arg(QString::fromStdString(out_dir.string())));
        for (const auto& f : written) {
            export_log_->appendPlainText("  • " + QString::fromStdString(f));
        }
        refreshSavedAnalysesButton();
        emitSessionChanged();

        QString file_preview;
        for (size_t i = 0; i < written.size() && i < 12; ++i) {
            file_preview += QString("  - %1\n").arg(QString::fromStdString(written[i]));
        }
        if (written.size() > 12) {
            file_preview += QString("  ... and %1 more file(s)\n").arg(written.size() - 12);
        }
        QMessageBox::information(
            this,
            "Export Successful",
            QString("Successfully exported %1 file(s) to:\n%2\n\nFiles:\n%3")
                .arg(written.size())
                .arg(QString::fromStdString(out_dir.string()))
                .arg(file_preview));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Export Failed", e.what());
    }
}

void PageSingleTrace::openLastExportFolder() {
    if (!last_export_dir_.empty()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(last_export_dir_.string())));
    }
}

std::vector<PlotPanelSpec> PageSingleTrace::buildFitTracePanels() {
    std::vector<PlotPanelSpec> panels;
    if (!recording_) return panels;

    // Build marker vlines (shifted by valid range start or explicit zero_time_min)
    double zshift = 0.0;
    if (normalized_ && normalized_->config.zero_time_min.has_value()) zshift = *normalized_->config.zero_time_min;
    else if (processed_) zshift = processed_->zero_time_min;
    else if (valid_range_applied_) zshift = applied_range_start_min_;

    auto add_offset_f0_hlines = [&](PlotPanelSpec& p, const std::string& wl) {
        if (!show_offset_f0_guides_) return;
        auto it = auto_offset_f0_.find(wl);
        if (it == auto_offset_f0_.end()) return;
        PlotHLine h_off;
        h_off.y = it->second.offset;
        h_off.color = QColor(239, 68, 68, 220);
        h_off.pen_style = Qt::DashLine;
        h_off.line_width = 1.6;
        h_off.label = QString("Offset = %1").arg(it->second.offset, 0, 'f', 2);
        p.hlines.push_back(h_off);

        PlotHLine h_f0;
        h_f0.y = it->second.f0;
        h_f0.color = QColor(14, 165, 233, 225);
        h_f0.pen_style = Qt::DashLine;
        h_f0.line_width = 1.6;
        h_f0.label = QString("F0 = %1").arg(it->second.f0, 0, 'f', 2);
        p.hlines.push_back(h_f0);
    };

    std::vector<PlotVLine> mk_lines;
    for (const auto& m : working_markers_) {
        PlotVLine vl;
        vl.x = m.time_min - zshift;
        if (m.duration_s > 0.0) vl.x_end = vl.x + m.duration_s / 60.0;
        vl.label = QString::fromStdString(m.name);
        vl.color = QColor(239, 68, 68, 150);
        mk_lines.push_back(vl);
    }

    if (!processed_) {
        // Preview raw selected channel (cropped & re-zeroed if Valid Range was applied!)
        std::string ch = ch_combo_->currentText().toStdString();
        auto it = recording_->channel_wavelengths.find(ch);
        if (it == recording_->channel_wavelengths.end()) return panels;
        for (const auto& wl : it->second) {
            std::string col = ch + "-" + wl;
            auto cit = recording_->columns.find(col);
            if (cit == recording_->columns.end()) continue;
            PlotPanelSpec p;
            p.title = valid_range_applied_
                ? QString("%1 Valid Range Preview [0 - %2 min] (Raw)")
                      .arg(QString::fromStdString(col))
                      .arg(applied_range_end_min_ - applied_range_start_min_, 0, 'f', 2)
                : QString("%1 Raw Preview (Click 'Apply Valid Range' or 'Apply Correction')")
                      .arg(QString::fromStdString(col));
            p.x_label = "Time (min)";
            p.y_label = "Fluorescence";
            p.vlines = mk_lines;
            add_offset_f0_hlines(p, wl);

            PlotSeries s;
            s.label = QString::fromStdString(col);
            if (valid_range_applied_) {
                double t0_crop = kNaN;
                for (size_t i = 0; i < recording_->time_min.size(); ++i) {
                    double tm = recording_->time_min[i];
                    if (tm >= applied_range_start_min_ && tm <= applied_range_end_min_) {
                        if (!std::isfinite(t0_crop)) t0_crop = tm;
                        s.x.push_back(tm - t0_crop);
                        s.y.push_back(cit->second[i]);
                    }
                }
            } else {
                s.x = recording_->time_min;
                s.y = cit->second;
            }
            s.color = wavelength_color(wl);
            p.series.push_back(std::move(s));
            panels.push_back(std::move(p));
        }
        return panels;
    }

    const auto& t = normalized_ ? normalized_->relative_time_min : processed_->relative_time_min;
    QString x_lbl = "Time (min)";
    QString tview = trace_view_combo_->currentData().toString();
    bool show_fit = show_fitted_chk_->isChecked();
    auto ncfg = readNormConfigFromUi();
    auto stride = compute_display_stride_indices(t.size(), processed_->sample_rate_hz, ncfg);

    auto pick = [&](const std::vector<double>& v, bool do_smooth) {
        std::vector<double> src = do_smooth ? apply_display_smoothing(v, processed_->sample_rate_hz, ncfg.display_smooth_s) : v;
        if (stride.size() == src.size()) return src;
        std::vector<double> out;
        out.reserve(stride.size());
        for (size_t idx : stride) out.push_back(src[idx]);
        return out;
    };
    auto t_ds = pick(t, false);

    // Wavelength panels (show corrected 470 & 410 traces!)
    // When only Step 1 (Bleaching Correction) has been applied, show corrected 470/410 cleanly on the right.
    for (const auto& wl : processed_->wavelengths) {
        PlotPanelSpec p;
        p.title = motion_applied_
            ? QString("%1-%2 nm").arg(QString::fromStdString(processed_->applied_config.source_channel),
                                      QString::fromStdString(wl))
            : QString("%1-%2 nm (Bleaching Corrected)").arg(QString::fromStdString(processed_->applied_config.source_channel),
                                                            QString::fromStdString(wl));
        p.x_label = x_lbl;
        p.y_label = "Fluorescence";
        p.vlines = mk_lines;
        if (tview != "corrected") add_offset_f0_hlines(p, wl);

        if (motion_applied_) {
            if (tview != "corrected" && processed_->raw_traces.count(wl)) {
                PlotSeries s;
                s.label = QString("%1 Raw").arg(QString::fromStdString(wl));
                s.x = t_ds;
                s.y = pick(processed_->raw_traces.at(wl), false);
                s.color = wavelength_color(wl).lighter(135);
                s.line_width = 1.1;
                p.series.push_back(std::move(s));
            }
            if (show_fit && tview != "corrected" && processed_->fitted_curves.count(wl)) {
                PlotSeries s;
                s.label = QString("%1 Fit").arg(QString::fromStdString(wl));
                s.x = t_ds;
                s.y = pick(processed_->fitted_curves.at(wl), false);
                s.color = QColor(245, 158, 11);
                s.line_width = 1.8;
                s.pen_style = Qt::DashLine;
                p.series.push_back(std::move(s));
            }
        }
        if (tview != "raw" && processed_->corrected_traces.count(wl)) {
            PlotSeries s;
            s.label = QString("%1 Corrected").arg(QString::fromStdString(wl));
            s.x = t_ds;
            s.y = pick(processed_->corrected_traces.at(wl), true);
            s.color = wavelength_color(wl);
            s.line_width = 1.6;
            p.series.push_back(std::move(s));
        }
        panels.push_back(std::move(p));
    }

    // Only show MotionCorrected / dF/F0 / Z-score panels after Step 3 (Apply Motion Correction)!
    if (!motion_applied_) {
        return panels;
    }

    // Combined / dF/F0 / Z-score panels
    if (normalized_) {
        PlotPanelSpec pd;
        pd.title = QString("dF/F0 (%) — %1").arg(QString::fromStdString(processed_->analysis_label));
        pd.x_label = x_lbl;
        pd.y_label = "dF/F0 (%)";
        pd.vlines = mk_lines;
        PlotSeries sd;
        sd.label = "dF/F0 (%)";
        sd.x = t_ds;
        sd.y = pick(normalized_->dff_percent, true);
        sd.color = QColor(14, 165, 233);
        sd.line_width = 1.6;
        pd.series.push_back(std::move(sd));
        panels.push_back(std::move(pd));

        PlotPanelSpec pz;
        pz.title = QString("Z-score — %1").arg(QString::fromStdString(processed_->analysis_label));
        pz.x_label = x_lbl;
        pz.y_label = "Z-score";
        pz.vlines = mk_lines;
        PlotSeries sz;
        sz.label = "Z-score";
        sz.x = t_ds;
        sz.y = pick(normalized_->zscore, true);
        sz.color = QColor(245, 158, 11);
        sz.line_width = 1.6;
        pz.series.push_back(std::move(sz));
        panels.push_back(std::move(pz));
    } else {
        PlotPanelSpec pa;
        pa.title = QString::fromStdString(processed_->analysis_label);
        pa.x_label = x_lbl;
        pa.y_label = "Fluorescence";
        pa.vlines = mk_lines;
        PlotSeries sa;
        sa.label = "MotionCorrected";
        sa.x = t_ds;
        sa.y = pick(processed_->analysis_trace, true);
        sa.color = QColor(14, 165, 233);
        sa.line_width = 1.7;
        pa.series.push_back(std::move(sa));
        panels.push_back(std::move(pa));
    }
    return panels;
}

std::vector<PlotPanelSpec> PageSingleTrace::buildEventPanels() {
    std::vector<PlotPanelSpec> panels;
    if (!event_result_ || event_result_->signal_order.empty()) return panels;

    const auto& t = event_result_->relative_time_s;
    for (const auto& skey : event_result_->signal_order) {
        const auto& sig = event_result_->by_signal.at(skey);
        if (sig.trials.empty()) continue;

        PlotVLine zero_l;
        zero_l.x = 0.0;
        zero_l.color = QColor(239, 68, 68, 180);
        zero_l.label = "Event";

        // dF/F0 mean ± SEM
        PlotPanelSpec pd;
        pd.title = QString("%1 — Event dF/F0 (n=%2)").arg(QString::fromStdString(sig.signal_label)).arg(sig.trials.size());
        pd.x_label = "Time from Event (s)";
        pd.y_label = "dF/F0 (%)";
        pd.vlines.push_back(zero_l);
        PlotSeries sd;
        sd.label = "Mean ± SEM";
        sd.x = t;
        sd.y = sig.dff_mean;
        sd.sem = sig.dff_sem;
        sd.color = QColor(14, 165, 233);
        sd.line_width = 2.0;
        pd.series.push_back(std::move(sd));
        panels.push_back(std::move(pd));

        // Z-score mean ± SEM
        PlotPanelSpec pz;
        pz.title = QString("%1 — Event Z-score").arg(QString::fromStdString(sig.signal_label));
        pz.x_label = "Time from Event (s)";
        pz.y_label = "Z-score";
        pz.vlines.push_back(zero_l);
        PlotSeries sz;
        sz.label = (event_result_->config.average_z_mode == "z_of_mean_dff") ? "Z of Mean dF/F0" : "Mean Z ± SEM";
        sz.x = t;
        sz.y = (event_result_->config.average_z_mode == "z_of_mean_dff") ? sig.zscore_of_average : sig.zscore_mean;
        if (event_result_->config.average_z_mode != "z_of_mean_dff") sz.sem = sig.zscore_sem;
        sz.color = QColor(245, 158, 11);
        sz.line_width = 2.0;
        pz.series.push_back(std::move(sz));
        panels.push_back(std::move(pz));

        // Trial Heatmap with user-selected LUT & Color Scale
        PlotPanelSpec ph;
        ph.title = QString("%1 — Z-score Trial Heatmap").arg(QString::fromStdString(sig.signal_label));
        ph.x_label = "Time from Event (s)";
        ph.y_label = "Trial";
        ph.min_height_px = std::max(185, static_cast<int>(sig.trials.size()) * 16 + 70);
        ph.heatmap.enabled = true;
        ph.heatmap.x_axis = t;
        ph.heatmap.colormap = ev_cmap_combo_->currentData().toString();
        ph.heatmap.colorbar_label = "Z";
        double abs_max = 3.0;
        for (const auto& tr : sig.trials) {
            ph.heatmap.row_labels.push_back(QString("#%1 %2").arg(tr.trial_index).arg(QString::fromStdString(tr.marker_name)));
            ph.heatmap.matrix.push_back(tr.zscore);
            for (double v : tr.zscore) {
                if (std::isfinite(v)) abs_max = std::max(abs_max, std::min(15.0, std::abs(v)));
            }
        }
        if (!ev_cscale_auto_chk_->isChecked() && ev_cmax_spin_->value() > ev_cmin_spin_->value()) {
            ph.heatmap.vmin = ev_cmin_spin_->value();
            ph.heatmap.vmax = ev_cmax_spin_->value();
        } else {
            ph.heatmap.vmin = -abs_max;
            ph.heatmap.vmax = abs_max;
            updating_ui_ = true;
            ev_cmin_spin_->setValue(-abs_max);
            ev_cmax_spin_->setValue(abs_max);
            updating_ui_ = false;
        }
        ph.vlines.push_back(zero_l);
        panels.push_back(std::move(ph));
    }
    return panels;
}

std::vector<PlotPanelSpec> PageSingleTrace::buildExportPreviewPanels(const QString& full_unit, const QString& event_unit) {
    std::vector<PlotPanelSpec> panels;
    if (!recording_) return panels;

    // 1. Full Trace preview (x_group = 0)
    if (processed_) {
        double zshift = (normalized_ && normalized_->config.zero_time_min.has_value())
            ? *normalized_->config.zero_time_min
            : processed_->zero_time_min;
        std::vector<PlotVLine> mk_lines;
        for (const auto& m : working_markers_) {
            PlotVLine vl;
            vl.x = m.time_min - zshift;
            if (m.duration_s > 0.0) vl.x_end = vl.x + m.duration_s / 60.0;
            vl.label = QString::fromStdString(m.name);
            vl.color = QColor(239, 68, 68, 150);
            mk_lines.push_back(vl);
        }

        const auto& t = normalized_ ? normalized_->relative_time_min : processed_->relative_time_min;
        auto ncfg = readNormConfigFromUi();
        auto stride = compute_display_stride_indices(t.size(), processed_->sample_rate_hz, ncfg);
        auto pick = [&](const std::vector<double>& v, bool do_smooth) {
            std::vector<double> src = do_smooth ? apply_display_smoothing(v, processed_->sample_rate_hz, ncfg.display_smooth_s) : v;
            if (stride.size() == src.size()) return src;
            std::vector<double> out;
            out.reserve(stride.size());
            for (size_t idx : stride) out.push_back(src[idx]);
            return out;
        };
        auto t_ds = pick(t, false);
        QString full_xlbl = QString("Time (%1)").arg(full_unit);

        if (normalized_) {
            PlotPanelSpec pd;
            pd.title = QString("Full Trace — dF/F0 (%) — %1").arg(QString::fromStdString(processed_->analysis_label));
            pd.x_label = full_xlbl;
            pd.y_label = "dF/F0 (%)";
            pd.vlines = mk_lines;
            pd.x_group = 0;
            pd.x_unit_override = full_unit;
            PlotSeries sd;
            sd.label = "dF/F0 (%)";
            sd.x = t_ds;
            sd.y = pick(normalized_->dff_percent, true);
            sd.color = QColor(14, 165, 233);
            sd.line_width = 1.6;
            pd.series.push_back(std::move(sd));
            rescale_panel_x_unit(pd, "min", full_unit);
            panels.push_back(std::move(pd));

            PlotPanelSpec pz;
            pz.title = QString("Full Trace — Z-score — %1").arg(QString::fromStdString(processed_->analysis_label));
            pz.x_label = full_xlbl;
            pz.y_label = "Z-score";
            pz.vlines = mk_lines;
            pz.x_group = 0;
            pz.x_unit_override = full_unit;
            PlotSeries sz;
            sz.label = "Z-score";
            sz.x = t_ds;
            sz.y = pick(normalized_->zscore, true);
            sz.color = QColor(245, 158, 11);
            sz.line_width = 1.6;
            pz.series.push_back(std::move(sz));
            rescale_panel_x_unit(pz, "min", full_unit);
            panels.push_back(std::move(pz));
        } else {
            PlotPanelSpec pa;
            pa.title = QString("Full Trace — %1").arg(QString::fromStdString(processed_->analysis_label));
            pa.x_label = full_xlbl;
            pa.y_label = "Fluorescence";
            pa.vlines = mk_lines;
            pa.x_group = 0;
            pa.x_unit_override = full_unit;
            PlotSeries sa;
            sa.label = "MotionCorrected";
            sa.x = t_ds;
            sa.y = pick(processed_->analysis_trace, true);
            sa.color = QColor(14, 165, 233);
            sa.line_width = 1.7;
            pa.series.push_back(std::move(sa));
            rescale_panel_x_unit(pa, "min", full_unit);
            panels.push_back(std::move(pa));
        }
    } else {
        auto raw_panels = buildFitTracePanels();
        for (auto& p : raw_panels) {
            p.x_group = 0;
            p.x_unit_override = full_unit;
            p.x_label = QString("Time (%1)").arg(full_unit);
            rescale_panel_x_unit(p, "min", full_unit);
            panels.push_back(std::move(p));
        }
    }

    // 2. Event Trace Average preview (x_group = 1)
    if (event_result_ && !event_result_->signal_order.empty()) {
        static const std::vector<QColor> kSigColors = {
            QColor(14, 165, 233), QColor(16, 185, 129), QColor(124, 58, 237), QColor(239, 68, 68)
        };
        const auto& te = event_result_->relative_time_s;
        const bool z_of_avg = (event_result_->config.average_z_mode == "z_of_mean_dff");
        QString ev_xlbl = QString("Time from Event (%1)").arg(event_unit);

        PlotVLine zero_l;
        zero_l.x = 0.0;
        zero_l.color = QColor(239, 68, 68, 185);
        zero_l.label = "Event";

        PlotShadedRegion base_reg;
        base_reg.x0 = -event_result_->config.baseline_seconds;
        base_reg.x1 = 0.0;
        base_reg.color = QColor(14, 165, 233, 30);
        base_reg.border_color = QColor(14, 165, 233, 120);
        base_reg.label = "Base";
        const bool global_base = event_result_->config.use_trace_baseline;

        PlotPanelSpec ed;
        ed.title = "Event Average — dF/F0 (%) (Mean ± SEM)";
        ed.x_label = ev_xlbl;
        ed.y_label = "dF/F0 (%)";
        ed.x_group = 1;
        ed.x_unit_override = event_unit;
        ed.vlines.push_back(zero_l);
        if (!global_base) ed.regions.push_back(base_reg);

        PlotPanelSpec ez;
        ez.title = z_of_avg ? "Event Average — Z-score of Mean dF/F0" : "Event Average — Z-score (Mean ± SEM)";
        ez.x_label = ev_xlbl;
        ez.y_label = "Z-score";
        ez.x_group = 1;
        ez.x_unit_override = event_unit;
        ez.vlines.push_back(zero_l);
        if (!global_base) ez.regions.push_back(base_reg);

        bool any_trials = false;
        for (size_t si = 0; si < event_result_->signal_order.size(); ++si) {
            const auto& sig = event_result_->by_signal.at(event_result_->signal_order[si]);
            if (sig.trials.empty()) continue;
            any_trials = true;
            QColor col = kSigColors[si % kSigColors.size()];
            QString lbl = QString("%1 (n=%2)").arg(QString::fromStdString(sig.signal_label)).arg(sig.trials.size());

            PlotSeries sd;
            sd.label = lbl;
            sd.x = te;
            sd.y = sig.dff_mean;
            sd.sem = sig.dff_sem;
            sd.color = col;
            sd.line_width = 2.0;
            ed.series.push_back(std::move(sd));

            PlotSeries sz;
            sz.label = lbl;
            sz.x = te;
            sz.y = z_of_avg ? sig.zscore_of_average : sig.zscore_mean;
            if (!z_of_avg) sz.sem = sig.zscore_sem;
            sz.color = col;
            sz.line_width = 2.0;
            ez.series.push_back(std::move(sz));
        }

        if (any_trials) {
            rescale_panel_x_unit(ed, "s", event_unit);
            rescale_panel_x_unit(ez, "s", event_unit);
            panels.push_back(std::move(ed));
            panels.push_back(std::move(ez));
        }
    }

    return panels;
}

void PageSingleTrace::refreshPlotsForCurrentTab(bool preserve_zoom) {
    int tab = tabs_->currentIndex();
    const bool is_event_view = (tab == 2 && event_result_.has_value() && !event_result_->relative_time_s.empty());
    const bool is_export_view = (tab == 3);

    double full_span_s = 0.0;
    if (normalized_ && normalized_->relative_time_s.size() >= 2) {
        full_span_s = normalized_->relative_time_s.back() - normalized_->relative_time_s.front();
    } else if (processed_ && processed_->relative_time_s.size() >= 2) {
        full_span_s = processed_->relative_time_s.back() - processed_->relative_time_s.front();
    } else if (valid_range_applied_) {
        full_span_s = std::max(0.0, (applied_range_end_min_ - applied_range_start_min_) * 60.0);
    } else if (recording_ && recording_->time_s.size() >= 2) {
        full_span_s = recording_->time_s.back() - recording_->time_s.front();
    }
    double ev_span_s = (event_result_ && event_result_->relative_time_s.size() >= 2)
        ? (event_result_->relative_time_s.back() - event_result_->relative_time_s.front())
        : 35.0;

    QString mode = x_unit_combo_->currentData().toString();
    QString full_auto_u = choose_auto_time_unit(full_span_s);
    QString ev_auto_u = choose_auto_time_unit(ev_span_s);

    QString target_u = is_event_view
        ? ((mode == "auto") ? ev_auto_u : mode)
        : ((mode == "auto") ? full_auto_u : mode);
    QString full_u = (mode == "auto") ? full_auto_u : mode;
    QString ev_u = (mode == "auto") ? ev_auto_u : mode;
    x_unit_combo_->setItemText(0, QString("Auto (%1)").arg(is_event_view ? ev_auto_u : full_auto_u));

    QString prev_u = active_x_unit_;
    bool unit_changed = (target_u != prev_u);
    auto [prev_l, prev_r] = plot_view_->canvas()->currentXRange();

    std::vector<PlotPanelSpec> panels;
    if (is_export_view) {
        panels = buildExportPreviewPanels(full_u, ev_u);
    } else {
        const QString native_u = is_event_view ? "s" : "min";
        panels = is_event_view ? buildEventPanels() : buildFitTracePanels();
        QString x_lbl = is_event_view
            ? QString("Time from Event (%1)").arg(target_u)
            : QString("Time (%1)").arg(target_u);
        for (auto& p : panels) {
            rescale_panel_x_unit(p, native_u, target_u);
            p.x_label = x_lbl;
            p.x_unit_override = target_u;
        }
    }

    active_x_unit_ = target_u;
    plot_view_->canvas()->setXUnit(target_u);
    plot_view_->canvas()->setPanels(panels, preserve_zoom && !unit_changed);
    if (preserve_zoom && unit_changed && prev_r > prev_l && !is_export_view) {
        double factor = time_unit_seconds_per_unit(prev_u) / time_unit_seconds_per_unit(target_u);
        plot_view_->canvas()->setSharedXRange(prev_l * factor, prev_r * factor);
    }

    auto [xmin, xmax] = plot_view_->canvas()->currentXRange();
    onPlotViewLimitsChanged(xmin, xmax);
    updateYSidebarPanels();
}

void PageSingleTrace::onPlotViewLimitsChanged(double xmin, double xmax) {
    syncing_x_footer_ = true;
    x_left_spin_->setValue(xmin);
    x_right_spin_->setValue(xmax);
    x_span_spin_->setValue(std::max(0.001, xmax - xmin));
    syncing_x_footer_ = false;
}

void PageSingleTrace::onXFooterEdited() {
    if (syncing_x_footer_) return;
    double a = x_left_spin_->value();
    double b = x_right_spin_->value();
    if (b <= a) b = a + 0.1;
    plot_view_->canvas()->setSharedXRange(a, b);
}

void PageSingleTrace::toggleYSidebar() {
    y_sidebar_->setVisible(y_toggle_btn_->isChecked());
    if (y_sidebar_->isVisible()) updateYSidebarPanels();
}

void PageSingleTrace::resetPlotView() {
    plot_view_->canvas()->restoreInitialView();
    auto [xmin, xmax] = plot_view_->canvas()->currentXRange();
    onPlotViewLimitsChanged(xmin, xmax);
    updateYSidebarPanels();
}

void PageSingleTrace::updateYSidebarPanels() {
    if (!y_sidebar_->isVisible()) return;
    auto* lay = qobject_cast<QVBoxLayout*>(y_sidebar_host_->layout());
    while (lay->count() > 0) {
        QLayoutItem* item = lay->takeAt(0);
        if (item->widget()) delete item->widget();
        delete item;
    }
    const auto& panels = plot_view_->canvas()->panels();
    for (int i = 0; i < static_cast<int>(panels.size()); ++i) {
        if (panels[i].heatmap.enabled) continue;
        auto* grp = new QGroupBox(QString("P%1: %2").arg(i + 1).arg(panels[i].title.left(18)), y_sidebar_host_);
        auto* f = new QFormLayout(grp);
        f->setContentsMargins(6, 8, 6, 6);
        f->setSpacing(4);
        auto [ymin, ymax] = plot_view_->canvas()->panelYRange(i);
        auto* min_s = new QDoubleSpinBox(grp);
        min_s->setRange(-1e7, 1e7);
        min_s->setDecimals(2);
        min_s->setValue(ymin);
        auto* max_s = new QDoubleSpinBox(grp);
        max_s->setRange(-1e7, 1e7);
        max_s->setDecimals(2);
        max_s->setValue(ymax);
        f->addRow("Min:", min_s);
        f->addRow("Max:", max_s);

        auto apply_y = [this, i, min_s, max_s]() {
            if (max_s->value() > min_s->value()) {
                plot_view_->canvas()->setPanelYRange(i, min_s->value(), max_s->value());
            }
        };
        connect(min_s, &QDoubleSpinBox::editingFinished, this, apply_y);
        connect(max_s, &QDoubleSpinBox::editingFinished, this, apply_y);
        lay->addWidget(grp);
    }
    lay->addStretch(1);
}

SessionState PageSingleTrace::buildCurrentSessionState() const {
    SessionState st;
    if (recording_) st.recording = *recording_;
    st.working_markers = working_markers_;
    st.has_saved_config = processed_.has_value() || !wl_rows_.empty();
    st.processing_config = readProcessingConfigFromUi();
    st.norm_config = readNormConfigFromUi();
    double win_to_s = (ev_win_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
    double base_to_s = (ev_base_unit_combo_->currentText() == "min") ? 60.0 : 1.0;
    st.event_pre_s = ev_pre_spin_->value() * win_to_s;
    st.event_post_s = ev_post_spin_->value() * win_to_s;
    st.event_base_s = ev_base_spin_->value() * base_to_s;
    st.event_trace_baseline = ev_trace_baseline_chk_->isChecked();
    st.event_pooled_sd = ev_pooled_chk_->isChecked();
    st.event_z_mode = ev_zmode_combo_->currentData().toString().toStdString();
    st.event_smooth_s = ev_smooth_s_spin_->value();
    st.event_downsample_enabled = ev_ds_enable_chk_->isChecked();
    st.event_downsample_mode = ev_ds_mode_combo_->currentData().toString().toStdString();
    st.event_downsample_value = ev_ds_val_spin_->value();
    st.event_has_result = event_result_.has_value();
    if (event_result_) {
        st.event_signal_keys = event_result_->config.signal_keys;
        std::set<std::string> mn_set;
        for (const auto& m : event_result_->config.selected_markers) {
            if (!m.name.empty()) mn_set.insert(m.name);
        }
        st.event_marker_names.assign(mn_set.begin(), mn_set.end());
    }
    st.event_heatmap_cmap = ev_cmap_combo_->currentData().toString().toStdString();
    st.event_heatmap_auto = ev_cscale_auto_chk_->isChecked();
    st.event_heatmap_vmin = ev_cmin_spin_->value();
    st.event_heatmap_vmax = ev_cmax_spin_->value();
    st.saved_fits = fit_cache_.snapshot();
    return st;
}

void PageSingleTrace::emitSessionChanged() {
    if (!recording_) return;
    emit sessionStateChanged(buildCurrentSessionState());
}

} // namespace aaplot

#include "ui/page_marker_check.hpp"
#include "core/csv_io.hpp"
#include "core/injection_finder.hpp"
#include "plotting/figure_exporter.hpp"

#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QProgressBar>
#include <QScrollArea>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <set>

namespace aaplot {

namespace {

QColor wl_color_mc(const std::string& wl) {
    if (wl == "410") return QColor(124, 58, 237);
    if (wl == "470") return QColor(5, 150, 105);
    if (wl == "560") return QColor(225, 29, 72);
    return QColor(15, 118, 110);
}

// Embedded InjectionFinder dialog working directly on in-memory RWD CSV or Inper data.db!
class InjectionDetectDialog : public QDialog {
public:
    InjectionDetectDialog(const RwdRecording& rec, bool dark_mode, QWidget* parent = nullptr)
        : QDialog(parent), rec_(rec) {
        setWindowTitle("Auto-Detect Injection Artifact (InjectionFinder)");
        resize(1040, 700);
        auto* root = new QHBoxLayout(this);

        auto* left = new QWidget();
        left->setFixedWidth(330);
        auto* llay = new QVBoxLayout(left);

        auto* box = new QGroupBox("Detection Parameters");
        auto* pf = new QFormLayout(box);
        double max_min = rec.time_min.empty() ? 120.0 : rec.time_min.back();
        start_s_ = new QDoubleSpinBox(); start_s_->setRange(0, std::max(1000.0, max_min)); start_s_->setValue(std::min(30.0, max_min * 0.2)); start_s_->setSuffix(" min");
        end_s_ = new QDoubleSpinBox(); end_s_->setRange(0, std::max(1000.0, max_min)); end_s_->setValue(std::min(90.0, max_min)); end_s_->setSuffix(" min");
        thr_s_ = new QDoubleSpinBox(); thr_s_->setRange(0.5, 500.0); thr_s_->setValue(3.0); thr_s_->setSuffix(" x med");
        dur_s_ = new QDoubleSpinBox(); dur_s_->setRange(0.1, 600.0); dur_s_->setValue(1.0); dur_s_->setSuffix(" s");
        name_e_ = new QLineEdit("Injection");
        insert_mode_ = new QComboBox();
        insert_mode_->addItem("Single Epoch Marker (with Duration)", "epoch");
        insert_mode_->addItem("Two Point Markers (Start & End)", "start_end");
        insert_mode_->addItem("Single Midpoint Marker", "midpoint");

        auto* mrow = new QHBoxLayout();
        motion_e_ = new QLineEdit(); motion_e_->setPlaceholderText("Optional FreezingOutput.csv");
        auto* mb = new QPushButton("..."); mb->setFixedWidth(38);
        mrow->addWidget(motion_e_, 1); mrow->addWidget(mb);

        pf->addRow("Search Start:", start_s_);
        pf->addRow("Search End:", end_s_);
        pf->addRow("Threshold:", thr_s_);
        pf->addRow("Min Duration:", dur_s_);
        pf->addRow("Marker Name:", name_e_);
        pf->addRow("Insert Mode:", insert_mode_);
        pf->addRow("Motion CSV:", mrow);
        llay->addWidget(box);

        detect_btn_ = new QPushButton("Run Artifact Detection");
        detect_btn_->setProperty("primary", true);
        llay->addWidget(detect_btn_);

        prog_ = new QProgressBar(); prog_->setVisible(false);
        llay->addWidget(prog_);

        res_lbl_ = new QLabel("Click 'Run Artifact Detection' to analyze all loaded channels in memory.");
        res_lbl_->setWordWrap(true);
        llay->addWidget(res_lbl_);
        llay->addStretch();

        save_png_btn_ = new QPushButton("Save Verification PNG...");
        save_png_btn_->setEnabled(false);
        add_btn_ = new QPushButton("Add Detected Marker(s) to Working List");
        add_btn_->setProperty("primary", true);
        add_btn_->setEnabled(false);
        auto* close_btn = new QPushButton("Close");
        llay->addWidget(save_png_btn_);
        llay->addWidget(add_btn_);
        llay->addWidget(close_btn);
        root->addWidget(left);

        plot_ = new ScrollablePlotView();
        plot_->setDarkMode(dark_mode);
        plot_->canvas()->setXUnit("min");
        root->addWidget(plot_, 1);

        connect(mb, &QPushButton::clicked, this, [this]() {
            QString f = QFileDialog::getOpenFileName(this, "Select Motion CSV", "", "CSV (*.csv)");
            if (!f.isEmpty()) motion_e_->setText(f);
        });
        connect(detect_btn_, &QPushButton::clicked, this, [this]() { runDetect(); });
        connect(save_png_btn_, &QPushButton::clicked, this, [this]() {
            if (!result_.has_value()) return;
            QString fp = QFileDialog::getSaveFileName(this, "Save Verification PNG",
                QString::fromStdString((rec_.folder / "injection_window.png").string()), "PNG (*.png)");
            if (!fp.isEmpty()) {
                auto copy = *result_; copy.out_figure_path = std::filesystem::path(fp.toStdString());
                export_injection_finder_figure(copy);
                QMessageBox::information(this, "Saved", "Saved verification figure to:\n" + fp);
            }
        });
        connect(add_btn_, &QPushButton::clicked, this, &QDialog::accept);
        connect(close_btn, &QPushButton::clicked, this, &QDialog::reject);
    }

    std::vector<RwdMarker> generatedMarkers() const {
        std::vector<RwdMarker> out;
        if (!result_.has_value()) return out;
        const auto& c = result_->candidate;
        std::string nm = name_e_->text().trimmed().isEmpty() ? "Injection" : name_e_->text().trimmed().toStdString();
        QString mode = insert_mode_->currentData().toString();
        if (mode == "epoch") {
            out.push_back({"inj_epoch_" + std::to_string(c.start_s), c.start_s / 60.0, std::max(0.0, c.end_s - c.start_s), nm, "auto_injection"});
        } else if (mode == "start_end") {
            out.push_back({"inj_s_" + std::to_string(c.start_s), c.start_s / 60.0, 0.0, nm + "Start", "auto_injection"});
            out.push_back({"inj_e_" + std::to_string(c.end_s), c.end_s / 60.0, 0.0, nm + "End", "auto_injection"});
        } else {
            double mid = 0.5 * (c.start_s + c.end_s);
            out.push_back({"inj_m_" + std::to_string(mid), mid / 60.0, 0.0, nm, "auto_injection"});
        }
        return out;
    }

private:
    void runDetect() {
        detect_btn_->setEnabled(false);
        prog_->setVisible(true); prog_->setRange(0, 0);
        InjectionFinderConfig cfg;
        cfg.start_min = start_s_->value(); cfg.end_min = end_s_->value();
        cfg.threshold = thr_s_->value(); cfg.min_duration_s = dur_s_->value();
        cfg.marker_name = name_e_->text().trimmed().toStdString();
        if (!motion_e_->text().trimmed().isEmpty()) cfg.motion_path = std::filesystem::path(motion_e_->text().trimmed().toStdString());

        (void)QtConcurrent::run([this, cfg]() {
            try {
                auto res = detect_injection_in_memory(rec_, cfg);
                auto panels = build_injection_finder_panels(res);
                QMetaObject::invokeMethod(this, [this, res = std::move(res), panels = std::move(panels)]() {
                    result_ = res;
                    plot_->canvas()->setPanels(panels);
                    res_lbl_->setText(QString("<b>Detected Window:</b> %1 - %2 min (%3 s)<br><b>Peak:</b> %4x @ %5 min (%6 event(s))")
                        .arg(res.candidate.start_s / 60.0, 0, 'f', 2).arg(res.candidate.end_s / 60.0, 0, 'f', 2)
                        .arg(res.candidate.end_s - res.candidate.start_s, 0, 'f', 1)
                        .arg(res.candidate.peak, 0, 'f', 1).arg(res.candidate.peak_t_s / 60.0, 0, 'f', 2)
                        .arg(res.candidate.event_count));
                    add_btn_->setEnabled(true); save_png_btn_->setEnabled(true);
                    detect_btn_->setEnabled(true); prog_->setVisible(false);
                }, Qt::QueuedConnection);
            } catch (const std::exception& e) {
                QString err = QString::fromStdString(e.what());
                QMetaObject::invokeMethod(this, [this, err]() {
                    res_lbl_->setText("Error: " + err);
                    detect_btn_->setEnabled(true); prog_->setVisible(false);
                }, Qt::QueuedConnection);
            }
        });
    }

    const RwdRecording& rec_;
    std::optional<InjectionFinderResult> result_;
    QDoubleSpinBox *start_s_, *end_s_, *thr_s_, *dur_s_;
    QLineEdit *name_e_, *motion_e_;
    QComboBox* insert_mode_;
    QPushButton *detect_btn_, *add_btn_, *save_png_btn_;
    QProgressBar* prog_;
    QLabel* res_lbl_;
    ScrollablePlotView* plot_;
};

} // namespace

PageMarkerCheck::PageMarkerCheck(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    auto* top = new QHBoxLayout();
    auto* hdr = new QLabel("2. Marker Check & Batch Editor");
    hdr->setProperty("pageHeader", true);
    auto* hint = new QLabel("Tip: Click or Alt+Drag markers on plot, then Right-Click (plot or table) for batch Name / Duration / Time editing. Shift+Click plot to pick time.");
    hint->setProperty("pageDesc", true);
    hint->setWordWrap(true);
    auto* next_btn = new QPushButton("3. Data QC ->");
    next_btn->setProperty("primary", true);
    top->addWidget(hdr);
    top->addSpacing(10);
    top->addWidget(hint, 1);
    top->addWidget(next_btn);
    root->addLayout(top);

    auto* splitter = new QSplitter(Qt::Horizontal);

    // LEFT: Scrollable controls (NO horizontal scrollbar!)
    auto* left_scroll = new QScrollArea();
    left_scroll->setWidgetResizable(true);
    left_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left_scroll->setMinimumWidth(420);
    left_scroll->setMaximumWidth(540);
    auto* left_w = new QWidget();
    auto* llay = new QVBoxLayout(left_w);
    llay->setContentsMargins(0, 0, 6, 0);
    llay->setSpacing(8);

    // Marker Table Card
    auto* tbl_box = new QGroupBox("Working Markers (Right-Click for Batch Edit)");
    auto* tlay = new QVBoxLayout(tbl_box);
    auto* frow = new QHBoxLayout();
    filter_name_combo_ = new QComboBox();
    filter_name_combo_->addItem("(All Names)");
    count_lbl_ = new QLabel("0 markers");
    count_lbl_->setProperty("badge", true);
    frow->addWidget(new QLabel("Filter:"));
    frow->addWidget(filter_name_combo_, 1);
    frow->addWidget(count_lbl_);
    tlay->addLayout(frow);

    marker_tbl_ = new QTableWidget(0, 5);
    marker_tbl_->setHorizontalHeaderLabels({"Name", "Time (min)", "Time (s)", "Dur (s)", "Source"});
    marker_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    marker_tbl_->setSelectionBehavior(QAbstractItemView::SelectRows);
    marker_tbl_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    marker_tbl_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    marker_tbl_->setAlternatingRowColors(true);
    marker_tbl_->setContextMenuPolicy(Qt::CustomContextMenu);
    marker_tbl_->setMinimumHeight(210);
    tlay->addWidget(marker_tbl_);

    auto* tbtns = new QHBoxLayout();
    auto* b_batch_edit = new QPushButton("Edit Selected...");
    auto* b_del = new QPushButton("Delete Selected");
    auto* b_rest = new QPushButton("Restore Original");
    tbtns->addWidget(b_batch_edit);
    tbtns->addWidget(b_del);
    tbtns->addWidget(b_rest);
    tlay->addLayout(tbtns);
    llay->addWidget(tbl_box);

    // Add / Batch Add Tabs
    auto* add_tabs = new QTabWidget();

    // Tab A: Direct Single Marker
    {
        auto* w = new QWidget();
        auto* f = new QFormLayout(w);
        add_name_edit_ = new QLineEdit("Stim");
        auto* tr = new QHBoxLayout();
        add_time_spin_ = new QDoubleSpinBox(); add_time_spin_->setRange(0, 1e6); add_time_spin_->setDecimals(3);
        add_time_unit_ = new QComboBox(); add_time_unit_->addItems({"min", "s"});
        tr->addWidget(add_time_spin_, 1); tr->addWidget(add_time_unit_);
        add_dur_spin_ = new QDoubleSpinBox(); add_dur_spin_->setRange(0, 36000); add_dur_spin_->setDecimals(2); add_dur_spin_->setSuffix(" s");
        auto* add_btn = new QPushButton("Add Single Marker");
        add_btn->setProperty("primary", true);
        f->addRow("Name:", add_name_edit_);
        f->addRow("Start Time:", tr);
        f->addRow("Duration:", add_dur_spin_);
        f->addRow("", add_btn);
        connect(add_btn, &QPushButton::clicked, this, &PageMarkerCheck::addSingleMarker);
        add_tabs->addTab(w, "Direct Add");
    }

    // Tab B: Batch Train Generator + CSV Import
    {
        auto* w = new QWidget();
        auto* f = new QFormLayout(w);
        batch_name_edit_ = new QLineEdit("Stim");
        batch_autonum_chk_ = new QCheckBox("Append index (_1, _2, ...)");
        batch_start_spin_ = new QDoubleSpinBox(); batch_start_spin_->setRange(0, 1e6); batch_start_spin_->setDecimals(3); batch_start_spin_->setValue(5.0);
        batch_interval_spin_ = new QDoubleSpinBox(); batch_interval_spin_->setRange(0.01, 1e6); batch_interval_spin_->setDecimals(3); batch_interval_spin_->setValue(60.0);
        batch_unit_combo_ = new QComboBox(); batch_unit_combo_->addItems({"s (start in min, step in s)", "min (both in min)", "s (both in s)"});
        batch_dur_spin_ = new QDoubleSpinBox(); batch_dur_spin_->setRange(0, 36000); batch_dur_spin_->setDecimals(2); batch_dur_spin_->setValue(2.0); batch_dur_spin_->setSuffix(" s");
        batch_count_spin_ = new QSpinBox(); batch_count_spin_->setRange(1, 5000); batch_count_spin_->setValue(10);

        auto* br = new QHBoxLayout();
        auto* gen_btn = new QPushButton("Batch Generate");
        gen_btn->setProperty("primary", true);
        auto* imp_btn = new QPushButton("Import CSV...");
        br->addWidget(gen_btn, 1); br->addWidget(imp_btn);

        f->addRow("Name:", batch_name_edit_);
        f->addRow("", batch_autonum_chk_);
        f->addRow("First Time:", batch_start_spin_);
        f->addRow("Interval:", batch_interval_spin_);
        f->addRow("Units:", batch_unit_combo_);
        f->addRow("Duration:", batch_dur_spin_);
        f->addRow("Count (N):", batch_count_spin_);
        f->addRow("", br);
        connect(gen_btn, &QPushButton::clicked, this, &PageMarkerCheck::batchGenerateMarkers);
        connect(imp_btn, &QPushButton::clicked, this, &PageMarkerCheck::importMarkersCsv);
        add_tabs->addTab(w, "Batch Import / Train");
    }

    llay->addWidget(add_tabs);

    // Integrated InjectionFinder Tool Card
    auto* inj_box = new QGroupBox("Automatic Artifact Detection");
    auto* il = new QVBoxLayout(inj_box);
    inj_detect_btn_ = new QPushButton("Auto-Detect Injection Artifact (InjectionFinder)...");
    inj_detect_btn_->setEnabled(false);
    il->addWidget(inj_detect_btn_);
    llay->addWidget(inj_box);
    llay->addStretch();

    left_scroll->setWidget(left_w);
    splitter->addWidget(left_scroll);

    // RIGHT: Channel selector + Interactive Marker Plot
    auto* right_w = new QWidget();
    auto* rlay = new QVBoxLayout(right_w);
    rlay->setContentsMargins(6, 0, 0, 0);
    auto* ptop = new QHBoxLayout();
    preview_ch_combo_ = new QComboBox();
    x_unit_combo_ = new QComboBox();
    x_unit_combo_->addItem("Auto", "auto");
    x_unit_combo_->addItem("s", "s");
    x_unit_combo_->addItem("min", "min");
    x_unit_combo_->addItem("h", "h");
    x_unit_combo_->setFixedWidth(112);
    auto* reset_btn = new QPushButton("Restore View");
    ptop->addWidget(new QLabel("Preview Channel:"));
    ptop->addWidget(preview_ch_combo_);
    ptop->addStretch();
    ptop->addWidget(new QLabel("X Unit:"));
    ptop->addWidget(x_unit_combo_);
    ptop->addWidget(reset_btn);
    rlay->addLayout(ptop);

    plot_view_ = new ScrollablePlotView();
    plot_view_->canvas()->setXUnit("min");
    plot_view_->canvas()->setMarkerInteractionEnabled(true);
    rlay->addWidget(plot_view_, 1);

    splitter->addWidget(right_w);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    connect(next_btn, &QPushButton::clicked, this, &PageMarkerCheck::goToSingleTrace);
    connect(filter_name_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { refreshTableAndPlot(true); });
    connect(preview_ch_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { refreshTableAndPlot(false); });
    connect(x_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() { refreshTableAndPlot(true); });
    connect(reset_btn, &QPushButton::clicked, plot_view_->canvas(), &SciPlotCanvas::restoreInitialView);
    connect(inj_detect_btn_, &QPushButton::clicked, this, &PageMarkerCheck::openInjectionDetectorDialog);
    connect(b_rest, &QPushButton::clicked, this, &PageMarkerCheck::restoreOriginalMarkers);
    connect(b_del, &QPushButton::clicked, this, [this]() { batchDeleteMarkers(selectedTableMarkerIndices()); });
    connect(b_batch_edit, &QPushButton::clicked, this, [this]() {
        auto idxs = selectedTableMarkerIndices();
        if (idxs.empty()) { QMessageBox::information(this, "No Selection", "Select one or more markers in the table or plot first."); return; }
        showMarkerContextMenu(QCursor::pos(), idxs);
    });
    connect(marker_tbl_, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        auto idxs = selectedTableMarkerIndices();
        if (!idxs.empty()) showMarkerContextMenu(marker_tbl_->viewport()->mapToGlobal(pos), idxs);
    });
    connect(marker_tbl_, &QTableWidget::itemSelectionChanged, this, &PageMarkerCheck::onTableSelectionChanged);
    connect(plot_view_->canvas(), &SciPlotCanvas::markerSelectionChanged, this, &PageMarkerCheck::onPlotMarkerSelectionChanged);
    connect(plot_view_->canvas(), &SciPlotCanvas::markerContextMenuRequested, this, &PageMarkerCheck::showMarkerContextMenu);
    connect(plot_view_->canvas(), &SciPlotCanvas::timePicked, this, [this](double x_display) {
        double x_min = x_display * time_unit_seconds_per_unit(active_x_unit_) / 60.0;
        double v = (add_time_unit_->currentIndex() == 1) ? (x_min * 60.0) : x_min;
        add_time_spin_->setValue(std::max(0.0, v));
    });
}

void PageMarkerCheck::setDarkMode(bool dark) {
    dark_mode_ = dark;
    plot_view_->setDarkMode(dark);
}

void PageMarkerCheck::clearSession() {
    recording_.reset();
    working_markers_.clear();
    displayed_to_working_idx_.clear();
    marker_tbl_->setRowCount(0);
    plot_view_->canvas()->setPanels({});
    inj_detect_btn_->setEnabled(false);
}

void PageMarkerCheck::setSession(const SessionState& st) {
    clearSession();
    recording_ = st.recording;
    working_markers_ = st.working_markers;
    inj_detect_btn_->setEnabled(true);

    preview_ch_combo_->blockSignals(true);
    preview_ch_combo_->clear();
    for (const auto& ch : recording_->channel_names) preview_ch_combo_->addItem(QString::fromStdString(ch));
    preview_ch_combo_->blockSignals(false);
    refreshTableAndPlot(false);
}

void PageMarkerCheck::emitAndNotify() {
    std::stable_sort(working_markers_.begin(), working_markers_.end(),
                     [](const RwdMarker& a, const RwdMarker& b) { return a.time_min < b.time_min; });
    refreshTableAndPlot(true);
    emit markersUpdated(working_markers_);
}

std::vector<int> PageMarkerCheck::selectedTableMarkerIndices() const {
    std::vector<int> out;
    auto rows = marker_tbl_->selectionModel()->selectedRows();
    for (const auto& r : rows) {
        int row = r.row();
        if (row >= 0 && row < static_cast<int>(displayed_to_working_idx_.size())) {
            out.push_back(displayed_to_working_idx_[static_cast<size_t>(row)]);
        }
    }
    return out;
}

void PageMarkerCheck::onTableSelectionChanged() {
    if (syncing_sel_) return;
    syncing_sel_ = true;
    auto idxs = selectedTableMarkerIndices();
    plot_view_->canvas()->setSelectedMarkerIndices(std::set<int>(idxs.begin(), idxs.end()));
    syncing_sel_ = false;
}

void PageMarkerCheck::onPlotMarkerSelectionChanged(const std::vector<int>& indices) {
    if (syncing_sel_) return;
    syncing_sel_ = true;
    std::set<int> want(indices.begin(), indices.end());
    marker_tbl_->clearSelection();
    for (size_t row = 0; row < displayed_to_working_idx_.size(); ++row) {
        if (want.count(displayed_to_working_idx_[row])) marker_tbl_->selectRow(static_cast<int>(row));
    }
    syncing_sel_ = false;
}

void PageMarkerCheck::refreshTableAndPlot(bool preserve_zoom) {
    // Update name filter dropdown
    QString prev_f = filter_name_combo_->currentText();
    std::set<std::string> names;
    for (const auto& m : working_markers_) names.insert(m.name);
    filter_name_combo_->blockSignals(true);
    filter_name_combo_->clear();
    filter_name_combo_->addItem("(All Names)");
    for (const auto& nm : names) filter_name_combo_->addItem(QString::fromStdString(nm));
    int fidx = filter_name_combo_->findText(prev_f);
    filter_name_combo_->setCurrentIndex(fidx >= 0 ? fidx : 0);
    filter_name_combo_->blockSignals(false);
    QString active_f = filter_name_combo_->currentText();

    displayed_to_working_idx_.clear();
    for (size_t i = 0; i < working_markers_.size(); ++i) {
        if (active_f == "(All Names)" || QString::fromStdString(working_markers_[i].name) == active_f) {
            displayed_to_working_idx_.push_back(static_cast<int>(i));
        }
    }

    syncing_sel_ = true;
    marker_tbl_->setRowCount(static_cast<int>(displayed_to_working_idx_.size()));
    for (size_t r = 0; r < displayed_to_working_idx_.size(); ++r) {
        const auto& m = working_markers_[static_cast<size_t>(displayed_to_working_idx_[r])];
        marker_tbl_->setItem(static_cast<int>(r), 0, new QTableWidgetItem(QString::fromStdString(m.name)));
        marker_tbl_->setItem(static_cast<int>(r), 1, new QTableWidgetItem(QString::number(m.time_min, 'f', 3)));
        marker_tbl_->setItem(static_cast<int>(r), 2, new QTableWidgetItem(QString::number(m.time_min * 60.0, 'f', 2)));
        marker_tbl_->setItem(static_cast<int>(r), 3, new QTableWidgetItem(QString::number(m.duration_s, 'f', 2)));
        marker_tbl_->setItem(static_cast<int>(r), 4, new QTableWidgetItem(QString::fromStdString(m.source)));
    }
    syncing_sel_ = false;
    count_lbl_->setText(QString("%1 / %2 markers").arg(displayed_to_working_idx_.size()).arg(working_markers_.size()));

    if (!recording_.has_value()) return;
    std::string ch = preview_ch_combo_->currentText().toStdString();
    if (!recording_->channel_wavelengths.count(ch)) return;

    double span_s = recording_->time_s.empty() ? 0.0 : (recording_->time_s.back() - recording_->time_s.front());
    QString auto_u = choose_auto_time_unit(span_s);
    x_unit_combo_->setItemText(0, QString("Auto (%1)").arg(auto_u));
    QString mode = x_unit_combo_->currentData().toString();
    QString target_u = (mode == "auto") ? auto_u : mode;
    QString prev_u = active_x_unit_;
    bool unit_changed = (target_u != prev_u);
    auto [prev_l, prev_r] = plot_view_->canvas()->currentXRange();

    std::vector<PlotPanelSpec> panels;
    const auto& wls = recording_->channel_wavelengths.at(ch);
    for (size_t wi = 0; wi < wls.size(); ++wi) {
        const auto& wl = wls[wi];
        PlotPanelSpec p;
        p.title = QString("%1 - %2 nm (Click/Alt+Drag markers, Right-Click to edit)").arg(QString::fromStdString(ch), QString::fromStdString(wl));
        p.y_label = "Raw Counts";
        p.series.push_back({QString("%1").arg(QString::fromStdString(wl)), recording_->time_min, recording_->columns.at(ch + "-" + wl), {}, wl_color_mc(wl), 1.3});
        for (int midx : displayed_to_working_idx_) {
            const auto& m = working_markers_[static_cast<size_t>(midx)];
            PlotVLine vl;
            vl.x = m.time_min;
            vl.x_end = (m.duration_s > 0.0) ? (m.time_min + m.duration_s / 60.0) : m.time_min;
            vl.color = QColor(239, 68, 68, 175);
            vl.line_width = 1.2;
            vl.label = (wi == 0) ? QString::fromStdString(m.name) : QString();
            vl.marker_index = midx;
            p.vlines.push_back(vl);
        }
        rescale_panel_x_unit(p, "min", target_u);
        panels.push_back(std::move(p));
    }
    if (!panels.empty()) panels.back().x_label = QString("Time (%1)").arg(target_u);
    active_x_unit_ = target_u;
    plot_view_->canvas()->setXUnit(target_u);
    plot_view_->canvas()->setPanels(panels, preserve_zoom && !unit_changed);
    if (preserve_zoom && unit_changed && prev_r > prev_l) {
        double factor = time_unit_seconds_per_unit(prev_u) / time_unit_seconds_per_unit(target_u);
        plot_view_->canvas()->setSharedXRange(prev_l * factor, prev_r * factor);
    }
}

void PageMarkerCheck::addSingleMarker() {
    QString nm = add_name_edit_->text().trimmed();
    if (nm.isEmpty()) nm = "Manual";
    double t_min = (add_time_unit_->currentIndex() == 1) ? (add_time_spin_->value() / 60.0) : add_time_spin_->value();
    double dur = add_dur_spin_->value();
    working_markers_.push_back({"manual_" + std::to_string(working_markers_.size()) + "_" + std::to_string(t_min),
                                t_min, dur, nm.toStdString(), "manual"});
    emitAndNotify();
}

void PageMarkerCheck::batchGenerateMarkers() {
    QString base_nm = batch_name_edit_->text().trimmed();
    if (base_nm.isEmpty()) base_nm = "Stim";
    int cnt = batch_count_spin_->value();
    double dur = batch_dur_spin_->value();
    int u = batch_unit_combo_->currentIndex();
    double t0_min = (u == 2) ? (batch_start_spin_->value() / 60.0) : batch_start_spin_->value();
    double step_min = (u == 1) ? batch_interval_spin_->value() : (batch_interval_spin_->value() / 60.0);

    for (int i = 0; i < cnt; ++i) {
        double tm = t0_min + static_cast<double>(i) * step_min;
        std::string nm = batch_autonum_chk_->isChecked() ? (base_nm.toStdString() + "_" + std::to_string(i + 1)) : base_nm.toStdString();
        working_markers_.push_back({"batch_" + std::to_string(working_markers_.size()) + "_" + std::to_string(tm),
                                    tm, dur, nm, "batch"});
    }
    emitAndNotify();
}

void PageMarkerCheck::importMarkersCsv() {
    QString fp = QFileDialog::getOpenFileName(this, "Import Marker CSV", "", "CSV/TXT (*.csv *.txt)");
    if (fp.isEmpty()) return;
    try {
        auto tbl = read_csv_table(std::filesystem::path(fp.toStdString()), 0, ',');
        auto tmin_c = find_column_alias(tbl.headers, {"time_min", "TimeMin", "Minutes"});
        auto ts_c = find_column_alias(tbl.headers, {"TimeStamp", "Time_s", "Time(s)", "Time", "Seconds"});
        auto nm_c = find_column_alias(tbl.headers, {"Name", "Marker", "Event"});
        auto dur_c = find_column_alias(tbl.headers, {"Duration", "Duration_s", "Duration(s)"});
        int added = 0;
        for (const auto& r : tbl.rows) {
            double tm = kNaN;
            if (tmin_c.has_value() && *tmin_c < r.size()) tm = parse_double_or_nan(r[*tmin_c]);
            else if (ts_c.has_value() && *ts_c < r.size()) {
                double v = parse_double_or_nan(r[*ts_c]);
                if (std::isfinite(v)) tm = (normalize_col_name(tbl.headers[*ts_c]) == "timestamp") ? (v / 60000.0) : (v / 60.0);
            }
            if (!std::isfinite(tm)) continue;
            std::string nm = (nm_c.has_value() && *nm_c < r.size() && !r[*nm_c].empty()) ? r[*nm_c] : "Imported";
            double dur = (dur_c.has_value() && *dur_c < r.size()) ? parse_finite_double(r[*dur_c]).value_or(0.0) : 0.0;
            working_markers_.push_back({"imp_" + std::to_string(working_markers_.size()) + "_" + std::to_string(tm), tm, std::max(0.0, dur), nm, "batch"});
            ++added;
        }
        emitAndNotify();
        QMessageBox::information(this, "Imported Markers", QString("Imported %1 marker(s).").arg(added));
    } catch (const std::exception& e) {
        QMessageBox::critical(this, "Import Failed", QString::fromStdString(e.what()));
    }
}

void PageMarkerCheck::openInjectionDetectorDialog() {
    if (!recording_.has_value()) return;
    InjectionDetectDialog dlg(*recording_, dark_mode_, this);
    if (dlg.exec() == QDialog::Accepted) {
        auto added = dlg.generatedMarkers();
        for (auto& m : added) working_markers_.push_back(std::move(m));
        emitAndNotify();
    }
}

void PageMarkerCheck::restoreOriginalMarkers() {
    if (!recording_.has_value()) return;
    working_markers_ = recording_->original_markers;
    emitAndNotify();
}

void PageMarkerCheck::showMarkerContextMenu(const QPoint& global_pos, const std::vector<int>& indices) {
    if (indices.empty()) return;
    QMenu menu(this);
    QString tag = (indices.size() == 1) ? "Selected Marker" : QString("%1 Selected Markers").arg(indices.size());
    auto* a_name = menu.addAction("Set Name for " + tag + "...");
    auto* a_dur = menu.addAction("Set Duration (s) for " + tag + "...");
    auto* a_time = menu.addAction(indices.size() == 1 ? "Set Time..." : "Shift Time (+/- s) for " + tag + "...");
    menu.addSeparator();
    auto* a_del = menu.addAction("Delete " + tag);

    QAction* chosen = menu.exec(global_pos);
    if (chosen == a_name) batchSetName(indices);
    else if (chosen == a_dur) batchSetDuration(indices);
    else if (chosen == a_time) batchSetOrShiftTime(indices);
    else if (chosen == a_del) batchDeleteMarkers(indices);
}

void PageMarkerCheck::batchSetName(const std::vector<int>& indices) {
    bool ok = false;
    QString cur = QString::fromStdString(working_markers_[static_cast<size_t>(indices[0])].name);
    QString val = QInputDialog::getText(this, "Set Marker Name",
        QString("Enter new name for %1 marker(s):").arg(indices.size()), QLineEdit::Normal, cur, &ok);
    if (!ok || val.trimmed().isEmpty()) return;
    std::string nm = val.trimmed().toStdString();
    for (int idx : indices) if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) working_markers_[static_cast<size_t>(idx)].name = nm;
    emitAndNotify();
}

void PageMarkerCheck::batchSetDuration(const std::vector<int>& indices) {
    bool ok = false;
    double cur = working_markers_[static_cast<size_t>(indices[0])].duration_s;
    double val = QInputDialog::getDouble(this, "Set Marker Duration",
        QString("Enter duration (seconds) for %1 marker(s):").arg(indices.size()), cur, 0.0, 36000.0, 2, &ok);
    if (!ok) return;
    for (int idx : indices) if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) working_markers_[static_cast<size_t>(idx)].duration_s = val;
    emitAndNotify();
}

void PageMarkerCheck::batchSetOrShiftTime(const std::vector<int>& indices) {
    bool ok = false;
    if (indices.size() == 1) {
        double cur = working_markers_[static_cast<size_t>(indices[0])].time_min;
        double val = QInputDialog::getDouble(this, "Set Marker Time", "New start time (minutes):", cur, 0.0, 1e6, 4, &ok);
        if (!ok) return;
        working_markers_[static_cast<size_t>(indices[0])].time_min = val;
    } else {
        double shift_s = QInputDialog::getDouble(this, "Batch Shift Marker Times",
            QString("Shift %1 marker(s) by delta (seconds, negative = earlier):").arg(indices.size()), 0.0, -36000.0, 36000.0, 2, &ok);
        if (!ok) return;
        for (int idx : indices) {
            if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) {
                working_markers_[static_cast<size_t>(idx)].time_min = std::max(0.0, working_markers_[static_cast<size_t>(idx)].time_min + shift_s / 60.0);
            }
        }
    }
    emitAndNotify();
}

void PageMarkerCheck::batchDeleteMarkers(const std::vector<int>& indices) {
    std::vector<int> sorted = indices;
    std::sort(sorted.rbegin(), sorted.rend());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
    for (int idx : sorted) {
        if (idx >= 0 && idx < static_cast<int>(working_markers_.size())) {
            working_markers_.erase(working_markers_.begin() + idx);
        }
    }
    plot_view_->canvas()->setSelectedMarkerIndices({});
    emitAndNotify();
}

} // namespace aaplot

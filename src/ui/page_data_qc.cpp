#include "ui/page_data_qc.hpp"

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QScrollArea>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace aaplot {

namespace {

QColor wl_color_qc(const std::string& wl) {
    if (wl == "410") return QColor(124, 58, 237);
    if (wl == "470") return QColor(5, 150, 105);
    if (wl == "560") return QColor(225, 29, 72);
    return QColor(15, 118, 110);
}

QComboBox* make_time_unit_combo(QWidget* parent) {
    auto* cb = new QComboBox(parent);
    cb->addItems({"min", "s", "h"});
    cb->setFixedWidth(66);
    return cb;
}

double unit_to_min_factor(const QString& u) {
    if (u == "s") return 1.0 / 60.0;
    if (u == "h") return 60.0;
    return 1.0;
}

} // namespace

PageDataQc::PageDataQc(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    // Top bar
    auto* top = new QHBoxLayout();
    auto* hdr = new QLabel("3. Data QC (Artifact Removal & Signal Jump Correction)", this);
    hdr->setProperty("pageHeader", true);
    auto* hint = new QLabel(
        "Runs BEFORE Bleaching Correction. Shift+Click on the right plot to pick Start/End times. Raw data stays untouched.",
        this);
    hint->setProperty("pageDesc", true);
    hint->setWordWrap(true);
    auto* next_btn = new QPushButton("4. Single Trace Analysis ->", this);
    next_btn->setProperty("primary", true);
    top->addWidget(hdr);
    top->addSpacing(10);
    top->addWidget(hint, 1);
    top->addWidget(next_btn);
    root->addLayout(top);

    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // LEFT: Scrollable controls
    auto* left_scroll = new QScrollArea(splitter);
    left_scroll->setWidgetResizable(true);
    left_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left_scroll->setMinimumWidth(430);
    left_scroll->setMaximumWidth(540);
    auto* left_w = new QWidget(left_scroll);
    auto* llay = new QVBoxLayout(left_w);
    llay->setContentsMargins(0, 0, 6, 0);
    llay->setSpacing(8);

    // Card 1: Artifact Removal (Excise & Splice)
    {
        auto* box = new QGroupBox("1. Artifact Removal (Delete Interval && Auto-Splice)", left_w);
        auto* v = new QVBoxLayout(box);
        v->setSpacing(6);

        auto* desc = new QLabel(
            "Removes samples inside each interval and splices subsequent data seamlessly. Markers outside move with their data; markers covered by a removed interval are relocated to the splice point.",
            box);
        desc->setProperty("pageDesc", true);
        desc->setWordWrap(true);
        v->addWidget(desc);

        auto* f = new QFormLayout();
        f->setSpacing(6);

        auto* rrow = new QHBoxLayout();
        rrow->setSpacing(4);
        art_start_spin_ = new QDoubleSpinBox(box);
        art_start_spin_->setRange(0.0, 1e9);
        art_start_spin_->setDecimals(3);
        art_start_spin_->setValue(0.0);
        art_end_spin_ = new QDoubleSpinBox(box);
        art_end_spin_->setRange(0.0, 1e9);
        art_end_spin_->setDecimals(3);
        art_end_spin_->setValue(1.0);
        art_unit_combo_ = make_time_unit_combo(box);
        art_unit_combo_->setProperty("prevUnit", "min");
        connect(art_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            if (updating_ui_) return;
            QString prev = art_unit_combo_->property("prevUnit").toString();
            QString next = art_unit_combo_->currentText();
            double factor = unit_to_min_factor(prev) / unit_to_min_factor(next);
            art_start_spin_->setValue(art_start_spin_->value() * factor);
            art_end_spin_->setValue(art_end_spin_->value() * factor);
            art_unit_combo_->setProperty("prevUnit", next);
        });
        rrow->addWidget(art_start_spin_, 1);
        rrow->addWidget(new QLabel("to", box));
        rrow->addWidget(art_end_spin_, 1);
        rrow->addWidget(art_unit_combo_);
        f->addRow("Remove Range:", rrow);

        art_note_edit_ = new QLineEdit(box);
        art_note_edit_->setPlaceholderText("Optional label (e.g. Cable disconnect)");
        f->addRow("Note:", art_note_edit_);
        v->addLayout(f);

        auto* brow = new QHBoxLayout();
        auto* add_btn = new QPushButton("Add Removal Interval", box);
        add_btn->setProperty("primary", true);
        auto* del_btn = new QPushButton("Remove Selected", box);
        brow->addWidget(add_btn, 1);
        brow->addWidget(del_btn);
        v->addLayout(brow);

        art_tbl_ = new QTableWidget(0, 4, box);
        art_tbl_->setHorizontalHeaderLabels({"Start (min)", "End (min)", "Dur (s)", "Note"});
        art_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        art_tbl_->setSelectionBehavior(QAbstractItemView::SelectRows);
        art_tbl_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        art_tbl_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        art_tbl_->setAlternatingRowColors(true);
        art_tbl_->setMinimumHeight(92);
        art_tbl_->setMaximumHeight(130);
        v->addWidget(art_tbl_);

        connect(add_btn, &QPushButton::clicked, this, &PageDataQc::addArtifactInterval);
        connect(del_btn, &QPushButton::clicked, this, &PageDataQc::removeSelectedArtifacts);
        llay->addWidget(box);
    }

    // Card 2: Signal Jump Correction
    {
        auto* box = new QGroupBox("2. Signal Jump Correction (Align Step to Baseline)", left_w);
        auto* v = new QVBoxLayout(box);
        v->setSpacing(6);

        auto* desc = new QLabel(
            "Runs AFTER Artifact Removal (uses post-splice time shown in 'After QC' view). Subtracts (Jump median - Baseline median) to align the jumped segment onto the baseline.",
            box);
        desc->setProperty("pageDesc", true);
        desc->setWordWrap(true);
        v->addWidget(desc);

        auto* f = new QFormLayout();
        f->setSpacing(6);

        auto* trow = new QHBoxLayout();
        trow->setSpacing(4);
        jmp_ch_combo_ = new QComboBox(box);
        jmp_ch_combo_->addItem("All Channels", "All");
        jmp_wl_combo_ = new QComboBox(box);
        jmp_wl_combo_->addItem("All Wavelengths", "All");
        trow->addWidget(jmp_ch_combo_, 1);
        trow->addWidget(jmp_wl_combo_, 1);
        f->addRow("Target:", trow);

        auto* brow_in = new QHBoxLayout();
        brow_in->setSpacing(4);
        jmp_base_start_spin_ = new QDoubleSpinBox(box);
        jmp_base_start_spin_->setRange(0.0, 1e9);
        jmp_base_start_spin_->setDecimals(3);
        jmp_base_start_spin_->setValue(0.0);
        jmp_base_end_spin_ = new QDoubleSpinBox(box);
        jmp_base_end_spin_->setRange(0.0, 1e9);
        jmp_base_end_spin_->setDecimals(3);
        jmp_base_end_spin_->setValue(1.0);
        jmp_base_unit_combo_ = make_time_unit_combo(box);
        jmp_base_unit_combo_->setProperty("prevUnit", "min");
        connect(jmp_base_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            if (updating_ui_) return;
            QString prev = jmp_base_unit_combo_->property("prevUnit").toString();
            QString next = jmp_base_unit_combo_->currentText();
            double factor = unit_to_min_factor(prev) / unit_to_min_factor(next);
            jmp_base_start_spin_->setValue(jmp_base_start_spin_->value() * factor);
            jmp_base_end_spin_->setValue(jmp_base_end_spin_->value() * factor);
            jmp_base_unit_combo_->setProperty("prevUnit", next);
        });
        brow_in->addWidget(jmp_base_start_spin_, 1);
        brow_in->addWidget(new QLabel("to", box));
        brow_in->addWidget(jmp_base_end_spin_, 1);
        brow_in->addWidget(jmp_base_unit_combo_);
        f->addRow("Baseline Window:", brow_in);

        auto* jrow_in = new QHBoxLayout();
        jrow_in->setSpacing(4);
        jmp_win_start_spin_ = new QDoubleSpinBox(box);
        jmp_win_start_spin_->setRange(0.0, 1e9);
        jmp_win_start_spin_->setDecimals(3);
        jmp_win_start_spin_->setValue(1.0);
        jmp_win_end_spin_ = new QDoubleSpinBox(box);
        jmp_win_end_spin_->setRange(0.0, 1e9);
        jmp_win_end_spin_->setDecimals(3);
        jmp_win_end_spin_->setValue(2.0);
        jmp_win_unit_combo_ = make_time_unit_combo(box);
        jmp_win_unit_combo_->setProperty("prevUnit", "min");
        connect(jmp_win_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
            if (updating_ui_) return;
            QString prev = jmp_win_unit_combo_->property("prevUnit").toString();
            QString next = jmp_win_unit_combo_->currentText();
            double factor = unit_to_min_factor(prev) / unit_to_min_factor(next);
            jmp_win_start_spin_->setValue(jmp_win_start_spin_->value() * factor);
            jmp_win_end_spin_->setValue(jmp_win_end_spin_->value() * factor);
            jmp_win_unit_combo_->setProperty("prevUnit", next);
        });
        jrow_in->addWidget(jmp_win_start_spin_, 1);
        jrow_in->addWidget(new QLabel("to", box));
        jrow_in->addWidget(jmp_win_end_spin_, 1);
        jrow_in->addWidget(jmp_win_unit_combo_);
        f->addRow("Jump Window:", jrow_in);

        jmp_to_end_chk_ = new QCheckBox("Extend shift to end of recording (permanent step)", box);
        jmp_to_end_chk_->setToolTip(
            "Unchecked: shift only inside Jump Window. Checked: measure post-jump stable level in Jump Window and shift all samples from Jump Start to end.");
        f->addRow("", jmp_to_end_chk_);
        v->addLayout(f);

        auto* brow = new QHBoxLayout();
        auto* add_btn = new QPushButton("Add Jump Correction", box);
        add_btn->setProperty("primary", true);
        auto* del_btn = new QPushButton("Remove Selected", box);
        brow->addWidget(add_btn, 1);
        brow->addWidget(del_btn);
        v->addLayout(brow);

        jmp_tbl_ = new QTableWidget(0, 4, box);
        jmp_tbl_->setHorizontalHeaderLabels({"Target", "Baseline (min)", "Jump (min)", "Scope"});
        jmp_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        jmp_tbl_->setSelectionBehavior(QAbstractItemView::SelectRows);
        jmp_tbl_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        jmp_tbl_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        jmp_tbl_->setAlternatingRowColors(true);
        jmp_tbl_->setMinimumHeight(92);
        jmp_tbl_->setMaximumHeight(130);
        v->addWidget(jmp_tbl_);

        connect(add_btn, &QPushButton::clicked, this, &PageDataQc::addJumpCorrection);
        connect(del_btn, &QPushButton::clicked, this, &PageDataQc::removeSelectedJumps);
        llay->addWidget(box);
    }

    // Bottom Actions + Log
    {
        auto* act_box = new QGroupBox("QC Summary && Actions", left_w);
        auto* av = new QVBoxLayout(act_box);
        av->setSpacing(6);

        summary_lbl_ = new QLabel("No recording loaded.", act_box);
        summary_lbl_->setWordWrap(true);
        summary_lbl_->setProperty("pageDesc", true);
        av->addWidget(summary_lbl_);

        auto* arow = new QHBoxLayout();
        apply_btn_ = new QPushButton("Apply && Save QC", act_box);
        apply_btn_->setProperty("primary", true);
        apply_btn_->setEnabled(false);
        clear_btn_ = new QPushButton("Clear All QC", act_box);
        clear_btn_->setEnabled(false);
        arow->addWidget(apply_btn_, 2);
        arow->addWidget(clear_btn_, 1);
        av->addLayout(arow);

        qc_log_ = new QPlainTextEdit(act_box);
        qc_log_->setReadOnly(true);
        qc_log_->setMinimumHeight(70);
        qc_log_->setMaximumHeight(110);
        av->addWidget(qc_log_);

        connect(apply_btn_, &QPushButton::clicked, this, &PageDataQc::applyQcAndSave);
        connect(clear_btn_, &QPushButton::clicked, this, &PageDataQc::clearAllQc);
        llay->addWidget(act_box);
    }
    llay->addStretch(1);

    left_scroll->setWidget(left_w);
    splitter->addWidget(left_scroll);

    // RIGHT: Interactive Before/After QC Preview
    auto* right_w = new QWidget(splitter);
    auto* rlay = new QVBoxLayout(right_w);
    rlay->setContentsMargins(6, 0, 0, 0);
    rlay->setSpacing(6);

    auto* ptop = new QHBoxLayout();
    ptop->setSpacing(6);
    preview_ch_combo_ = new QComboBox(right_w);
    view_mode_combo_ = new QComboBox(right_w);
    view_mode_combo_->addItem("Before vs After QC", "compare");
    view_mode_combo_->addItem("Original + QC Regions", "original");
    view_mode_combo_->addItem("After QC Only", "after");

    pick_target_combo_ = new QComboBox(right_w);
    pick_target_combo_->addItem("Artifact Range", "artifact");
    pick_target_combo_->addItem("Jump Baseline", "jump_base");
    pick_target_combo_->addItem("Jump Window", "jump_win");

    x_unit_combo_ = new QComboBox(right_w);
    x_unit_combo_->addItem("Auto", "auto");
    x_unit_combo_->addItem("s", "s");
    x_unit_combo_->addItem("min", "min");
    x_unit_combo_->addItem("h", "h");
    x_unit_combo_->setFixedWidth(112);

    auto* reset_btn = new QPushButton("Reset View", right_w);

    ptop->addWidget(new QLabel("Channel:", right_w));
    ptop->addWidget(preview_ch_combo_);
    ptop->addWidget(new QLabel("View:", right_w));
    ptop->addWidget(view_mode_combo_);
    ptop->addWidget(new QLabel("Shift+Click ->", right_w));
    ptop->addWidget(pick_target_combo_);
    ptop->addStretch(1);
    ptop->addWidget(new QLabel("X Unit:", right_w));
    ptop->addWidget(x_unit_combo_);
    ptop->addWidget(reset_btn);
    rlay->addLayout(ptop);

    plot_view_ = new ScrollablePlotView(right_w);
    plot_view_->canvas()->setXUnit("min");
    rlay->addWidget(plot_view_, 1);

    splitter->addWidget(right_w);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    connect(next_btn, &QPushButton::clicked, this, [this]() {
        if (raw_recording_) emit qcUpdated(qc_config_, true);
        emit goToSingleTrace();
    });
    connect(preview_ch_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (!updating_ui_) refreshPlot(false);
    });
    connect(view_mode_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (!updating_ui_) refreshPlot(false);
    });
    connect(pick_target_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        pick_next_is_end_ = false;
    });
    connect(x_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        if (!updating_ui_) refreshPlot(true);
    });
    connect(reset_btn, &QPushButton::clicked, plot_view_->canvas(), &SciPlotCanvas::restoreInitialView);
    connect(plot_view_->canvas(), &SciPlotCanvas::timePicked, this, [this](double x_disp) {
        double x_min = std::max(0.0, x_disp * time_unit_seconds_per_unit(active_x_unit_) / 60.0);
        QString tgt = pick_target_combo_->currentData().toString();
        auto assign_pair = [&](QDoubleSpinBox* s, QDoubleSpinBox* e, const QComboBox* ucb) {
            double v = minToSpin(x_min, ucb);
            if (!pick_next_is_end_) {
                s->setValue(v);
                if (e->value() <= v) e->setValue(v + minToSpin(0.5, ucb));
                pick_next_is_end_ = true;
            } else {
                if (v < s->value()) {
                    double old_s = s->value();
                    s->setValue(v);
                    e->setValue(old_s);
                } else {
                    e->setValue(v);
                }
                pick_next_is_end_ = false;
            }
        };
        if (tgt == "artifact") assign_pair(art_start_spin_, art_end_spin_, art_unit_combo_);
        else if (tgt == "jump_base") assign_pair(jmp_base_start_spin_, jmp_base_end_spin_, jmp_base_unit_combo_);
        else assign_pair(jmp_win_start_spin_, jmp_win_end_spin_, jmp_win_unit_combo_);
    });
}

void PageDataQc::setDarkMode(bool dark) {
    dark_mode_ = dark;
    if (plot_view_) plot_view_->setDarkMode(dark);
}

void PageDataQc::clearSession() {
    raw_recording_.reset();
    raw_markers_.clear();
    qc_config_ = RwdDataQcConfig{};
    preview_result_.reset();
    art_tbl_->setRowCount(0);
    jmp_tbl_->setRowCount(0);
    qc_log_->clear();
    summary_lbl_->setText("No recording loaded.");
    apply_btn_->setEnabled(false);
    clear_btn_->setEnabled(false);
    if (plot_view_) plot_view_->canvas()->setPanels({});
}

void PageDataQc::setSession(const SessionState& st) {
    updating_ui_ = true;
    clearSession();
    raw_recording_ = st.recording;
    raw_markers_ = st.working_markers;
    qc_config_ = st.qc_config;
    apply_btn_->setEnabled(true);
    clear_btn_->setEnabled(true);
    populateChannelSelectors();
    updating_ui_ = false;

    recomputePreview();
    refreshTables();
    refreshPlot(false);
}

void PageDataQc::setWorkingMarkers(const std::vector<RwdMarker>& raw_markers) {
    raw_markers_ = raw_markers;
    if (!raw_recording_) return;
    recomputePreview();
    refreshPlot(true);
}

void PageDataQc::populateChannelSelectors() {
    preview_ch_combo_->clear();
    jmp_ch_combo_->clear();
    jmp_wl_combo_->clear();
    jmp_ch_combo_->addItem("All Channels", "All");
    jmp_wl_combo_->addItem("All Wavelengths", "All");
    if (!raw_recording_) return;

    std::vector<std::string> all_wls;
    for (const auto& ch : raw_recording_->channel_names) {
        QString qch = QString::fromStdString(ch);
        preview_ch_combo_->addItem(qch);
        jmp_ch_combo_->addItem(qch, qch);
        if (raw_recording_->channel_wavelengths.count(ch)) {
            for (const auto& wl : raw_recording_->channel_wavelengths.at(ch)) {
                if (std::find(all_wls.begin(), all_wls.end(), wl) == all_wls.end()) {
                    all_wls.push_back(wl);
                }
            }
        }
    }
    for (const auto& wl : all_wls) {
        QString qwl = QString::fromStdString(wl);
        jmp_wl_combo_->addItem(qwl + " nm", qwl);
    }
}

double PageDataQc::spinToMin(double val, const QComboBox* unit_cb) const {
    return val * unit_to_min_factor(unit_cb ? unit_cb->currentText() : "min");
}

double PageDataQc::minToSpin(double val_min, const QComboBox* unit_cb) const {
    return val_min / unit_to_min_factor(unit_cb ? unit_cb->currentText() : "min");
}

void PageDataQc::addArtifactInterval() {
    if (!raw_recording_) return;
    double a = spinToMin(art_start_spin_->value(), art_unit_combo_);
    double b = spinToMin(art_end_spin_->value(), art_unit_combo_);
    if (!(std::isfinite(a) && std::isfinite(b) && b > a)) {
        QMessageBox::warning(this, "Invalid Interval", "Artifact removal End must be greater than Start.");
        return;
    }
    RwdDataQcConfig trial = qc_config_;
    trial.artifact_removals.push_back({a, b, art_note_edit_->text().trimmed().toStdString()});
    try {
        auto check = apply_data_qc(*raw_recording_, raw_markers_, trial);
        qc_config_ = std::move(trial);
        preview_result_ = std::move(check);
    } catch (const std::exception& e) {
        QMessageBox::warning(this, "Artifact Removal Error", e.what());
        return;
    }
    refreshTables();
    refreshPlot(true);
    emit qcUpdated(qc_config_, false);
}

void PageDataQc::removeSelectedArtifacts() {
    auto rows = art_tbl_->selectionModel()->selectedRows();
    if (rows.empty()) return;
    std::vector<int> idxs;
    for (const auto& r : rows) idxs.push_back(r.row());
    std::sort(idxs.rbegin(), idxs.rend());
    for (int idx : idxs) {
        if (idx >= 0 && idx < static_cast<int>(qc_config_.artifact_removals.size())) {
            qc_config_.artifact_removals.erase(qc_config_.artifact_removals.begin() + idx);
        }
    }
    recomputePreview();
    refreshTables();
    refreshPlot(true);
    emit qcUpdated(qc_config_, false);
}

void PageDataQc::addJumpCorrection() {
    if (!raw_recording_) return;
    double b0 = spinToMin(jmp_base_start_spin_->value(), jmp_base_unit_combo_);
    double b1 = spinToMin(jmp_base_end_spin_->value(), jmp_base_unit_combo_);
    double j0 = spinToMin(jmp_win_start_spin_->value(), jmp_win_unit_combo_);
    double j1 = spinToMin(jmp_win_end_spin_->value(), jmp_win_unit_combo_);
    if (!(std::isfinite(b0) && std::isfinite(b1) && b1 > b0)) {
        QMessageBox::warning(this, "Invalid Baseline Window", "Baseline End must be greater than Baseline Start.");
        return;
    }
    if (!(std::isfinite(j0) && std::isfinite(j1) && j1 > j0)) {
        QMessageBox::warning(this, "Invalid Jump Window", "Jump End must be greater than Jump Start.");
        return;
    }
    SignalJumpCorrection jc;
    jc.channel = jmp_ch_combo_->currentData().toString().toStdString();
    jc.wavelength = jmp_wl_combo_->currentData().toString().toStdString();
    jc.baseline_start_min = b0;
    jc.baseline_end_min = b1;
    jc.jump_start_min = j0;
    jc.jump_end_min = j1;
    jc.apply_to_end = jmp_to_end_chk_->isChecked();

    qc_config_.jump_corrections.push_back(std::move(jc));
    recomputePreview();
    refreshTables();
    refreshPlot(true);
    emit qcUpdated(qc_config_, false);
}

void PageDataQc::removeSelectedJumps() {
    auto rows = jmp_tbl_->selectionModel()->selectedRows();
    if (rows.empty()) return;
    std::vector<int> idxs;
    for (const auto& r : rows) idxs.push_back(r.row());
    std::sort(idxs.rbegin(), idxs.rend());
    for (int idx : idxs) {
        if (idx >= 0 && idx < static_cast<int>(qc_config_.jump_corrections.size())) {
            qc_config_.jump_corrections.erase(qc_config_.jump_corrections.begin() + idx);
        }
    }
    recomputePreview();
    refreshTables();
    refreshPlot(true);
    emit qcUpdated(qc_config_, false);
}

void PageDataQc::clearAllQc() {
    if (!raw_recording_) return;
    qc_config_ = RwdDataQcConfig{};
    recomputePreview();
    refreshTables();
    refreshPlot(false);
    emit qcUpdated(qc_config_, true);
}

void PageDataQc::applyQcAndSave() {
    if (!raw_recording_) return;
    recomputePreview();
    refreshTables();
    refreshPlot(true);
    emit qcUpdated(qc_config_, true);
    qc_log_->appendPlainText("Applied Data QC to Single Trace Analysis & saved to .aafpa session.");
}

void PageDataQc::recomputePreview() {
    preview_result_.reset();
    qc_log_->clear();
    if (!raw_recording_) {
        summary_lbl_->setText("No recording loaded.");
        return;
    }
    try {
        preview_result_ = apply_data_qc(*raw_recording_, raw_markers_, qc_config_);
        double orig_dur = raw_recording_->time_min.empty() ? 0.0 : (raw_recording_->time_min.back() - raw_recording_->time_min.front());
        double new_dur = preview_result_->recording.time_min.empty() ? 0.0 : (preview_result_->recording.time_min.back() - preview_result_->recording.time_min.front());
        summary_lbl_->setText(
            QString("Original: %1 min (%2 pts) -> After QC: %3 min (%4 pts) | %5 removal(s), %6 jump fix(es)")
                .arg(orig_dur, 0, 'f', 2)
                .arg(raw_recording_->time_min.size())
                .arg(new_dur, 0, 'f', 2)
                .arg(preview_result_->recording.time_min.size())
                .arg(qc_config_.artifact_removals.size())
                .arg(qc_config_.jump_corrections.size()));
        for (const auto& line : preview_result_->log_notes) {
            qc_log_->appendPlainText(QString::fromStdString(line));
        }
        if (qc_config_.empty()) {
            qc_log_->appendPlainText("No QC operations configured. Raw recording passes directly to Bleaching Correction.");
        }
    } catch (const std::exception& e) {
        summary_lbl_->setText(QString("QC Preview Error: %1").arg(e.what()));
        qc_log_->appendPlainText(QString("[ERROR] %1").arg(e.what()));
    }
}

void PageDataQc::refreshTables() {
    art_tbl_->setRowCount(static_cast<int>(qc_config_.artifact_removals.size()));
    for (size_t i = 0; i < qc_config_.artifact_removals.size(); ++i) {
        const auto& a = qc_config_.artifact_removals[i];
        art_tbl_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::number(a.start_min, 'f', 3)));
        art_tbl_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(QString::number(a.end_min, 'f', 3)));
        art_tbl_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(QString::number((a.end_min - a.start_min) * 60.0, 'f', 1)));
        art_tbl_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(QString::fromStdString(a.note)));
    }

    jmp_tbl_->setRowCount(static_cast<int>(qc_config_.jump_corrections.size()));
    for (size_t i = 0; i < qc_config_.jump_corrections.size(); ++i) {
        const auto& j = qc_config_.jump_corrections[i];
        QString tgt = QString("%1 / %2").arg(QString::fromStdString(j.channel), QString::fromStdString(j.wavelength));
        QString base_s = QString("%1-%2").arg(j.baseline_start_min, 0, 'f', 2).arg(j.baseline_end_min, 0, 'f', 2);
        QString jmp_s = QString("%1-%2").arg(j.jump_start_min, 0, 'f', 2).arg(j.jump_end_min, 0, 'f', 2);
        QString scope = j.apply_to_end ? "To End" : "Window";
        jmp_tbl_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(tgt));
        jmp_tbl_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(base_s));
        jmp_tbl_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(jmp_s));
        jmp_tbl_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(scope));
    }
}

void PageDataQc::refreshPlot(bool preserve_zoom) {
    if (!raw_recording_) return;
    std::string ch = preview_ch_combo_->currentText().toStdString();
    if (!raw_recording_->channel_wavelengths.count(ch)) return;

    double span_s = raw_recording_->time_s.empty() ? 0.0 : (raw_recording_->time_s.back() - raw_recording_->time_s.front());
    QString auto_u = choose_auto_time_unit(span_s);
    x_unit_combo_->setItemText(0, QString("Auto (%1)").arg(auto_u));
    QString mode = x_unit_combo_->currentData().toString();
    QString target_u = (mode == "auto") ? auto_u : mode;
    QString prev_u = active_x_unit_;
    bool unit_changed = (target_u != prev_u);
    auto [prev_l, prev_r] = plot_view_->canvas()->currentXRange();

    QString vmode = view_mode_combo_->currentData().toString();
    bool show_orig = (vmode == "original" || vmode == "compare" || qc_config_.empty());
    bool show_after = ((vmode == "after" || vmode == "compare") && preview_result_.has_value() && !qc_config_.empty());
    if (vmode == "after" && preview_result_.has_value()) {
        show_orig = false;
        show_after = true;
    }

    const auto& wls = raw_recording_->channel_wavelengths.at(ch);
    std::vector<PlotPanelSpec> panels;

    auto add_art_regions = [&](PlotPanelSpec& p) {
        for (const auto& a : qc_config_.artifact_removals) {
            p.regions.push_back({a.start_min, a.end_min, QColor(239, 68, 68, 55), QColor(220, 38, 38, 190), "Remove"});
        }
    };
    auto add_jump_regions = [&](PlotPanelSpec& p, const std::string& wl) {
        for (const auto& j : qc_config_.jump_corrections) {
            bool ch_ok = (j.channel.empty() || j.channel == "All" || j.channel == ch);
            bool wl_ok = (j.wavelength.empty() || j.wavelength == "All" || j.wavelength == wl);
            if (!ch_ok || !wl_ok) continue;
            p.regions.push_back({j.baseline_start_min, j.baseline_end_min, QColor(14, 165, 233, 45), QColor(2, 132, 199, 180), "Base"});
            p.regions.push_back({j.jump_start_min, j.jump_end_min, QColor(245, 158, 11, 50), QColor(217, 119, 6, 190), "Jump"});
        }
    };

    for (const auto& wl : wls) {
        std::string col = ch + "-" + wl;
        if (show_orig && raw_recording_->columns.count(col)) {
            PlotPanelSpec p;
            p.title = QString("Original %1 - %2 nm").arg(QString::fromStdString(ch), QString::fromStdString(wl));
            p.y_label = "Raw Counts";
            p.series.push_back({QString("Orig %1").arg(QString::fromStdString(wl)),
                                raw_recording_->time_min, raw_recording_->columns.at(col), {}, wl_color_qc(wl), 1.3});
            add_art_regions(p);
            if (qc_config_.artifact_removals.empty()) {
                add_jump_regions(p, wl);
            }
            for (const auto& m : raw_markers_) {
                PlotVLine vl;
                vl.x = m.time_min;
                vl.x_end = (m.duration_s > 0.0) ? (m.time_min + m.duration_s / 60.0) : m.time_min;
                vl.color = QColor(148, 163, 184, 140);
                vl.line_width = 1.0;
                p.vlines.push_back(vl);
            }
            rescale_panel_x_unit(p, "min", target_u);
            panels.push_back(std::move(p));
        }

        if (show_after && preview_result_->recording.columns.count(col)) {
            PlotPanelSpec p;
            p.title = QString("After QC %1 - %2 nm (Spliced & Jump-Corrected)")
                          .arg(QString::fromStdString(ch), QString::fromStdString(wl));
            p.y_label = "QC Counts";
            p.series.push_back({QString("QC %1").arg(QString::fromStdString(wl)),
                                preview_result_->recording.time_min, preview_result_->recording.columns.at(col), {}, wl_color_qc(wl), 1.5});
            add_jump_regions(p, wl);
            for (double st_min : preview_result_->splice_times_min) {
                PlotVLine sl;
                sl.x = st_min;
                sl.x_end = st_min;
                sl.color = QColor(148, 163, 184, 210);
                sl.pen_style = Qt::DashLine;
                sl.line_width = 1.3;
                sl.label = "Splice";
                p.vlines.push_back(sl);
            }
            for (const auto& m : preview_result_->working_markers) {
                PlotVLine vl;
                vl.x = m.time_min;
                vl.x_end = (m.duration_s > 0.0) ? (m.time_min + m.duration_s / 60.0) : m.time_min;
                vl.color = QColor(239, 68, 68, 150);
                vl.line_width = 1.0;
                p.vlines.push_back(vl);
            }
            rescale_panel_x_unit(p, "min", target_u);
            panels.push_back(std::move(p));
        }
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

} // namespace aaplot

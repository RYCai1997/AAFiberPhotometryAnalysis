#include "ui/page_spont_events.hpp"

#include "core/csv_io.hpp"
#include "plotting/figure_exporter.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFont>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QFrame>
#include <QHeaderView>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStringList>
#include <QTableWidget>
#include <QSplitter>
#include <QTime>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <fstream>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace aaplot {
namespace {

QColor source_color(const std::string& source) {
    if (source == "410") return QColor(139, 92, 246);
    if (source == "ratio") return QColor(245, 158, 11);
    if (source == "470") return QColor(14, 165, 233);
    return QColor(13, 148, 136);
}

QString fmt_double(double v, int prec = 3) {
    if (!std::isfinite(v)) return QStringLiteral("n/a");
    return QString::number(v, 'f', prec);
}

} // namespace

PageSpontEvents::PageSpontEvents(QWidget* parent) : QWidget(parent) {
    buildUi();
    prep_poll_ = new QTimer(this);
    prep_poll_->setInterval(150);
    connect(prep_poll_, &QTimer::timeout, this, &PageSpontEvents::pollPrepare);
    updateAvailability();
}

PageSpontEvents::~PageSpontEvents() {
    if (prep_cancel_) prep_cancel_->store(true);
    if (prep_future_.valid()) prep_future_.wait();
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------

void PageSpontEvents::buildUi() {
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    root->addWidget(splitter, 1);

    // --- left: controls (scrollable) + fixed action footer ---
    auto* left_panel = new QWidget(splitter);
    left_panel->setMinimumWidth(370);
    left_panel->setMaximumWidth(480);
    auto* left_panel_lay = new QVBoxLayout(left_panel);
    left_panel_lay->setContentsMargins(0, 0, 0, 0);
    left_panel_lay->setSpacing(6);

    auto* left_scroll = new QScrollArea(left_panel);
    left_scroll->setWidgetResizable(true);
    left_scroll->setFrameShape(QFrame::NoFrame);
    left_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* left = new QWidget(left_scroll);
    auto* lv = new QVBoxLayout(left);
    lv->setContentsMargins(2, 2, 8, 2);
    lv->setSpacing(10);

    auto* title = new QLabel(tr("5. Spontaneous Events"), left);
    title->setProperty("pageHeader", true);
    lv->addWidget(title);
    auto* desc = new QLabel(
        tr("Finds stimulus-free transients: sliding local baseline and local SD, "
           "n x SD thresholding, onset/peak/offset segmentation, and peri-event averaging."),
        left);
    desc->setProperty("pageDesc", true);
    desc->setWordWrap(true);
    lv->addWidget(desc);

    // Recording + signal source
    auto* rec_box = new QGroupBox(tr("Recording && Signal"), left);
    auto* rec_lay = new QVBoxLayout(rec_box);
    recording_label_ = new QLabel(tr("No recording loaded."), rec_box);
    recording_label_->setWordWrap(true);
    rec_lay->addWidget(recording_label_);

    auto* sig_form = new QFormLayout();
    sig_form->setContentsMargins(0, 4, 0, 0);
    sig_form->setSpacing(6);
    channel_combo_ = new QComboBox(rec_box);
    source_combo_ = new QComboBox(rec_box);
    sig_form->addRow(tr("Channel"), channel_combo_);
    sig_form->addRow(tr("Signal"), source_combo_);
    rec_lay->addLayout(sig_form);

    auto* adv_label = new QLabel(tr("Preprocessing (used only when no session config exists)"), rec_box);
    adv_label->setProperty("pageDesc", true);
    rec_lay->addWidget(adv_label);
    auto* adv_form = new QFormLayout();
    adv_form->setContentsMargins(0, 0, 0, 0);
    adv_form->setSpacing(6);
    analysis_wl_combo_ = new QComboBox(rec_box);
    reference_wl_combo_ = new QComboBox(rec_box);
    combine_combo_ = new QComboBox(rec_box);
    combine_combo_->addItem(tr("Regression"), QStringLiteral("Regression"));
    combine_combo_->addItem(tr("Ratio"), QStringLiteral("Ratio"));
    adv_form->addRow(tr("Analysis nm"), analysis_wl_combo_);
    adv_form->addRow(tr("Reference nm"), reference_wl_combo_);
    adv_form->addRow(tr("Combine"), combine_combo_);
    rec_lay->addLayout(adv_form);
    lv->addWidget(rec_box);

    // Single-event preview: the same transient seen in 470, 410 and ratio.
    // Kept right under the recording info so the event browser stays on screen
    // without scrolling the parameter column.
    auto* prev_box = new QGroupBox(tr("Single event preview"), left);
    auto* prev_form = new QFormLayout(prev_box);
    prev_form->setSpacing(6);
    preview_event_spin_ = new QSpinBox(prev_box);
    preview_event_spin_->setRange(1, 1);
    preview_event_spin_->setValue(1);
    preview_event_spin_->setMaximumWidth(90);
    {
        auto* row = new QWidget(prev_box);
        auto* hl = new QHBoxLayout(row);
        hl->setContentsMargins(0, 0, 0, 0);
        hl->setSpacing(4);
        auto* prev_btn = new QPushButton(tr("<"), row);
        prev_btn->setFixedWidth(28);
        auto* next_btn = new QPushButton(tr(">"), row);
        next_btn->setFixedWidth(28);
        hl->addWidget(prev_btn);
        hl->addWidget(preview_event_spin_, 1);
        hl->addWidget(next_btn);
        connect(prev_btn, &QPushButton::clicked, this, [this]() {
            preview_event_spin_->setValue(preview_event_spin_->value() - 1);
        });
        connect(next_btn, &QPushButton::clicked, this, [this]() {
            preview_event_spin_->setValue(preview_event_spin_->value() + 1);
        });
        prev_form->addRow(tr("Event #"), row);
    }
    preview_window_spin_ = new QDoubleSpinBox(prev_box);
    preview_window_spin_->setRange(1.0, 300.0);
    preview_window_spin_->setDecimals(1);
    preview_window_spin_->setSuffix(tr(" s"));
    preview_window_spin_->setValue(15.0);
    prev_form->addRow(tr("Half window (±)"), preview_window_spin_);
    preview_info_label_ = new QLabel(tr("Detect events to preview one transient in all three signals."), prev_box);
    preview_info_label_->setWordWrap(true);
    prev_form->addRow(preview_info_label_);
    preview_only_check_ = new QCheckBox(tr("Show only these three preview panels"), prev_box);
    preview_only_check_->setToolTip(tr("Hides the whole-recording trace and the peri-event panels so the "
                                       "470 / 410 / ratio previews fit on one screen."));
    prev_form->addRow(preview_only_check_);
    lv->addWidget(prev_box);

    // Detection parameters
    auto* det_box = new QGroupBox(tr("Detection"), left);
    auto* det_form = new QFormLayout(det_box);
    det_form->setSpacing(6);
    n_sd_spin_ = new QDoubleSpinBox(det_box);
    n_sd_spin_->setRange(0.5, 20.0);
    n_sd_spin_->setSingleStep(0.5);
    n_sd_spin_->setDecimals(2);
    n_sd_spin_->setValue(3.0);
    det_form->addRow(tr("Threshold (x SD)"), n_sd_spin_);

    baseline_window_spin_ = new QDoubleSpinBox(det_box);
    baseline_window_spin_->setRange(2.0, 900.0);
    baseline_window_spin_->setSingleStep(5.0);
    baseline_window_spin_->setDecimals(1);
    baseline_window_spin_->setSuffix(tr(" s"));
    baseline_window_spin_->setValue(30.0);
    det_form->addRow(tr("Baseline window"), baseline_window_spin_);

    stat_combo_ = new QComboBox(det_box);
    stat_combo_->addItem(tr("Robust (median + MAD)"), 1);
    stat_combo_->addItem(tr("Mean + SD"), 0);
    det_form->addRow(tr("Baseline statistic"), stat_combo_);

    smooth_spin_ = new QDoubleSpinBox(det_box);
    smooth_spin_->setRange(0.0, 20.0);
    smooth_spin_->setSingleStep(0.05);
    smooth_spin_->setDecimals(2);
    smooth_spin_->setSuffix(tr(" s"));
    smooth_spin_->setValue(0.20);
    det_form->addRow(tr("Smoothing"), smooth_spin_);

    min_iei_spin_ = new QDoubleSpinBox(det_box);
    min_iei_spin_->setRange(0.0, 300.0);
    min_iei_spin_->setSingleStep(0.5);
    min_iei_spin_->setDecimals(2);
    min_iei_spin_->setSuffix(tr(" s"));
    min_iei_spin_->setValue(2.0);
    det_form->addRow(tr("Min inter-event"), min_iei_spin_);

    max_width_spin_ = new QDoubleSpinBox(det_box);
    max_width_spin_->setRange(1.0, 600.0);
    max_width_spin_->setSingleStep(1.0);
    max_width_spin_->setDecimals(1);
    max_width_spin_->setSuffix(tr(" s"));
    max_width_spin_->setValue(30.0);
    det_form->addRow(tr("Max event width"), max_width_spin_);

    min_amp_spin_ = new QDoubleSpinBox(det_box);
    min_amp_spin_->setRange(0.0, 1000.0);
    min_amp_spin_->setSingleStep(0.5);
    min_amp_spin_->setDecimals(2);
    min_amp_spin_->setSuffix(tr(" %"));
    min_amp_spin_->setValue(0.0);
    det_form->addRow(tr("Min amplitude"), min_amp_spin_);

    direction_combo_ = new QComboBox(det_box);
    direction_combo_->addItem(tr("Upward (increase)"), 0);
    direction_combo_->addItem(tr("Downward (decrease)"), 1);
    det_form->addRow(tr("Direction"), direction_combo_);
    lv->addWidget(det_box);

    // Stimulus markers (avoid counting evoked responses as spontaneous)
    auto* marker_box = new QGroupBox(tr("Stimulus markers"), left);
    auto* marker_form = new QFormLayout(marker_box);
    marker_form->setSpacing(6);
    marker_exclude_check_ = new QCheckBox(tr("Ignore windows around markers"), marker_box);
    marker_exclude_check_->setChecked(true);
    marker_form->addRow(marker_exclude_check_);
    marker_pre_spin_ = new QDoubleSpinBox(marker_box);
    marker_pre_spin_->setRange(0.0, 600.0);
    marker_pre_spin_->setSingleStep(1.0);
    marker_pre_spin_->setDecimals(1);
    marker_pre_spin_->setSuffix(tr(" s"));
    marker_pre_spin_->setValue(5.0);
    marker_form->addRow(tr("Before marker"), marker_pre_spin_);
    marker_post_spin_ = new QDoubleSpinBox(marker_box);
    marker_post_spin_->setRange(0.0, 1200.0);
    marker_post_spin_->setSingleStep(5.0);
    marker_post_spin_->setDecimals(1);
    marker_post_spin_->setSuffix(tr(" s"));
    marker_post_spin_->setValue(30.0);
    marker_form->addRow(tr("After marker"), marker_post_spin_);
    marker_info_label_ = new QLabel(tr("No markers in this recording."), marker_box);
    marker_info_label_->setWordWrap(true);
    marker_form->addRow(marker_info_label_);
    lv->addWidget(marker_box);

    // Peri-event
    auto* peri_box = new QGroupBox(tr("Peri-event window"), left);
    auto* peri_form = new QFormLayout(peri_box);
    peri_form->setSpacing(6);
    pre_spin_ = new QDoubleSpinBox(peri_box);
    pre_spin_->setRange(0.2, 120.0);
    pre_spin_->setDecimals(1);
    pre_spin_->setSuffix(tr(" s"));
    pre_spin_->setValue(5.0);
    peri_form->addRow(tr("Pre"), pre_spin_);
    post_spin_ = new QDoubleSpinBox(peri_box);
    post_spin_->setRange(0.2, 300.0);
    post_spin_->setDecimals(1);
    post_spin_->setSuffix(tr(" s"));
    post_spin_->setValue(10.0);
    peri_form->addRow(tr("Post"), post_spin_);
    peri_baseline_spin_ = new QDoubleSpinBox(peri_box);
    peri_baseline_spin_->setRange(0.0, 120.0);
    peri_baseline_spin_->setDecimals(1);
    peri_baseline_spin_->setSuffix(tr(" s"));
    peri_baseline_spin_->setValue(5.0);
    peri_form->addRow(tr("Trial baseline"), peri_baseline_spin_);
    align_combo_ = new QComboBox(peri_box);
    align_combo_->addItem(tr("Onset"), 0);
    align_combo_->addItem(tr("Peak"), 1);
    peri_form->addRow(tr("Align to"), align_combo_);
    lv->addWidget(peri_box);

    // Analysis window
    auto* win_box = new QGroupBox(tr("Analysis window"), left);
    auto* win_lay = new QVBoxLayout(win_box);
    win_lay->setSpacing(6);
    auto* win_grid = new QGridLayout();
    win_grid->setSpacing(6);
    window_start_spin_ = new QDoubleSpinBox(win_box);
    window_start_spin_->setRange(-100000.0, 100000.0);
    window_start_spin_->setDecimals(3);
    window_start_spin_->setSuffix(tr(" min"));
    window_end_spin_ = new QDoubleSpinBox(win_box);
    window_end_spin_->setRange(-100000.0, 100000.0);
    window_end_spin_->setDecimals(3);
    window_end_spin_->setSuffix(tr(" min"));
    win_grid->addWidget(new QLabel(tr("Start"), win_box), 0, 0);
    win_grid->addWidget(window_start_spin_, 0, 1);
    win_grid->addWidget(new QLabel(tr("End"), win_box), 1, 0);
    win_grid->addWidget(window_end_spin_, 1, 1);
    win_lay->addLayout(win_grid);
    auto* full_button = new QPushButton(tr("Full recording"), win_box);
    win_lay->addWidget(full_button);
    region_edit_check_ = new QCheckBox(tr("Select range by dragging on the trace"), win_box);
    win_lay->addWidget(region_edit_check_);
    lv->addWidget(win_box);

    // Amplitude / interval split table
    auto* bin_box = new QGroupBox(tr("Amplitude / interval split"), left);
    auto* bin_lay = new QVBoxLayout(bin_box);
    bin_lay->setSpacing(6);
    bin_lay->addWidget(new QLabel(tr("Events grouped into quartile bins of amplitude and of inter-event interval."), bin_box));
    bin_table_ = new QTableWidget(0, 6, bin_box);
    bin_table_->setHorizontalHeaderLabels({tr("Group"), tr("Range"), tr("n"), tr("Amp %"), tr("Width s"), tr("IEI s")});
    bin_table_->verticalHeader()->setVisible(false);
    bin_table_->horizontalHeader()->setStretchLastSection(true);
    bin_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    bin_table_->setSelectionMode(QAbstractItemView::NoSelection);
    bin_table_->setMinimumHeight(150);
    bin_table_->setMaximumHeight(210);
    bin_lay->addWidget(bin_table_);
    lv->addWidget(bin_box);

    // Actions (fixed footer, always visible)
    auto* footer = new QWidget(left_panel);
    auto* fv = new QVBoxLayout(footer);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->setSpacing(6);

    prepare_button_ = new QPushButton(tr("Preprocess && Detect"), footer);
    prepare_button_->setProperty("primary", true);
    detect_button_ = new QPushButton(tr("Detect events"), footer);
    export_button_ = new QPushButton(tr("Export results..."), footer);
    fv->addWidget(prepare_button_);
    auto* row = new QHBoxLayout();
    row->addWidget(detect_button_);
    row->addWidget(export_button_);
    fv->addLayout(row);

    status_label_ = new QLabel(tr("Ready."), footer);
    status_label_->setProperty("pageDesc", true);
    status_label_->setWordWrap(true);
    fv->addWidget(status_label_);

    log_view_ = new QPlainTextEdit(footer);
    log_view_->setReadOnly(true);
    log_view_->setMaximumBlockCount(400);
    log_view_->setMinimumHeight(80);
    log_view_->setMaximumHeight(120);
    fv->addWidget(log_view_);
    lv->addStretch(1);

    left_scroll->setWidget(left);
    left_panel_lay->addWidget(left_scroll, 1);
    left_panel_lay->addWidget(footer);
    splitter->addWidget(left_panel);

    // --- right: plots ---
    auto* right = new QWidget(splitter);
    auto* rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(8);

    summary_label_ = new QLabel(tr("Load a recording and press Preprocess && Detect."), right);
    summary_label_->setWordWrap(true);
    summary_label_->setTextFormat(Qt::RichText);
    rv->addWidget(summary_label_);

    plot_view_ = new ScrollablePlotView(right);
    rv->addWidget(plot_view_, 1);

    hint_label_ = new QLabel(
        tr("Wheel: zoom | Alt+Wheel: zoom Y | Shift+Wheel: scroll | Drag: box zoom | Double-click: reset"),
        right);
    hint_label_->setProperty("pageDesc", true);
    rv->addWidget(hint_label_);

    splitter->addWidget(right);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({400, 1100});

    // --- connections ---
    connect(prepare_button_, &QPushButton::clicked, this, &PageSpontEvents::startPrepare);
    connect(detect_button_, &QPushButton::clicked, this, &PageSpontEvents::runDetection);
    connect(export_button_, &QPushButton::clicked, this, &PageSpontEvents::exportResults);
    connect(full_button, &QPushButton::clicked, this, &PageSpontEvents::resetWindowToFull);
    connect(source_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        applyDefaultDirection();
        rebuildSignal();
        runDetection();
    });
    connect(channel_combo_, &QComboBox::currentIndexChanged, this, [this](int) {
        populateWavelengthCombos();
        updateRecordingLabel();
        if (has_session_) startPrepare();
    });
    connect(n_sd_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(baseline_window_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(stat_combo_, &QComboBox::currentIndexChanged, this, [this](int) { runDetection(); });
    connect(smooth_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(min_iei_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(max_width_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(min_amp_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(direction_combo_, &QComboBox::currentIndexChanged, this, [this](int) { runDetection(); });
    connect(pre_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(post_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(peri_baseline_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(align_combo_, &QComboBox::currentIndexChanged, this, [this](int) { runDetection(); });
    connect(window_start_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(window_end_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(region_edit_check_, &QCheckBox::toggled, this, [this](bool) { refreshPlots(); });
    connect(preview_only_check_, &QCheckBox::toggled, this, [this](bool) { refreshPlots(); });
    connect(marker_exclude_check_, &QCheckBox::toggled, this, [this](bool) { runDetection(); });
    connect(marker_pre_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(marker_post_spin_, &QDoubleSpinBox::editingFinished, this, &PageSpontEvents::runDetection);
    connect(preview_event_spin_, &QSpinBox::valueChanged, this, [this](int) {
        updatePreview();
        refreshPlots();
        updateSummary();
    });
    connect(preview_window_spin_, &QDoubleSpinBox::editingFinished, this, [this]() {
        updatePreview();
        refreshPlots();
    });
    connect(plot_view_->canvas(), &SciPlotCanvas::regionsModified, this, &PageSpontEvents::onRegionModified);
}

// ---------------------------------------------------------------------------
// Session
// ---------------------------------------------------------------------------

void PageSpontEvents::setSession(const SessionState& state) {
    session_ = state;
    has_session_ = true;
    full_duration_min_ = 0.0;
    if (state.recording.time_min.size() > 1) {
        full_duration_min_ = state.recording.time_min.back();
    }

    populateChannels();
    populateWavelengthCombos();
    updateMarkerInfo();
    if (state.event_pre_s > 0.0) marker_pre_spin_->setValue(state.event_pre_s);
    if (state.event_post_s > 0.0) marker_post_spin_->setValue(state.event_post_s);
    if (state.has_saved_config) {
        const auto& cfg = state.processing_config;
        auto set_combo = [](QComboBox* combo, const std::string& value) {
            const int idx = combo->findData(QString::fromStdString(value));
            if (idx >= 0) combo->setCurrentIndex(idx);
        };
        set_combo(analysis_wl_combo_, cfg.analysis_wavelength);
        set_combo(reference_wl_combo_, cfg.reference_wavelength);
        set_combo(combine_combo_, canonical_combine_mode(cfg.combine_mode));
        set_combo(channel_combo_, cfg.source_channel);
    }
    updateRecordingLabel();
    updateAvailability();
    startPrepare();
}

void PageSpontEvents::clearSession() {
    if (prep_cancel_) prep_cancel_->store(true);
    session_ = SessionState{};
    has_session_ = false;
    processed_.reset();
    normalized_.reset();
    signal_ = SpontSignal{};
    result_ = SpontEventResult{};
    preview_ = SpontEventPreview{};
    preview_signals_.clear();
    has_result_ = false;
    full_duration_min_ = 0.0;
    if (plot_view_) plot_view_->canvas()->setPanels({}, false);
    if (summary_label_) summary_label_->setText(tr("No recording loaded."));
    if (recording_label_) recording_label_->setText(tr("No recording loaded."));
    if (status_label_) status_label_->setText(tr("Ready."));
    updateMarkerInfo();
    updateAvailability();
}

void PageSpontEvents::setDarkMode(bool dark) {
    dark_mode_ = dark;
    if (plot_view_) plot_view_->setDarkMode(dark);
    refreshPlots();
}

void PageSpontEvents::populateChannels() {
    const QString current = channel_combo_->currentData().isValid() ? channel_combo_->currentData().toString()
                                                                   : channel_combo_->currentText();
    channel_combo_->blockSignals(true);
    channel_combo_->clear();
    const auto& channels = session_.recording.channel_names;
    if (channels.empty()) {
        channel_combo_->addItem(QStringLiteral("CH1"), QStringLiteral("CH1"));
    } else {
        for (const auto& ch : channels) {
            channel_combo_->addItem(QString::fromStdString(ch), QString::fromStdString(ch));
        }
    }
    const int idx = channel_combo_->findText(current);
    if (idx >= 0) channel_combo_->setCurrentIndex(idx);
    channel_combo_->blockSignals(false);
}

void PageSpontEvents::populateWavelengthCombos() {
    std::vector<std::string> wls;
    const std::string channel = channel_combo_->currentData().isValid()
        ? channel_combo_->currentData().toString().toStdString()
        : channel_combo_->currentText().toStdString();
    const auto it = session_.recording.channel_wavelengths.find(channel);
    if (it != session_.recording.channel_wavelengths.end()) wls = it->second;
    if (wls.empty()) {
        const std::string prefix = channel + "-";
        for (const auto& kv : session_.recording.columns) {
            if (kv.first.rfind(prefix, 0) == 0) wls.push_back(kv.first.substr(prefix.size()));
        }
    }
    std::sort(wls.begin(), wls.end());
    wls.erase(std::unique(wls.begin(), wls.end()), wls.end());

    auto fill = [&](QComboBox* combo, bool allow_none, const std::string& prefer) {
        const QString cur = combo->currentData().toString();
        combo->blockSignals(true);
        combo->clear();
        for (const auto& wl : wls) combo->addItem(QString::fromStdString(wl), QString::fromStdString(wl));
        if (allow_none) combo->addItem(tr("None"), QStringLiteral("None"));
        int idx = combo->findData(cur);
        if (idx < 0) idx = combo->findData(QString::fromStdString(prefer));
        if (idx < 0 && combo->count() > 0) idx = allow_none ? combo->count() - 1 : 0;
        combo->setCurrentIndex(idx);
        combo->blockSignals(false);
    };
    fill(analysis_wl_combo_, false, "470");
    fill(reference_wl_combo_, true, "410");
}

void PageSpontEvents::populateSources() {
    const QString current = source_combo_->currentData().toString();
    source_combo_->blockSignals(true);
    source_combo_->clear();
    std::vector<std::string> wavelengths;
    if (processed_) {
        for (const auto& wl : processed_->wavelengths) wavelengths.push_back(wl);
    }
    if (wavelengths.empty() && has_session_) {
        const std::string channel = channel_combo_->currentData().isValid()
            ? channel_combo_->currentData().toString().toStdString()
            : channel_combo_->currentText().toStdString();
        if (const auto it = session_.recording.channel_wavelengths.find(channel);
            it != session_.recording.channel_wavelengths.end()) {
            for (const auto& wl : it->second) wavelengths.push_back(wl);
        }
    }
    for (const auto& wl : wavelengths) {
        source_combo_->addItem(QString::fromStdString(wl + " dF/F0"), QString::fromStdString(wl));
    }
    if (wavelengths.size() >= 2) {
        source_combo_->addItem(tr("Ratio dF/F0"), QStringLiteral("ratio"));
    }
    if (source_combo_->count() == 0) {
        source_combo_->addItem(QStringLiteral("470 dF/F0"), QStringLiteral("470"));
    }
    int idx = source_combo_->findData(current);
    if (idx < 0) {
        const std::string preferred = session_.has_saved_config
            ? session_.processing_config.analysis_wavelength
            : std::string();
        if (!preferred.empty()) idx = source_combo_->findData(QString::fromStdString(preferred));
    }
    if (idx < 0) idx = 0;
    source_combo_->setCurrentIndex(idx);
    source_combo_->blockSignals(false);
}

void PageSpontEvents::updateRecordingLabel() {
    if (!has_session_) {
        recording_label_->setText(tr("No recording loaded."));
        return;
    }
    const auto& rec = session_.recording;
    QString name = QString::fromStdString(rec.folder.filename().string());
    if (name.isEmpty()) name = QString::fromStdString(rec.source_file.filename().string());
    const double duration_min = rec.time_min.size() > 1 ? rec.time_min.back() : 0.0;
    QString text = tr("<b>%1</b><br/>Samples: %2 | Duration: %3 min")
                       .arg(name.isEmpty() ? tr("recording") : name)
                       .arg(static_cast<qulonglong>(rec.time_min.size()))
                       .arg(fmt_double(duration_min, 2));
    if (!processed_) {
        text += tr("<br/><i>Not preprocessed yet.</i>");
    }
    recording_label_->setText(text);
}

// ---------------------------------------------------------------------------
// Processing
// ---------------------------------------------------------------------------

void PageSpontEvents::startPrepare() {
    if (!has_session_) return;
    if (prep_future_.valid()) {
        if (prep_cancel_) prep_cancel_->store(true);
        return;
    }

    RwdProcessingConfig cfg = session_.processing_config;
    if (!session_.has_saved_config) {
        cfg = RwdProcessingConfig{};
        cfg.source_channel = channel_combo_->currentData().toString().toStdString();
        if (cfg.source_channel.empty()) cfg.source_channel = channel_combo_->currentText().toStdString();
    }
    const int wl_idx = analysis_wl_combo_->currentData().isValid() ? analysis_wl_combo_->currentIndex() : -1;
    auto combo_value = [](QComboBox* combo, const std::string& fallback) {
        if (combo->count() == 0) return fallback;
        const QVariant data = combo->currentData();
        if (!data.isValid()) return combo->currentText().toStdString();
        const std::string v = data.toString().toStdString();
        return v.empty() ? fallback : v;
    };
    cfg.analysis_wavelength = combo_value(analysis_wl_combo_, cfg.analysis_wavelength);
    cfg.reference_wavelength = combo_value(reference_wl_combo_, cfg.reference_wavelength);
    cfg.combine_mode = canonical_combine_mode(combo_value(combine_combo_, cfg.combine_mode));
    cfg.source_channel = combo_value(channel_combo_, cfg.source_channel);
    (void)wl_idx;

    // Full recording range so the analysis window can be chosen afterwards.
    if (!session_.recording.time_min.empty()) {
        cfg.range_start_min = session_.recording.time_min.front();
        cfg.range_end_min = session_.recording.time_min.back();
    }

    RwdNormConfig ncfg = session_.norm_config;
    if (!session_.has_saved_config || !(ncfg.baseline_end_min > ncfg.baseline_start_min)) {
        ncfg.baseline_start_min = cfg.range_start_min;
        const double span = std::max(0.5, (cfg.range_end_min - cfg.range_start_min) * 0.05);
        ncfg.baseline_end_min = cfg.range_start_min + std::min(span, 120.0);
        ncfg.zero_time_min.reset();
    }

    const RwdRecording rec = session_.recording;
    const auto fits = session_.saved_fits;
    auto markers = session_.working_markers;
    if (!cfg.exclude_marker_windows) markers.clear();
    const double start = cfg.range_start_min;

    prep_cancel_ = std::make_shared<std::atomic<bool>>(false);
    const auto cancel = prep_cancel_;
    const quint64 generation = ++prep_generation_;

    appendLog(tr("Preprocessing %1 ...").arg(QString::fromStdString(rec.folder.filename().string())));
    setBusy(true, tr("Preprocessing..."));

    prep_future_ = std::async(std::launch::async, [rec, cfg, ncfg, fits, markers, cancel, start]() {
        PrepOutcome out;
        const auto t0 = std::chrono::steady_clock::now();
        try {
            RwdFitCache cache;
            if (!fits.empty()) seed_cache_from_session_fits(fits, rec, cfg, cache);
            out.processed = process_rwd_data(rec, cfg, markers, &cache, cancel.get());
            if (cancel->load()) {
                out.cancelled = true;
                out.error = "cancelled";
                return out;
            }
            out.norm = calculate_rwd_normalization(out.processed, ncfg);
            out.ok = true;
        } catch (const std::exception& e) {
            out.error = e.what();
        } catch (...) {
            out.error = "unknown preprocessing error";
        }
        out.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        (void)start;
        return out;
    });
    (void)generation;
    prep_poll_->start();
}

void PageSpontEvents::pollPrepare() {
    if (!prep_future_.valid()) {
        prep_poll_->stop();
        return;
    }
    if (prep_future_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
    prep_poll_->stop();
    onPrepareReady();
}

void PageSpontEvents::onPrepareReady() {
    if (!prep_future_.valid()) return;
    PrepOutcome out = prep_future_.get();

    if (out.cancelled) {
        setBusy(false, tr("Preprocessing cancelled."));
        return;
    }
    if (!out.ok) {
        setBusy(false, tr("Preprocessing failed."));
        appendLog(tr("ERROR: %1").arg(QString::fromStdString(out.error)));
        QMessageBox::warning(this, tr("Preprocessing failed"),
                             tr("Could not preprocess the recording:\n%1").arg(QString::fromStdString(out.error)));
        return;
    }

    processed_ = std::make_unique<RwdProcessedData>(std::move(out.processed));
    normalized_ = std::make_unique<RwdNormalizedData>(std::move(out.norm));
    preview_signals_.clear();
    preview_ = SpontEventPreview{};
    zero_min_ = processed_->zero_time_min;
    if (!normalized_->relative_time_min.empty()) {
        full_duration_min_ = normalized_->relative_time_min.back();
    } else if (!processed_->relative_time_min.empty()) {
        full_duration_min_ = processed_->relative_time_min.back();
    }

    appendLog(tr("Preprocessing done in %1 s.").arg(fmt_double(out.elapsed_ms / 1000.0, 2)));
    populateSources();
    applyDefaultDirection();
    updateRecordingLabel();

    window_start_spin_->blockSignals(true);
    window_end_spin_->blockSignals(true);
    window_start_spin_->setRange(-100000.0, 100000.0);
    window_end_spin_->setRange(-100000.0, 100000.0);
    window_start_spin_->setValue(processed_->relative_time_min.empty() ? 0.0 : processed_->relative_time_min.front());
    window_end_spin_->setValue(full_duration_min_ > 0.0 ? full_duration_min_ : 1.0);
    window_start_spin_->blockSignals(false);
    window_end_spin_->blockSignals(false);

    setBusy(false, tr("Ready."));
    rebuildSignal();
    runDetection();
}

void PageSpontEvents::setBusy(bool busy, const QString& message) {
    status_label_->setText(message);
    prepare_button_->setEnabled(!busy && has_session_);
    detect_button_->setEnabled(!busy && has_session_ && processed_ != nullptr);
    export_button_->setEnabled(!busy && has_result_);
    if (busy) QApplication::setOverrideCursor(Qt::BusyCursor);
    else QApplication::restoreOverrideCursor();
}

void PageSpontEvents::updateAvailability() {
    const bool ready = has_session_ && processed_ != nullptr;
    prepare_button_->setEnabled(has_session_ && !prep_future_.valid());
    detect_button_->setEnabled(ready);
    source_combo_->setEnabled(ready);
    export_button_->setEnabled(has_result_);
}

void PageSpontEvents::appendLog(const QString& text) {
    if (!log_view_) return;
    log_view_->appendPlainText(QStringLiteral("[%1] %2")
                                   .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")), text));
}

// ---------------------------------------------------------------------------
// Detection
// ---------------------------------------------------------------------------

void PageSpontEvents::rebuildSignal() {
    signal_ = SpontSignal{};
    if (!processed_) return;
    const std::string source = source_combo_->currentData().isValid()
        ? source_combo_->currentData().toString().toStdString()
        : std::string("470");
    signal_ = build_spont_signal(*processed_, normalized_.get(), source);
    if (!signal_.ok) {
        appendLog(tr("Signal not available: %1").arg(QString::fromStdString(signal_.error)));
    }
}

SpontEventConfig PageSpontEvents::readConfig() const {
    SpontEventConfig cfg;
    cfg.channel = channel_combo_->currentData().isValid() ? channel_combo_->currentData().toString().toStdString()
                                                          : channel_combo_->currentText().toStdString();
    cfg.source = source_combo_->currentData().isValid() ? source_combo_->currentData().toString().toStdString()
                                                       : std::string("470");
    cfg.n_sd = n_sd_spin_->value();
    cfg.baseline_window_s = baseline_window_spin_->value();
    cfg.robust_baseline = stat_combo_->currentData().toInt() != 0;
    cfg.smooth_s = smooth_spin_->value();
    cfg.min_inter_event_s = min_iei_spin_->value();
    cfg.min_duration_s = 0.02;
    cfg.max_duration_s = max_width_spin_->value();
    cfg.min_prominence_percent = min_amp_spin_->value();
    cfg.detect_downward = direction_combo_->currentData().toInt() != 0;
    cfg.pre_s = pre_spin_->value();
    cfg.post_s = post_spin_->value();
    cfg.peri_baseline_s = peri_baseline_spin_->value();
    cfg.align_to_peak = align_combo_->currentData().toInt() != 0;
    cfg.window_start_min = window_start_spin_->value();
    cfg.window_end_min = window_end_spin_->value();
    cfg.exclude_markers = marker_exclude_check_->isChecked();
    cfg.exclude_pre_s = marker_pre_spin_->value();
    cfg.exclude_post_s = marker_post_spin_->value();
    cfg.marker_times_min.clear();
    if (cfg.exclude_markers && has_session_) {
        cfg.marker_times_min.reserve(session_.working_markers.size());
        for (const auto& m : session_.working_markers) {
            if (std::isfinite(m.time_min)) cfg.marker_times_min.push_back(m.time_min - zero_min_);
        }
    }
    return cfg;
}

// 470 dF/F0 rises with activity, 410 is the isosbestic reference (its residual
// dips during a transient), and the 470/410 ratio rises. Pick the matching
// detection direction whenever the signal source changes; the user can still
// override it afterwards.
void PageSpontEvents::applyDefaultDirection() {
    const std::string src = source_combo_->currentData().isValid()
                                ? source_combo_->currentData().toString().toStdString()
                                : source_combo_->currentText().toStdString();
    const int wanted = spont_default_downward(src) ? 1 : 0;
    if (direction_combo_->currentIndex() == wanted) return;
    direction_combo_->blockSignals(true);
    direction_combo_->setCurrentIndex(wanted);
    direction_combo_->blockSignals(false);
}

void PageSpontEvents::updateMarkerInfo() {
    if (!marker_info_label_) return;
    if (!has_session_ || session_.working_markers.empty()) {
        marker_info_label_->setText(tr("No markers in this recording."));
        marker_exclude_check_->setEnabled(false);
        return;
    }
    marker_exclude_check_->setEnabled(true);
    size_t epoch = 0;
    for (const auto& m : session_.working_markers) {
        if (m.duration_s > 0.0) ++epoch;
    }
    marker_info_label_->setText(
        tr("%1 marker(s) (%2 with epoch duration) will be masked; events touching a masked window are dropped.")
            .arg(session_.working_markers.size())
            .arg(epoch));
}

void PageSpontEvents::applyWindowFromSpins() {
    if (!has_result_) return;
}

void PageSpontEvents::runDetection() {
    if (!processed_ || !has_session_) return;
    if (prep_future_.valid()) return;
    if (!signal_.ok) {
        rebuildSignal();
        if (!signal_.ok) {
            updateAvailability();
            has_result_ = false;
            export_button_->setEnabled(false);
            refreshPlots();
            summary_label_->setText(tr("Signal not available: %1")
                                        .arg(QString::fromStdString(signal_.error)));
            return;
        }
    }
    const SpontEventConfig cfg = readConfig();
    try {
        result_ = detect_spontaneous_events(signal_, cfg);
    } catch (const std::exception& e) {
        has_result_ = false;
        appendLog(tr("Detection failed: %1").arg(QString::fromStdString(e.what())));
        status_label_->setText(tr("Detection failed: %1").arg(QString::fromStdString(e.what())));
        export_button_->setEnabled(false);
        return;
    }
    has_result_ = true;
    appendLog(tr("%1 event(s) in %2 min (rate %3 /min).")
                  .arg(result_.events.size())
                  .arg(fmt_double(result_.duration_min, 2))
                  .arg(fmt_double(result_.rate_per_min, 3)));
    for (const auto& w : result_.warnings) appendLog(tr("Note: %1").arg(QString::fromStdString(w)));

    // Peri-event means for the three signals at exactly the same event times:
    // the events were detected on the selected signal, but the 410 and ratio
    // averages are built from the same anchors.
    peri_curves_.clear();
    ensurePreviewSignals();
    if (!result_.events.empty() && preview_signals_.size() == 3) {
        std::vector<double> anchors;
        anchors.reserve(result_.events.size());
        for (const auto& ev : result_.events) {
            anchors.push_back(result_.config.align_to_peak ? ev.peak_min : ev.onset_min);
        }
        peri_curves_.reserve(3);
        for (const auto& s : preview_signals_) {
            peri_curves_.push_back(average_peri_events(s, anchors, result_.config));
        }
    }
    if (peri_curves_.size() == 3 && peri_curves_[0].ok) {
        appendLog(tr("Peri-event mean: 470 n=%1 | 410 n=%2 | ratio n=%3")
                      .arg(peri_curves_[0].n_events)
                      .arg(peri_curves_[1].ok ? peri_curves_[1].n_events : 0)
                      .arg(peri_curves_[2].ok ? peri_curves_[2].n_events : 0));
    }
    if (preview_event_spin_) {
        const int max_idx = result_.events.empty() ? 1 : static_cast<int>(result_.events.size());
        preview_event_spin_->blockSignals(true);
        preview_event_spin_->setRange(1, max_idx);
        if (preview_event_spin_->value() > max_idx) preview_event_spin_->setValue(max_idx);
        preview_event_spin_->blockSignals(false);
    }
    updatePreview();
    updateAvailability();
    refreshPlots();
    updateSummary();
}

// Build the 470 / 410 / ratio signals once per preprocessing so any event can be
// inspected in all three channels at the same time point.
void PageSpontEvents::ensurePreviewSignals() {
    preview_signals_.assign(3, SpontSignal{});
    if (!processed_) return;
    preview_signals_[0] = build_spont_signal(*processed_, normalized_.get(), "470");
    preview_signals_[1] = build_spont_signal(*processed_, normalized_.get(), "410");
    preview_signals_[2] = build_spont_signal(*processed_, normalized_.get(), "ratio");
}

void PageSpontEvents::updatePreview() {
    preview_ = SpontEventPreview{};
    if (!has_result_ || result_.events.empty() || !preview_event_spin_) {
        if (preview_info_label_) {
            preview_info_label_->setText(has_result_
                                             ? tr("No event to preview in the current window.")
                                             : tr("Detect events to preview one transient in all three signals."));
        }
        return;
    }
    if (preview_signals_.size() != 3 || !preview_signals_[0].ok) ensurePreviewSignals();
    const int idx = static_cast<int>(preview_event_spin_->value());
    const double half = preview_window_spin_ ? preview_window_spin_->value() : 15.0;
    preview_ = extract_event_preview(preview_signals_[0], preview_signals_[1], preview_signals_[2],
                                     result_, idx, half);
    {
        auto stats = [](const std::vector<double>& v, const char* tag) {
            size_t fin = 0;
            double lo = std::numeric_limits<double>::infinity();
            double hi = -std::numeric_limits<double>::infinity();
            for (double x : v) {
                if (!std::isfinite(x)) continue;
                ++fin;
                lo = std::min(lo, x);
                hi = std::max(hi, x);
            }
            return QString("%1 %2/%3 [%4, %5]")
                .arg(QString::fromUtf8(tag))
                .arg(fin)
                .arg(v.size())
                .arg(fin ? fmt_double(lo, 2) : QString("nan"))
                .arg(fin ? fmt_double(hi, 2) : QString("nan"));
        };
        appendLog(tr("Preview #%1 (%2 min): %3 | %4 | %5")
                      .arg(preview_.event_index)
                      .arg(fmt_double(preview_.onset_min, 3))
                      .arg(stats(preview_.y_470, "470"))
                      .arg(stats(preview_.y_410, "410"))
                      .arg(stats(preview_.y_ratio, "ratio")));
    }
    if (preview_info_label_) {
        QStringList have;
        if (preview_.has_470) have << "470";
        if (preview_.has_410) have << "410";
        if (preview_.has_ratio) have << "ratio";
        preview_info_label_->setText(
            tr("Event #%1 at %2 min (±%3 s) &nbsp;|&nbsp; %4")
                .arg(preview_.event_index)
                .arg(fmt_double(preview_.onset_min, 3))
                .arg(fmt_double(preview_.half_window_s, 1))
                .arg(have.isEmpty() ? tr("no signal available") : have.join(" / ")));
    }
}

void PageSpontEvents::resetWindowToFull() {
    if (!processed_) return;
    window_start_spin_->blockSignals(true);
    window_end_spin_->blockSignals(true);
    window_start_spin_->setValue(processed_->relative_time_min.empty() ? 0.0 : processed_->relative_time_min.front());
    window_end_spin_->setValue(full_duration_min_ > 0.0 ? full_duration_min_ : 1.0);
    window_start_spin_->blockSignals(false);
    window_end_spin_->blockSignals(false);
    runDetection();
}

void PageSpontEvents::onRegionModified(const std::vector<std::pair<double, double>>& regions, int selected_idx) {
    (void)selected_idx;
    if (!has_result_ || regions.empty()) return;
    const auto& r = regions.front();
    if (!(r.second > r.first)) return;
    syncing_region_ = true;
    window_start_spin_->blockSignals(true);
    window_end_spin_->blockSignals(true);
    window_start_spin_->setValue(r.first);
    window_end_spin_->setValue(r.second);
    window_start_spin_->blockSignals(false);
    window_end_spin_->blockSignals(false);
    syncing_region_ = false;
    runDetection();
}

// ---------------------------------------------------------------------------
// Plots
// ---------------------------------------------------------------------------

std::vector<PlotPanelSpec> PageSpontEvents::buildPanels() const {
    // One transient, three signals: -15..+15 s around the same onset. Built first
    // because "preview only" mode returns just these three panels.
    auto build_preview_panels = [&]() {
        std::vector<PlotPanelSpec> out;
        if (preview_.event_index <= 0 || preview_.time_s.empty()) return out;
        auto add_preview = [&](bool has, const std::vector<double>& y, const char* label, const char* key) {
            if (!has || y.empty()) return;
            PlotPanelSpec p;
            p.title = QString("Event #%1 — %2 @ %3 min")
                          .arg(preview_.event_index)
                          .arg(QString::fromUtf8(label))
                          .arg(fmt_double(preview_.onset_min, 3));
            p.x_label = "Time from onset (s)";
            p.y_label = "dF/F0 (%)";
            p.min_height_px = 200;
            p.x_group = 1;
            p.x_min = -preview_.half_window_s;
            p.x_max = preview_.half_window_s;
            // Full finite range: percentile clipping would push a drifting ratio
            // baseline onto the axis line and make the trace look like gaps.
            {
                double lo = std::numeric_limits<double>::infinity();
                double hi = -std::numeric_limits<double>::infinity();
                for (double v : y) {
                    if (!std::isfinite(v)) continue;
                    lo = std::min(lo, v);
                    hi = std::max(hi, v);
                }
                if (std::isfinite(lo) && std::isfinite(hi) && hi > lo) {
                    const double pad = 0.06 * (hi - lo);
                    p.y_min = lo - pad;
                    p.y_max = hi + pad;
                }
            }
            PlotSeries s;
            s.label = QString::fromUtf8(label);
            s.x = preview_.time_s;
            s.y = y;
            s.color = source_color(key);
            s.line_width = 1.4;
            p.series.push_back(std::move(s));
            PlotVLine onset_line;
            onset_line.x = 0.0;
            onset_line.color = QColor(239, 68, 68, 170);
            onset_line.line_width = 1.1;
            onset_line.pen_style = Qt::DashLine;
            p.vlines.push_back(onset_line);
            if (std::isfinite(preview_.peak_min)) {
                PlotVLine peak_line;
                peak_line.x = (preview_.peak_min - preview_.onset_min) * 60.0;
                peak_line.color = QColor(100, 116, 139, 160);
                peak_line.line_width = 1.0;
                peak_line.pen_style = Qt::DotLine;
                p.vlines.push_back(peak_line);
            }
            out.push_back(std::move(p));
        };
        add_preview(preview_.has_470, preview_.y_470, "470 dF/F0", "470");
        add_preview(preview_.has_410, preview_.y_410, "410 dF/F0", "410");
        add_preview(preview_.has_ratio, preview_.y_ratio, "Ratio 470/410", "ratio");
        return out;
    };

    // Peri-event means of the same events in 470 / 410 / ratio.
    auto add_peri_mean_panels = [&](std::vector<PlotPanelSpec>& out) {
        if (result_.peri_time_s.empty() || result_.peri_matrix.empty()) return;
        auto add_one = [&](const SpontPeriCurve& cv) {
            if (!cv.ok || cv.mean.empty() || cv.time_s.empty()) return;
            PlotPanelSpec peri;
            peri.title = QString("Peri-event mean — %1 (n = %2, aligned to %3)")
                             .arg(QString::fromStdString(cv.source_label))
                             .arg(cv.n_events)
                             .arg(result_.config.align_to_peak ? "peak" : "onset");
            peri.x_label = "Time from onset (s)";
            peri.y_label = "dF/F0 (%)";
            peri.min_height_px = 230;
            peri.x_group = 1;
            peri.x_unit_override = QStringLiteral("s");

            PlotSeries mean_series;
            mean_series.label = "Mean ± SEM";
            mean_series.x = cv.time_s;
            mean_series.y = cv.mean;
            mean_series.color = source_color(cv.source_key);
            mean_series.line_width = 1.9;
            peri.series.push_back(mean_series);

            std::vector<double> upper(cv.mean.size(), kNaN);
            std::vector<double> lower(cv.mean.size(), kNaN);
            for (size_t i = 0; i < cv.mean.size(); ++i) {
                const double sem = i < cv.sem.size() ? cv.sem[i] : 0.0;
                if (std::isfinite(cv.mean[i]) && std::isfinite(sem)) {
                    upper[i] = cv.mean[i] + sem;
                    lower[i] = cv.mean[i] - sem;
                }
            }
            PlotSeries up_series;
            up_series.label = "+SEM";
            up_series.x = cv.time_s;
            up_series.y = upper;
            up_series.color = QColor(148, 163, 184);
            up_series.line_width = 0.9;
            up_series.pen_style = Qt::DotLine;
            up_series.show_in_legend = false;
            peri.series.push_back(up_series);

            PlotSeries low_series = up_series;
            low_series.label = "-SEM";
            low_series.y = lower;
            peri.series.push_back(low_series);

            PlotVLine zero;
            zero.x = 0.0;
            zero.color = QColor(100, 116, 139, 180);
            zero.pen_style = Qt::DashLine;
            zero.label = result_.config.align_to_peak ? "Peak" : "Onset";
            peri.vlines.push_back(zero);
            out.push_back(std::move(peri));
        };
        if (!peri_curves_.empty()) {
            for (const auto& cv : peri_curves_) add_one(cv);
        } else {
            SpontPeriCurve fallback;
            fallback.ok = true;
            fallback.time_s = result_.peri_time_s;
            fallback.mean = result_.peri_mean;
            fallback.sem = result_.peri_sem;
            fallback.n_events = result_.n_peri_events;
            fallback.source_key = result_.source_key;
            fallback.source_label = result_.source_label;
            add_one(fallback);
        }
    };

    if (preview_only_check_ && preview_only_check_->isChecked()) {
        auto only = build_preview_panels();
        if (has_result_) add_peri_mean_panels(only);
        return only;
    }

    std::vector<PlotPanelSpec> panels;
    if (!has_result_) return panels;

    const QColor color = source_color(result_.source_key);

    PlotPanelSpec trace;
    trace.title = QString::fromStdString("Spontaneous Activity — " + result_.source_label +
                                         " (" + result_.config.channel + ")");
    trace.x_label = "Time (min)";
    trace.y_label = QString::fromStdString("dF/F0 (" + result_.signal_unit + ")");
    trace.min_height_px = 300;
    trace.x_group = 0;

    PlotSeries sig_series;
    sig_series.label = "Signal";
    sig_series.x = result_.trace_time_min;
    sig_series.y = result_.trace_y;
    sig_series.color = color;
    sig_series.line_width = 1.2;
    trace.series.push_back(sig_series);

    PlotSeries base_series;
    base_series.label = "Local baseline";
    base_series.x = result_.trace_time_min;
    base_series.y = result_.baseline_curve;
    base_series.color = QColor(100, 116, 139);
    base_series.line_width = 1.1;
    base_series.pen_style = Qt::DashLine;
    trace.series.push_back(base_series);

    PlotSeries thr_series;
    thr_series.label = QString("Threshold (%1 x SD)").arg(n_sd_spin_->value(), 0, 'f', 1);
    thr_series.x = result_.trace_time_min;
    thr_series.y = result_.threshold_curve;
    thr_series.color = QColor(239, 68, 68);
    thr_series.line_width = 1.0;
    thr_series.pen_style = Qt::DotLine;
    trace.series.push_back(thr_series);

    for (const auto& ev : result_.events) {
        PlotVLine line;
        line.x = ev.onset_min;
        line.color = QColor(13, 148, 136, 170);
        line.line_width = 1.0;
        line.pen_style = Qt::DashLine;
        trace.vlines.push_back(line);
    }
    PlotShadedRegion region;
    region.x0 = result_.window_start_min;
    region.x1 = result_.window_end_min;
    region.color = QColor(14, 165, 233, 22);
    region.border_color = QColor(14, 165, 233, 120);
    trace.regions.push_back(region);

    // Stimulus windows that were masked out of the spontaneous statistics
    for (const auto& iv : result_.exclusion_windows) {
        PlotShadedRegion mask;
        mask.x0 = iv.first;
        mask.x1 = iv.second;
        mask.color = QColor(148, 163, 184, 60);
        mask.border_color = QColor(148, 163, 184, 0);
        trace.regions.push_back(mask);
    }
    panels.push_back(std::move(trace));

    if (region_edit_check_->isChecked()) return panels;

    // One transient, three signals: -15..+15 s around the same onset
    for (auto& pv : build_preview_panels()) panels.push_back(std::move(pv));
    if (!result_.peri_time_s.empty() && !result_.peri_matrix.empty()) {
        add_peri_mean_panels(panels);

        PlotPanelSpec heat;
        heat.title = "Peri-event trials (sorted by onset)";
        heat.x_label = "Time from onset (s)";
        heat.y_label = "Event #";
        heat.min_height_px = 300;
        heat.x_group = 2;
        heat.x_unit_override = QStringLiteral("s");
        heat.heatmap.enabled = true;
        heat.heatmap.x_axis = result_.peri_time_s;
        heat.heatmap.matrix = result_.peri_matrix;
        heat.heatmap.colorbar_label = QString::fromStdString("dF/F0 (" + result_.signal_unit + ")");
        // Robust symmetric colour limits (98th percentile of |value|) so a single
        // huge transient does not flatten every other trial into one colour.
        std::vector<double> mags;
        for (const auto& row : result_.peri_matrix) {
            for (double v : row) {
                if (std::isfinite(v)) mags.push_back(std::abs(v));
            }
        }
        double vmax = 0.0;
        if (!mags.empty()) {
            std::sort(mags.begin(), mags.end());
            const size_t k = std::min(mags.size() - 1,
                                      static_cast<size_t>(0.98 * static_cast<double>(mags.size() - 1)));
            vmax = mags[k];
        }
        if (!(vmax > 0.0)) vmax = 1.0;
        heat.heatmap.vmin = -vmax;
        heat.heatmap.vmax = vmax;
        heat.heatmap.colormap = QStringLiteral("bgy");
        for (size_t i = 0; i < result_.peri_matrix.size(); ++i) {
            heat.heatmap.row_labels.push_back(QString("#%1").arg(i + 1));
        }
        panels.push_back(std::move(heat));
    }
    return panels;
}

void PageSpontEvents::refreshPlots() {
    if (!plot_view_) return;
    auto* canvas = plot_view_->canvas();
    const auto panels = buildPanels();
    // A previous per-panel Y zoom would otherwise stick to the preview panels and
    // hide most of the trace, so an event change resets the view.
    canvas->setPanels(panels, !reset_zoom_next_);
    reset_zoom_next_ = false;
    canvas->setDarkMode(dark_mode_);

    const bool edit = region_edit_check_->isChecked();
    canvas->setRegionEditEnabled(edit);
    canvas->setRegionCreateEnabled(edit);
    if (edit && has_result_) {
        std::vector<std::pair<double, double>> regions{{result_.window_start_min, result_.window_end_min}};
        canvas->setEditableRegions(regions, 0);
    } else {
        canvas->setEditableRegions({}, -1);
    }
}

void PageSpontEvents::updateSummary() {
    if (!has_result_) {
        summary_label_->setText(tr("No result yet. Press Preprocess && Detect."));
        return;
    }
    const auto& r = result_;
    QString html;
    html += tr("<b>%1</b> &nbsp;|&nbsp; %2 events &nbsp;|&nbsp; rate %3 /min &nbsp;|&nbsp; range %4 – %5 min")
                .arg(QString::fromStdString(r.source_label))
                .arg(r.events.size())
                .arg(fmt_double(r.rate_per_min, 2))
                .arg(fmt_double(r.window_start_min, 3))
                .arg(fmt_double(r.window_end_min, 3));
    if (!r.events.empty()) {
        html += tr("<br/>Amplitude: mean %1 %2 (median %3, SD %4) &nbsp;|&nbsp; width mean %5 s, FWHM %6 s")
                    .arg(fmt_double(r.mean_amplitude, 3))
                    .arg(QString::fromStdString(r.signal_unit))
                    .arg(fmt_double(r.median_amplitude, 3))
                    .arg(fmt_double(r.sd_amplitude, 3))
                    .arg(fmt_double(r.mean_width_s, 2))
                    .arg(fmt_double(r.mean_fwhm_s, 2));
        html += tr("<br/>IEI: mean %1 s (median %2, CV %3) &nbsp;|&nbsp; active %4 % of samples")
                    .arg(fmt_double(r.mean_iei_s, 2))
                    .arg(fmt_double(r.median_iei_s, 2))
                    .arg(fmt_double(r.cv_iei, 3))
                    .arg(fmt_double(r.active_fraction_percent, 2));
    }
    if (r.config.exclude_markers) {
        html += tr("<br/>Stimulus masking: %1 window(s) from %2 marker(s) &nbsp;|&nbsp; %3 event(s) suppressed")
                    .arg(r.exclusion_windows.size())
                    .arg(r.config.marker_times_min.size())
                    .arg(r.n_rejected_marker);
    }
    if (!r.warnings.empty()) {
        html += tr("<br/><span style='color:#b45309;'>%1</span>")
                    .arg(QString::fromStdString(r.warnings.front()));
    }
    summary_label_->setText(html);
    status_label_->setText(tr("%1 event(s) | %2 ms").arg(r.events.size()).arg(fmt_double(r.elapsed_ms, 0)));

    // Amplitude / interval split table
    bin_table_->setRowCount(0);
    auto add_bins = [&](const std::vector<SpontBinStats>& bins, const QString& prefix, const QString& unit, bool amp_range) {
        for (const auto& b : bins) {
            const int row = bin_table_->rowCount();
            bin_table_->insertRow(row);
            const QString range = amp_range
                ? tr("%1 – %2 %3").arg(fmt_double(b.low, 2)).arg(fmt_double(b.high, 2)).arg(unit)
                : tr("%1 – %2 %3").arg(fmt_double(b.low, 1)).arg(fmt_double(b.high, 1)).arg(unit);
            bin_table_->setItem(row, 0, new QTableWidgetItem(prefix + QString::fromStdString(b.label)));
            bin_table_->setItem(row, 1, new QTableWidgetItem(range));
            bin_table_->setItem(row, 2, new QTableWidgetItem(QString::number(b.count)));
            bin_table_->setItem(row, 3, new QTableWidgetItem(fmt_double(b.mean_amplitude, 3)));
            bin_table_->setItem(row, 4, new QTableWidgetItem(fmt_double(b.mean_width_s, 2)));
            bin_table_->setItem(row, 5, new QTableWidgetItem(fmt_double(b.mean_iei_s, 1)));
        }
    };
    add_bins(r.amplitude_bins, tr("Amp "), QString::fromStdString(r.signal_unit), true);
    add_bins(r.interval_bins, tr("IEI "), tr("s"), false);
    bin_table_->resizeColumnsToContents();
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------

void PageSpontEvents::exportResults() {
    if (!has_result_) return;

    std::filesystem::path base_dir;
    try {
        if (has_session_ && !session_.recording.folder.empty()) {
            base_dir = get_analysis_directory(session_.recording.folder);
        }
    } catch (...) {
        base_dir.clear();
    }
    const QString start_dir = base_dir.empty() ? QDir::homePath() : QString::fromStdString(base_dir.string());
    const QString chosen = QFileDialog::getExistingDirectory(this, tr("Export spontaneous event results"), start_dir);
    if (chosen.isEmpty()) return;

    const std::string channel = readConfig().channel;
    const std::string source = result_.source_key;
    const std::string stamp = current_timestamp_str();
    std::string base_name = "spontaneous_" + channel + "_" + source;
    std::replace(base_name.begin(), base_name.end(), '/', '_');

    std::error_code ec;
    std::filesystem::path out_dir;
    try {
        out_dir = next_output_directory(std::filesystem::path(chosen.toStdWString()), base_name);
    } catch (...) {
        out_dir = std::filesystem::path(chosen.toStdWString()) / base_name;
    }
    std::filesystem::create_directories(out_dir, ec);

    try {
        const auto written = write_spont_outputs(out_dir, base_name, result_, true, true, true);
        for (const auto& name : written) appendLog(tr("Wrote %1").arg(QString::fromStdString(name)));

        // Single-event preview table: the same transient in 470 / 410 / ratio
        if (preview_.event_index > 0 && !preview_.time_s.empty()) {
            std::ostringstream os;
            os << "# event #" << preview_.event_index << ", onset " << preview_.onset_min
               << " min, window +/-" << preview_.half_window_s << " s\n";
            os << "time_s,470_dff_percent,410_dff_percent,ratio_dff_percent\n";
            for (size_t i = 0; i < preview_.time_s.size(); ++i) {
                os << preview_.time_s[i];
                const auto cell = [&](const std::vector<double>& v) {
                    os << ',' << (i < v.size() && std::isfinite(v[i]) ? std::to_string(v[i]) : std::string("nan"));
                };
                cell(preview_.y_470);
                cell(preview_.y_410);
                cell(preview_.y_ratio);
                os << '\n';
            }
            const auto pv = out_dir / (base_name + "_event_preview.csv");
            std::ofstream f(pv, std::ios::binary | std::ios::trunc);
            f << os.str();
            f.close();
            appendLog(tr("Wrote %1").arg(QString::fromStdString(pv.filename().string())));
        }

        // Peri-event means of the same events in 470 / 410 / ratio
        if (peri_curves_.size() == 3 && peri_curves_[0].ok && !peri_curves_[0].time_s.empty()) {
            const auto& base_curve = peri_curves_[0];
            std::ostringstream os;
            os << "# " << base_curve.n_events << " event(s) aligned to "
               << (result_.config.align_to_peak ? "peak" : "onset") << ", per-trial baseline -"
               << result_.config.peri_baseline_s << "..0 s removed\n";
            os << "time_s";
            for (const auto& cv : peri_curves_) {
                os << ',' << cv.source_key << "_mean," << cv.source_key << "_sem";
            }
            os << '\n';
            for (size_t i = 0; i < base_curve.time_s.size(); ++i) {
                os << base_curve.time_s[i];
                for (const auto& cv : peri_curves_) {
                    os << ',' << (i < cv.mean.size() && std::isfinite(cv.mean[i]) ? std::to_string(cv.mean[i]) : std::string("nan"));
                    os << ',' << (i < cv.sem.size() && std::isfinite(cv.sem[i]) ? std::to_string(cv.sem[i]) : std::string("nan"));
                }
                os << '\n';
            }
            const auto pm = out_dir / (base_name + "_peri_event_means.csv");
            std::ofstream f(pm, std::ios::binary | std::ios::trunc);
            f << os.str();
            f.close();
            appendLog(tr("Wrote %1").arg(QString::fromStdString(pm.filename().string())));
        }

        const auto panels = buildPanels();
        if (!panels.empty()) {
            PlotRenderStyle style;
            style.dark_mode = dark_mode_;
            style.font_scale = 1.0;
            const int height = static_cast<int>(panels.size()) * 320 + 90;
            const auto png = out_dir / (base_name + "_events.png");
            export_panels_to_png(png, panels, 1500, height, style);
            const auto svg = out_dir / (base_name + "_events.svg");
            export_panels_to_svg(svg, panels, 1500, height, style);
            appendLog(tr("Wrote %1 / %2").arg(QString::fromStdString(png.filename().string()),
                                              QString::fromStdString(svg.filename().string())));
        }
        (void)stamp;

        status_label_->setText(tr("Exported to %1").arg(QString::fromStdString(out_dir.string())));
        if (QMessageBox::question(this, tr("Export complete"),
                                  tr("Results written to:\n%1\n\nOpen the folder now?")
                                      .arg(QString::fromStdString(out_dir.string()))) == QMessageBox::Yes) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(out_dir.string())));
        }
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("Export failed"), QString::fromStdString(e.what()));
    }
}

} // namespace aaplot

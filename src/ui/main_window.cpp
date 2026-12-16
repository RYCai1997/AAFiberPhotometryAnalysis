#include "ui/main_window.hpp"

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

namespace aaplot {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("AAFiberPhotometryAnalysis v1.1 — Fiber Photometry Workstation");
    resize(1500, 920);
    setMinimumSize(1160, 720);

    auto* central = new QWidget(this);
    auto* root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Sidebar navigation
    auto* sidebar = new QFrame(central);
    sidebar->setObjectName("NavSidebar");
    sidebar->setFixedWidth(248);
    auto* sv = new QVBoxLayout(sidebar);
    sv->setContentsMargins(12, 16, 12, 14);
    sv->setSpacing(6);

    auto* brand = new QLabel("AAFiberPhotometry", sidebar);
    brand->setObjectName("BrandTitle");
    sv->addWidget(brand);

    auto* ver = new QLabel("v1.1 • Yulong Li Lab", sidebar);
    ver->setObjectName("BrandSubtitle");
    sv->addWidget(ver);
    sv->addSpacing(10);

    auto add_section = [&](const QString& text) {
        auto* lbl = new QLabel(text, sidebar);
        lbl->setStyleSheet("color: #64748B; font-size: 10px; font-weight: 700; padding: 6px 4px 2px 4px; letter-spacing: 0.6px;");
        sv->addWidget(lbl);
    };

    auto add_nav = [&](const QString& title, int idx) {
        auto* btn = new QPushButton(title, sidebar);
        btn->setProperty("nav", true);
        btn->setProperty("active", false);
        btn->setCursor(Qt::PointingHandCursor);
        connect(btn, &QPushButton::clicked, this, [this, idx]() { selectPage(idx); });
        sv->addWidget(btn);
        nav_buttons_.push_back(btn);
    };

    add_section("SINGLE RECORDING ANALYSIS");
    add_nav("1. Data Input", 0);
    add_nav("2. Marker Check", 1);
    add_nav("3. Data QC", 2);
    add_nav("4. Single Trace Analysis", 3);
    add_nav("5. Spontaneous Events", 4);

    sv->addSpacing(10);
    auto* div = new QFrame(sidebar);
    div->setFrameShape(QFrame::HLine);
    div->setStyleSheet("background-color: #1E293B; max-height: 1px; border: none;");
    sv->addWidget(div);
    sv->addSpacing(4);

    add_section("BATCH ANALYSIS");
    add_nav("6. Fiber Trace Batch", 5);

    sv->addStretch(1);

    session_status_lbl_ = new QLabel("No active recording", sidebar);
    session_status_lbl_->setStyleSheet("color: #94A3B8; font-size: 11px; padding: 6px 4px;");
    session_status_lbl_->setWordWrap(true);
    sv->addWidget(session_status_lbl_);
    sv->addSpacing(6);

    auto* help_btn = new QPushButton("User Guide / Help", sidebar);
    help_btn->setProperty("nav", true);
    help_btn->setCursor(Qt::PointingHandCursor);
    connect(help_btn, &QPushButton::clicked, this, &MainWindow::showUserGuide);
    sv->addWidget(help_btn);

    theme_btn_ = new QPushButton("Switch to Dark Mode", sidebar);
    theme_btn_->setProperty("nav", true);
    theme_btn_->setCursor(Qt::PointingHandCursor);
    connect(theme_btn_, &QPushButton::clicked, this, &MainWindow::toggleTheme);
    sv->addWidget(theme_btn_);

    root->addWidget(sidebar);

    // Stacked pages
    stack_ = new QStackedWidget(central);
    page_data_input_ = new PageDataInput(stack_);
    page_marker_check_ = new PageMarkerCheck(stack_);
    page_data_qc_ = new PageDataQc(stack_);
    page_single_trace_ = new PageSingleTrace(stack_);
    page_spont_events_ = new PageSpontEvents(stack_);
    page_fiber_batch_ = new PageFiberBatch(stack_);

    stack_->addWidget(page_data_input_);
    stack_->addWidget(page_marker_check_);
    stack_->addWidget(page_data_qc_);
    stack_->addWidget(page_single_trace_);
    stack_->addWidget(page_spont_events_);
    stack_->addWidget(page_fiber_batch_);
    root->addWidget(stack_, 1);

    setCentralWidget(central);

    // Wire workflow signals
    connect(page_data_input_, &PageDataInput::sessionLoaded, this, &MainWindow::onSessionLoaded);
    connect(page_data_input_, &PageDataInput::goToMarkerCheck, this, [this]() { selectPage(1); });
    connect(page_data_input_, &PageDataInput::goToSingleTrace, this, [this]() { selectPage(3); });

    connect(page_marker_check_, &PageMarkerCheck::markersUpdated, this, &MainWindow::onMarkersUpdated);
    connect(page_marker_check_, &PageMarkerCheck::goToSingleTrace, this, [this]() {
        if (markers_dirty_) {
            markers_dirty_ = false;
            schedulePersistSessionBinary();
        }
        selectPage(2); // Proceed to Step 3: Data QC
    });

    connect(page_data_qc_, &PageDataQc::qcUpdated, this, &MainWindow::onQcUpdated);
    connect(page_data_qc_, &PageDataQc::goToSingleTrace, this, [this]() {
        if (markers_dirty_ || qc_dirty_) {
            markers_dirty_ = false;
            qc_dirty_ = false;
            schedulePersistSessionBinary();
        }
        selectPage(3);
    });

    connect(page_single_trace_, &PageSingleTrace::sessionStateChanged, this, &MainWindow::onSessionStateChanged);
    connect(page_single_trace_, &PageSingleTrace::savedAnalysisLoaded, this, &MainWindow::onSavedAnalysisLoaded);

    // Debounced, strictly serialized .aafpa persistence (prevents concurrent multi-100MB snapshots & .tmp file races!)
    save_debounce_timer_ = new QTimer(this);
    save_debounce_timer_->setSingleShot(true);
    save_debounce_timer_->setInterval(400);
    connect(save_debounce_timer_, &QTimer::timeout, this, [this]() { runSerializedSessionSave(); });

    // Restore persisted theme preference
    QSettings settings("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    QString saved_theme = settings.value("ui/theme", "light").toString();
    applyThemeToAll(saved_theme == "dark" ? ThemeMode::Dark : ThemeMode::Light);

    selectPage(0);
    statusBar()->showMessage("Ready — Select a recording folder in Step 1 (Data Input) or open Step 6 (Fiber Trace Batch).");
}

void MainWindow::selectPage(int idx) {
    if (idx < 0 || idx >= stack_->count()) return;
    if ((idx == 3 || idx == 4) && (markers_dirty_ || qc_dirty_)) {
        markers_dirty_ = false;
        qc_dirty_ = false;
        schedulePersistSessionBinary();
    }
    stack_->setCurrentIndex(idx);
    for (int i = 0; i < static_cast<int>(nav_buttons_.size()); ++i) {
        nav_buttons_[i]->setProperty("active", i == idx);
        nav_buttons_[i]->style()->unpolish(nav_buttons_[i]);
        nav_buttons_[i]->style()->polish(nav_buttons_[i]);
    }
}

void MainWindow::toggleTheme() {
    ThemeMode next = (theme_mode_ == ThemeMode::Light) ? ThemeMode::Dark : ThemeMode::Light;
    applyThemeToAll(next);
    QSettings settings("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    settings.setValue("ui/theme", next == ThemeMode::Dark ? "dark" : "light");
}

void MainWindow::showUserGuide() {
    QDialog dlg(this);
    dlg.setWindowTitle("AAFiberPhotometryAnalysis v1.1 — User Guide");
    dlg.resize(840, 680);

    auto* lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(14, 14, 14, 12);
    lay->setSpacing(10);

    auto* browser = new QTextBrowser(&dlg);
    browser->setOpenExternalLinks(false);
    bool dark = (theme_mode_ == ThemeMode::Dark);
    QString accent = dark ? "#2DD4BF" : "#0F766E";
    QString muted = dark ? "#94A3B8" : "#475569";
    QString code_bg = dark ? "#1E293B" : "#F1F5F9";
    QString border = dark ? "#334155" : "#CBD5E1";

    QString html = QString(R"(
        <style>
            body { font-family: "Segoe UI", sans-serif; font-size: 13px; line-height: 1.55; }
            h1 { color: %1; font-size: 20px; margin-bottom: 4px; }
            h2 { color: %1; font-size: 15px; margin-top: 18px; border-bottom: 1px solid %4; padding-bottom: 4px; }
            h3 { font-size: 13.5px; margin-top: 12px; margin-bottom: 4px; }
            p, li { margin: 4px 0; }
            .muted { color: %2; font-size: 12px; }
            code { background-color: %3; padding: 1px 5px; border-radius: 4px; font-family: Consolas, monospace; font-size: 12px; }
            table { border-collapse: collapse; width: 100%%; margin-top: 8px; }
            th, td { border: 1px solid %4; padding: 6px 8px; text-align: left; }
            th { background-color: %3; }
        </style>
        <h1>AAFiberPhotometryAnalysis v1.1 — User Guide</h1>
        <p class="muted">Native C++20 / Qt6 Fiber Photometry Workstation • Yulong Li Lab</p>

        <h2>Overview &amp; Non-Destructive Storage</h2>
        <ul>
            <li><b>Supported Raw Formats:</b> RWD CSV recordings (<code>Fluorescence.csv</code> + <code>Events.csv</code>) and Inper SQLite recordings (<code>data.db</code>, loaded directly in memory).</li>
            <li><b>Raw Files Stay Read-Only:</b> All intermediate data, markers, fit parameters, and exported results are stored automatically inside <code>&lt;RecordingFolder&gt;/&lt;FolderName&gt;-Analysis/</code>.</li>
            <li><b>Instant Reload:</b> A binary session file (<code>AAFiberPhotometry_session.aafpa</code>) is auto-saved inside the <code>-Analysis</code> folder. Opening the same recording folder later restores your previous parameters and cached bleaching fits in milliseconds.</li>
        </ul>

        <h2>Step 1: Data Input</h2>
        <ol>
            <li>Click <b>Select Folder...</b> (or <b>Select .csv / .db...</b>) and choose your recording directory.</li>
            <li>The software automatically detects whether an existing <code>.aafpa</code> session cache is present, or reads RWD CSV / Inper <code>data.db</code> directly. Use <b>Re-read Raw</b> to ignore the cache and re-parse raw data.</li>
            <li>Inspect the raw channels on the right plot using mouse wheel zoom, drag box zoom, or <b>Reset View</b>.</li>
            <li>Click <b>2. Marker Check -&gt;</b> to verify or edit event markers.</li>
        </ol>

        <h2>Step 2: Marker Check</h2>
        <ul>
            <li>Automatically imports markers from RWD <code>Events.csv</code> and Inper SQLite (preserving TTL pulse <code>Duration (s)</code>).</li>
            <li><b>Direct Add:</b> Enter Name, Start Time (<code>min</code> or <code>s</code>), and Duration, or <b>Shift + Click</b> anywhere on the trace plot to pick the exact timestamp.</li>
            <li><b>Batch Import / Train:</b> Generate evenly spaced marker trains (start time, interval, duration, count) or import timestamps from CSV.</li>
            <li><b>Batch Editing:</b> Select one or more markers in the table <i>or</i> directly on the plot (<b>Click</b>, <b>Ctrl + Click</b>, or <b>Alt + Drag</b> box select), then <b>Right-Click</b> to batch-edit Name, Duration, Time/Shift, or Delete.</li>
            <li><b>InjectionFinder:</b> Click <b>Auto-Detect Injection Artifact (InjectionFinder)...</b> to automatically detect high-frequency handling/injection artifacts in memory for both RWD and Inper recordings.</li>
        </ul>

        <h2>Step 3: Data QC (Pre-Bleaching Quality Control)</h2>
        <ul>
            <li><b>Artifact Removal (Delete &amp; Auto-Splice):</b> Specify one or more artifact intervals (in <code>min</code>, <code>s</code>, or <code>h</code>). Samples inside those intervals are excised before Bleaching Correction, subsequent samples &amp; markers shift seamlessly to fill the gap, and any marker covered by a removed interval is preserved at the splice point.</li>
            <li><b>Signal Jump Correction:</b> Specify a preceding <b>Baseline Window</b> and a <b>Jump Window</b> (for all or selected channels/wavelengths). The shifted segment's median level is aligned back to the baseline median before Bleaching Correction (optionally extending to the end of the recording for permanent cable slips).</li>
            <li>All Data QC rules are non-destructive and saved in <code>AAFiberPhotometry_session.aafpa</code>; raw data remains untouched.</li>
        </ul>

        <h2>Step 4: Single Trace Analysis</h2>
        <h3>Tab 1 — Fit (Recommended Top-to-Bottom Workflow)</h3>
        <ol>
            <li><b>1. Channel, Offset, F0 &amp; Bleaching Correction:</b>
                <ul>
                    <li>Select the recording channel (<code>CH1</code>, <code>CH2</code>, ...). Switching channels immediately refreshes the plot to the selected channel's raw traces.</li>
                    <li>Click <b>Auto-Search Offset &amp; F0 (Full Recording)</b> to locate the lowest stable dark floor (<code>Offset</code>) and the stable pre-drop baseline plateau (<code>F0</code>), displayed as labeled horizontal dashed lines on the right plot.</li>
                    <li>Click <b>Fit...</b> next to any wavelength to customize its bleaching model (<code>Double Exponential</code>, <code>Single Exponential</code>, <code>Linear</code>, <code>Penalized airPLS</code>, or <code>None</code>) and drag fitting regions.</li>
                    <li>Click <b>Apply Bleaching Correction</b> to fit and immediately view the bleaching-corrected <code>410</code> and <code>470</code> traces on the right.</li>
                </ul>
            </li>
            <li><b>2. Valid Data Range:</b> Enter Start and End times (<code>min</code> or <code>s</code>) and click <b>Apply Valid Range (Crop &amp; Zero Time)</b>. The trace is cropped and time is re-zeroed starting at <code>0.00 min</code>.</li>
            <li><b>3. Motion Correction:</b> Choose the Analysis Signal, Reference Signal (or <code>None</code>), and Correction Mode (<code>Regression</code> for robust Soft-L1 motion fit, or <code>Ratio</code>), then click <b>Apply Motion Correction</b>.</li>
            <li><b>Reset Trace to Raw:</b> Click the top-right <b>Reset Trace to Raw</b> button at any time to clear all fitted/cropped state for the current channel and restart from raw data.</li>
        </ol>

        <h3>Tab 2 — Trace</h3>
        <p>Switch between <code>Raw + Corrected</code>, <code>Corrected Only</code>, and <code>Raw Only</code>, adjust optional display smoothing/downsampling, and compute full-trace <code>dF/F0 (%)</code> and <code>Z-score</code> using either a manual baseline window or a pre-marker window.</p>

        <h3>Tab 3 — Events</h3>
        <ul>
            <li>Select signals (default: <code>MotionCorrected</code>) and filter/select markers, set Pre/Post/Baseline durations (in seconds), choose average Z-score mode, and click <b>Calculate Event dF/F0 &amp; Z-score</b>.</li>
            <li>Customize the trial heatmap <b>Colormap (LUT)</b> (<code>Blue-Green-Yellow</code>, <code>Jet</code>, <code>RdBu_r</code>, <code>Parula</code>, <code>Plasma</code>) and <b>Color Scale</b> (<code>Auto</code> or manual Min/Max).</li>
            <li>Adjusting the horizontal X-axis range (scroll zoom or footer X Left / Span / Right) synchronizes both the average curves and the trial heatmap.</li>
        </ul>

        <h3>Tab 4 — Export</h3>
        <ul>
            <li><b>Default Batch Analysis Inputs:</b> <code>Event dF/F0 CSV</code> and <code>Event Z-score CSV</code> are checked by default so exported recordings can be loaded directly into Step 6 (<b>Fiber Trace Batch</b>). Unchecking either displays a reminder.</li>
            <li>Optional Event figures (<code>Event Overview SVG</code>, <code>Event Heatmap PNG</code>, etc.) and Full-Trace CSV/PNG/SVG outputs can be toggled as needed; your preferences are remembered automatically.</li>
            <li>All exported files are written inside <code>&lt;RecordingFolder&gt;/&lt;FolderName&gt;-Analysis/&lt;OutputSubfolder&gt;/</code>.</li>
        </ul>

        <h2>Step 5: Spontaneous Events</h2>
        <p>Finds stimulus-free transients in a recording that is already loaded in Steps 1–3. No markers are required.</p>
        <ol>
            <li><b>Recording &amp; Signal:</b> pick the channel and the signal to analyse (<code>470 dF/F0</code>, <code>410 dF/F0</code>, or the <code>Ratio</code>). The analysis/reference wavelength and combine mode are used only when the loaded session has no saved configuration.</li>
            <li><b>Detection:</b> <b>Preprocess &amp; Detect</b> re-runs bleaching/motion correction over the analysis window and thresholds the signal at baseline ± <code>n × SD</code> with a sliding baseline window (<code>median + 1.4826·MAD</code> by default). <b>Min inter-event</b> (refractory), <b>Max event width</b>, <b>Min amplitude</b> and <b>Direction</b> (upward/downward) reject unwanted events; excursions clipped by the analysis-window edges are dropped automatically.</li>
            <li><b>Analysis window:</b> type <b>Start</b>/<b>End</b> in minutes, or tick <b>Select range by dragging on the trace</b> and drag out the interval directly on the trace (drag the two handles to fine-tune); <b>Full recording</b> restores the whole run. Detection re-runs automatically after the window changes.</li>
            <li><b>Results:</b> event count and rate, amplitude (mean/median/SD), width above threshold, FWHM, inter-event interval (mean/median/CV), active fraction, and per-event AUC and z-score. The <b>Amplitude / interval split</b> table reports the events grouped into quartile bins of amplitude and of inter-event interval.</li>
            <li><b>Peri-event:</b> <b>Pre</b>/<b>Post</b> and <b>Trial baseline</b> build one row per event, aligned to onset or peak; the page plots the trial matrix plus the mean ± SEM and the median.</li>
            <li><b>Export results...</b> writes <code>*_spontaneous_events.csv</code>, <code>*_spontaneous_peri_event.csv</code>, <code>*_spontaneous_bins.csv</code>, <code>*_spontaneous_summary.txt</code> and PNG/SVG figures into the chosen folder (defaults to the <code>-Analysis</code> folder).</li>
        </ol>

        <h2>Step 6: Fiber Trace Batch</h2>
        <ol>
            <li>Browse your project directory on the <b>right</b> pane (drag column headers to widen <code>Name</code> as needed) and transfer recording folders, <code>-Analysis</code> folders, or <code>event_trials_*.csv</code> files to the <b>left</b> queue using <b>&lt;- Add</b> or <b>&lt;- Scan Folder</b>.</li>
            <li>Batch Analysis exclusively loads Event Trial CSVs (<code>event_trials_*_zscore.csv</code> / <code>event_trials_*_dFF0.csv</code>) and ignores full-trace files.</li>
            <li>Choose Signal Source (<code>Z-score</code> or <code>dF/F0</code>), optional Marker Filter, Time Unit (<code>s</code>, <code>min</code>, or <code>h</code>), and Plot Scale (default <code>4.0 × 3.0 in</code>, 4:3 aspect ratio).</li>
            <li>Click <b>Run Batch Plot</b> (or <b>Auto Scale Axes</b>) to preview the aligned group mean ± SEM plot and export <code>plot.svg</code>, <code>metrics.csv</code>, and <code>aligned_summary.csv</code>.</li>
        </ol>

        <h2>Plot Mouse &amp; Keyboard Shortcuts</h2>
        <table>
            <tr><th>Action</th><th>Effect</th></tr>
            <tr><td><code>Mouse Wheel</code> (over plot)</td><td>Zoom X-axis in/out around cursor</td></tr>
            <tr><td><code>Alt + Mouse Wheel</code></td><td>Zoom Y-axis of hovered panel</td></tr>
            <tr><td><code>Shift + Mouse Wheel</code></td><td>Scroll vertically through stacked panels</td></tr>
            <tr><td><code>Left-Drag</code> (inside plot)</td><td>Box zoom to selected region</td></tr>
            <tr><td><code>Left-Drag</code> (on X or Y axis labels)</td><td>Pan X-axis or Y-axis</td></tr>
            <tr><td><code>Double-Click</code> (on plot)</td><td>Restore initial full view</td></tr>
            <tr><td><code>Shift + Click</code> (Marker Check)</td><td>Pick timestamp into Direct Add box</td></tr>
            <tr><td><code>Click / Ctrl+Click / Alt+Drag + Right-Click</code> (Marker Check)</td><td>Select &amp; batch-edit markers directly on plot</td></tr>
        </table>
    )").arg(accent, muted, code_bg, border);

    browser->setHtml(html);
    lay->addWidget(browser, 1);

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::accept);
    lay->addWidget(btns);

    dlg.exec();
}

void MainWindow::applyThemeToAll(ThemeMode mode) {
    theme_mode_ = mode;
    bool dark = (mode == ThemeMode::Dark);
    apply_app_theme(*qApp, mode);
    theme_btn_->setText(dark ? "Switch to Light Mode" : "Switch to Dark Mode");
    page_data_input_->setDarkMode(dark);
    page_marker_check_->setDarkMode(dark);
    page_data_qc_->setDarkMode(dark);
    page_single_trace_->setDarkMode(dark);
    page_spont_events_->setDarkMode(dark);
    page_fiber_batch_->setDarkMode(dark);
}

SessionState MainWindow::buildQcAppliedSession(const SessionState& raw_st) const {
    SessionState out = raw_st;
    if (!raw_st.qc_config.empty() && !raw_st.recording.time_min.empty()) {
        try {
            auto qc_res = apply_data_qc(raw_st.recording, raw_st.working_markers, raw_st.qc_config);
            out.recording = std::move(qc_res.recording);
            out.working_markers = std::move(qc_res.working_markers);
        } catch (...) {
            // Fall back to raw recording if saved QC rules cannot be applied cleanly
        }
    }
    return out;
}

void MainWindow::updateSessionStatusLabel() {
    if (!current_session_) {
        session_status_lbl_->setText("No active recording");
        return;
    }
    QString qc_tag;
    if (!current_session_->qc_config.empty()) {
        qc_tag = QString(" | QC: %1A/%2J")
                     .arg(current_session_->qc_config.artifact_removals.size())
                     .arg(current_session_->qc_config.jump_corrections.size());
    }
    session_status_lbl_->setText(
        QString("Active: %1\n%2 | %3 markers%4")
            .arg(QString::fromStdString(current_session_->recording.folder.filename().string()))
            .arg(QString::fromStdString(current_session_->recording.source_type))
            .arg(current_session_->working_markers.size())
            .arg(qc_tag));
}

void MainWindow::onSessionLoaded(const SessionState& st) {
    // Explicitly free old recording buffers across all pages BEFORE attaching the new recording!
    save_debounce_timer_->stop();
    save_pending_ = false;
    markers_dirty_ = false;
    qc_dirty_ = false;
    page_marker_check_->clearSession();
    page_data_qc_->clearSession();
    page_single_trace_->clearSession();
    page_spont_events_->clearSession();
    current_session_.reset();

    current_session_ = st;
    page_marker_check_->setSession(*current_session_);
    page_data_qc_->setSession(*current_session_);
    page_single_trace_->setRawWorkingMarkers(current_session_->working_markers);
    page_single_trace_->setSession(buildQcAppliedSession(*current_session_));
    page_spont_events_->setSession(buildQcAppliedSession(*current_session_));

    updateSessionStatusLabel();
    statusBar()->showMessage(
        QString("Loaded %1 (%2) in %3 ms%4")
            .arg(QString::fromStdString(st.recording.folder.string()))
            .arg(QString::fromStdString(st.recording.source_type))
            .arg(st.load_elapsed_ms, 0, 'f', 0)
            .arg(st.loaded_from_binary_cache ? " [from .aafpa binary cache]" : ""),
        6000);

    // If freshly loaded from raw data (no binary cache yet), write initial binary cache non-destructively!
    if (!st.loaded_from_binary_cache) {
        schedulePersistSessionBinary();
    }
}

void MainWindow::onMarkersUpdated(const std::vector<RwdMarker>& markers) {
    if (!current_session_) return;
    current_session_->working_markers = markers;
    page_data_qc_->setWorkingMarkers(markers);
    page_single_trace_->setRawWorkingMarkers(markers);
    if (!current_session_->qc_config.empty() && !current_session_->recording.time_min.empty()) {
        try {
            auto qc_res = apply_data_qc(current_session_->recording, markers, current_session_->qc_config);
            page_single_trace_->setWorkingMarkers(qc_res.working_markers);
        } catch (...) {
            page_single_trace_->setWorkingMarkers(markers);
        }
    } else {
        page_single_trace_->setWorkingMarkers(markers);
    }
    page_data_input_->displaySessionSummary(*current_session_);
    updateSessionStatusLabel();
    // Mark dirty in memory only; persist to .aafpa on milestone button
    markers_dirty_ = true;
}

void MainWindow::onQcUpdated(const RwdDataQcConfig& qc_cfg, bool persist_now) {
    if (!current_session_) return;
    current_session_->qc_config = qc_cfg;
    current_session_->saved_fits.clear();
    current_session_->has_saved_config = false;

    SessionState qc_st = buildQcAppliedSession(*current_session_);
    qc_st.has_saved_config = false;
    qc_st.saved_fits.clear();
    page_single_trace_->setRawWorkingMarkers(current_session_->working_markers);
    page_single_trace_->setSession(qc_st);
    page_spont_events_->clearSession();
    page_spont_events_->setSession(qc_st);
    updateSessionStatusLabel();

    if (persist_now) {
        qc_dirty_ = false;
        schedulePersistSessionBinary();
    } else {
        qc_dirty_ = true;
    }
}

void MainWindow::onSavedAnalysisLoaded(const LoadedSavedAnalysis& saved) {
    if (!current_session_) return;
    LoadedSavedAnalysis resolved = saved;
    if (!saved.json_path.empty()) {
        try {
            resolved = load_saved_rwd_analysis(saved.json_path, current_session_->recording);
        } catch (...) {}
    }

    apply_saved_analysis_to_session(*current_session_, resolved);
    page_marker_check_->setSession(*current_session_);
    page_data_qc_->setSession(*current_session_);
    page_single_trace_->setRawWorkingMarkers(current_session_->working_markers);
    page_single_trace_->setSession(buildQcAppliedSession(*current_session_));
    page_spont_events_->setSession(buildQcAppliedSession(*current_session_));
    page_data_input_->displaySessionSummary(*current_session_);
    updateSessionStatusLabel();
    schedulePersistSessionBinary();
    statusBar()->showMessage(
        QString("Restored saved analysis from %1 — inspect, edit, and re-export anytime.")
            .arg(QString::fromStdString(resolved.suggested_output_name)),
        6000);
}

void MainWindow::onSessionStateChanged(const SessionState& st) {
    if (!current_session_) {
        current_session_ = st;
    } else {
        // Keep raw unmodified recording, raw working_markers, and qc_config intact so .aafpa stays non-destructive!
        current_session_->has_saved_config = st.has_saved_config;
        current_session_->processing_config = st.processing_config;
        current_session_->norm_config = st.norm_config;
        current_session_->event_pre_s = st.event_pre_s;
        current_session_->event_post_s = st.event_post_s;
        current_session_->event_base_s = st.event_base_s;
        current_session_->event_pooled_sd = st.event_pooled_sd;
        current_session_->event_z_mode = st.event_z_mode;
        current_session_->event_smooth_s = st.event_smooth_s;
        current_session_->event_downsample_enabled = st.event_downsample_enabled;
        current_session_->event_downsample_mode = st.event_downsample_mode;
        current_session_->event_downsample_value = st.event_downsample_value;
        current_session_->event_has_result = st.event_has_result;
        current_session_->event_signal_keys = st.event_signal_keys;
        current_session_->event_marker_names = st.event_marker_names;
        current_session_->event_heatmap_cmap = st.event_heatmap_cmap;
        current_session_->event_heatmap_auto = st.event_heatmap_auto;
        current_session_->event_heatmap_vmin = st.event_heatmap_vmin;
        current_session_->event_heatmap_vmax = st.event_heatmap_vmax;
        current_session_->saved_fits = st.saved_fits;
    }
    schedulePersistSessionBinary();
}

void MainWindow::schedulePersistSessionBinary() {
    if (!current_session_ || current_session_->recording.folder.empty()) return;
    if (save_in_flight_) {
        save_pending_ = true;
        return;
    }
    save_debounce_timer_->start();
}

void MainWindow::runSerializedSessionSave() {
    if (!current_session_ || current_session_->recording.folder.empty()) return;
    if (save_in_flight_) {
        save_pending_ = true;
        return;
    }
    save_in_flight_ = true;
    save_pending_ = false;
    auto analysis_dir = get_analysis_directory(current_session_->recording.folder);
    auto target = analysis_dir / kSessionBinaryFilename;
    SessionState snapshot = *current_session_;
    (void)QtConcurrent::run([this, analysis_dir, target, snapshot = std::move(snapshot)]() {
        try {
            std::filesystem::create_directories(analysis_dir);
            save_session_binary(target, snapshot);
        } catch (...) {
            // Non-fatal if recording folder is read-only
        }
        QMetaObject::invokeMethod(this, [this]() {
            save_in_flight_ = false;
            if (save_pending_) {
                save_pending_ = false;
                save_debounce_timer_->start();
            }
        }, Qt::QueuedConnection);
    });
}

} // namespace aaplot

#include "ui/page_data_input.hpp"
#include "core/inper_transfer.hpp"

#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QMetaObject>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

namespace aaplot {

namespace {
QColor wl_col(const std::string& wl) {
    if (wl == "410") return QColor(124, 58, 237);
    if (wl == "470") return QColor(5, 150, 105);
    if (wl == "560") return QColor(225, 29, 72);
    return QColor(15, 118, 110);
}
} // namespace

PageDataInput::PageDataInput(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(10);

    auto* hdr = new QLabel("1. Data Input (RWD CSV / Inper SQLite Auto-Loader)");
    hdr->setProperty("pageHeader", true);
    auto* desc = new QLabel("Select a recording folder (Fluorescence.csv or data.db). Original raw files are strictly read-only. Session cache & analysis outputs are saved automatically in <FolderName>-Analysis/.");
    desc->setProperty("pageDesc", true);
    desc->setWordWrap(true);
    root->addWidget(hdr);
    root->addWidget(desc);

    auto* splitter = new QSplitter(Qt::Horizontal);

    auto* left_scroll = new QScrollArea();
    left_scroll->setWidgetResizable(true);
    left_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left_scroll->setMinimumWidth(410);
    left_scroll->setMaximumWidth(520);

    auto* left_w = new QWidget();
    auto* llay = new QVBoxLayout(left_w);
    llay->setContentsMargins(0, 0, 6, 0);
    llay->setSpacing(10);

    auto* src_box = new QGroupBox("Recording Source");
    auto* sl = new QVBoxLayout(src_box);
    path_edit_ = new QLineEdit();
    path_edit_->setPlaceholderText("Choose folder containing Fluorescence.csv or data.db...");
    QSettings qs("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    path_edit_->setText(qs.value("last_input_path", "").toString());

    auto* browse_row = new QHBoxLayout();
    auto* b_dir = new QPushButton("Select Folder...");
    auto* b_file = new QPushButton("Select .csv / .db...");
    browse_row->addWidget(b_dir, 1);
    browse_row->addWidget(b_file, 1);

    auto* act_row = new QHBoxLayout();
    load_btn_ = new QPushButton("Load Recording");
    load_btn_->setProperty("primary", true);
    reload_raw_btn_ = new QPushButton("Re-read Raw");
    reload_raw_btn_->setToolTip("Ignore binary session cache and re-parse Fluorescence.csv / data.db");
    cancel_btn_ = new QPushButton("Cancel");
    cancel_btn_->setProperty("danger", true);
    cancel_btn_->setEnabled(false);
    act_row->addWidget(load_btn_, 2);
    act_row->addWidget(reload_raw_btn_, 1);
    act_row->addWidget(cancel_btn_);

    sl->addWidget(path_edit_);
    sl->addLayout(browse_row);
    sl->addLayout(act_row);
    llay->addWidget(src_box);

    progress_ = new QProgressBar();
    progress_->setVisible(false);
    llay->addWidget(progress_);

    auto* sum_box = new QGroupBox("Loaded Recording Summary");
    auto* suml = new QVBoxLayout(sum_box);
    summary_lbl_ = new QLabel("No recording loaded yet.");
    summary_lbl_->setWordWrap(true);
    summary_lbl_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    suml->addWidget(summary_lbl_);

    export_csv_btn_ = new QPushButton("Optional: Export Inper Raw CSVs to Disk...");
    export_csv_btn_->setEnabled(false);
    suml->addWidget(export_csv_btn_);
    llay->addWidget(sum_box);

    auto* nav_box = new QGroupBox("Next Pipeline Step");
    auto* navl = new QHBoxLayout(nav_box);
    next_marker_btn_ = new QPushButton("2. Marker Check ->");
    next_marker_btn_->setProperty("primary", true);
    next_marker_btn_->setEnabled(false);
    next_trace_btn_ = new QPushButton("3. Single Trace ->");
    next_trace_btn_->setEnabled(false);
    navl->addWidget(next_marker_btn_, 1);
    navl->addWidget(next_trace_btn_, 1);
    llay->addWidget(nav_box);

    auto* log_box = new QGroupBox("Load Log");
    auto* logl = new QVBoxLayout(log_box);
    log_view_ = new QPlainTextEdit();
    log_view_->setReadOnly(true);
    log_view_->setFont(QFont("Consolas", 8));
    log_view_->setMinimumHeight(140);
    logl->addWidget(log_view_);
    llay->addWidget(log_box, 1);

    left_scroll->setWidget(left_w);
    splitter->addWidget(left_scroll);

    auto* right_w = new QWidget();
    auto* rlay = new QVBoxLayout(right_w);
    rlay->setContentsMargins(6, 0, 0, 0);
    rlay->setSpacing(6);
    auto* ptop = new QHBoxLayout();
    auto* zhint = new QLabel("Wheel: Zoom X  |  Alt+Wheel: Zoom Y  |  Shift+Wheel: Scroll  |  Drag: Box Zoom  |  Double-Click: Reset");
    zhint->setProperty("pageDesc", true);
    auto* reset_btn = new QPushButton("Reset View");
    ptop->addWidget(zhint, 1);
    ptop->addWidget(reset_btn);
    rlay->addLayout(ptop);

    plot_view_ = new ScrollablePlotView();
    plot_view_->canvas()->setXUnit("min");
    rlay->addWidget(plot_view_, 1);
    connect(reset_btn, &QPushButton::clicked, plot_view_->canvas(), &SciPlotCanvas::restoreInitialView);

    splitter->addWidget(right_w);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    root->addWidget(splitter, 1);

    connect(b_dir, &QPushButton::clicked, this, &PageDataInput::browseFolder);
    connect(b_file, &QPushButton::clicked, this, &PageDataInput::browseFile);
    connect(load_btn_, &QPushButton::clicked, this, [this]() { loadSelectedPath(false); });
    connect(reload_raw_btn_, &QPushButton::clicked, this, [this]() { loadSelectedPath(true); });
    connect(cancel_btn_, &QPushButton::clicked, this, &PageDataInput::cancelLoad);
    connect(export_csv_btn_, &QPushButton::clicked, this, &PageDataInput::exportInperCsvs);
    connect(next_marker_btn_, &QPushButton::clicked, this, &PageDataInput::goToMarkerCheck);
    connect(next_trace_btn_, &QPushButton::clicked, this, &PageDataInput::goToSingleTrace);
}

void PageDataInput::setDarkMode(bool dark) {
    plot_view_->setDarkMode(dark);
}

void PageDataInput::setBusy(bool busy) {
    load_btn_->setEnabled(!busy);
    reload_raw_btn_->setEnabled(!busy);
    cancel_btn_->setEnabled(busy);
    progress_->setVisible(busy);
    if (busy) progress_->setRange(0, 0);
}

void PageDataInput::browseFolder() {
    QString d = QFileDialog::getExistingDirectory(this, "Select Recording Folder", path_edit_->text());
    if (!d.isEmpty()) {
        path_edit_->setText(d);
        loadSelectedPath(false);
    }
}

void PageDataInput::browseFile() {
    QString f = QFileDialog::getOpenFileName(this, "Select Fluorescence.csv or data.db", path_edit_->text(),
                                             "Photometry Data (Fluorescence.csv *.db *.csv);;All Files (*.*)");
    if (!f.isEmpty()) {
        path_edit_->setText(f);
        loadSelectedPath(false);
    }
}

void PageDataInput::cancelLoad() {
    cancel_flag_.store(true, std::memory_order_relaxed);
    log_view_->appendPlainText("Cancellation requested...");
}

void PageDataInput::loadSelectedPath(bool force_raw) {
    QString p = path_edit_->text().trimmed();
    if (p.isEmpty()) {
        QMessageBox::warning(this, "Missing Path", "Please select a recording folder or data file.");
        return;
    }
    QSettings qs("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    qs.setValue("last_input_path", p);

    log_view_->clear();
    // Free previous raw preview plot vectors immediately before loading the next folder!
    plot_view_->canvas()->setPanels({});
    cancel_flag_.store(false, std::memory_order_relaxed);
    const uint64_t gen = ++load_gen_;
    setBusy(true);

    auto log_cb = [this](const std::string& msg) {
        QString qm = QString::fromStdString(msg);
        QMetaObject::invokeMethod(this, [this, qm]() { log_view_->appendPlainText(qm); }, Qt::QueuedConnection);
    };

    std::filesystem::path fpath(p.toStdString());
    (void)QtConcurrent::run([this, fpath, force_raw, log_cb, gen]() {
        try {
            SessionState st = load_recording_session_auto(fpath, force_raw, log_cb, &cancel_flag_);
            QMetaObject::invokeMethod(this, [this, gen, st = std::move(st)]() mutable {
                if (gen != load_gen_) return;
                setBusy(false);
                displaySessionSummary(st);
                emit sessionLoaded(st);
            }, Qt::QueuedConnection);
        } catch (const std::exception& e) {
            QString err = QString::fromStdString(e.what());
            QMetaObject::invokeMethod(this, [this, gen, err]() {
                if (gen != load_gen_) return;
                setBusy(false);
                log_view_->appendPlainText("[ERROR] " + err);
                QMessageBox::critical(this, "Data Load Error", err);
            }, Qt::QueuedConnection);
        }
    });
}

void PageDataInput::displaySessionSummary(const SessionState& st) {
    const auto& rec = st.recording;
    current_db_path_ = (rec.source_file.extension() == ".db") ? rec.source_file : std::filesystem::path{};
    export_csv_btn_->setEnabled(!current_db_path_.empty());
    next_marker_btn_->setEnabled(true);
    next_trace_btn_->setEnabled(true);

    QString ch_info;
    for (const auto& ch : rec.channel_names) {
        ch_info += QString::fromStdString(ch) + " (";
        const auto& wls = rec.channel_wavelengths.at(ch);
        for (size_t i = 0; i < wls.size(); ++i) ch_info += (i ? "/" : "") + QString::fromStdString(wls[i]);
        ch_info += ")  ";
    }
    double dur_min = rec.time_min.empty() ? 0.0 : (rec.time_min.back() - rec.time_min.front());
    QString cache_note = st.loaded_from_binary_cache
        ? QString("<span style='color:#0D9488;font-weight:700;'>Restored from binary cache (%1 ms)</span>").arg(st.load_elapsed_ms, 0, 'f', 0)
        : QString("Loaded from raw source (%1 ms) & saved binary cache").arg(st.load_elapsed_ms, 0, 'f', 0);

    summary_lbl_->setText(QString(
        "<b>Folder:</b> %1<br>"
        "<b>Format:</b> %2<br>"
        "<b>Status:</b> %3<br>"
        "<b>Samples:</b> %4 &nbsp;|&nbsp; <b>Duration:</b> %5 min &nbsp;|&nbsp; <b>Rate:</b> %6 Hz<br>"
        "<b>Channels:</b> %7<br>"
        "<b>Working Markers:</b> %8")
        .arg(QString::fromStdString(rec.folder.filename().string()),
             QString::fromStdString(rec.source_type),
             cache_note)
        .arg(rec.time_s.size())
        .arg(dur_min, 0, 'f', 2)
        .arg(rec.sample_rate_hz, 0, 'f', 2)
        .arg(ch_info)
        .arg(st.working_markers.size()));

    for (const auto& w : rec.warnings) log_view_->appendPlainText("[INFO] " + QString::fromStdString(w));

    // Preview raw channels
    std::vector<PlotPanelSpec> panels;
    for (const auto& ch : rec.channel_names) {
        for (const auto& wl : rec.channel_wavelengths.at(ch)) {
            PlotPanelSpec p;
            p.title = QString("Raw %1 - %2 nm").arg(QString::fromStdString(ch), QString::fromStdString(wl));
            p.y_label = "Counts";
            p.series.push_back({QString("%1-%2").arg(QString::fromStdString(ch), QString::fromStdString(wl)),
                                rec.time_min, rec.columns.at(ch + "-" + wl), {}, wl_col(wl), 1.3});
            for (const auto& m : st.working_markers) {
                PlotVLine vl; vl.x = m.time_min;
                vl.x_end = (m.duration_s > 0.0) ? (m.time_min + m.duration_s / 60.0) : m.time_min;
                vl.color = QColor(239, 68, 68, 150); vl.line_width = 1.0;
                p.vlines.push_back(vl);
            }
            panels.push_back(std::move(p));
        }
    }
    if (!panels.empty()) panels.back().x_label = "Time (min)";
    plot_view_->canvas()->setPanels(panels);
}

void PageDataInput::exportInperCsvs() {
    if (current_db_path_.empty()) return;
    QString out = QFileDialog::getExistingDirectory(this, "Choose Output Folder for Inper CSVs",
                                                    QString::fromStdString(current_db_path_.parent_path().string()));
    if (out.isEmpty()) return;
    InperTransferOptions opts;
    opts.input_path = current_db_path_;
    opts.output_dir = std::filesystem::path(out.toStdString());
    opts.overwrite = true;
    opts.skip_unaligned = true;
    setBusy(true);
    log_view_->appendPlainText("Exporting Inper CSVs to " + out + " ...");
    (void)QtConcurrent::run([this, opts]() {
        try {
            auto stats = run_inper_transfer_single(opts);
            QMetaObject::invokeMethod(this, [this, stats]() {
                setBusy(false);
                log_view_->appendPlainText(QString("Exported %1 aligned rows & %2 markers to %3")
                    .arg(stats.aligned_rows).arg(stats.marker_count).arg(QString::fromStdString(stats.output_dir.string())));
            }, Qt::QueuedConnection);
        } catch (const std::exception& e) {
            QString err = QString::fromStdString(e.what());
            QMetaObject::invokeMethod(this, [this, err]() {
                setBusy(false);
                QMessageBox::critical(this, "Export Error", err);
            }, Qt::QueuedConnection);
        }
    });
}

} // namespace aaplot

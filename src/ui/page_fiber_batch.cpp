#include "ui/page_fiber_batch.hpp"
#include "core/fiber_batch.hpp"
#include "plotting/figure_exporter.hpp"

#include <QColorDialog>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrent>

#include <algorithm>
#include <cmath>

namespace aaplot {

PageFiberBatch::PageFiberBatch(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(14, 12, 14, 12);
    root->setSpacing(8);

    auto* hdr = new QLabel("Fiber Trace Batch Analysis (Multi-Animal / Multi-Channel Event Picker)");
    hdr->setProperty("pageHeader", true);
    auto* desc = new QLabel("Supports hierarchy: <AnimalID>/<AnimalID>-Analysis/<ChannelFolder>/event_trials_*.csv. Pick animal/channel folders on the right, filter by channel or wavelength (MotionCorrected, 470, 410), and customize aspect ratio & typography.");
    desc->setProperty("pageDesc", true);
    desc->setWordWrap(true);
    root->addWidget(hdr);
    root->addWidget(desc);

    auto* vsplit = new QSplitter(Qt::Vertical);

    // TOP: Dual-Pane Selector (Left: Analysis Queue | Middle: Arrows | Right: File Browser)
    auto* dual_box = new QGroupBox("Select Event Trial Items (Left: Queue  <-->  Right: File && Folder Browser)");
    auto* dual_lay = new QHBoxLayout(dual_box);
    dual_lay->setSpacing(10);

    auto* q_col = new QVBoxLayout();
    q_col->addWidget(new QLabel("<b>Selected Event Trial Items (Animal / Channel)</b>"));
    queue_tbl_ = new QTableWidget(0, 3);
    queue_tbl_->setHorizontalHeaderLabels({"Animal / Channel", "Detected Result", "Path"});
    queue_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    queue_tbl_->horizontalHeader()->setStretchLastSection(true);
    queue_tbl_->setColumnWidth(0, 180);
    queue_tbl_->setColumnWidth(1, 130);
    queue_tbl_->setSelectionBehavior(QAbstractItemView::SelectRows);
    queue_tbl_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    queue_tbl_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    queue_tbl_->setAlternatingRowColors(true);
    q_col->addWidget(queue_tbl_, 1);
    dual_lay->addLayout(q_col, 5);

    auto* mid_col = new QVBoxLayout();
    mid_col->addStretch();
    auto* btn_add = new QPushButton("<- Add");
    btn_add->setProperty("primary", true);
    btn_add->setToolTip("Add selected files/folders (auto-expands multi-channel folders inside -Analysis)");
    auto* btn_add_dir = new QPushButton("<- Scan Folder");
    btn_add_dir->setToolTip("Recursively scan selected folder on right for all matching channel Event Trial CSVs");
    auto* btn_rem = new QPushButton("Remove ->");
    auto* btn_clr = new QPushButton("Clear All ->");
    for (auto* b : {btn_add, btn_add_dir, btn_rem, btn_clr}) { b->setMinimumWidth(115); mid_col->addWidget(b); }
    mid_col->addStretch();
    dual_lay->addLayout(mid_col, 0);

    auto* b_col = new QVBoxLayout();
    auto* b_top = new QHBoxLayout();
    browser_root_edit_ = new QLineEdit();
    QSettings qs("YulongLiLab", "AAFiberPhotometryAnalysisv1.0");
    QString init_root = qs.value("batch_browser_root", "D:/").toString();
    browser_root_edit_->setText(init_root);
    auto* b_go = new QPushButton("Go");
    auto* b_pick = new QPushButton("Browse...");
    b_top->addWidget(new QLabel("<b>Browse:</b>"));
    b_top->addWidget(browser_root_edit_, 1);
    b_top->addWidget(b_go);
    b_top->addWidget(b_pick);
    b_col->addLayout(b_top);

    fs_model_ = new QFileSystemModel(this);
    fs_model_->setFilter(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot);
    fs_tree_ = new QTreeView();
    fs_tree_->setModel(fs_model_);
    fs_tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    fs_tree_->setAlternatingRowColors(true);
    fs_tree_->setIndentation(14);
    fs_tree_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    fs_tree_->setColumnHidden(1, true);
    fs_tree_->setColumnHidden(2, true);
    // Stretch last visible column (Date Modified) to fill viewport (eliminates empty white box!)
    // while keeping Name Interactive so user can freely drag Name arbitrarily wide!
    fs_tree_->header()->setStretchLastSection(true);
    fs_tree_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    fs_tree_->header()->setSectionResizeMode(3, QHeaderView::Interactive);
    fs_tree_->setColumnWidth(0, 340);
    fs_tree_->setColumnWidth(3, 130);
    fs_tree_->setRootIndex(fs_model_->setRootPath(init_root));
    b_col->addWidget(fs_tree_, 1);
    dual_lay->addLayout(b_col, 5);

    vsplit->addWidget(dual_box);

    // BOTTOM: Parameters (Left) + Preview/Metrics Tabs (Right)
    auto* bot_split = new QSplitter(Qt::Horizontal);

    auto* p_scroll = new QScrollArea();
    p_scroll->setWidgetResizable(true);
    p_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    p_scroll->setMinimumWidth(420);
    p_scroll->setMaximumWidth(500);
    auto* pw = new QWidget();
    auto* pl = new QVBoxLayout(pw);
    pl->setContentsMargins(0, 0, 6, 0);
    pl->setSpacing(8);

    // Group 1: Data & Channel/Wavelength Selection
    auto* data_box = new QGroupBox("1. Data, Channel && Wavelength Filter");
    auto* df = new QFormLayout(data_box);
    df->setSpacing(6);

    auto* out_r = new QHBoxLayout();
    out_dir_edit_ = new QLineEdit();
    out_dir_edit_->setPlaceholderText("Choose batch output folder...");
    out_dir_edit_->setText(qs.value("batch_output_dir", "").toString());
    auto* b_out = new QPushButton("..."); b_out->setFixedWidth(38);
    out_r->addWidget(out_dir_edit_, 1); out_r->addWidget(b_out);

    out_preview_lbl_ = new QLabel("Auto subfolder: <Parent>_<Metric>_<Event>_<Channel>_<Wavelength>");
    out_preview_lbl_->setProperty("pageDesc", true);
    out_preview_lbl_->setWordWrap(true);

    sig_pref_combo_ = new QComboBox();
    sig_pref_combo_->addItem("Z-score (Event Trials)", "zscore");
    sig_pref_combo_->addItem("dF/F0 (%) (Event Trials)", "dff");

    wl_filter_combo_ = new QComboBox();
    wl_filter_combo_->addItem("Auto (MotionCorrected first)", "auto");
    wl_filter_combo_->addItem("MotionCorrected", "MotionCorrected");
    wl_filter_combo_->addItem("470 nm", "470");
    wl_filter_combo_->addItem("410 nm", "410");
    wl_filter_combo_->addItem("560 nm", "560");

    channel_filter_combo_ = new QComboBox();
    channel_filter_combo_->setEditable(true);
    channel_filter_combo_->addItem("All Channels", "");
    channel_filter_combo_->lineEdit()->setPlaceholderText("Auto-detected channels (e.g. CH1, CH2)");

    align_marker_combo_ = new QComboBox();
    align_marker_combo_->setEditable(true);
    align_marker_combo_->addItem("All Events", "");
    align_marker_combo_->lineEdit()->setPlaceholderText("Auto-detected event names (e.g. shock)");

    pool_trials_chk_ = new QCheckBox("Pool individual trials (unchecked = mean per channel)");

    df->addRow("Output Folder:", out_r);
    df->addRow("", out_preview_lbl_);
    df->addRow("Metric:", sig_pref_combo_);
    df->addRow("Trace / Wavelength:", wl_filter_combo_);
    df->addRow("Channel (Auto):", channel_filter_combo_);
    df->addRow("Event (Auto):", align_marker_combo_);
    df->addRow("", pool_trials_chk_);
    pl->addWidget(data_box);

    // Group 2: Plot Scale, Aspect Ratio & Axes
    auto* cfg_box = new QGroupBox("2. Plot Aspect Ratio, Axes && Metrics");
    auto* cf = new QFormLayout(cfg_box);
    cf->setSpacing(6);

    time_unit_combo_ = new QComboBox();
    time_unit_combo_->addItem("Auto", "auto");
    time_unit_combo_->addItem("Seconds (s)", "s");
    time_unit_combo_->addItem("Minutes (min)", "min");
    time_unit_combo_->addItem("Hours (h)", "h");

    color_combo_ = new QComboBox(); color_combo_->addItems({"Yellow", "Blue"});
    sem_chk_ = new QCheckBox("Show SEM shading band");
    sem_chk_->setChecked(false);

    aspect_preset_combo_ = new QComboBox();
    aspect_preset_combo_->addItem("4:3 (Default)", "4:3");
    aspect_preset_combo_->addItem("1:1 (Square)", "1:1");
    aspect_preset_combo_->addItem("16:9 (Wide)", "16:9");
    aspect_preset_combo_->addItem("3:2", "3:2");
    aspect_preset_combo_->addItem("Custom W x H", "custom");

    w_spin_ = new QDoubleSpinBox(); w_spin_->setRange(1.0, 30.0); w_spin_->setDecimals(2); w_spin_->setValue(4.0); w_spin_->setSuffix(" in");
    h_spin_ = new QDoubleSpinBox(); h_spin_->setRange(1.0, 30.0); h_spin_->setDecimals(2); h_spin_->setValue(3.0); h_spin_->setSuffix(" in");
    auto* szr = new QHBoxLayout();
    szr->addWidget(new QLabel("W:")); szr->addWidget(w_spin_, 1);
    szr->addWidget(new QLabel("H:")); szr->addWidget(h_spin_, 1);

    xmin_spin_ = new QDoubleSpinBox(); xmin_spin_->setRange(-1e5, 1e5); xmin_spin_->setValue(-5.0); xmin_spin_->setDecimals(3);
    xmax_spin_ = new QDoubleSpinBox(); xmax_spin_->setRange(-1e5, 1e5); xmax_spin_->setValue(30.0); xmax_spin_->setDecimals(3);
    xstep_spin_ = new QDoubleSpinBox(); xstep_spin_->setRange(0.001, 1e5); xstep_spin_->setValue(10.0); xstep_spin_->setDecimals(3);
    auto* xr = new QHBoxLayout(); xr->addWidget(xmin_spin_, 1); xr->addWidget(new QLabel("to")); xr->addWidget(xmax_spin_, 1);

    ymin_spin_ = new QDoubleSpinBox(); ymin_spin_->setRange(-1e6, 1e6); ymin_spin_->setValue(-5.0); ymin_spin_->setDecimals(2);
    ymax_spin_ = new QDoubleSpinBox(); ymax_spin_->setRange(-1e6, 1e6); ymax_spin_->setValue(30.0); ymax_spin_->setDecimals(2);
    ystep_spin_ = new QDoubleSpinBox(); ystep_spin_->setRange(0.01, 1e6); ystep_spin_->setValue(10.0); ystep_spin_->setDecimals(2);
    auto* yr = new QHBoxLayout(); yr->addWidget(ymin_spin_, 1); yr->addWidget(new QLabel("to")); yr->addWidget(ymax_spin_, 1);

    auto_scale_btn_ = new QPushButton("Auto Scale Axes");

    auc_start_spin_ = new QDoubleSpinBox(); auc_start_spin_->setRange(-1e5, 1e5); auc_start_spin_->setValue(0.0); auc_start_spin_->setDecimals(3);
    auc_end_spin_ = new QDoubleSpinBox(); auc_end_spin_->setRange(-1e5, 1e5); auc_end_spin_->setValue(30.0); auc_end_spin_->setDecimals(3);
    auto* ar = new QHBoxLayout(); ar->addWidget(auc_start_spin_, 1); ar->addWidget(new QLabel("to")); ar->addWidget(auc_end_spin_, 1);
    mean_center_spin_ = new QDoubleSpinBox(); mean_center_spin_->setRange(-1e5, 1e5); mean_center_spin_->setValue(5.0); mean_center_spin_->setDecimals(3);

    x_range_lbl_ = new QLabel("X Range (s):");
    x_step_lbl_ = new QLabel("X Step (s):");
    auc_lbl_ = new QLabel("AUC Window (s):");
    mean_lbl_ = new QLabel("Mean Center (s):");

    cf->addRow("Time Unit:", time_unit_combo_);
    cf->addRow("Color Scheme:", color_combo_);
    cf->addRow("Aspect Ratio:", aspect_preset_combo_);
    cf->addRow("Custom Size:", szr);
    cf->addRow(x_range_lbl_, xr);
    cf->addRow(x_step_lbl_, xstep_spin_);
    cf->addRow("Y Range:", yr);
    cf->addRow("Y Step:", ystep_spin_);
    cf->addRow("", auto_scale_btn_);
    cf->addRow(auc_lbl_, ar);
    cf->addRow(mean_lbl_, mean_center_spin_);
    cf->addRow("", sem_chk_);
    pl->addWidget(cfg_box);

    // Group 3: Trace, Axis & Event Marker Style
    auto* style_box = new QGroupBox("3. Trace, Axis && Event Marker Style");
    auto* sf = new QFormLayout(style_box);
    sf->setSpacing(6);

    indiv_lw_spin_ = new QDoubleSpinBox(); indiv_lw_spin_->setRange(0.1, 10.0); indiv_lw_spin_->setDecimals(2); indiv_lw_spin_->setValue(2.0); indiv_lw_spin_->setSuffix(" pt");
    mean_lw_spin_ = new QDoubleSpinBox(); mean_lw_spin_->setRange(0.2, 12.0); mean_lw_spin_->setDecimals(2); mean_lw_spin_->setValue(5.0); mean_lw_spin_->setSuffix(" pt");
    auto* tr_w_row = new QHBoxLayout();
    tr_w_row->addWidget(new QLabel("Single:")); tr_w_row->addWidget(indiv_lw_spin_, 1);
    tr_w_row->addWidget(new QLabel("Avg:")); tr_w_row->addWidget(mean_lw_spin_, 1);
    sf->addRow("Trace Width:", tr_w_row);

    axis_lw_spin_ = new QDoubleSpinBox(); axis_lw_spin_->setRange(0.2, 10.0); axis_lw_spin_->setDecimals(2); axis_lw_spin_->setValue(2.0); axis_lw_spin_->setSuffix(" pt");
    tick_len_spin_ = new QDoubleSpinBox(); tick_len_spin_->setRange(0.0, 30.0); tick_len_spin_->setDecimals(1); tick_len_spin_->setValue(5.0); tick_len_spin_->setSuffix(" px");
    auto* ax_row = new QHBoxLayout();
    ax_row->addWidget(new QLabel("Axis:")); ax_row->addWidget(axis_lw_spin_, 1);
    ax_row->addWidget(new QLabel("Tick Len:")); ax_row->addWidget(tick_len_spin_, 1);
    sf->addRow("Axis & Ticks:", ax_row);

    tick_pad_spin_ = new QDoubleSpinBox(); tick_pad_spin_->setRange(0.0, 50.0); tick_pad_spin_->setDecimals(1); tick_pad_spin_->setValue(6.0); tick_pad_spin_->setSuffix(" px");
    sf->addRow("Tick-Axis Dist:", tick_pad_spin_);

    xlabel_pad_spin_ = new QDoubleSpinBox(); xlabel_pad_spin_->setRange(0.0, 60.0); xlabel_pad_spin_->setDecimals(1); xlabel_pad_spin_->setValue(8.0); xlabel_pad_spin_->setSuffix(" px");
    ylabel_pad_spin_ = new QDoubleSpinBox(); ylabel_pad_spin_->setRange(0.0, 60.0); ylabel_pad_spin_->setDecimals(1); ylabel_pad_spin_->setValue(8.0); ylabel_pad_spin_->setSuffix(" px");
    auto* lpad_row = new QHBoxLayout();
    lpad_row->addWidget(new QLabel("X:")); lpad_row->addWidget(xlabel_pad_spin_, 1);
    lpad_row->addWidget(new QLabel("Y:")); lpad_row->addWidget(ylabel_pad_spin_, 1);
    sf->addRow("Title-Axis Dist:", lpad_row);

    ev_marker_mode_combo_ = new QComboBox();
    ev_marker_mode_combo_->addItem("Dashed Line (Above Traces)", "dashed");
    ev_marker_mode_combo_->addItem("Shadow / Event Duration (Below Traces)", "shadow");
    ev_marker_mode_combo_->addItem("None", "none");
    sf->addRow("Event Marker:", ev_marker_mode_combo_);

    dash_lw_spin_ = new QDoubleSpinBox(); dash_lw_spin_->setRange(0.2, 10.0); dash_lw_spin_->setDecimals(2); dash_lw_spin_->setValue(5.0); dash_lw_spin_->setSuffix(" pt");
    dash_color_btn_ = new QPushButton("#000000");
    dash_color_btn_->setFixedWidth(88);
    auto* dash_r1 = new QHBoxLayout();
    dash_r1->addWidget(new QLabel("Width:")); dash_r1->addWidget(dash_lw_spin_, 1);
    dash_r1->addWidget(dash_color_btn_, 0);
    sf->addRow("Dashed Line:", dash_r1);

    dash_len_spin_ = new QDoubleSpinBox(); dash_len_spin_->setRange(1.0, 40.0); dash_len_spin_->setDecimals(1); dash_len_spin_->setValue(20.0); dash_len_spin_->setSuffix(" px");
    dash_gap_spin_ = new QDoubleSpinBox(); dash_gap_spin_->setRange(1.0, 40.0); dash_gap_spin_->setDecimals(1); dash_gap_spin_->setValue(20.0); dash_gap_spin_->setSuffix(" px");
    auto* dash_r2 = new QHBoxLayout();
    dash_r2->addWidget(new QLabel("Dash:")); dash_r2->addWidget(dash_len_spin_, 1);
    dash_r2->addWidget(new QLabel("Gap:")); dash_r2->addWidget(dash_gap_spin_, 1);
    sf->addRow("Dash Spacing:", dash_r2);

    ev_dur_lbl_ = new QLabel("Shadow Dur (s):");
    ev_dur_spin_ = new QDoubleSpinBox(); ev_dur_spin_->setRange(0.01, 1e5); ev_dur_spin_->setDecimals(3); ev_dur_spin_->setValue(2.0);
    sf->addRow(ev_dur_lbl_, ev_dur_spin_);

    shadow_alpha_spin_ = new QDoubleSpinBox(); shadow_alpha_spin_->setRange(0.0, 100.0); shadow_alpha_spin_->setDecimals(0); shadow_alpha_spin_->setValue(25.0); shadow_alpha_spin_->setSuffix(" %");
    shadow_color_btn_ = new QPushButton("#94A3B8");
    shadow_color_btn_->setFixedWidth(88);
    auto* sh_row = new QHBoxLayout();
    sh_row->addWidget(new QLabel("Opacity:")); sh_row->addWidget(shadow_alpha_spin_, 1);
    sh_row->addWidget(shadow_color_btn_, 0);
    sf->addRow("Shadow Style:", sh_row);
    pl->addWidget(style_box);

    // Group 4: Custom Fonts & Font Sizes for Every Plot Text Element (All default 30 pt)
    auto* typo_box = new QGroupBox("4. Custom Fonts && Font Sizes (Default 30 pt)");
    auto* tf = new QFormLayout(typo_box);
    tf->setSpacing(6);

    plot_title_edit_ = new QLineEdit();
    plot_title_edit_->setPlaceholderText("Optional plot title...");
    show_legend_chk_ = new QCheckBox("Show Legend");
    show_legend_chk_->setChecked(false);

    auto make_font_row = [&](QFontComboBox*& cb, QDoubleSpinBox*& sp, double def_pt) {
        cb = new QFontComboBox();
        cb->setCurrentFont(QFont("Arial"));
        cb->setMinimumWidth(140);
        sp = new QDoubleSpinBox();
        sp->setRange(5.0, 96.0);
        sp->setDecimals(1);
        sp->setValue(def_pt);
        sp->setSuffix(" pt");
        sp->setFixedWidth(82);
        auto* row = new QHBoxLayout();
        row->setSpacing(5);
        row->addWidget(cb, 1);
        row->addWidget(sp, 0);
        return row;
    };

    tf->addRow("Plot Title:", plot_title_edit_);
    tf->addRow("", show_legend_chk_);
    tf->addRow("Title Font:", make_font_row(title_font_cb_, title_pt_spin_, 30.0));
    tf->addRow("X-Label Font:", make_font_row(xlabel_font_cb_, xlabel_pt_spin_, 30.0));
    tf->addRow("Y-Label Font:", make_font_row(ylabel_font_cb_, ylabel_pt_spin_, 30.0));
    tf->addRow("Tick Font:", make_font_row(tick_font_cb_, tick_pt_spin_, 30.0));
    tf->addRow("Legend Font:", make_font_row(legend_font_cb_, legend_pt_spin_, 30.0));
    pl->addWidget(typo_box);

    auto* act = new QHBoxLayout();
    preview_btn_ = new QPushButton("Preview Batch Plot"); preview_btn_->setProperty("primary", true);
    save_btn_ = new QPushButton("Save Batch"); save_btn_->setProperty("primary", true);
    act->addWidget(preview_btn_, 1); act->addWidget(save_btn_, 1);
    pl->addLayout(act);

    auto* act2 = new QHBoxLayout();
    cancel_btn_ = new QPushButton("Cancel"); cancel_btn_->setProperty("danger", true); cancel_btn_->setEnabled(false);
    open_out_btn_ = new QPushButton("Open Output"); open_out_btn_->setEnabled(false);
    act2->addWidget(cancel_btn_, 1); act2->addWidget(open_out_btn_, 1);
    pl->addLayout(act2);

    progress_ = new QProgressBar(); progress_->setVisible(false);
    pl->addWidget(progress_);

    log_view_ = new QPlainTextEdit();
    log_view_->setReadOnly(true); log_view_->setFont(QFont("Consolas", 8)); log_view_->setMinimumHeight(85);
    pl->addWidget(log_view_, 1);

    p_scroll->setWidget(pw);
    bot_split->addWidget(p_scroll);

    auto* rtabs = new QTabWidget();
    auto* preview_tab = new QWidget();
    auto* pv_lay = new QVBoxLayout(preview_tab);
    pv_lay->setContentsMargins(4, 4, 4, 4);
    pv_lay->setSpacing(4);
    auto* pv_top = new QHBoxLayout();
    auto* pv_hint = new QLabel("Ctrl+Wheel: Zoom Preview");
    pv_hint->setProperty("pageDesc", true);
    preview_x_unit_combo_ = new QComboBox();
    preview_x_unit_combo_->addItem("Auto", "auto");
    preview_x_unit_combo_->addItem("s", "s");
    preview_x_unit_combo_->addItem("min", "min");
    preview_x_unit_combo_->addItem("h", "h");
    preview_x_unit_combo_->setFixedWidth(112);
    pv_top->addWidget(pv_hint, 1);
    pv_top->addWidget(new QLabel("X Unit:"));
    pv_top->addWidget(preview_x_unit_combo_);
    pv_lay->addLayout(pv_top);

    plot_view_ = new ScrollablePlotView();
    plot_view_->canvas()->setXUnit("s");
    plot_view_->setFixedFigurePreviewMode(true, 960, 720, 0.60);
    pv_lay->addWidget(plot_view_, 1);
    rtabs->addTab(preview_tab, "Batch Plot Preview");

    metrics_tbl_ = new QTableWidget(0, 5);
    metrics_tbl_->setHorizontalHeaderLabels({"Animal / Channel", "Source", "Trials", "AUC", "Mean"});
    metrics_tbl_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    metrics_tbl_->setAlternatingRowColors(true);
    rtabs->addTab(metrics_tbl_, "Metrics (metrics.csv)");

    bot_split->addWidget(rtabs);
    bot_split->setStretchFactor(0, 0);
    bot_split->setStretchFactor(1, 1);
    vsplit->addWidget(bot_split);
    vsplit->setStretchFactor(0, 2);
    vsplit->setStretchFactor(1, 3);
    root->addWidget(vsplit, 1);

    connect(btn_add, &QPushButton::clicked, this, &PageFiberBatch::addSelectedFromBrowser);
    connect(btn_add_dir, &QPushButton::clicked, this, &PageFiberBatch::addFolderResultsFromBrowser);
    connect(btn_rem, &QPushButton::clicked, this, &PageFiberBatch::removeSelectedQueueItems);
    connect(btn_clr, &QPushButton::clicked, this, &PageFiberBatch::clearQueue);
    connect(fs_tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex& idx) {
        std::filesystem::path p(fs_model_->filePath(idx).toStdString());
        if (!std::filesystem::is_directory(p)) {
            if (inspect_batch_item(p, sig_pref_combo_->currentData().toString().toStdString(),
                                   currentMarkerFilter(),
                                   currentChannelFilter()).valid) {
                addPathToQueue(p);
                updateDetectedFiltersFromQueue();
                refreshQueueTable();
            }
        }
    });
    connect(b_pick, &QPushButton::clicked, this, &PageFiberBatch::browseRootFolder);
    connect(b_go, &QPushButton::clicked, this, [this]() {
        QString r = browser_root_edit_->text().trimmed();
        if (!r.isEmpty() && QDir(r).exists()) {
            fs_tree_->setRootIndex(fs_model_->setRootPath(r));
            QSettings("YulongLiLab", "AAFiberPhotometryAnalysisv1.0").setValue("batch_browser_root", r);
        }
    });
    connect(b_out, &QPushButton::clicked, this, &PageFiberBatch::browseOutputDir);
    connect(out_dir_edit_, &QLineEdit::textChanged, this, [this]() { updateOutputPreviewLabel(); });
    connect(sig_pref_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        refreshQueueTable();
        updateOutputPreviewLabel();
    });
    connect(wl_filter_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this]() {
        updateOutputPreviewLabel();
    });
    connect(channel_filter_combo_, &QComboBox::currentTextChanged, this, [this]() {
        refreshQueueTable();
        updateOutputPreviewLabel();
    });
    connect(align_marker_combo_, &QComboBox::currentTextChanged, this, [this]() {
        refreshQueueTable();
        updateOutputPreviewLabel();
    });
    connect(time_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PageFiberBatch::onTimeUnitChanged);
    connect(preview_x_unit_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        if (time_unit_combo_->currentIndex() != idx) {
            time_unit_combo_->setCurrentIndex(idx);
        }
    });
    connect(aspect_preset_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PageFiberBatch::onAspectPresetChanged);
    connect(auto_scale_btn_, &QPushButton::clicked, this, &PageFiberBatch::applyAutoScale);

    for (QDoubleSpinBox* sb : {xmin_spin_, xmax_spin_, xstep_spin_, ymin_spin_, ymax_spin_, ystep_spin_}) {
        connect(sb, &QDoubleSpinBox::editingFinished, this, [this]() {
            user_manual_scale_ = true;
            refreshPreviewFromLastResult();
        });
    }
    for (QDoubleSpinBox* sb : {w_spin_, h_spin_}) {
        connect(sb, &QDoubleSpinBox::editingFinished, this, [this]() {
            if (!updating_aspect_) {
                updating_aspect_ = true;
                aspect_preset_combo_->setCurrentIndex(aspect_preset_combo_->findData("custom"));
                updating_aspect_ = false;
            }
            refreshPreviewFromLastResult();
        });
    }
    connect(color_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PageFiberBatch::refreshPreviewFromLastResult);
    connect(sem_chk_, &QCheckBox::toggled, this, &PageFiberBatch::refreshPreviewFromLastResult);
    connect(ev_marker_mode_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &PageFiberBatch::onEventMarkerModeChanged);
    connect(dash_color_btn_, &QPushButton::clicked, this, &PageFiberBatch::pickDashColor);
    connect(shadow_color_btn_, &QPushButton::clicked, this, &PageFiberBatch::pickShadowColor);
    for (QDoubleSpinBox* sp : {indiv_lw_spin_, mean_lw_spin_, axis_lw_spin_, tick_len_spin_, tick_pad_spin_,
                               xlabel_pad_spin_, ylabel_pad_spin_, dash_lw_spin_, dash_len_spin_, dash_gap_spin_,
                               ev_dur_spin_, shadow_alpha_spin_}) {
        connect(sp, &QDoubleSpinBox::editingFinished, this, &PageFiberBatch::refreshPreviewFromLastResult);
    }
    onEventMarkerModeChanged();
    dash_color_btn_->setStyleSheet(QString("background-color: %1; color: #FFFFFF;").arg(dash_color_.name()));
    shadow_color_btn_->setStyleSheet(QString("background-color: %1; color: #0F172A;").arg(shadow_color_.name()));

    connect(plot_title_edit_, &QLineEdit::editingFinished, this, &PageFiberBatch::refreshPreviewFromLastResult);
    connect(show_legend_chk_, &QCheckBox::toggled, this, &PageFiberBatch::refreshPreviewFromLastResult);
    for (QFontComboBox* fc : {title_font_cb_, xlabel_font_cb_, ylabel_font_cb_, tick_font_cb_, legend_font_cb_}) {
        connect(fc, &QFontComboBox::currentFontChanged, this, [this](const QFont&) { refreshPreviewFromLastResult(); });
    }
    for (QDoubleSpinBox* sp : {title_pt_spin_, xlabel_pt_spin_, ylabel_pt_spin_, tick_pt_spin_, legend_pt_spin_}) {
        connect(sp, &QDoubleSpinBox::editingFinished, this, &PageFiberBatch::refreshPreviewFromLastResult);
    }

    connect(preview_btn_, &QPushButton::clicked, this, &PageFiberBatch::previewBatch);
    connect(save_btn_, &QPushButton::clicked, this, &PageFiberBatch::saveBatch);
    connect(cancel_btn_, &QPushButton::clicked, this, &PageFiberBatch::cancelBatch);
    connect(open_out_btn_, &QPushButton::clicked, this, &PageFiberBatch::openOutputFolder);
}

void PageFiberBatch::setDarkMode(bool dark) {
    dark_mode_ = dark;
    // Always keep Batch Plot figure white-background; only style surrounding preview backdrop
    plot_view_->setPreviewBackdropDark(dark);
    if (last_result_) refreshPreviewFromLastResult();
}

std::string PageFiberBatch::currentChannelFilter() const {
    if (!channel_filter_combo_) return "";
    QString txt = channel_filter_combo_->currentText().trimmed();
    if (txt.isEmpty() || txt.compare("All Channels", Qt::CaseInsensitive) == 0) return "";
    return txt.toStdString();
}

std::string PageFiberBatch::currentMarkerFilter() const {
    if (!align_marker_combo_) return "";
    QString txt = align_marker_combo_->currentText().trimmed();
    if (txt.isEmpty() || txt.compare("All Events", Qt::CaseInsensitive) == 0) return "";
    return txt.toStdString();
}

void PageFiberBatch::updateDetectedFiltersFromQueue() {
    auto meta = discover_batch_metadata(selected_items_);

    // Update Channel combo while preserving user selection if still applicable
    {
        QString prev = channel_filter_combo_->currentText().trimmed();
        channel_filter_combo_->blockSignals(true);
        channel_filter_combo_->clear();
        channel_filter_combo_->addItem("All Channels", "");
        for (const auto& ch : meta.channels) {
            channel_filter_combo_->addItem(QString::fromStdString(ch), QString::fromStdString(ch));
        }
        int idx = (!prev.isEmpty() && prev.compare("All Channels", Qt::CaseInsensitive) != 0)
            ? channel_filter_combo_->findText(prev, Qt::MatchFixedString)
            : -1;
        if (idx >= 0) {
            channel_filter_combo_->setCurrentIndex(idx);
        } else if (meta.channels.size() == 1) {
            channel_filter_combo_->setCurrentIndex(1); // Auto-select single detected channel!
        } else if (!prev.isEmpty() && prev.compare("All Channels", Qt::CaseInsensitive) != 0) {
            channel_filter_combo_->setEditText(prev);
        } else {
            channel_filter_combo_->setCurrentIndex(0);
        }
        channel_filter_combo_->blockSignals(false);
    }

    // Update Event combo and auto-select when a unique event (e.g. "shock") is detected
    {
        QString prev = align_marker_combo_->currentText().trimmed();
        align_marker_combo_->blockSignals(true);
        align_marker_combo_->clear();
        align_marker_combo_->addItem("All Events", "");
        for (const auto& ev : meta.events) {
            align_marker_combo_->addItem(QString::fromStdString(ev), QString::fromStdString(ev));
        }
        int idx = (!prev.isEmpty() && prev.compare("All Events", Qt::CaseInsensitive) != 0)
            ? align_marker_combo_->findText(prev, Qt::MatchFixedString)
            : -1;
        if (idx >= 0) {
            align_marker_combo_->setCurrentIndex(idx);
        } else if (meta.events.size() == 1) {
            align_marker_combo_->setCurrentIndex(1); // Auto-select single detected event!
        } else if (!prev.isEmpty() && prev.compare("All Events", Qt::CaseInsensitive) != 0) {
            align_marker_combo_->setEditText(prev);
        } else {
            align_marker_combo_->setCurrentIndex(0);
        }
        align_marker_combo_->blockSignals(false);
    }

    // Auto-fill Shadow Event Duration if analysis_params.json recorded a positive duration for the selected event
    std::string cur_ev = currentMarkerFilter();
    double det_dur_s = 0.0;
    if (!cur_ev.empty() && meta.event_durations_s.count(cur_ev)) det_dur_s = meta.event_durations_s.at(cur_ev);
    else if (meta.event_durations_s.size() == 1) det_dur_s = meta.event_durations_s.begin()->second;
    if (det_dur_s > 0.0 && ev_dur_spin_) {
        double div = batch_time_unit_divisor(prev_time_unit_.toStdString());
        ev_dur_spin_->setValue(det_dur_s / div);
    }

    updateOutputPreviewLabel();
}

void PageFiberBatch::updateOutputPreviewLabel() {
    if (!out_preview_lbl_) return;
    QString out_s = out_dir_edit_->text().trimmed();
    if (out_s.isEmpty()) {
        out_preview_lbl_->setText("Auto subfolder: <Parent>_<Metric>_<Event>_<Channel>_<Wavelength>");
        return;
    }
    auto cfg = readConfigFromUi(!user_manual_scale_);
    auto meta = discover_batch_metadata(selected_items_);
    std::string sub = build_batch_output_subfolder_name(
        std::filesystem::path(out_s.toStdString()), cfg, meta.events, meta.channels, meta.wavelengths);
    out_preview_lbl_->setText(QString("Will create subfolder: %1").arg(QString::fromStdString(sub)));
}

void PageFiberBatch::addPathToQueue(const std::filesystem::path& p) {
    for (const auto& ex : selected_items_) if (ex == p) return;
    selected_items_.push_back(p);
}

void PageFiberBatch::addSelectedFromBrowser() {
    auto idxs = fs_tree_->selectionModel()->selectedRows();
    std::string pref = sig_pref_combo_->currentData().toString().toStdString();
    for (const auto& idx : idxs) {
        std::filesystem::path p(fs_model_->filePath(idx).toStdString());
        if (std::filesystem::is_directory(p)) {
            // Auto-expand cohort / animal / -Analysis folders into distinct channel folders (unfiltered so all channels/events are detected!)
            auto found = discover_batch_items_in_folder(p, pref, "", "");
            if (found.empty()) {
                // Also try alternate metric in case folder currently holds the other metric
                found = discover_batch_items_in_folder(p, (pref == "dff" ? "zscore" : "dff"), "", "");
            }
            if (!found.empty()) {
                for (const auto& fp : found) addPathToQueue(fp);
            } else {
                addPathToQueue(p);
            }
        } else {
            addPathToQueue(p);
        }
    }
    updateDetectedFiltersFromQueue();
    refreshQueueTable();
}

void PageFiberBatch::addFolderResultsFromBrowser() {
    auto idxs = fs_tree_->selectionModel()->selectedRows();
    std::string pref = sig_pref_combo_->currentData().toString().toStdString();
    auto scan_one = [&](const std::filesystem::path& p) {
        if (std::filesystem::is_directory(p)) {
            auto found = discover_batch_items_in_folder(p, pref, "", "");
            if (found.empty()) found = discover_batch_items_in_folder(p, (pref == "dff" ? "zscore" : "dff"), "", "");
            if (found.empty()) addPathToQueue(p);
            else for (const auto& fp : found) addPathToQueue(fp);
        } else {
            addPathToQueue(p);
        }
    };
    if (idxs.isEmpty()) {
        std::filesystem::path root_p(browser_root_edit_->text().trimmed().toStdString());
        scan_one(root_p);
    } else {
        for (const auto& idx : idxs) {
            scan_one(std::filesystem::path(fs_model_->filePath(idx).toStdString()));
        }
    }
    updateDetectedFiltersFromQueue();
    refreshQueueTable();
}

void PageFiberBatch::removeSelectedQueueItems() {
    auto rows = queue_tbl_->selectionModel()->selectedRows();
    std::vector<int> rlist;
    for (const auto& r : rows) rlist.push_back(r.row());
    std::sort(rlist.rbegin(), rlist.rend());
    for (int r : rlist) if (r >= 0 && r < static_cast<int>(selected_items_.size())) selected_items_.erase(selected_items_.begin() + r);
    updateDetectedFiltersFromQueue();
    refreshQueueTable();
}

void PageFiberBatch::clearQueue() {
    selected_items_.clear();
    updateDetectedFiltersFromQueue();
    refreshQueueTable();
}

void PageFiberBatch::refreshQueueTable() {
    std::string pref = sig_pref_combo_->currentData().toString().toStdString();
    std::string mf = currentMarkerFilter();
    std::string cf = currentChannelFilter();
    queue_tbl_->setRowCount(static_cast<int>(selected_items_.size()));
    for (size_t i = 0; i < selected_items_.size(); ++i) {
        auto prev = inspect_batch_item(selected_items_[i], pref, mf, cf);
        queue_tbl_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::fromStdString(prev.display_name)));
        QString status_txt = QString::fromStdString(prev.detected_type);
        if (prev.valid && !prev.event_name.empty()) {
            status_txt += QString(" [%1]").arg(QString::fromStdString(prev.event_name));
        }
        auto* st_item = new QTableWidgetItem(status_txt);
        st_item->setForeground(prev.valid ? QColor(13, 148, 136) : QColor(220, 38, 38));
        st_item->setToolTip(QString::fromStdString(prev.note));
        queue_tbl_->setItem(static_cast<int>(i), 1, st_item);
        queue_tbl_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(QString::fromStdString(selected_items_[i].string())));
    }
    updateOutputPreviewLabel();
}

void PageFiberBatch::browseRootFolder() {
    QString d = QFileDialog::getExistingDirectory(this, "Select Root Folder to Browse", browser_root_edit_->text());
    if (!d.isEmpty()) {
        browser_root_edit_->setText(d);
        fs_tree_->setRootIndex(fs_model_->setRootPath(d));
        QSettings("YulongLiLab", "AAFiberPhotometryAnalysisv1.0").setValue("batch_browser_root", d);
    }
}

void PageFiberBatch::browseOutputDir() {
    QString d = QFileDialog::getExistingDirectory(this, "Select Batch Output Folder", out_dir_edit_->text());
    if (!d.isEmpty()) {
        out_dir_edit_->setText(d);
        QSettings("YulongLiLab", "AAFiberPhotometryAnalysisv1.0").setValue("batch_output_dir", d);
    }
}

void PageFiberBatch::onAspectPresetChanged() {
    if (updating_aspect_) return;
    QString p = aspect_preset_combo_->currentData().toString();
    if (p == "custom") return;
    updating_aspect_ = true;
    if (p == "4:3") { w_spin_->setValue(4.0); h_spin_->setValue(3.0); }
    else if (p == "1:1") { w_spin_->setValue(4.0); h_spin_->setValue(4.0); }
    else if (p == "16:9") { w_spin_->setValue(6.4); h_spin_->setValue(3.6); }
    else if (p == "3:2") { w_spin_->setValue(4.5); h_spin_->setValue(3.0); }
    updating_aspect_ = false;
    refreshPreviewFromLastResult();
}

void PageFiberBatch::onEventMarkerModeChanged() {
    QString mode = ev_marker_mode_combo_->currentData().toString();
    bool is_dash = (mode == "dashed");
    bool is_shad = (mode == "shadow");
    dash_lw_spin_->setEnabled(is_dash);
    dash_len_spin_->setEnabled(is_dash);
    dash_gap_spin_->setEnabled(is_dash);
    dash_color_btn_->setEnabled(is_dash);
    ev_dur_spin_->setEnabled(is_shad);
    shadow_alpha_spin_->setEnabled(is_shad);
    shadow_color_btn_->setEnabled(is_shad);
    refreshPreviewFromLastResult();
}

void PageFiberBatch::pickDashColor() {
    QColor c = QColorDialog::getColor(dash_color_, this, "Select Dashed Event Line Color");
    if (c.isValid()) {
        dash_color_ = c;
        QString fg = (c.lightness() < 130) ? "#FFFFFF" : "#0F172A";
        dash_color_btn_->setText(c.name().toUpper());
        dash_color_btn_->setStyleSheet(QString("background-color: %1; color: %2;").arg(c.name(), fg));
        refreshPreviewFromLastResult();
    }
}

void PageFiberBatch::pickShadowColor() {
    QColor c = QColorDialog::getColor(shadow_color_, this, "Select Event Shadow Color");
    if (c.isValid()) {
        shadow_color_ = c;
        QString fg = (c.lightness() < 130) ? "#FFFFFF" : "#0F172A";
        shadow_color_btn_->setText(c.name().toUpper());
        shadow_color_btn_->setStyleSheet(QString("background-color: %1; color: %2;").arg(c.name(), fg));
        refreshPreviewFromLastResult();
    }
}

QString PageFiberBatch::effectiveTimeUnit() const {
    QString sel = time_unit_combo_->currentData().toString();
    if (sel != "auto") return sel;
    if (last_result_ && last_result_->common_time_s.size() >= 2) {
        return choose_auto_time_unit(last_result_->common_time_s.back() - last_result_->common_time_s.front());
    }
    return prev_time_unit_;
}

void PageFiberBatch::applyResolvedTimeUnit(const QString& next_u, bool refresh_preview) {
    if (next_u == prev_time_unit_) {
        if (refresh_preview) refreshPreviewFromLastResult();
        return;
    }
    double old_div = batch_time_unit_divisor(prev_time_unit_.toStdString());
    double new_div = batch_time_unit_divisor(next_u.toStdString());
    double scale = old_div / new_div;

    xmin_spin_->setValue(xmin_spin_->value() * scale);
    xmax_spin_->setValue(xmax_spin_->value() * scale);
    xstep_spin_->setValue(std::max(0.001, xstep_spin_->value() * scale));
    auc_start_spin_->setValue(auc_start_spin_->value() * scale);
    auc_end_spin_->setValue(auc_end_spin_->value() * scale);
    mean_center_spin_->setValue(mean_center_spin_->value() * scale);
    ev_dur_spin_->setValue(std::max(0.001, ev_dur_spin_->value() * scale));

    x_range_lbl_->setText(QString("X Range (%1):").arg(next_u));
    x_step_lbl_->setText(QString("X Step (%1):").arg(next_u));
    auc_lbl_->setText(QString("AUC Window (%1):").arg(next_u));
    mean_lbl_->setText(QString("Mean Center (%1):").arg(next_u));
    ev_dur_lbl_->setText(QString("Shadow Dur (%1):").arg(next_u));
    plot_view_->canvas()->setXUnit(next_u);
    prev_time_unit_ = next_u;

    if (last_result_) {
        last_result_->time_unit = next_u.toStdString();
        last_result_->common_time_unit.resize(last_result_->common_time_s.size());
        for (size_t i = 0; i < last_result_->common_time_s.size(); ++i) {
            last_result_->common_time_unit[i] = last_result_->common_time_s[i] / new_div;
        }
        last_result_->auto_x_min *= scale;
        last_result_->auto_x_max *= scale;
        last_result_->auto_x_step *= scale;
        if (refresh_preview) refreshPreviewFromLastResult();
    }
}

void PageFiberBatch::onTimeUnitChanged() {
    if (preview_x_unit_combo_ && preview_x_unit_combo_->currentIndex() != time_unit_combo_->currentIndex()) {
        preview_x_unit_combo_->blockSignals(true);
        preview_x_unit_combo_->setCurrentIndex(time_unit_combo_->currentIndex());
        preview_x_unit_combo_->blockSignals(false);
    }
    applyResolvedTimeUnit(effectiveTimeUnit(), true);
}

void PageFiberBatch::applyAutoScale() {
    user_manual_scale_ = false;
    if (last_result_) {
        xmin_spin_->setValue(last_result_->auto_x_min);
        xmax_spin_->setValue(last_result_->auto_x_max);
        xstep_spin_->setValue(std::max(0.001, last_result_->auto_x_step));
        ymin_spin_->setValue(last_result_->auto_y_min);
        ymax_spin_->setValue(last_result_->auto_y_max);
        ystep_spin_->setValue(std::max(0.01, last_result_->auto_y_step));
        refreshPreviewFromLastResult();
    } else if (!selected_items_.empty()) {
        previewBatch();
    }
}

FiberBatchConfig PageFiberBatch::readConfigFromUi(bool auto_scale) const {
    FiberBatchConfig cfg;
    cfg.input_items = selected_items_;
    QString out_s = out_dir_edit_->text().trimmed();
    if (!out_s.isEmpty()) cfg.output_dir = std::filesystem::path(out_s.toStdString());
    cfg.signal_preference = sig_pref_combo_->currentData().toString().toStdString();
    cfg.wavelength_filter = wl_filter_combo_->currentData().toString().toStdString();
    cfg.channel_filter = currentChannelFilter();
    cfg.align_marker_name = currentMarkerFilter();
    cfg.pool_individual_trials = pool_trials_chk_->isChecked();
    cfg.time_unit = effectiveTimeUnit().toStdString();
    cfg.color_scheme = color_combo_->currentText().toStdString();
    cfg.show_sem_band = sem_chk_->isChecked();
    cfg.plot_width_in = w_spin_->value();
    cfg.plot_height_in = h_spin_->value();
    cfg.auto_scale = auto_scale;
    cfg.x_min = xmin_spin_->value();
    cfg.x_max = xmax_spin_->value();
    cfg.x_tick_step = xstep_spin_->value();
    cfg.y_min = ymin_spin_->value();
    cfg.y_max = ymax_spin_->value();
    cfg.y_tick_step = ystep_spin_->value();
    cfg.auc_start = auc_start_spin_->value();
    cfg.auc_end = auc_end_spin_->value();
    cfg.mean_center = mean_center_spin_->value();

    cfg.individual_trace_width = indiv_lw_spin_->value();
    cfg.mean_trace_width = mean_lw_spin_->value();
    cfg.axis_line_width = axis_lw_spin_->value();
    cfg.tick_length_px = tick_len_spin_->value();
    cfg.tick_label_pad_px = tick_pad_spin_->value();
    cfg.xlabel_pad_px = xlabel_pad_spin_->value();
    cfg.ylabel_pad_px = ylabel_pad_spin_->value();
    cfg.event_marker_style = ev_marker_mode_combo_->currentData().toString().toStdString();
    cfg.event_dash_width = dash_lw_spin_->value();
    cfg.event_dash_len = dash_len_spin_->value();
    cfg.event_dash_gap = dash_gap_spin_->value();
    cfg.event_dash_color = dash_color_.name().toStdString();
    cfg.event_duration = ev_dur_spin_->value();
    cfg.event_shadow_color = shadow_color_.name().toStdString();
    cfg.event_shadow_alpha = shadow_alpha_spin_->value() / 100.0;

    cfg.plot_title = plot_title_edit_->text().trimmed().toStdString();
    cfg.show_legend = show_legend_chk_->isChecked();
    cfg.title_font_family = title_font_cb_->currentFont().family().toStdString();
    cfg.title_font_pt = title_pt_spin_->value();
    cfg.xlabel_font_family = xlabel_font_cb_->currentFont().family().toStdString();
    cfg.xlabel_font_pt = xlabel_pt_spin_->value();
    cfg.ylabel_font_family = ylabel_font_cb_->currentFont().family().toStdString();
    cfg.ylabel_font_pt = ylabel_pt_spin_->value();
    cfg.tick_font_family = tick_font_cb_->currentFont().family().toStdString();
    cfg.tick_font_pt = tick_pt_spin_->value();
    cfg.legend_font_family = legend_font_cb_->currentFont().family().toStdString();
    cfg.legend_font_pt = legend_pt_spin_->value();
    return cfg;
}

void PageFiberBatch::refreshPreviewFromLastResult() {
    if (!last_result_) return;
    auto cfg = readConfigFromUi(!user_manual_scale_);
    auto [fw, fh] = compute_fiber_batch_canvas_size(cfg);
    plot_view_->canvas()->setFixedFigureSize(fw, fh);
    auto panels = build_fiber_batch_panels(cfg, *last_result_);
    if (!panels.empty()) {
        panels[0].transparent_bg = false;
        panels[0].aspect_ratio = 0.0; // Fixed canvas itself has exact W:H aspect ratio
    }
    plot_view_->canvas()->setRenderStyle(build_fiber_batch_render_style(cfg, false, false));
    plot_view_->canvas()->setPanels(panels, false);
    // Preview updates on-screen only — files are written only when the user clicks 'Save Batch'!
}

void PageFiberBatch::setBusy(bool busy) {
    preview_btn_->setEnabled(!busy);
    save_btn_->setEnabled(!busy);
    cancel_btn_->setEnabled(busy);
    progress_->setVisible(busy); if (busy) progress_->setRange(0, 0);
}

void PageFiberBatch::appendLog(const QString& line) { log_view_->appendPlainText(line); }
void PageFiberBatch::cancelBatch() { cancel_flag_.store(true, std::memory_order_relaxed); }

void PageFiberBatch::openOutputFolder() {
    if (!last_out_dir_.empty()) QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(last_out_dir_.string())));
}

void PageFiberBatch::previewBatch() {
    executeBatch(false);
}

void PageFiberBatch::saveBatch() {
    executeBatch(true);
}

void PageFiberBatch::executeBatch(bool save_to_disk) {
    if (selected_items_.empty()) { QMessageBox::warning(this, "Empty Queue", "Add Event Trial items to the left queue first."); return; }
    QString out_s = out_dir_edit_->text().trimmed();
    if (save_to_disk && out_s.isEmpty()) {
        out_s = QString::fromStdString((selected_items_.front().parent_path() / "combined_event_batch").string());
        out_dir_edit_->setText(out_s);
    }

    auto cfg = readConfigFromUi(!user_manual_scale_);
    cfg.write_files = save_to_disk;
    if (!out_s.isEmpty()) cfg.output_dir = std::filesystem::path(out_s.toStdString());

    log_view_->clear(); cancel_flag_.store(false, std::memory_order_relaxed); setBusy(true);
    auto log_cb = [this](const std::string& msg) {
        QString qm = QString::fromStdString(msg);
        QMetaObject::invokeMethod(this, [this, qm]() { appendLog(qm); }, Qt::QueuedConnection);
    };

    (void)QtConcurrent::run([this, cfg, save_to_disk, log_cb]() {
        try {
            auto res = run_fiber_batch_analysis(cfg, log_cb, &cancel_flag_);
            QMetaObject::invokeMethod(this, [this, cfg, save_to_disk, res = std::move(res)]() mutable {
                try {
                    last_result_ = res;
                    if (last_result_->common_time_s.size() >= 2) {
                        QString auto_u = choose_auto_time_unit(last_result_->common_time_s.back() - last_result_->common_time_s.front());
                        time_unit_combo_->setItemText(0, QString("Auto (%1)").arg(auto_u));
                        if (preview_x_unit_combo_) preview_x_unit_combo_->setItemText(0, QString("Auto (%1)").arg(auto_u));
                        if (time_unit_combo_->currentData().toString() == "auto" && auto_u != prev_time_unit_) {
                            applyResolvedTimeUnit(auto_u, false);
                        }
                    }
                    if (!user_manual_scale_) {
                        xmin_spin_->setValue(last_result_->auto_x_min);
                        xmax_spin_->setValue(last_result_->auto_x_max);
                        xstep_spin_->setValue(std::max(0.001, last_result_->auto_x_step));
                        ymin_spin_->setValue(last_result_->auto_y_min);
                        ymax_spin_->setValue(last_result_->auto_y_max);
                        ystep_spin_->setValue(std::max(0.01, last_result_->auto_y_step));
                    }
                    auto eff_cfg = readConfigFromUi(!user_manual_scale_);
                    auto [fw, fh] = compute_fiber_batch_canvas_size(eff_cfg);
                    plot_view_->canvas()->setFixedFigureSize(fw, fh);
                    auto panels = build_fiber_batch_panels(eff_cfg, *last_result_);
                    if (!panels.empty()) {
                        panels[0].transparent_bg = false;
                        panels[0].aspect_ratio = 0.0; // Fixed canvas itself has exact W:H aspect ratio
                    }
                    plot_view_->canvas()->setRenderStyle(build_fiber_batch_render_style(eff_cfg, false, false));
                    plot_view_->canvas()->setPanels(panels, false);

                    metrics_tbl_->setRowCount(static_cast<int>(res.file_metrics.size()));
                    for (size_t i = 0; i < res.file_metrics.size(); ++i) {
                        const auto& fm = res.file_metrics[i];
                        metrics_tbl_->setItem(static_cast<int>(i), 0, new QTableWidgetItem(QString::fromStdString(fm.file_stem)));
                        metrics_tbl_->setItem(static_cast<int>(i), 1, new QTableWidgetItem(QString::fromStdString(fm.source_type)));
                        metrics_tbl_->setItem(static_cast<int>(i), 2, new QTableWidgetItem(QString::number(fm.trial_count)));
                        metrics_tbl_->setItem(static_cast<int>(i), 3, new QTableWidgetItem(std::isfinite(fm.auc) ? QString::number(fm.auc, 'f', 4) : "NaN"));
                        metrics_tbl_->setItem(static_cast<int>(i), 4, new QTableWidgetItem(std::isfinite(fm.mean_window) ? QString::number(fm.mean_window, 'f', 4) : "NaN"));
                    }
                    if (save_to_disk) {
                        export_fiber_batch_svg(eff_cfg, *last_result_);
                        export_fiber_batch_png(eff_cfg, *last_result_);
                        last_out_dir_ = res.output_dir;
                        open_out_btn_->setEnabled(true);
                        appendLog(QString("Saved plot.svg, plot.png, metrics.csv, aligned_summary.csv, analysis_parameters.txt to:\n  %1")
                                      .arg(QString::fromStdString(res.output_dir.string())));
                        QMessageBox::information(
                            this,
                            "Batch Saved",
                            QString("Successfully saved plot.svg, plot.png, and CSV outputs to:\n%1")
                                .arg(QString::fromStdString(res.output_dir.string())));
                    } else {
                        appendLog("Preview updated (not saved yet — click 'Save Batch' to export SVG/PNG & CSV files).");
                    }
                } catch (const std::exception& e) { appendLog(QString("[ERROR] %1").arg(e.what())); }
                setBusy(false);
            }, Qt::QueuedConnection);
        } catch (const std::exception& e) {
            QString err = QString::fromStdString(e.what());
            QMetaObject::invokeMethod(this, [this, err]() {
                setBusy(false); appendLog("[ERROR] " + err); QMessageBox::critical(this, "Batch Error", err);
            }, Qt::QueuedConnection);
        }
    });
}

} // namespace aaplot

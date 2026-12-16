#pragma once

#include "core/fiber_pretreatment.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QWidget>

#include <atomic>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace aaplot {

class PageSingleTrace : public QWidget {
    Q_OBJECT
public:
    explicit PageSingleTrace(QWidget* parent = nullptr);
    void setSession(const SessionState& st);
    void clearSession();
    void setWorkingMarkers(const std::vector<RwdMarker>& markers);
    void setRawWorkingMarkers(const std::vector<RwdMarker>& raw_markers) { raw_working_markers_ = raw_markers; }
    void setDarkMode(bool dark);

    SessionState buildCurrentSessionState() const;

signals:
    void sessionStateChanged(const SessionState& state);
    void savedAnalysisLoaded(const LoadedSavedAnalysis& saved);

private slots:
    void onChannelChanged();
    void resetToRawData();
    void openLoadSavedAnalysisDialog();
    void onRangeUnitChanged();
    void autoSearchOffsets();
    void applyBleachingCorrection();
    void applyValidRange();
    void openFitDialog(const QString& wl);
    void applyCorrection();
    void cancelFit();

    void calculateNormalization();
    void updateTracePlots();

    void onEventFilterChanged();
    void calculateEvents();
    void onHeatmapStyleChanged();

    void exportSelected();
    void openLastExportFolder();

    void onPlotViewLimitsChanged(double xmin, double xmax);
    void onXFooterEdited();
    void toggleYSidebar();
    void resetPlotView();

private:
    struct WlRowWidgets {
        QDoubleSpinBox* offset_spin = nullptr;
        QDoubleSpinBox* baseline_spin = nullptr;
        QPushButton* fit_btn = nullptr;
        QLabel* status_lbl = nullptr;
    };

    QWidget* buildFitTab();
    QWidget* buildTraceTab();
    QWidget* buildEventsTab();
    QWidget* buildExportTab();

    void rebuildChannelControls();
    void updateExportFolderName();
    void refreshSavedAnalysesButton();
    void populateMarkerSelectors();
    void populateSignalSelector();
    RwdProcessingConfig readProcessingConfigFromUi() const;
    RwdNormConfig readNormConfigFromUi() const;
    void applyProcessingConfigToUi(const RwdProcessingConfig& cfg);
    void applyNormConfigToUi(const RwdNormConfig& cfg);
    void updateEventBaselineMode();

    void loadExportPrefs();
    void saveExportPrefs() const;
    void updateYSidebarPanels();
    void refreshPlotsForCurrentTab(bool preserve_zoom = false);
    std::vector<PlotPanelSpec> buildFitTracePanels();
    std::vector<PlotPanelSpec> buildEventPanels();
    std::vector<PlotPanelSpec> buildExportPreviewPanels(const QString& full_unit, const QString& event_unit);
    void setFitBusy(bool busy);
    void appendStatus(const QString& msg);
    void emitSessionChanged();

    // State
    std::optional<RwdRecording> recording_;
    std::vector<RwdMarker> working_markers_;
    std::vector<RwdMarker> raw_working_markers_;
    std::optional<RwdProcessedData> full_processed_;
    std::optional<RwdProcessedData> processed_;
    std::optional<RwdNormalizedData> normalized_;
    std::optional<RwdEventAnalysisResult> event_result_;
    RwdFitCache fit_cache_;

    // Pending auto-restore of Event analysis after applyCorrection() finishes
    bool pending_auto_events_ = false;
    std::vector<std::string> pending_event_signals_;
    std::vector<std::string> pending_event_markers_;
    std::string pending_export_folder_name_;

    // Per-wavelength fit settings
    std::map<std::string, std::string> fit_models_;
    std::map<std::string, std::string> baseline_modes_;
    std::map<std::string, std::vector<std::pair<double, double>>> fit_regions_min_;
    std::map<std::string, double> fit_betas_;
    std::map<std::string, double> fit_smoothing_s_;

    std::atomic<bool> cancel_flag_{false};
    uint64_t async_gen_ = 0;
    bool suppress_next_persist_ = false;
    bool dark_mode_ = false;
    bool updating_ui_ = false;
    bool syncing_x_footer_ = false;
    bool valid_range_applied_ = false;
    double applied_range_start_min_ = 0.0;
    double applied_range_end_min_ = 0.0;
    bool bleaching_applied_ = false;
    bool motion_applied_ = false;
    bool show_offset_f0_guides_ = false;
    std::map<std::string, AutoOffsetF0Result> auto_offset_f0_;
    std::filesystem::path last_export_dir_;

    // Left tabs
    QTabWidget* tabs_ = nullptr;
    QLabel* rec_banner_lbl_ = nullptr;
    QPushButton* load_saved_btn_ = nullptr;
    QPushButton* reset_raw_btn_ = nullptr;

    // Tab 1: Fit
    QComboBox* ch_combo_ = nullptr;
    QDoubleSpinBox* range_start_spin_ = nullptr;
    QDoubleSpinBox* range_end_spin_ = nullptr;
    QComboBox* range_unit_combo_ = nullptr;
    QWidget* wl_rows_host_ = nullptr;
    std::map<std::string, WlRowWidgets> wl_rows_;

    QComboBox* bleach_form_combo_ = nullptr;
    QComboBox* analysis_wl_combo_ = nullptr;
    QComboBox* ref_wl_combo_ = nullptr;
    QComboBox* combine_mode_combo_ = nullptr; // Strictly Regression / Ratio

    QCheckBox* excl_markers_chk_ = nullptr;
    QDoubleSpinBox* excl_before_spin_ = nullptr;
    QDoubleSpinBox* excl_after_spin_ = nullptr;
    QComboBox* excl_unit_combo_ = nullptr;

    QPushButton* apply_bleach_btn_ = nullptr;
    QPushButton* apply_btn_ = nullptr;
    QPushButton* cancel_btn_ = nullptr;
    QProgressBar* fit_progress_ = nullptr;
    QPlainTextEdit* status_log_ = nullptr;

    // Tab 2: Trace
    QComboBox* trace_view_combo_ = nullptr;
    QCheckBox* show_fitted_chk_ = nullptr;
    QDoubleSpinBox* smooth_s_spin_ = nullptr;
    QCheckBox* ds_enable_chk_ = nullptr;
    QComboBox* ds_mode_combo_ = nullptr;
    QDoubleSpinBox* ds_val_spin_ = nullptr;

    QComboBox* base_mode_combo_ = nullptr;
    QDoubleSpinBox* base_start_spin_ = nullptr;
    QDoubleSpinBox* base_end_spin_ = nullptr;
    QComboBox* base_manual_unit_combo_ = nullptr;
    QComboBox* base_marker_combo_ = nullptr;
    QDoubleSpinBox* base_pre_s_spin_ = nullptr;
    QComboBox* base_pre_unit_combo_ = nullptr;
    QComboBox* zero_ref_combo_ = nullptr;
    QPushButton* calc_norm_btn_ = nullptr;
    QLabel* norm_summary_lbl_ = nullptr;

    // Tab 3: Events
    QListWidget* ev_signal_list_ = nullptr;
    QComboBox* ev_filter_combo_ = nullptr;
    QListWidget* ev_marker_list_ = nullptr;
    QDoubleSpinBox* ev_pre_spin_ = nullptr;
    QDoubleSpinBox* ev_post_spin_ = nullptr;
    QComboBox* ev_win_unit_combo_ = nullptr;
    QDoubleSpinBox* ev_base_spin_ = nullptr;
    QComboBox* ev_base_unit_combo_ = nullptr;
    QCheckBox* ev_trace_baseline_chk_ = nullptr;
    QLabel* ev_trace_baseline_lbl_ = nullptr;
    QComboBox* ev_zmode_combo_ = nullptr;
    QCheckBox* ev_pooled_chk_ = nullptr;
    QDoubleSpinBox* ev_smooth_s_spin_ = nullptr;
    QCheckBox* ev_ds_enable_chk_ = nullptr;
    QComboBox* ev_ds_mode_combo_ = nullptr;
    QDoubleSpinBox* ev_ds_val_spin_ = nullptr;
    QComboBox* ev_cmap_combo_ = nullptr;
    QCheckBox* ev_cscale_auto_chk_ = nullptr;
    QDoubleSpinBox* ev_cmin_spin_ = nullptr;
    QDoubleSpinBox* ev_cmax_spin_ = nullptr;
    QPushButton* calc_ev_btn_ = nullptr;
    QLabel* ev_summary_lbl_ = nullptr;

    // Tab 4: Export (Defaults to Batch Input Event dF/F0 CSV & Event Z-score CSV; all others optional)
    QLineEdit* export_name_edit_ = nullptr;
    QCheckBox* exp_corr_csv_ = nullptr;
    QCheckBox* exp_corr_png_ = nullptr;
    QCheckBox* exp_dff_csv_ = nullptr;
    QCheckBox* exp_dff_png_ = nullptr;
    QCheckBox* exp_dff_svg_ = nullptr;
    QCheckBox* exp_z_csv_ = nullptr;
    QCheckBox* exp_z_png_ = nullptr;
    QCheckBox* exp_z_svg_ = nullptr;
    QCheckBox* exp_ev_dff_csv_ = nullptr;
    QCheckBox* exp_ev_zscore_csv_ = nullptr;
    QCheckBox* exp_ev_avg_csv_ = nullptr;
    QCheckBox* exp_ev_over_png_ = nullptr;
    QCheckBox* exp_ev_over_svg_ = nullptr;
    QCheckBox* exp_ev_trials_png_ = nullptr;
    QCheckBox* exp_ev_heat_png_ = nullptr;
    QComboBox* exp_annot_combo_ = nullptr;
    QPushButton* export_btn_ = nullptr;
    QPushButton* open_exp_btn_ = nullptr;
    QPlainTextEdit* export_log_ = nullptr;

    // Right Plot Area + Collapsible Y-sidebar + X footer
    ScrollablePlotView* plot_view_ = nullptr;
    QWidget* y_sidebar_ = nullptr;
    QWidget* y_sidebar_host_ = nullptr;
    QPushButton* y_toggle_btn_ = nullptr;
    QDoubleSpinBox* x_left_spin_ = nullptr;
    QDoubleSpinBox* x_span_spin_ = nullptr;
    QDoubleSpinBox* x_right_spin_ = nullptr;
    QComboBox* x_unit_combo_ = nullptr;
    QString active_x_unit_ = "min";
    QLabel* hover_lbl_ = nullptr;
};

} // namespace aaplot

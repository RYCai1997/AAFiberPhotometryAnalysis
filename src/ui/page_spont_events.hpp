#pragma once

#include "core/fiber_pretreatment.hpp"
#include "core/spont_events.hpp"

#include <QString>
#include <QWidget>

#include <QSpinBox>

class QTableWidget;

#include <atomic>
#include <future>
#include <memory>
#include <set>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTimer;

namespace aaplot {

class ScrollablePlotView;
struct PlotPanelSpec;

// Page 4: stimulus-free (spontaneous) event detection.
//
// Signal -> sliding local baseline + local SD -> n*SD thresholding ->
// event segmentation (onset / peak / offset) -> peri-event averaging.
class PageSpontEvents : public QWidget {
    Q_OBJECT

public:
    explicit PageSpontEvents(QWidget* parent = nullptr);
    ~PageSpontEvents() override;

    void setSession(const SessionState& state);
    void clearSession();
    void setDarkMode(bool dark);

private:
    struct PrepOutcome {
        bool ok = false;
        bool cancelled = false;
        std::string error;
        RwdProcessedData processed;
        RwdNormalizedData norm;
        double elapsed_ms = 0.0;
    };

    void buildUi();
    QWidget* buildControlPanel();

    void populateChannels();
    void populateWavelengthCombos();
    void populateSources();
    void updateRecordingLabel();

    void startPrepare();
    void pollPrepare();
    void onPrepareReady();
    void runDetection();
    void applyWindowFromSpins();
    void onRegionModified(const std::vector<std::pair<double, double>>& regions, int selected_idx);

    void rebuildSignal();
    void refreshPlots();
    void updateSummary();
    void updateAvailability();
    void setBusy(bool busy, const QString& message);
    void appendLog(const QString& text);

    SpontEventConfig readConfig() const;
    void applyDefaultDirection();
    void updateMarkerInfo();
    void ensurePreviewSignals();
    void updatePreview();
    std::vector<PlotPanelSpec> buildPanels() const;

    void exportResults();
    void resetWindowToFull();

    // ---- session / processing ----
    SessionState session_;
    bool has_session_ = false;
    std::unique_ptr<RwdProcessedData> processed_;
    std::unique_ptr<RwdNormalizedData> normalized_;

    std::future<PrepOutcome> prep_future_;
    std::shared_ptr<std::atomic<bool>> prep_cancel_;
    quint64 prep_generation_ = 0;
    QTimer* prep_poll_ = nullptr;

    // ---- results ----
    SpontSignal signal_;
    SpontEventResult result_;
    std::vector<SpontSignal> preview_signals_;  // 470 / 410 / ratio for the single-event view
    SpontEventPreview preview_;
    std::vector<SpontPeriCurve> peri_curves_;   // 470 / 410 / ratio means at the same event times
    bool has_result_ = false;
    double full_duration_min_ = 0.0;
    double zero_min_ = 0.0;

    // ---- widgets ----
    QLabel* recording_label_ = nullptr;
    QLabel* status_label_ = nullptr;
    QLabel* summary_label_ = nullptr;
    QLabel* hint_label_ = nullptr;
    QComboBox* channel_combo_ = nullptr;
    QComboBox* source_combo_ = nullptr;
    QComboBox* analysis_wl_combo_ = nullptr;
    QComboBox* reference_wl_combo_ = nullptr;
    QComboBox* combine_combo_ = nullptr;
    QDoubleSpinBox* n_sd_spin_ = nullptr;
    QDoubleSpinBox* baseline_window_spin_ = nullptr;
    QComboBox* stat_combo_ = nullptr;
    QDoubleSpinBox* smooth_spin_ = nullptr;
    QDoubleSpinBox* min_iei_spin_ = nullptr;
    QDoubleSpinBox* max_width_spin_ = nullptr;
    QDoubleSpinBox* min_amp_spin_ = nullptr;
    QComboBox* direction_combo_ = nullptr;
    QCheckBox* marker_exclude_check_ = nullptr;
    QDoubleSpinBox* marker_pre_spin_ = nullptr;
    QDoubleSpinBox* marker_post_spin_ = nullptr;
    QLabel* marker_info_label_ = nullptr;
    QSpinBox* preview_event_spin_ = nullptr;
    QDoubleSpinBox* preview_window_spin_ = nullptr;
    QCheckBox* preview_only_check_ = nullptr;
    QLabel* preview_info_label_ = nullptr;
    QDoubleSpinBox* pre_spin_ = nullptr;
    QDoubleSpinBox* post_spin_ = nullptr;
    QDoubleSpinBox* peri_baseline_spin_ = nullptr;
    QComboBox* align_combo_ = nullptr;
    QDoubleSpinBox* window_start_spin_ = nullptr;
    QDoubleSpinBox* window_end_spin_ = nullptr;
    QCheckBox* region_edit_check_ = nullptr;
    QPushButton* prepare_button_ = nullptr;
    QPushButton* detect_button_ = nullptr;
    QPushButton* export_button_ = nullptr;
    QTableWidget* bin_table_ = nullptr;
    QPlainTextEdit* log_view_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;

    bool dark_mode_ = false;
    bool reset_zoom_next_ = false;
    bool syncing_region_ = false;
};

} // namespace aaplot

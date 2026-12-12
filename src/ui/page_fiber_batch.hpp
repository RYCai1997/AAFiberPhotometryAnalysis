#pragma once

#include "core/fiber_batch.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileSystemModel>
#include <QFontComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QTableWidget>
#include <QTreeView>
#include <QWidget>

#include <atomic>
#include <filesystem>
#include <optional>
#include <vector>

namespace aaplot {

class PageFiberBatch : public QWidget {
    Q_OBJECT
public:
    explicit PageFiberBatch(QWidget* parent = nullptr);
    void setDarkMode(bool dark);

private slots:
    void addSelectedFromBrowser();
    void addFolderResultsFromBrowser();
    void removeSelectedQueueItems();
    void clearQueue();
    void browseRootFolder();
    void browseOutputDir();
    void onTimeUnitChanged();
    void onAspectPresetChanged();
    void onEventMarkerModeChanged();
    void pickDashColor();
    void pickShadowColor();
    void applyAutoScale();
    void refreshPreviewFromLastResult();
    void previewBatch();
    void saveBatch();
    void cancelBatch();
    void openOutputFolder();

private:
    QString effectiveTimeUnit() const;
    void applyResolvedTimeUnit(const QString& next_u, bool refresh_preview);
    void executeBatch(bool save_to_disk);
    void refreshQueueTable();
    void updateDetectedFiltersFromQueue();
    void updateOutputPreviewLabel();
    std::string currentChannelFilter() const;
    std::string currentMarkerFilter() const;
    void addPathToQueue(const std::filesystem::path& p);
    void setBusy(bool busy);
    void appendLog(const QString& line);
    FiberBatchConfig readConfigFromUi(bool auto_scale) const;

    // Dual-pane selector: Left = Selected Event Items | Right = File Browser
    QTableWidget* queue_tbl_ = nullptr;
    QLineEdit* browser_root_edit_ = nullptr;
    QFileSystemModel* fs_model_ = nullptr;
    QTreeView* fs_tree_ = nullptr;
    std::vector<std::filesystem::path> selected_items_;

    // Data & Filtering Settings
    QLineEdit* out_dir_edit_ = nullptr;
    QLabel* out_preview_lbl_ = nullptr;
    QComboBox* sig_pref_combo_ = nullptr;
    QComboBox* wl_filter_combo_ = nullptr;
    QComboBox* channel_filter_combo_ = nullptr;
    QComboBox* align_marker_combo_ = nullptr;
    QCheckBox* pool_trials_chk_ = nullptr;
    QComboBox* time_unit_combo_ = nullptr;
    QComboBox* preview_x_unit_combo_ = nullptr;
    QString prev_time_unit_ = "s";
    QComboBox* color_combo_ = nullptr;
    QCheckBox* sem_chk_ = nullptr;

    // Aspect Ratio & Axis Scale
    QComboBox* aspect_preset_combo_ = nullptr;
    QDoubleSpinBox* w_spin_ = nullptr;
    QDoubleSpinBox* h_spin_ = nullptr;
    QDoubleSpinBox* xmin_spin_ = nullptr;
    QDoubleSpinBox* xmax_spin_ = nullptr;
    QDoubleSpinBox* xstep_spin_ = nullptr;
    QDoubleSpinBox* ymin_spin_ = nullptr;
    QDoubleSpinBox* ymax_spin_ = nullptr;
    QDoubleSpinBox* ystep_spin_ = nullptr;
    QDoubleSpinBox* auc_start_spin_ = nullptr;
    QDoubleSpinBox* auc_end_spin_ = nullptr;
    QDoubleSpinBox* mean_center_spin_ = nullptr;
    QLabel* x_range_lbl_ = nullptr;
    QLabel* x_step_lbl_ = nullptr;
    QLabel* auc_lbl_ = nullptr;
    QLabel* mean_lbl_ = nullptr;

    // Trace, Axis & Event Marker Style
    QDoubleSpinBox* indiv_lw_spin_ = nullptr;
    QDoubleSpinBox* mean_lw_spin_ = nullptr;
    QDoubleSpinBox* axis_lw_spin_ = nullptr;
    QDoubleSpinBox* tick_len_spin_ = nullptr;
    QDoubleSpinBox* tick_pad_spin_ = nullptr;
    QDoubleSpinBox* xlabel_pad_spin_ = nullptr;
    QDoubleSpinBox* ylabel_pad_spin_ = nullptr;
    QComboBox* ev_marker_mode_combo_ = nullptr;
    QDoubleSpinBox* dash_lw_spin_ = nullptr;
    QDoubleSpinBox* dash_len_spin_ = nullptr;
    QDoubleSpinBox* dash_gap_spin_ = nullptr;
    QPushButton* dash_color_btn_ = nullptr;
    QColor dash_color_ = QColor(0, 0, 0);
    QLabel* ev_dur_lbl_ = nullptr;
    QDoubleSpinBox* ev_dur_spin_ = nullptr;
    QDoubleSpinBox* shadow_alpha_spin_ = nullptr;
    QPushButton* shadow_color_btn_ = nullptr;
    QColor shadow_color_ = QColor(148, 163, 184);

    // Custom Typography (per-element font family + pt size, default 30 pt)
    QLineEdit* plot_title_edit_ = nullptr;
    QCheckBox* show_legend_chk_ = nullptr;
    QFontComboBox* title_font_cb_ = nullptr;
    QDoubleSpinBox* title_pt_spin_ = nullptr;
    QFontComboBox* xlabel_font_cb_ = nullptr;
    QDoubleSpinBox* xlabel_pt_spin_ = nullptr;
    QFontComboBox* ylabel_font_cb_ = nullptr;
    QDoubleSpinBox* ylabel_pt_spin_ = nullptr;
    QFontComboBox* tick_font_cb_ = nullptr;
    QDoubleSpinBox* tick_pt_spin_ = nullptr;
    QFontComboBox* legend_font_cb_ = nullptr;
    QDoubleSpinBox* legend_pt_spin_ = nullptr;

    QPushButton* auto_scale_btn_ = nullptr;
    QPushButton* preview_btn_ = nullptr;
    QPushButton* save_btn_ = nullptr;
    QPushButton* cancel_btn_ = nullptr;
    QPushButton* open_out_btn_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPlainTextEdit* log_view_ = nullptr;
    QTableWidget* metrics_tbl_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;

    std::atomic<bool> cancel_flag_{false};
    std::filesystem::path last_out_dir_;
    std::optional<FiberBatchResult> last_result_;
    bool user_manual_scale_ = true;
    bool dark_mode_ = false;
    bool updating_aspect_ = false;
};

} // namespace aaplot

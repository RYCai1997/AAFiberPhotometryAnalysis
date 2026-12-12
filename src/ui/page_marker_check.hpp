#pragma once

#include "core/fiber_pretreatment.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QWidget>

#include <optional>
#include <vector>

namespace aaplot {

class PageMarkerCheck : public QWidget {
    Q_OBJECT
public:
    explicit PageMarkerCheck(QWidget* parent = nullptr);
    void setSession(const SessionState& st);
    void clearSession();
    void setDarkMode(bool dark);

signals:
    void markersUpdated(const std::vector<RwdMarker>& markers);
    void goToSingleTrace();

private slots:
    void addSingleMarker();
    void batchGenerateMarkers();
    void importMarkersCsv();
    void openInjectionDetectorDialog();
    void restoreOriginalMarkers();
    void showMarkerContextMenu(const QPoint& global_pos, const std::vector<int>& marker_indices);
    void onTableSelectionChanged();
    void onPlotMarkerSelectionChanged(const std::vector<int>& indices);

private:
    void refreshTableAndPlot(bool preserve_zoom = true);
    void emitAndNotify();
    std::vector<int> selectedTableMarkerIndices() const;
    void batchSetName(const std::vector<int>& indices);
    void batchSetDuration(const std::vector<int>& indices);
    void batchSetOrShiftTime(const std::vector<int>& indices);
    void batchDeleteMarkers(const std::vector<int>& indices);

    std::optional<RwdRecording> recording_;
    std::vector<RwdMarker> working_markers_;
    std::vector<int> displayed_to_working_idx_;
    bool syncing_sel_ = false;
    bool dark_mode_ = false;

    QComboBox* filter_name_combo_ = nullptr;
    QComboBox* preview_ch_combo_ = nullptr;
    QComboBox* x_unit_combo_ = nullptr;
    QString active_x_unit_ = "min";
    QTableWidget* marker_tbl_ = nullptr;
    QLabel* count_lbl_ = nullptr;

    // Direct add controls
    QLineEdit* add_name_edit_ = nullptr;
    QDoubleSpinBox* add_time_spin_ = nullptr;
    QComboBox* add_time_unit_ = nullptr;
    QDoubleSpinBox* add_dur_spin_ = nullptr;

    // Batch train controls
    QLineEdit* batch_name_edit_ = nullptr;
    QCheckBox* batch_autonum_chk_ = nullptr;
    QDoubleSpinBox* batch_start_spin_ = nullptr;
    QDoubleSpinBox* batch_interval_spin_ = nullptr;
    QComboBox* batch_unit_combo_ = nullptr;
    QDoubleSpinBox* batch_dur_spin_ = nullptr;
    QSpinBox* batch_count_spin_ = nullptr;

    QPushButton* inj_detect_btn_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;
};

} // namespace aaplot

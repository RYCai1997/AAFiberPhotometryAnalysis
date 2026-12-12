#pragma once

#include "core/fiber_pretreatment.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QWidget>

#include <optional>
#include <vector>

namespace aaplot {

class PageDataQc : public QWidget {
    Q_OBJECT
public:
    explicit PageDataQc(QWidget* parent = nullptr);
    void setSession(const SessionState& st);
    void setWorkingMarkers(const std::vector<RwdMarker>& raw_markers);
    void clearSession();
    void setDarkMode(bool dark);

    const RwdDataQcConfig& qcConfig() const { return qc_config_; }

signals:
    void qcUpdated(const RwdDataQcConfig& qc_cfg, bool persist_now);
    void goToSingleTrace();

private slots:
    void addArtifactInterval();
    void removeSelectedArtifacts();
    void addJumpCorrection();
    void removeSelectedJumps();
    void clearAllQc();
    void applyQcAndSave();

private:
    void recomputePreview();
    void refreshTables();
    void refreshPlot(bool preserve_zoom = false);
    void populateChannelSelectors();
    double spinToMin(double val, const QComboBox* unit_cb) const;
    double minToSpin(double val_min, const QComboBox* unit_cb) const;

    std::optional<RwdRecording> raw_recording_;
    std::vector<RwdMarker> raw_markers_;
    RwdDataQcConfig qc_config_;
    std::optional<DataQcApplyResult> preview_result_;
    bool dark_mode_ = false;
    bool updating_ui_ = false;
    bool pick_next_is_end_ = false;
    QString active_x_unit_ = "min";

    // Artifact removal controls
    QDoubleSpinBox* art_start_spin_ = nullptr;
    QDoubleSpinBox* art_end_spin_ = nullptr;
    QComboBox* art_unit_combo_ = nullptr;
    QLineEdit* art_note_edit_ = nullptr;
    QTableWidget* art_tbl_ = nullptr;

    // Signal jump correction controls
    QComboBox* jmp_ch_combo_ = nullptr;
    QComboBox* jmp_wl_combo_ = nullptr;
    QDoubleSpinBox* jmp_base_start_spin_ = nullptr;
    QDoubleSpinBox* jmp_base_end_spin_ = nullptr;
    QComboBox* jmp_base_unit_combo_ = nullptr;
    QDoubleSpinBox* jmp_win_start_spin_ = nullptr;
    QDoubleSpinBox* jmp_win_end_spin_ = nullptr;
    QComboBox* jmp_win_unit_combo_ = nullptr;
    QCheckBox* jmp_to_end_chk_ = nullptr;
    QTableWidget* jmp_tbl_ = nullptr;

    // Summary & log
    QLabel* summary_lbl_ = nullptr;
    QPlainTextEdit* qc_log_ = nullptr;
    QPushButton* apply_btn_ = nullptr;
    QPushButton* clear_btn_ = nullptr;

    // Right preview controls
    QComboBox* preview_ch_combo_ = nullptr;
    QComboBox* view_mode_combo_ = nullptr;
    QComboBox* pick_target_combo_ = nullptr;
    QComboBox* x_unit_combo_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;
};

} // namespace aaplot

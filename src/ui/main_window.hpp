#pragma once

#include "core/fiber_pretreatment.hpp"
#include "ui/page_data_input.hpp"
#include "ui/page_data_qc.hpp"
#include "ui/page_fiber_batch.hpp"
#include "ui/page_marker_check.hpp"
#include "ui/page_single_trace.hpp"
#include "ui/page_spont_events.hpp"
#include "ui/theme.hpp"

#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>

#include <optional>
#include <vector>

namespace aaplot {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

public slots:
    void selectPage(int idx);

private slots:
    void toggleTheme();
    void showUserGuide();
    void onSessionLoaded(const SessionState& st);
    void onMarkersUpdated(const std::vector<RwdMarker>& markers);
    void onQcUpdated(const RwdDataQcConfig& qc_cfg, bool persist_now);
    void onSavedAnalysisLoaded(const LoadedSavedAnalysis& saved);
    void onSessionStateChanged(const SessionState& st);

private:
    SessionState buildQcAppliedSession(const SessionState& raw_st) const;
    void updateSessionStatusLabel();
    void schedulePersistSessionBinary();
    void runSerializedSessionSave();
    void applyThemeToAll(ThemeMode mode);

    ThemeMode theme_mode_ = ThemeMode::Light;
    std::optional<SessionState> current_session_;
    QTimer* save_debounce_timer_ = nullptr;
    bool save_in_flight_ = false;
    bool save_pending_ = false;
    bool markers_dirty_ = false;
    bool qc_dirty_ = false;

    QStackedWidget* stack_ = nullptr;
    std::vector<QPushButton*> nav_buttons_;
    QPushButton* theme_btn_ = nullptr;
    QLabel* session_status_lbl_ = nullptr;

    PageDataInput* page_data_input_ = nullptr;
    PageMarkerCheck* page_marker_check_ = nullptr;
    PageDataQc* page_data_qc_ = nullptr;
    PageSingleTrace* page_single_trace_ = nullptr;
    PageSpontEvents* page_spont_events_ = nullptr;
    PageFiberBatch* page_fiber_batch_ = nullptr;
};

} // namespace aaplot

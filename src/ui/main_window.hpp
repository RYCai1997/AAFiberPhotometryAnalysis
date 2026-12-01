#pragma once

#include "core/fiber_pretreatment.hpp"
#include "ui/page_data_input.hpp"
#include "ui/page_fiber_batch.hpp"
#include "ui/page_marker_check.hpp"
#include "ui/page_single_trace.hpp"
#include "ui/theme.hpp"

#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QStackedWidget>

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
    void onSessionStateChanged(const SessionState& st);

private:
    void persistSessionBinaryAsync();
    void applyThemeToAll(ThemeMode mode);

    ThemeMode theme_mode_ = ThemeMode::Light;
    std::optional<SessionState> current_session_;

    QStackedWidget* stack_ = nullptr;
    std::vector<QPushButton*> nav_buttons_;
    QPushButton* theme_btn_ = nullptr;
    QLabel* session_status_lbl_ = nullptr;

    PageDataInput* page_data_input_ = nullptr;
    PageMarkerCheck* page_marker_check_ = nullptr;
    PageSingleTrace* page_single_trace_ = nullptr;
    PageFiberBatch* page_fiber_batch_ = nullptr;
};

} // namespace aaplot

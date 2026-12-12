#pragma once

#include "core/fiber_pretreatment.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QWidget>

#include <atomic>

namespace aaplot {

class PageDataInput : public QWidget {
    Q_OBJECT
public:
    explicit PageDataInput(QWidget* parent = nullptr);
    void setDarkMode(bool dark);
    void displaySessionSummary(const SessionState& st);

signals:
    void sessionLoaded(const SessionState& state);
    void goToMarkerCheck();
    void goToSingleTrace();

private slots:
    void browseFolder();
    void browseFile();
    void loadSelectedPath(bool force_raw);
    void cancelLoad();
    void exportInperCsvs();

private:
    void setBusy(bool busy);
    void onXUnitChanged();

    QLineEdit* path_edit_ = nullptr;
    QPushButton* load_btn_ = nullptr;
    QPushButton* reload_raw_btn_ = nullptr;
    QPushButton* cancel_btn_ = nullptr;
    QPushButton* export_csv_btn_ = nullptr;
    QPushButton* next_marker_btn_ = nullptr;
    QPushButton* next_trace_btn_ = nullptr;
    QProgressBar* progress_ = nullptr;

    QLabel* summary_lbl_ = nullptr;
    QPlainTextEdit* log_view_ = nullptr;
    QComboBox* x_unit_combo_ = nullptr;
    ScrollablePlotView* plot_view_ = nullptr;
    QString active_x_unit_ = "min";
    double data_span_s_ = 0.0;

    std::atomic<bool> cancel_flag_{false};
    uint64_t load_gen_ = 0;
    std::filesystem::path current_db_path_;
};

} // namespace aaplot

#include "core/fiber_batch.hpp"
#include "core/inper_transfer.hpp"
#include "core/injection_finder.hpp"
#include "plotting/figure_exporter.hpp"
#include "ui/main_window.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QEvent>
#include <QLineEdit>
#include <QPixmap>
#include <QSurfaceFormat>

#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <cstdio>
#endif

namespace {

void attach_parent_console_if_cli() {
#ifdef _WIN32
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fp = nullptr;
        freopen_s(&fp, "CONOUT$", "w", stdout);
        freopen_s(&fp, "CONOUT$", "w", stderr);
    }
#endif
}

int run_cli(int argc, char* argv[]) {
    attach_parent_console_if_cli();
    std::string cmd = argv[1];
    if (cmd == "--version" || cmd == "-v") {
        std::cout << "AAFiberPhotometryAnalysis v1.0.0 (C++20 / Qt6)\n";
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        std::cout
            << "AAFiberPhotometryAnalysis v1.0.0\n"
            << "Usage:\n"
            << "  AAFiberPhotometryAnalysis.exe                       Launch GUI workstation\n"
            << "  AAFiberPhotometryAnalysis.exe --version             Print version\n"
            << "  AAFiberPhotometryAnalysis.exe inper <db_or_dir> [-o out_dir] [--batch] [--overwrite]\n"
            << "  AAFiberPhotometryAnalysis.exe injection <fluo.csv> [-e events.csv] [-o out_dir] [--start M] [--end M]\n";
        return 0;
    }

    try {
        if (cmd == "inper") {
            if (argc < 3) {
                std::cerr << "Error: missing input path.\n";
                return 2;
            }
            aaplot::InperTransferOptions opts;
            opts.input_path = argv[2];
            for (int i = 3; i < argc; ++i) {
                std::string a = argv[i];
                if ((a == "-o" || a == "--out") && i + 1 < argc) opts.output_dir = argv[++i];
                else if (a == "--batch") opts.batch = true;
                else if (a == "--overwrite") opts.overwrite = true;
                else if (a == "--skip-unaligned") opts.skip_unaligned = true;
                else if (a == "--in-place") opts.in_place = true;
            }
            auto log_cb = [](const std::string& m) { std::cout << m << "\n"; };
            if (opts.batch) {
                aaplot::run_inper_transfer_batch(opts, log_cb, nullptr);
            } else {
                aaplot::run_inper_transfer_single(opts, log_cb, nullptr);
            }
            return 0;
        }
        if (cmd == "injection") {
            if (argc < 3) {
                std::cerr << "Error: missing Fluorescence.csv path.\n";
                return 2;
            }
            aaplot::InjectionFinderConfig cfg;
            cfg.fluo_path = argv[2];
            for (int i = 3; i < argc; ++i) {
                std::string a = argv[i];
                if ((a == "-e" || a == "--events") && i + 1 < argc) cfg.events_path = argv[++i];
                else if ((a == "-m" || a == "--motion") && i + 1 < argc) cfg.motion_path = argv[++i];
                else if ((a == "-o" || a == "--out") && i + 1 < argc) cfg.out_dir = argv[++i];
                else if (a == "--start" && i + 1 < argc) cfg.start_min = std::stod(argv[++i]);
                else if (a == "--end" && i + 1 < argc) cfg.end_min = std::stod(argv[++i]);
                else if (a == "--threshold" && i + 1 < argc) cfg.threshold = std::stod(argv[++i]);
                else if (a == "--name" && i + 1 < argc) cfg.marker_name = argv[++i];
            }
            auto res = aaplot::run_injection_finder(cfg, [](const std::string& m) { std::cout << m << "\n"; });
            // Need QApplication for QPainter PNG figure export
            int qargc = 1;
            char* qargv[] = {argv[0]};
            QApplication app(qargc, qargv);
            aaplot::export_injection_finder_figure(res);
            std::cout << "Exported diagnostic figure: " << res.out_figure_path.string() << "\n";
            return 0;
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    std::cerr << "Unknown command: " << cmd << ". Run with --help.\n";
    return 2;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc > 1) {
        std::string a1 = argv[1];
        if (a1 == "--version" || a1 == "-v" || a1 == "--help" || a1 == "-h" ||
            a1 == "inper" || a1 == "injection") {
            return run_cli(argc, argv);
        }
    }

    QApplication app(argc, argv);
    app.setOrganizationName("YulongLiLab");
    app.setApplicationName("AAFiberPhotometryAnalysisv1.0");
    app.setApplicationVersion("1.0.0");

    aaplot::MainWindow win;
    if (argc >= 3 && std::string(argv[1]) == "--smoke-render") {
        win.resize(1600, 960);
        win.show();
        if (argc >= 4) win.selectPage(std::atoi(argv[3]));
        app.processEvents();
        QPixmap pm = win.grab();
        pm.save(QString::fromLocal8Bit(argv[2]));
        return 0;
    }
    win.showMaximized();
    return app.exec();
}

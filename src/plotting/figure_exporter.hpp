#pragma once

#include "core/fiber_batch.hpp"
#include "core/fiber_pretreatment.hpp"
#include "core/injection_finder.hpp"
#include "plotting/sci_plot_widget.hpp"

#include <filesystem>
#include <vector>

namespace aaplot {

void export_panels_to_png(
    const std::filesystem::path& path,
    const std::vector<PlotPanelSpec>& panels,
    int width_px,
    int height_px,
    const PlotRenderStyle& style = {});

void export_panels_to_svg(
    const std::filesystem::path& path,
    const std::vector<PlotPanelSpec>& panels,
    int width_px,
    int height_px,
    const PlotRenderStyle& style = {});

std::vector<PlotPanelSpec> build_injection_finder_panels(const InjectionFinderResult& res);
void export_injection_finder_figure(const InjectionFinderResult& res);

std::pair<int, int> compute_fiber_batch_canvas_size(const FiberBatchConfig& cfg);
PlotRenderStyle build_fiber_batch_render_style(const FiberBatchConfig& cfg, bool dark_mode, bool for_export);
std::vector<PlotPanelSpec> build_fiber_batch_panels(const FiberBatchConfig& cfg, const FiberBatchResult& res);
void export_fiber_batch_svg(const FiberBatchConfig& cfg, const FiberBatchResult& res);
void export_fiber_batch_png(const FiberBatchConfig& cfg, const FiberBatchResult& res);

void export_rwd_figures(
    const std::filesystem::path& out_dir,
    const RwdProcessedData& proc,
    const RwdNormalizedData* norm,
    const RwdEventAnalysisResult* events,
    const std::vector<RwdMarker>& working_markers,
    const RwdExportOptions& opts,
    std::vector<std::string>* out_written_files = nullptr);

} // namespace aaplot

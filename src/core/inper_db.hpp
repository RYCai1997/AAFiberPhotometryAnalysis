#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace aaplot {

struct InperFrame {
    int64_t t_ns = 0;
    int wavelength = 0; // 410, 470, 560
    std::vector<double> values;
};

struct InperMarker {
    std::string name;
    int64_t t_ns = 0;
    double duration_s = 0.0; // Populated automatically for Input<n> TTL pulses!
};

struct InperLightConfig {
    int wavelength = 0;
    bool enabled = false;
    double power = 0.0;
};

struct InperRoiConfig {
    double left = 0.0;
    double top = 0.0;
    double roi = 0.0;
};

struct InperRecording {
    std::filesystem::path db_path;
    bool is_legacy = false;
    int n_channels = 0;
    double nominal_sampling_hz = 10.0;
    double nominal_fps = 20.0;
    int64_t t0_ns = 0;
    int64_t t_end_ns = 0;
    int64_t row_t0_ns = 0;
    int primary_wavelength = 0;
    int64_t timer_scale = 1;

    std::vector<int> wavelengths;
    std::vector<InperFrame> frames;
    std::vector<InperMarker> markers;
    std::vector<InperLightConfig> lights;
    std::vector<InperRoiConfig> rois;
    std::vector<std::string> warnings;
};

std::vector<double> decode_inper_values(const char* text, size_t len);

InperRecording load_inper_recording(
    const std::filesystem::path& db_path,
    const std::function<void(const std::string&)>& log_cb = nullptr,
    const std::atomic<bool>* cancel = nullptr);

} // namespace aaplot

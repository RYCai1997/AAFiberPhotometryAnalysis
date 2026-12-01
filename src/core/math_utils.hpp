#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <Eigen/Dense>
#include <nlohmann/json.hpp>

namespace aaplot {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

inline bool is_finite(double v) noexcept { return std::isfinite(v); }

inline nlohmann::json json_num(double v) {
    return std::isfinite(v) ? nlohmann::json(v) : nlohmann::json(nullptr);
}

double nan_mean(const std::vector<double>& v);
double nan_median(std::vector<double> v);
double nan_std(const std::vector<double>& v, int ddof = 1);
double nan_sem(const std::vector<double>& v);
double nan_percentile(std::vector<double> v, double q);
double nan_mad(const std::vector<double>& v, double scale = 1.4826);
double pearson_r(const std::vector<double>& x, const std::vector<double>& y);

std::vector<size_t> uniform_sample_indices(size_t n, size_t max_points);

std::vector<double> linear_interp(
    const std::vector<double>& x_new,
    const std::vector<double>& x_old,
    const std::vector<double>& y_old,
    bool outside_nan = false,
    double preserve_gaps_over = -1.0);

struct GapFillInfo {
    size_t filled = 0;
    size_t filled_runs = 0;
    size_t left = 0;
    size_t longest_filled_run = 0;
    size_t longest_left_run = 0;
    std::optional<size_t> first_gap_index;
};

std::pair<std::vector<double>, GapFillInfo> fill_short_gaps(
    const std::vector<double>& values,
    size_t max_gap,
    bool boundary_clamp = true);

std::vector<double> rolling_mean_centered(const std::vector<double>& v, int window);
std::vector<double> rolling_median_centered(const std::vector<double>& v, int window, int min_periods = 1);
std::vector<double> rolling_std_centered(const std::vector<double>& v, int window, int ddof = 1, int min_periods = 1);

double trapezoid_integral(const std::vector<double>& x, const std::vector<double>& y);

struct LMOptions {
    double f_scale = 1.0;
    double ftol = 1e-6;
    double xtol = 1e-6;
    double gtol = 1e-6;
    int max_nfev = 3000;
    const std::atomic<bool>* cancel = nullptr;
};

struct LMResult {
    Eigen::VectorXd params;
    double cost = std::numeric_limits<double>::infinity();
    bool converged = false;
    bool cancelled = false;
    int nfev = 0;
};

using ResidualJacobianFn = std::function<void(const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J)>;

LMResult soft_l1_lm(
    const ResidualJacobianFn& fn,
    const Eigen::VectorXd& x0,
    const Eigen::VectorXd& lb,
    const Eigen::VectorXd& ub,
    int num_residuals,
    const LMOptions& opts = {});

struct RobustLineResult {
    double slope = 0.0;
    double intercept = 0.0;
    bool converged = false;
    size_t n_samples = 0;
};

RobustLineResult robust_linear_fit(
    const std::vector<double>& x,
    const std::vector<double>& y,
    bool fit_intercept = true,
    double f_scale_override = -1.0,
    const std::atomic<bool>* cancel = nullptr);

struct PlsOptions {
    double beta = 8.0;
    double lambda = 10.0;
    double smoothing_seconds = -1.0;
    size_t max_points = 1200;
    int max_iterations = 100;
    size_t knot_count = 200;
    const std::atomic<bool>* cancel = nullptr;
};

struct PlsResult {
    std::vector<double> curve;
    std::vector<double> knot_t;
    std::vector<double> knot_z;
    double beta = 8.0;
    double lambda = 10.0;
    double lambda_scaled = 0.0;
    double cutoff_seconds = 0.0;
    size_t fit_points = 0;
    bool downsampled = false;
    int iterations = 0;
    bool converged = false;
    bool cancelled = false;
    std::vector<std::string> warnings;
};

PlsResult fit_whittaker_pls(
    const std::vector<double>& x_sec,
    const std::vector<double>& y_adj,
    const std::vector<uint8_t>& include_mask,
    const PlsOptions& opts = {});

std::vector<size_t> envelope_downsample_indices(
    const std::vector<double>& y,
    size_t start_idx,
    size_t end_idx,
    size_t max_points);

} // namespace aaplot

#include "core/math_utils.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

#include <Eigen/Sparse>
#include <Eigen/SparseCholesky>

namespace aaplot {

double nan_mean(const std::vector<double>& v) {
    double sum = 0.0;
    size_t n = 0;
    for (double x : v) {
        if (std::isfinite(x)) { sum += x; ++n; }
    }
    return n > 0 ? sum / static_cast<double>(n) : kNaN;
}

double nan_median(std::vector<double> v) {
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
    if (v.empty()) return kNaN;
    const size_t n = v.size();
    const size_t mid = n / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(mid), v.end());
    double hi = v[mid];
    if (n % 2 == 1) return hi;
    auto it = std::max_element(v.begin(), v.begin() + static_cast<ptrdiff_t>(mid));
    return 0.5 * (*it + hi);
}

double nan_std(const std::vector<double>& v, int ddof) {
    double mean = 0.0, m2 = 0.0;
    size_t n = 0;
    for (double x : v) {
        if (std::isfinite(x)) {
            ++n;
            double d = x - mean;
            mean += d / static_cast<double>(n);
            m2 += d * (x - mean);
        }
    }
    if (static_cast<int64_t>(n) <= ddof) return kNaN;
    return std::sqrt(std::max(0.0, m2 / static_cast<double>(static_cast<int64_t>(n) - ddof)));
}

double nan_sem(const std::vector<double>& v) {
    size_t n = 0;
    for (double x : v) if (std::isfinite(x)) ++n;
    if (n < 2) return kNaN;
    return nan_std(v, 1) / std::sqrt(static_cast<double>(n));
}

double nan_percentile(std::vector<double> v, double q) {
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
    if (v.empty()) return kNaN;
    std::sort(v.begin(), v.end());
    q = std::clamp(q, 0.0, 100.0);
    double pos = (q / 100.0) * static_cast<double>(v.size() - 1);
    size_t lo = static_cast<size_t>(std::floor(pos));
    size_t hi = static_cast<size_t>(std::ceil(pos));
    double frac = pos - static_cast<double>(lo);
    return v[lo] * (1.0 - frac) + v[hi] * frac;
}

double nan_mad(const std::vector<double>& v, double scale) {
    double med = nan_median(v);
    if (!std::isfinite(med)) return kNaN;
    std::vector<double> dev;
    dev.reserve(v.size());
    for (double x : v) if (std::isfinite(x)) dev.push_back(std::abs(x - med));
    double m = nan_median(std::move(dev));
    return std::isfinite(m) ? scale * m : kNaN;
}

double pearson_r(const std::vector<double>& x, const std::vector<double>& y) {
    const size_t n = std::min(x.size(), y.size());
    double sx = 0.0, sy = 0.0;
    size_t cnt = 0;
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(x[i]) && std::isfinite(y[i])) { sx += x[i]; sy += y[i]; ++cnt; }
    }
    if (cnt < 2) return kNaN;
    double mx = sx / static_cast<double>(cnt), my = sy / static_cast<double>(cnt);
    double num = 0.0, dx2 = 0.0, dy2 = 0.0;
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(x[i]) && std::isfinite(y[i])) {
            double dx = x[i] - mx, dy = y[i] - my;
            num += dx * dy; dx2 += dx * dx; dy2 += dy * dy;
        }
    }
    double den = std::sqrt(dx2 * dy2);
    return den > 0.0 ? std::clamp(num / den, -1.0, 1.0) : kNaN;
}

std::vector<size_t> uniform_sample_indices(size_t n, size_t max_points) {
    std::vector<size_t> idx;
    if (n == 0 || max_points == 0) return idx;
    if (n <= max_points) {
        idx.resize(n);
        std::iota(idx.begin(), idx.end(), 0);
        return idx;
    }
    idx.reserve(max_points);
    for (size_t i = 0; i < max_points; ++i) {
        double pos = static_cast<double>(i) * static_cast<double>(n - 1) / static_cast<double>(max_points - 1);
        size_t k = static_cast<size_t>(std::llround(pos));
        if (idx.empty() || k != idx.back()) idx.push_back(k);
    }
    return idx;
}

std::vector<double> linear_interp(
    const std::vector<double>& x_new,
    const std::vector<double>& x_old,
    const std::vector<double>& y_old,
    bool outside_nan,
    double preserve_gaps_over) {
    std::vector<double> out(x_new.size(), kNaN);
    const size_t m = std::min(x_old.size(), y_old.size());
    std::vector<double> gx, gy;
    gx.reserve(m); gy.reserve(m);
    for (size_t i = 0; i < m; ++i) {
        if (std::isfinite(x_old[i]) && std::isfinite(y_old[i])) {
            if (!gx.empty() && x_old[i] == gx.back()) gy.back() = y_old[i];
            else { gx.push_back(x_old[i]); gy.push_back(y_old[i]); }
        }
    }
    if (gx.empty()) return out;
    if (gx.size() == 1) {
        for (size_t i = 0; i < x_new.size(); ++i) {
            if (!std::isfinite(x_new[i])) continue;
            if (!outside_nan || x_new[i] == gx[0]) out[i] = gy[0];
        }
        return out;
    }
    for (size_t i = 0; i < x_new.size(); ++i) {
        double xv = x_new[i];
        if (!std::isfinite(xv)) continue;
        if (xv < gx.front()) { out[i] = outside_nan ? kNaN : gy.front(); continue; }
        if (xv > gx.back()) { out[i] = outside_nan ? kNaN : gy.back(); continue; }
        auto it = std::lower_bound(gx.begin(), gx.end(), xv);
        size_t hi = static_cast<size_t>(it - gx.begin());
        if (hi == 0) { out[i] = gy[0]; continue; }
        size_t lo = hi - 1;
        double span = gx[hi] - gx[lo];
        if (preserve_gaps_over > 0.0 && span > preserve_gaps_over) { out[i] = kNaN; continue; }
        out[i] = (span <= 0.0) ? gy[lo] : (gy[lo] + ((xv - gx[lo]) / span) * (gy[hi] - gy[lo]));
    }
    return out;
}

std::pair<std::vector<double>, GapFillInfo> fill_short_gaps(
    const std::vector<double>& values,
    size_t max_gap,
    bool boundary_clamp) {
    std::vector<double> out = values;
    GapFillInfo info;
    const size_t n = values.size();
    size_t i = 0;
    while (i < n) {
        if (std::isfinite(values[i])) { ++i; continue; }
        size_t start = i;
        while (i < n && !std::isfinite(values[i])) ++i;
        size_t len = i - start;
        if (!info.first_gap_index.has_value()) info.first_gap_index = start;
        bool hl = (start > 0), hr = (i < n);
        bool can = (len <= max_gap) && (boundary_clamp ? (hl || hr) : (hl && hr));
        if (can) {
            if (hl && hr) {
                double vl = values[start - 1], vr = values[i];
                for (size_t k = 0; k < len; ++k) out[start + k] = vl + (static_cast<double>(k + 1) / static_cast<double>(len + 1)) * (vr - vl);
            } else if (hl) {
                for (size_t k = 0; k < len; ++k) out[start + k] = values[start - 1];
            } else if (hr) {
                for (size_t k = 0; k < len; ++k) out[start + k] = values[i];
            }
            info.filled += len;
            info.filled_runs += 1;
            info.longest_filled_run = std::max(info.longest_filled_run, len);
        } else {
            info.left += len;
            info.longest_left_run = std::max(info.longest_left_run, len);
        }
    }
    return {out, info};
}

std::vector<double> rolling_mean_centered(const std::vector<double>& v, int window) {
    const size_t n = v.size();
    if (n == 0 || window <= 1) return v;
    const int hl = window / 2, hr = window - 1 - hl;
    std::vector<double> ps(n + 1, 0.0);
    std::vector<size_t> pc(n + 1, 0);
    for (size_t i = 0; i < n; ++i) {
        ps[i + 1] = ps[i] + (std::isfinite(v[i]) ? v[i] : 0.0);
        pc[i + 1] = pc[i] + (std::isfinite(v[i]) ? 1 : 0);
    }
    std::vector<double> out(n, kNaN);
    for (size_t i = 0; i < n; ++i) {
        size_t lo = (static_cast<int64_t>(i) - hl > 0) ? static_cast<size_t>(static_cast<int64_t>(i) - hl) : 0;
        size_t hi = std::min(n - 1, i + static_cast<size_t>(hr));
        size_t cnt = pc[hi + 1] - pc[lo];
        if (cnt > 0) out[i] = (ps[hi + 1] - ps[lo]) / static_cast<double>(cnt);
    }
    return out;
}

std::vector<double> rolling_median_centered(const std::vector<double>& v, int window, int min_periods) {
    const size_t n = v.size();
    if (n == 0 || window <= 1) return v;
    const int hl = window / 2, hr = window - 1 - hl;
    std::vector<double> out(n, kNaN), buf;
    buf.reserve(static_cast<size_t>(window) + 2);
    size_t cur_lo = 0, cur_hi = 0;
    auto ins = [&](double x) { if (std::isfinite(x)) buf.insert(std::lower_bound(buf.begin(), buf.end(), x), x); };
    auto rem = [&](double x) {
        if (!std::isfinite(x)) return;
        auto it = std::lower_bound(buf.begin(), buf.end(), x);
        if (it != buf.end() && *it == x) buf.erase(it);
    };
    for (size_t i = 0; i < n; ++i) {
        size_t wlo = (static_cast<int64_t>(i) - hl > 0) ? static_cast<size_t>(static_cast<int64_t>(i) - hl) : 0;
        size_t whi = std::min(n, i + static_cast<size_t>(hr) + 1);
        while (cur_hi < whi) ins(v[cur_hi++]);
        while (cur_lo < wlo) rem(v[cur_lo++]);
        if (static_cast<int>(buf.size()) >= std::max(1, min_periods)) {
            size_t m = buf.size();
            out[i] = (m % 2 == 1) ? buf[m / 2] : 0.5 * (buf[m / 2 - 1] + buf[m / 2]);
        }
    }
    return out;
}

std::vector<double> rolling_std_centered(const std::vector<double>& v, int window, int ddof, int min_periods) {
    const size_t n = v.size();
    if (n == 0) return {};
    const int hl = window / 2, hr = window - 1 - hl;
    std::vector<double> out(n, kNaN);
    for (size_t i = 0; i < n; ++i) {
        size_t lo = (static_cast<int64_t>(i) - hl > 0) ? static_cast<size_t>(static_cast<int64_t>(i) - hl) : 0;
        size_t hi = std::min(n, i + static_cast<size_t>(hr) + 1);
        double mean = 0.0, m2 = 0.0;
        size_t cnt = 0;
        for (size_t j = lo; j < hi; ++j) {
            if (std::isfinite(v[j])) {
                ++cnt;
                double d = v[j] - mean;
                mean += d / static_cast<double>(cnt);
                m2 += d * (v[j] - mean);
            }
        }
        if (static_cast<int>(cnt) >= std::max(1, min_periods) && static_cast<int64_t>(cnt) > ddof) {
            out[i] = std::sqrt(std::max(0.0, m2 / static_cast<double>(static_cast<int64_t>(cnt) - ddof)));
        }
    }
    return out;
}

double trapezoid_integral(const std::vector<double>& x, const std::vector<double>& y) {
    const size_t n = std::min(x.size(), y.size());
    double total = 0.0, px = 0.0, py = 0.0;
    bool has_prev = false;
    size_t pts = 0;
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(x[i]) && std::isfinite(y[i])) {
            if (has_prev) total += 0.5 * (py + y[i]) * (x[i] - px);
            px = x[i]; py = y[i]; has_prev = true; ++pts;
        }
    }
    return pts >= 2 ? total : kNaN;
}

LMResult soft_l1_lm(
    const ResidualJacobianFn& fn,
    const Eigen::VectorXd& x0,
    const Eigen::VectorXd& lb,
    const Eigen::VectorXd& ub,
    int num_residuals,
    const LMOptions& opts) {
    LMResult res;
    const int k = static_cast<int>(x0.size());
    if (k == 0 || num_residuals <= 0) return res;

    const double f_scale = (std::isfinite(opts.f_scale) && opts.f_scale > 1e-12) ? opts.f_scale : 1.0;
    const double inv_s2 = 1.0 / (f_scale * f_scale);

    Eigen::VectorXd p = x0;
    for (int i = 0; i < k; ++i) {
        if (i < lb.size() && std::isfinite(lb(i))) p(i) = std::max(p(i), lb(i));
        if (i < ub.size() && std::isfinite(ub(i))) p(i) = std::min(p(i), ub(i));
    }

    auto eval_cost = [&](const Eigen::VectorXd& r) -> double {
        double c = 0.0;
        for (int i = 0; i < r.size(); ++i) c += (std::sqrt(1.0 + r(i) * r(i) * inv_s2) - 1.0);
        return c * (f_scale * f_scale);
    };

    Eigen::VectorXd r(num_residuals);
    Eigen::MatrixXd J(num_residuals, k);
    fn(p, r, &J);
    res.nfev = 1;
    double cost = eval_cost(r);

    double lambda = 1e-3;
    for (int iter = 0; iter < std::max(20, opts.max_nfev) && res.nfev < opts.max_nfev; ++iter) {
        if (opts.cancel && opts.cancel->load(std::memory_order_relaxed)) { res.cancelled = true; break; }
        Eigen::VectorXd w(num_residuals);
        for (int i = 0; i < num_residuals; ++i) w(i) = 1.0 / std::sqrt(1.0 + r(i) * r(i) * inv_s2);
        Eigen::VectorXd g = J.transpose() * w.cwiseProduct(r);
        Eigen::MatrixXd WJ = J;
        for (int i = 0; i < num_residuals; ++i) WJ.row(i) *= w(i);
        Eigen::MatrixXd H = J.transpose() * WJ;

        double pg_inf = 0.0;
        for (int i = 0; i < k; ++i) {
            double gi = g(i);
            if (i < lb.size() && p(i) <= lb(i) + 1e-15 && gi > 0.0) gi = 0.0;
            if (i < ub.size() && p(i) >= ub(i) - 1e-15 && gi < 0.0) gi = 0.0;
            pg_inf = std::max(pg_inf, std::abs(gi));
        }
        if (pg_inf < opts.gtol) { res.converged = true; break; }

        Eigen::VectorXd diag = H.diagonal().cwiseMax(1e-8);
        bool accepted = false;
        for (int tries = 0; tries < 12 && res.nfev < opts.max_nfev; ++tries) {
            Eigen::MatrixXd H_damped = H;
            for (int i = 0; i < k; ++i) H_damped(i, i) += lambda * diag(i);
            Eigen::VectorXd step = H_damped.ldlt().solve(-g);
            if (!step.allFinite()) { lambda = std::min(lambda * 10.0, 1e12); continue; }
            Eigen::VectorXd p_new = p + step;
            for (int i = 0; i < k; ++i) {
                if (i < lb.size() && std::isfinite(lb(i))) p_new(i) = std::max(p_new(i), lb(i));
                if (i < ub.size() && std::isfinite(ub(i))) p_new(i) = std::min(p_new(i), ub(i));
            }
            Eigen::VectorXd actual_step = p_new - p;
            Eigen::VectorXd r_new(num_residuals);
            fn(p_new, r_new, nullptr);
            ++res.nfev;
            double cost_new = eval_cost(r_new);
            if (std::isfinite(cost_new) && cost_new < cost) {
                double rel_f = (cost - cost_new) / std::max(1.0, cost);
                double rel_x = actual_step.norm() / std::max(1.0, p.norm());
                p = p_new; cost = cost_new;
                fn(p, r, &J); ++res.nfev;
                lambda = std::max(lambda * 0.3, 1e-12);
                accepted = true;
                if (rel_f < opts.ftol || rel_x < opts.xtol) res.converged = true;
                break;
            } else {
                lambda = std::min(lambda * 5.0, 1e12);
                if (actual_step.norm() <= opts.xtol * std::max(1.0, p.norm())) { res.converged = true; break; }
            }
        }
        if (res.converged || !accepted) break;
    }
    res.params = p;
    res.cost = cost;
    return res;
}

RobustLineResult robust_linear_fit(
    const std::vector<double>& x,
    const std::vector<double>& y,
    bool fit_intercept,
    double f_scale_override,
    const std::atomic<bool>* cancel) {
    RobustLineResult out;
    const size_t n = std::min(x.size(), y.size());
    std::vector<double> gx, gy;
    gx.reserve(n); gy.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (std::isfinite(x[i]) && std::isfinite(y[i])) { gx.push_back(x[i]); gy.push_back(y[i]); }
    }
    out.n_samples = gx.size();
    if (gx.size() < 2) return out;

    double f_scale = f_scale_override;
    if (!(std::isfinite(f_scale) && f_scale > 0.0)) {
        std::vector<double> dy;
        dy.reserve(gy.size() - 1);
        for (size_t i = 1; i < gy.size(); ++i) dy.push_back(std::abs(gy[i] - gy[i - 1]));
        f_scale = nan_median(std::move(dy));
        if (!(std::isfinite(f_scale) && f_scale > 0.0)) f_scale = nan_std(gy, 0);
        if (!(std::isfinite(f_scale) && f_scale > 0.0)) f_scale = 1.0;
    }

    if (fit_intercept) {
        double mx = nan_mean(gx), my = nan_mean(gy), sxx = 0.0, sxy = 0.0;
        for (size_t i = 0; i < gx.size(); ++i) { double dx = gx[i] - mx; sxx += dx * dx; sxy += dx * (gy[i] - my); }
        double slope0 = (sxx > 0.0) ? (sxy / sxx) : 0.0;
        Eigen::VectorXd p0(2); p0 << slope0, (my - slope0 * mx);
        Eigen::VectorXd lb = Eigen::VectorXd::Constant(2, -std::numeric_limits<double>::infinity());
        Eigen::VectorXd ub = Eigen::VectorXd::Constant(2, std::numeric_limits<double>::infinity());
        auto fn = [&](const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J) {
            for (int i = 0; i < static_cast<int>(gx.size()); ++i) {
                r(i) = (p(0) * gx[static_cast<size_t>(i)] + p(1)) - gy[static_cast<size_t>(i)];
                if (J) { (*J)(i, 0) = gx[static_cast<size_t>(i)]; (*J)(i, 1) = 1.0; }
            }
        };
        LMResult lm = soft_l1_lm(fn, p0, lb, ub, static_cast<int>(gx.size()), {f_scale, 1e-6, 1e-6, 1e-6, 500, cancel});
        out.slope = lm.params(0); out.intercept = lm.params(1); out.converged = lm.converged;
    } else {
        double sxx = 0.0, sxy = 0.0;
        for (size_t i = 0; i < gx.size(); ++i) { sxx += gx[i] * gx[i]; sxy += gx[i] * gy[i]; }
        Eigen::VectorXd p0(1); p0 << (sxx > 0.0 ? sxy / sxx : 0.0);
        Eigen::VectorXd lb = Eigen::VectorXd::Constant(1, -std::numeric_limits<double>::infinity());
        Eigen::VectorXd ub = Eigen::VectorXd::Constant(1, std::numeric_limits<double>::infinity());
        auto fn = [&](const Eigen::VectorXd& p, Eigen::VectorXd& r, Eigen::MatrixXd* J) {
            for (int i = 0; i < static_cast<int>(gx.size()); ++i) {
                r(i) = p(0) * gx[static_cast<size_t>(i)] - gy[static_cast<size_t>(i)];
                if (J) (*J)(i, 0) = gx[static_cast<size_t>(i)];
            }
        };
        LMResult lm = soft_l1_lm(fn, p0, lb, ub, static_cast<int>(gx.size()), {f_scale, 1e-6, 1e-6, 1e-6, 500, cancel});
        out.slope = lm.params(0); out.intercept = 0.0; out.converged = lm.converged;
    }
    return out;
}

PlsResult fit_whittaker_pls(
    const std::vector<double>& x_sec,
    const std::vector<double>& y_adj,
    const std::vector<uint8_t>& include_mask,
    const PlsOptions& opts) {
    PlsResult res;
    const size_t total_n = std::min(x_sec.size(), y_adj.size());
    res.curve.assign(total_n, kNaN);
    res.beta = std::clamp(opts.beta, 5.0, 12.0);
    res.lambda = std::clamp(opts.lambda, 1.0, 10.0);

    std::vector<size_t> finite_idx;
    finite_idx.reserve(total_n);
    for (size_t i = 0; i < total_n; ++i) {
        if (std::isfinite(x_sec[i]) && std::isfinite(y_adj[i])) finite_idx.push_back(i);
    }
    if (finite_idx.size() < 20) throw std::runtime_error("At least 20 finite samples are required for PLS baseline fitting.");

    auto grid_sel = uniform_sample_indices(finite_idx.size(), opts.max_points);
    const size_t n = grid_sel.size();
    res.fit_points = n;
    res.downsampled = (finite_idx.size() > opts.max_points);

    std::vector<double> gx(n), gy(n);
    std::vector<uint8_t> g_excluded(n, 0);
    for (size_t i = 0; i < n; ++i) {
        size_t orig = finite_idx[grid_sel[i]];
        gx[i] = x_sec[orig]; gy[i] = y_adj[orig];
        if (orig < include_mask.size() && include_mask[orig] == 0) g_excluded[i] = 1;
    }

    double p99 = nan_percentile(gy, 99.0);
    double floor_val = std::max(1e-3 * std::max(p99, 0.0), 1e-6);
    Eigen::VectorXd z(static_cast<int>(n));
    double z_min = std::numeric_limits<double>::infinity(), z_max = -std::numeric_limits<double>::infinity();
    for (size_t i = 0; i < n; ++i) {
        double zv = std::log(std::max(gy[i], floor_val));
        z(static_cast<int>(i)) = zv;
        z_min = std::min(z_min, zv); z_max = std::max(z_max, zv);
    }
    double z_span = std::max(z_max - z_min, 1e-9);

    std::vector<double> dt_pos, dz_abs;
    for (size_t i = 1; i < n; ++i) {
        if (gx[i] > gx[i - 1]) dt_pos.push_back(gx[i] - gx[i - 1]);
        dz_abs.push_back(std::abs(z(static_cast<int>(i)) - z(static_cast<int>(i - 1))));
    }
    double grid_dt = nan_median(std::move(dt_pos));
    if (!(std::isfinite(grid_dt) && grid_dt > 0.0)) grid_dt = 1.0;
    double sigma = nan_median(std::move(dz_abs)) / (0.6745 * std::sqrt(2.0));
    if (!(std::isfinite(sigma) && sigma > 1e-9)) sigma = 1e-9;

    double t_legacy = 2.0 * M_PI * grid_dt * std::pow(res.lambda * std::pow(static_cast<double>(n) / 1000.0, 2.0), 0.25);
    double cutoff_s = (opts.smoothing_seconds > 0.0) ? std::clamp(opts.smoothing_seconds, 2.0 * grid_dt, 1e6) : std::max(15.0, t_legacy);
    res.cutoff_seconds = cutoff_s;
    double lam_scaled = std::clamp(std::pow(cutoff_s / (2.0 * M_PI * grid_dt), 4.0), 1e-6, 1e14);
    res.lambda_scaled = lam_scaled;

    const int ni = static_cast<int>(n);
    std::vector<Eigen::Triplet<double>> triplets;
    triplets.reserve(static_cast<size_t>(ni) * 3);
    for (int i = 0; i < ni - 2; ++i) {
        triplets.emplace_back(i, i, 1.0);
        triplets.emplace_back(i, i + 1, -2.0);
        triplets.emplace_back(i, i + 2, 1.0);
    }
    Eigen::SparseMatrix<double> D(ni - 2, ni);
    D.setFromTriplets(triplets.begin(), triplets.end());
    Eigen::SparseMatrix<double> P = (D.transpose() * D) * lam_scaled;

    Eigen::VectorXd w = Eigen::VectorXd::Ones(ni);
    for (int i = 0; i < ni; ++i) if (g_excluded[static_cast<size_t>(i)]) w(i) = 1e-8;

    Eigen::SparseMatrix<double> I_diag(ni, ni); I_diag.setIdentity();
    Eigen::SparseMatrix<double> A = P + I_diag;
    Eigen::SimplicialLDLT<Eigen::SparseMatrix<double>> solver;
    solver.analyzePattern(A);

    Eigen::VectorXd z_hat = z, prev_z = z;
    const double tol = 1e-5 * z_span;

    for (int iter = 0; iter < opts.max_iterations; ++iter) {
        if (opts.cancel && opts.cancel->load(std::memory_order_relaxed)) { res.cancelled = true; return res; }
        std::vector<Eigen::Triplet<double>> wt;
        wt.reserve(static_cast<size_t>(ni));
        for (int i = 0; i < ni; ++i) wt.emplace_back(i, i, w(i));
        Eigen::SparseMatrix<double> W_mat(ni, ni);
        W_mat.setFromTriplets(wt.begin(), wt.end());
        A = P + W_mat;
        solver.factorize(A);
        if (solver.info() != Eigen::Success) { res.warnings.push_back("PLS sparse solver failed."); break; }
        z_hat = solver.solve(w.cwiseProduct(z));
        res.iterations = iter + 1;
        if (iter > 0 && (z_hat - prev_z).cwiseAbs().maxCoeff() < tol) { res.converged = true; break; }
        prev_z = z_hat;
        for (int i = 0; i < ni; ++i) {
            if (g_excluded[static_cast<size_t>(i)]) w(i) = 1e-8;
            else w(i) = std::max(std::exp(-res.beta * std::max(z(i) - z_hat(i), 0.0) / sigma), 1e-8);
        }
    }
    if (!res.converged) res.warnings.push_back("PLS baseline did not converge within iteration cap.");

    auto knot_idx = uniform_sample_indices(n, opts.knot_count);
    for (size_t ki : knot_idx) { res.knot_t.push_back(gx[ki]); res.knot_z.push_back(z_hat(static_cast<int>(ki))); }

    std::vector<double> z_grid(n), fx(finite_idx.size());
    for (size_t i = 0; i < n; ++i) z_grid[i] = z_hat(static_cast<int>(i));
    for (size_t i = 0; i < finite_idx.size(); ++i) fx[i] = x_sec[finite_idx[i]];
    auto fz = linear_interp(fx, gx, z_grid, false, -1.0);
    for (size_t i = 0; i < finite_idx.size(); ++i) res.curve[finite_idx[i]] = std::exp(fz[i]);
    return res;
}

std::vector<size_t> envelope_downsample_indices(
    const std::vector<double>& y,
    size_t start_idx,
    size_t end_idx,
    size_t max_points) {
    std::vector<size_t> out;
    if (y.empty() || start_idx >= y.size()) return out;
    end_idx = std::min(end_idx, y.size());
    if (end_idx <= start_idx) return out;
    const size_t count = end_idx - start_idx;
    if (count <= max_points || max_points < 4) {
        out.resize(count);
        std::iota(out.begin(), out.end(), start_idx);
        return out;
    }
    const size_t buckets = max_points / 2;
    out.reserve(buckets * 2 + 2);
    for (size_t b = 0; b < buckets; ++b) {
        size_t lo = start_idx + (b * count) / buckets;
        size_t hi = start_idx + ((b + 1) * count) / buckets;
        if (hi <= lo) continue;
        size_t min_i = lo, max_i = lo, first_nan = hi;
        double min_v = std::numeric_limits<double>::infinity(), max_v = -std::numeric_limits<double>::infinity();
        bool has_finite = false;
        for (size_t j = lo; j < hi; ++j) {
            if (std::isfinite(y[j])) {
                if (!has_finite || y[j] < min_v) { min_v = y[j]; min_i = j; }
                if (!has_finite || y[j] > max_v) { max_v = y[j]; max_i = j; }
                has_finite = true;
            } else if (first_nan == hi) first_nan = j;
        }
        if (!has_finite) out.push_back(first_nan);
        else {
            if (min_i <= max_i) { out.push_back(min_i); if (max_i != min_i) out.push_back(max_i); }
            else { out.push_back(max_i); if (min_i != max_i) out.push_back(min_i); }
            if (first_nan < hi && first_nan != min_i && first_nan != max_i) {
                out.push_back(first_nan);
                std::sort(out.end() - std::min<ptrdiff_t>(3, static_cast<ptrdiff_t>(out.size())), out.end());
            }
        }
    }
    return out;
}

} // namespace aaplot

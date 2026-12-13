#include "grid2d.h"

#include "bell_discretiser.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace grid2d {
namespace {

constexpr double kSupportSigmas = 8.5;
constexpr std::size_t kMaxCells = 4000000;
constexpr double kMinGrain = 1e-15;  // keeps cell counts below 2^53 so doubles stay exact
constexpr double kMaxRho = 0.999999;

struct Quadrature {
    std::vector<double> nodes;
    std::vector<double> weights;
};

Quadrature make_quadrature(int n) {
    const double pi = std::acos(-1.0);
    Quadrature q;
    for (int i = 0; i < n; ++i) {
        double z = std::cos(pi * (i + 0.75) / (n + 0.5));
        double derivative = 1.0;
        for (int iteration = 0; iteration < 100; ++iteration) {
            double p1 = 1.0, p2 = 0.0;
            for (int j = 1; j <= n; ++j) {
                const double p3 = p2;
                p2 = p1;
                p1 = ((2.0 * j - 1.0) * z * p2 - (j - 1.0) * p3) / j;
            }
            derivative = n * (z * p1 - p2) / (z * z - 1.0);
            const double previous = z;
            z = previous - p1 / derivative;
            if (std::abs(z - previous) < 1e-15) {
                break;
            }
        }
        q.nodes.push_back(z);
        q.weights.push_back(2.0 / ((1.0 - z * z) * derivative * derivative));
    }
    return q;
}

const Quadrature& quadrature() {
    static const Quadrature q = make_quadrature(12);
    return q;
}

void validate(const Parameters& p) {
    const double values[] = {p.mean_x, p.mean_y, p.sigma_x, p.sigma_y, p.rho,
                             p.bin_width_x, p.bin_width_y, p.grain_size};
    for (const double value : values) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("Grid parameters must be finite.");
        }
    }
    if (p.sigma_x <= 0.0 || p.sigma_y <= 0.0 || p.bin_width_x <= 0.0 || p.bin_width_y <= 0.0 ||
        p.grain_size < kMinGrain) {
        throw std::invalid_argument("Sigmas and bin widths must be positive and the grain size "
                                    "at least 1e-15.");
    }
    if (std::abs(p.rho) >= 1.0) {
        throw std::invalid_argument("The correlation must be strictly between -1 and 1.");
    }
}

// Probability mass of the bivariate Gaussian over one rectangular cell.
double rectangle_probability(double x0, double x1, double y0, double y1, const Parameters& p) {
    const double u0 = (x0 - p.mean_x) / p.sigma_x;
    const double u1 = (x1 - p.mean_x) / p.sigma_x;
    const double v0 = (y0 - p.mean_y) / p.sigma_y;
    const double v1 = (y1 - p.mean_y) / p.sigma_y;
    const double conditional_sigma = std::sqrt(1.0 - p.rho * p.rho);
    const double half = 0.5 * (u1 - u0);
    const double middle = 0.5 * (u0 + u1);
    const double inverse_root_two_pi = 1.0 / std::sqrt(2.0 * std::acos(-1.0));
    const Quadrature& q = quadrature();
    double sum = 0.0;
    for (std::size_t i = 0; i < q.nodes.size(); ++i) {
        const double u = middle + half * q.nodes[i];
        const double density = std::exp(-0.5 * u * u) * inverse_root_two_pi;
        sum += q.weights[i] * density *
               bell::bin_probability(v0, v1, p.rho * u, conditional_sigma);
    }
    return sum * half;
}

std::int64_t floor_index(double position) {
    if (!(std::abs(position) < 4.0e18)) {
        throw std::overflow_error("The grid extent exceeds the supported index range.");
    }
    return static_cast<std::int64_t>(std::floor(position));
}

void validate_kernel(const std::vector<std::int64_t>& kernel) {
    if (kernel.empty() || kernel.size() % 2 == 0) {
        throw std::invalid_argument("The kernel must have an odd, nonzero length.");
    }
    std::int64_t sum = 0;
    for (const std::int64_t weight : kernel) {
        if (weight < 0) {
            throw std::invalid_argument("Kernel entries must not be negative.");
        }
        if (weight > std::numeric_limits<std::int64_t>::max() - sum) {
            throw std::overflow_error("The kernel sum is too large.");
        }
        sum += weight;
    }
    if (sum == 0) {
        throw std::invalid_argument("The kernel must have a positive sum.");
    }
}

long double kernel_sum(const std::vector<std::int64_t>& kernel) {
    long double sum = 0.0L;
    for (const std::int64_t weight : kernel) {
        sum += static_cast<long double>(weight);
    }
    return sum;
}

struct Field {
    std::int64_t first_x = 0;
    std::int64_t first_y = 0;
    std::size_t nx = 0;
    std::size_t ny = 0;
    double bin_width_x = 0.0;
    double bin_width_y = 0.0;
    std::vector<long double> mass;  // grains, row-major
};

Moments moments_of(const Field& f) {
    long double total = 0.0L, sum_x = 0.0L, sum_y = 0.0L;
    for (std::size_t iy = 0; iy < f.ny; ++iy) {
        const long double y = (static_cast<long double>(f.first_y) + iy + 0.5L) * f.bin_width_y;
        for (std::size_t ix = 0; ix < f.nx; ++ix) {
            const long double m = f.mass[iy * f.nx + ix];
            const long double x = (static_cast<long double>(f.first_x) + ix + 0.5L) * f.bin_width_x;
            total += m;
            sum_x += m * x;
            sum_y += m * y;
        }
    }
    if (!(total > 0.0L)) {
        throw std::runtime_error("The grid has no mass.");
    }
    const long double mean_x = sum_x / total;
    const long double mean_y = sum_y / total;
    long double sxx = 0.0L, syy = 0.0L, sxy = 0.0L;
    for (std::size_t iy = 0; iy < f.ny; ++iy) {
        const long double dy =
            (static_cast<long double>(f.first_y) + iy + 0.5L) * f.bin_width_y - mean_y;
        for (std::size_t ix = 0; ix < f.nx; ++ix) {
            const long double m = f.mass[iy * f.nx + ix];
            const long double dx =
                (static_cast<long double>(f.first_x) + ix + 0.5L) * f.bin_width_x - mean_x;
            sxx += m * dx * dx;
            syy += m * dy * dy;
            sxy += m * dx * dy;
        }
    }
    // Sheppard's correction: cell-centre variance exceeds the Gaussian's by width^2 / 12.
    const long double var_x = sxx / total - static_cast<long double>(f.bin_width_x) * f.bin_width_x / 12.0L;
    const long double var_y = syy / total - static_cast<long double>(f.bin_width_y) * f.bin_width_y / 12.0L;
    if (!(var_x > 0.0L) || !(var_y > 0.0L)) {
        throw std::runtime_error("The grid is too coarse to estimate a positive variance.");
    }
    Moments m;
    m.mean_x = static_cast<double>(mean_x);
    m.mean_y = static_cast<double>(mean_y);
    m.sigma_x = static_cast<double>(std::sqrt(var_x));
    m.sigma_y = static_cast<double>(std::sqrt(var_y));
    m.rho = static_cast<double>(sxy / total / std::sqrt(var_x * var_y));
    m.total_mass = static_cast<double>(total);
    return m;
}

Field to_field(const Grid& g) {
    Field f;
    f.first_x = g.first_x;
    f.first_y = g.first_y;
    f.nx = g.nx;
    f.ny = g.ny;
    f.bin_width_x = g.bin_width_x;
    f.bin_width_y = g.bin_width_y;
    f.mass.assign(g.cells.begin(), g.cells.end());
    return f;
}

Field convolve(const Grid& g, const std::vector<std::int64_t>& kx,
               const std::vector<std::int64_t>& ky) {
    validate_kernel(kx);
    validate_kernel(ky);
    if (g.nx == 0 || g.ny == 0 || g.cells.size() != g.nx * g.ny) {
        throw std::invalid_argument("The grid is empty or inconsistent.");
    }
    const std::size_t out_nx = g.nx + kx.size() - 1;
    const std::size_t out_ny = g.ny + ky.size() - 1;
    if (out_nx > kMaxCells / out_ny) {
        throw std::length_error("The convolved grid exceeds the cell limit.");
    }
    const long double norm_x = kernel_sum(kx);
    const long double norm_y = kernel_sum(ky);

    std::vector<long double> along_x(out_nx * g.ny, 0.0L);
    for (std::size_t iy = 0; iy < g.ny; ++iy) {
        for (std::size_t ix = 0; ix < g.nx; ++ix) {
            const std::uint64_t cell = g.cells[iy * g.nx + ix];
            if (cell == 0) {
                continue;
            }
            const long double mass = static_cast<long double>(cell) / norm_x;
            for (std::size_t j = 0; j < kx.size(); ++j) {
                along_x[iy * out_nx + ix + j] += mass * static_cast<long double>(kx[j]);
            }
        }
    }

    Field out;
    out.first_x = g.first_x - static_cast<std::int64_t>(kx.size() / 2);
    out.first_y = g.first_y - static_cast<std::int64_t>(ky.size() / 2);
    out.nx = out_nx;
    out.ny = out_ny;
    out.bin_width_x = g.bin_width_x;
    out.bin_width_y = g.bin_width_y;
    out.mass.assign(out_nx * out_ny, 0.0L);
    for (std::size_t iy = 0; iy < g.ny; ++iy) {
        for (std::size_t ix = 0; ix < out_nx; ++ix) {
            const long double value = along_x[iy * out_nx + ix];
            if (value == 0.0L) {
                continue;
            }
            const long double scaled = value / norm_y;
            for (std::size_t j = 0; j < ky.size(); ++j) {
                out.mass[(iy + j) * out_nx + ix] += scaled * static_cast<long double>(ky[j]);
            }
        }
    }
    return out;
}

Parameters parameters_from(const Moments& m, const Grid& like) {
    Parameters p;
    p.mean_x = m.mean_x;
    p.mean_y = m.mean_y;
    p.sigma_x = m.sigma_x;
    p.sigma_y = m.sigma_y;
    p.rho = std::clamp(m.rho, -kMaxRho, kMaxRho);
    p.bin_width_x = like.bin_width_x;
    p.bin_width_y = like.bin_width_y;
    p.grain_size = like.grain_size;
    return p;
}

}  // namespace

FixedKernel::FixedKernel(std::vector<std::int64_t> kernel) : kernel_(std::move(kernel)) {
    validate_kernel(kernel_);
}

const std::vector<AxisRuleOption>& available_axis_rules() {
    static const FixedKernel rules[] = {
        FixedKernel({1}),
        FixedKernel({1, 1, 1}),
        FixedKernel({1, 2, 1}),
        FixedKernel({1, 4, 6, 4, 1}),
        FixedKernel({1, 0, 0, 0, 1}),
        FixedKernel({1, 1000, 1}),
        FixedKernel({1, 100000, 1}),
        FixedKernel({1, 1, 0}),
        FixedKernel({0, 1, 1}),
    };
    static const std::vector<AxisRuleOption> options = {
        {L"Identity [1]", &rules[0]},
        {L"[1 1 1]", &rules[1]},
        {L"[1 2 1]", &rules[2]},
        {L"[1 4 6 4 1]", &rules[3]},
        {L"[1 0 0 0 1]", &rules[4]},
        {L"[1 1000 1] (small step)", &rules[5]},
        {L"[1 100000 1] (tiny step)", &rules[6]},
        {L"[1 1 0] (drift left)", &rules[7]},
        {L"[0 1 1] (drift right)", &rules[8]},
    };
    return options;
}

Grid discretise(const Parameters& p) {
    validate(p);
    const std::int64_t lo_x = floor_index((p.mean_x - kSupportSigmas * p.sigma_x) / p.bin_width_x);
    const std::int64_t hi_x = floor_index((p.mean_x + kSupportSigmas * p.sigma_x) / p.bin_width_x);
    const std::int64_t lo_y = floor_index((p.mean_y - kSupportSigmas * p.sigma_y) / p.bin_width_y);
    const std::int64_t hi_y = floor_index((p.mean_y + kSupportSigmas * p.sigma_y) / p.bin_width_y);
    const std::size_t nx = static_cast<std::size_t>(hi_x - lo_x + 1);
    const std::size_t ny = static_cast<std::size_t>(hi_y - lo_y + 1);
    if (nx > kMaxCells / ny) {
        throw std::length_error("The grid would exceed 4,000,000 cells; increase the bin widths.");
    }

    const bool independent = std::abs(p.rho) < 1e-9;
    std::vector<double> px, py;
    if (independent) {
        px.resize(nx);
        py.resize(ny);
        for (std::size_t ix = 0; ix < nx; ++ix) {
            const double lower = static_cast<double>(lo_x + static_cast<std::int64_t>(ix)) * p.bin_width_x;
            px[ix] = bell::bin_probability(lower, lower + p.bin_width_x, p.mean_x, p.sigma_x);
        }
        for (std::size_t iy = 0; iy < ny; ++iy) {
            const double lower = static_cast<double>(lo_y + static_cast<std::int64_t>(iy)) * p.bin_width_y;
            py[iy] = bell::bin_probability(lower, lower + p.bin_width_y, p.mean_y, p.sigma_y);
        }
    }

    std::vector<std::uint64_t> cells(nx * ny, 0);
    std::size_t min_x = nx, max_x = 0, min_y = ny, max_y = 0;
    for (std::size_t iy = 0; iy < ny; ++iy) {
        const double y0 = static_cast<double>(lo_y + static_cast<std::int64_t>(iy)) * p.bin_width_y;
        for (std::size_t ix = 0; ix < nx; ++ix) {
            const double x0 = static_cast<double>(lo_x + static_cast<std::int64_t>(ix)) * p.bin_width_x;
            const double probability =
                independent ? px[ix] * py[iy]
                            : rectangle_probability(x0, x0 + p.bin_width_x, y0, y0 + p.bin_width_y, p);
            const double grains = std::round(probability / p.grain_size);
            if (grains >= 1.0) {
                cells[iy * nx + ix] = static_cast<std::uint64_t>(grains);
                min_x = std::min(min_x, ix);
                max_x = std::max(max_x, ix);
                min_y = std::min(min_y, iy);
                max_y = std::max(max_y, iy);
            }
        }
    }
    if (min_x > max_x) {
        throw std::runtime_error("The grain size is too coarse: the Gaussian produced no grains.");
    }

    // Keep one empty cell around the support, as in the 1D histograms.
    Grid grid;
    grid.bin_width_x = p.bin_width_x;
    grid.bin_width_y = p.bin_width_y;
    grid.grain_size = p.grain_size;
    grid.first_x = lo_x + static_cast<std::int64_t>(min_x) - 1;
    grid.first_y = lo_y + static_cast<std::int64_t>(min_y) - 1;
    grid.nx = max_x - min_x + 3;
    grid.ny = max_y - min_y + 3;
    grid.cells.assign(grid.nx * grid.ny, 0);
    for (std::size_t iy = min_y; iy <= max_y; ++iy) {
        for (std::size_t ix = min_x; ix <= max_x; ++ix) {
            grid.cells[(iy - min_y + 1) * grid.nx + (ix - min_x + 1)] = cells[iy * nx + ix];
        }
    }
    return grid;
}

Moments measure(const Grid& grid) {
    return moments_of(to_field(grid));
}

Iteration advance(const Grid& input, const AxisRule& rule_x, const AxisRule& rule_y,
                  std::size_t iteration) {
    const Field field = convolve(input, rule_x.kernel(iteration), rule_y.kernel(iteration));
    Iteration result;
    result.number = iteration;
    result.fit = moments_of(field);
    result.grid = discretise(parameters_from(result.fit, input));
    return result;
}

History run(const Parameters& initial, const AxisRule& rule_x, const AxisRule& rule_y,
            std::size_t iterations) {
    History history;
    Iteration first;
    first.grid = discretise(initial);
    first.fit = measure(first.grid);
    history.iterations.push_back(std::move(first));
    for (std::size_t i = 1; i <= iterations; ++i) {
        history.iterations.push_back(advance(history.iterations.back().grid, rule_x, rule_y, i));
    }
    return history;
}

}  // namespace grid2d

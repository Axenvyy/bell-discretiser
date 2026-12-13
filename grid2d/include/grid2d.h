#ifndef GRID2D_H
#define GRID2D_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace grid2d {

// A bivariate Gaussian on a grid of cells anchored at multiples of the bin widths.
struct Parameters {
    double mean_x = 0.0;
    double mean_y = 0.0;
    double sigma_x = 1.0;
    double sigma_y = 1.0;
    double rho = 0.0;
    double bin_width_x = 0.1;
    double bin_width_y = 0.1;
    double grain_size = 1e-14;
};

// Row-major cell counts: cells[iy * nx + ix]. Cell (ix, iy) covers
// [(first_x + ix) * bin_width_x, +bin_width_x) by [(first_y + iy) * bin_width_y, +bin_width_y).
struct Grid {
    std::int64_t first_x = 0;
    std::int64_t first_y = 0;
    std::size_t nx = 0;
    std::size_t ny = 0;
    double bin_width_x = 0.1;
    double bin_width_y = 0.1;
    double grain_size = 1e-14;
    std::vector<std::uint64_t> cells;

    std::uint64_t at(std::size_t ix, std::size_t iy) const { return cells[iy * nx + ix]; }
    double center_x(std::size_t ix) const {
        return (static_cast<double>(first_x) + static_cast<double>(ix) + 0.5) * bin_width_x;
    }
    double center_y(std::size_t iy) const {
        return (static_cast<double>(first_y) + static_cast<double>(iy) + 0.5) * bin_width_y;
    }
};

// Gaussian parameters recovered from cell masses by moment matching, with the
// bin-width variance (Sheppard) correction applied to each axis.
struct Moments {
    double mean_x = 0.0;
    double mean_y = 0.0;
    double sigma_x = 0.0;
    double sigma_y = 0.0;
    double rho = 0.0;
    double total_mass = 0.0;
};

// A rule for one axis: the odd-length, non-negative integer kernel applied along it.
// The kernel may depend on the iteration (1-based), so rules can be dynamic.
class AxisRule {
public:
    virtual ~AxisRule() = default;
    virtual std::vector<std::int64_t> kernel(std::size_t iteration) const = 0;
};

class FixedKernel final : public AxisRule {
public:
    explicit FixedKernel(std::vector<std::int64_t> kernel);
    std::vector<std::int64_t> kernel(std::size_t) const override { return kernel_; }

private:
    std::vector<std::int64_t> kernel_;
};

struct AxisRuleOption {
    const wchar_t* name;
    const AxisRule* rule;
};

// Identity plus the convolution presets, in GUI/viewer order.
const std::vector<AxisRuleOption>& available_axis_rules();

struct Iteration {
    std::size_t number = 0;
    Grid grid;
    Moments fit;
};

struct History {
    std::vector<Iteration> iterations;
};

Grid discretise(const Parameters& parameters);
Moments measure(const Grid& grid);

// Convolves along x with rule_x and along y with rule_y (each divided by its sum), measures
// the Gaussian parameters of the result, and rebuilds the grid from them at the same
// bin widths and grain size.
Iteration advance(const Grid& input, const AxisRule& rule_x, const AxisRule& rule_y,
                  std::size_t iteration);
History run(const Parameters& initial, const AxisRule& rule_x, const AxisRule& rule_y,
            std::size_t iterations);

}  // namespace grid2d

#endif

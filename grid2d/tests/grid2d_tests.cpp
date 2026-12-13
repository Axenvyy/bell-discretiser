#include "grid2d.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

bool near(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance;
}

void test_discretise() {
    grid2d::Parameters p;
    p.mean_x = 0.3;
    p.mean_y = -0.7;
    p.sigma_x = 1.2;
    p.sigma_y = 0.8;
    p.rho = 0.6;
    const grid2d::Grid grid = grid2d::discretise(p);
    require(grid.cells.size() == grid.nx * grid.ny, "Grid storage must match its size.");
    for (std::size_t ix = 0; ix < grid.nx; ++ix) {
        require(grid.at(ix, 0) == 0 && grid.at(ix, grid.ny - 1) == 0,
                "The grid needs empty rows on both ends.");
    }
    for (std::size_t iy = 0; iy < grid.ny; ++iy) {
        require(grid.at(0, iy) == 0 && grid.at(grid.nx - 1, iy) == 0,
                "The grid needs empty columns on both ends.");
    }
    const grid2d::Moments m = grid2d::measure(grid);
    require(near(m.total_mass * grid.grain_size, 1.0, 1e-6), "The grid should hold unit mass.");
    require(near(m.mean_x, p.mean_x, 1e-6) && near(m.mean_y, p.mean_y, 1e-6) &&
                near(m.sigma_x, p.sigma_x, 1e-6) && near(m.sigma_y, p.sigma_y, 1e-6) &&
                near(m.rho, p.rho, 1e-6),
            "Moments of the grid should recover the Gaussian parameters.");
}

void test_identity_and_validation() {
    const auto& rules = grid2d::available_axis_rules();
    grid2d::Parameters p;
    const grid2d::History history = grid2d::run(p, *rules[0].rule, *rules[0].rule, 3);
    require(history.iterations.size() == 4, "Identity run should keep every iteration.");
    require(near(history.iterations[3].fit.sigma_x, history.iterations[0].fit.sigma_x, 1e-9) &&
                near(history.iterations[3].fit.rho, 0.0, 1e-9),
            "Identity should not change the fit.");
    bool rejected = true;
    for (const std::vector<std::int64_t>& bad :
         {std::vector<std::int64_t>{}, {1, 1}, {1, -1, 1}, {0, 0, 0}}) {
        try {
            const grid2d::FixedKernel invalid(bad);
            rejected = false;
        } catch (const std::invalid_argument&) {
        }
    }
    require(rejected, "Invalid kernels must be rejected.");
    p.sigma_x = -1.0;
    bool bad_parameters = false;
    try {
        (void)grid2d::discretise(p);
    } catch (const std::invalid_argument&) {
        bad_parameters = true;
    }
    require(bad_parameters, "A non-positive sigma must be rejected.");
}

void test_independent_axes() {
    const grid2d::FixedKernel smooth({1, 2, 1});
    const grid2d::FixedKernel identity({1});
    grid2d::Parameters p;
    p.rho = 0.5;
    const grid2d::History history = grid2d::run(p, smooth, identity, 10);
    const double step = 0.5 * p.bin_width_x * p.bin_width_x;  // variance of [1 2 1] in bins^2
    for (std::size_t i = 1; i < history.iterations.size(); ++i) {
        const grid2d::Moments& before = history.iterations[i - 1].fit;
        const grid2d::Moments& after = history.iterations[i].fit;
        const double growth = after.sigma_x * after.sigma_x - before.sigma_x * before.sigma_x;
        require(near(growth, step, 1e-6), "x variance must grow by the x kernel variance.");
        require(near(after.sigma_y, before.sigma_y, 1e-6),
                "The y axis must be untouched by the x rule.");
        const double cov_before = before.rho * before.sigma_x * before.sigma_y;
        const double cov_after = after.rho * after.sigma_x * after.sigma_y;
        require(near(cov_before, cov_after, 1e-6), "Covariance is preserved by separable smoothing.");
    }
    require(history.iterations.back().fit.rho < history.iterations[0].fit.rho,
            "Widening one axis must reduce the correlation.");
}

void test_different_rules_per_axis() {
    const grid2d::FixedKernel x_rule({1, 4, 6, 4, 1});
    const grid2d::FixedKernel y_rule({1, 100000, 1});
    const grid2d::History history = grid2d::run({}, x_rule, y_rule, 4);
    const double wx = 0.1, wy = 0.1;
    const auto& a = history.iterations[3].fit;
    const auto& b = history.iterations[4].fit;
    require(near(b.sigma_x * b.sigma_x - a.sigma_x * a.sigma_x, 1.0 * wx * wx, 1e-6),
            "The binomial kernel has variance 1 bin^2.");
    const double dy = b.sigma_y - a.sigma_y;
    require(dy > 0.0 && dy < 1e-6, "The tiny-step kernel should give a tiny, resolved change.");
}

void test_drift() {
    const grid2d::FixedKernel left({1, 0, 0});
    const grid2d::FixedKernel identity({1});
    const grid2d::History history = grid2d::run({}, left, identity, 3);
    require(near(history.iterations[3].fit.mean_x - history.iterations[0].fit.mean_x, -0.3, 1e-6),
            "An asymmetric kernel should shift the mean by one bin per iteration.");
}

}  // namespace

int main() {
    try {
        test_discretise();
        test_identity_and_validation();
        test_independent_axes();
        test_different_rules_per_axis();
        test_drift();
        std::cout << "Grid2D tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Grid2D test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

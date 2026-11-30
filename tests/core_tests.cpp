#include "bell_discretiser.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void test_probability_and_density() {
    require(std::abs(bell::bin_probability(-10.0, 10.0, 0.0, 1.0) - 1.0) < 1e-12,
            "Gaussian probabilities should integrate to one.");
    const double tail_probability = bell::bin_probability(8.0, 9.0, 0.0, 1.0);
    require(tail_probability > 1e-16 && tail_probability < 1e-15,
            "Same-tail bin integration should preserve small positive probabilities.");
    require(std::abs(bell::normal_density(0.0, 0.0, 1.0) -
                     0.3989422804014327) < 1e-12,
            "Standard normal density at zero should be correct.");
}

void test_histogram_support_and_alignment() {
    bell::Parameters parameters;
    parameters.mean = 0.23;
    parameters.sigma = 0.8;
    parameters.bin_width = 0.2;
    parameters.grain_size = 0.02;
    const bell::Histogram histogram = bell::discretise(parameters);
    require(!histogram.bins.empty(), "A visible histogram should be generated.");
    require(histogram.bins.front().lower ==
                static_cast<double>(histogram.bins.front().index) * parameters.bin_width,
            "Bin edges should align to integer multiples of the width.");
    require(histogram.bins.back().index - histogram.bins.front().index + 1 ==
                static_cast<std::int64_t>(histogram.bins.size()),
            "Generated histogram bins should be contiguous.");
    require(histogram.bins.front().grains == 0 && histogram.bins.back().grains == 0 &&
                bell::bin_grains(histogram.bins.front().lower,
                                 histogram.bins.front().upper, parameters) == 0 &&
                bell::bin_grains(histogram.bins.back().lower,
                                 histogram.bins.back().upper, parameters) == 0,
            "The histogram should include exactly one zero bin at each boundary.");
    require(histogram.bins[1].grains > 0 &&
                histogram.bins[histogram.bins.size() - 2].grains > 0,
            "Bins inside the zero boundaries should be nonzero.");
}

void test_parameter_estimation() {
    bell::Parameters parameters;
    parameters.mean = 0.73;
    parameters.sigma = 1.15;
    parameters.bin_width = 0.2;
    parameters.grain_size = 0.002;
    parameters.bin_origin = 0.13;
    for (bool ceil_first : {true, false}) {
        parameters.ceil_first = ceil_first;
        const bell::Histogram histogram = bell::discretise(parameters);
        const bell::FitResult fit = bell::estimate_parameters(histogram);
        require(std::abs(fit.mean - parameters.mean) < 0.08,
                "Parameter estimation should recover the mean in both rounding modes.");
        require(std::abs(fit.sigma - parameters.sigma) < 0.12,
                "Parameter estimation should recover sigma in both rounding modes.");

        double expected_objective = 0.0;
        for (std::size_t i = 1; i + 1 < histogram.bins.size(); ++i) {
            const bell::Bin& bin = histogram.bins[i];
            const bool round_up = ((i - 1) % 2 == 0) == ceil_first;
            const double midpoint = round_up ? std::max(1.0, bin.grains - 0.5)
                                             : bin.grains + 0.5;
            const double probability =
                bell::bin_probability(bin.lower, bin.upper, fit.mean, fit.sigma);
            const double residual = probability / parameters.grain_size - midpoint;
            expected_objective += residual * residual;
        }
        for (double lower : {histogram.bins.front().lower, histogram.bins.back().lower}) {
            const double probability =
                bell::bin_probability(lower, lower + parameters.bin_width, fit.mean, fit.sigma);
            const double residual = probability / parameters.grain_size - 0.5;
            expected_objective += residual * residual;
        }
        require(std::abs(fit.objective - expected_objective) < 1e-8,
                "Fit objective should use the appropriate interval for each rounding mode.");

        const std::string json = bell::to_json(histogram, fit);
        require(json.find("\"schemaVersion\": 3") != std::string::npos &&
                    json.find(ceil_first ? "\"ceilFirst\": true" : "\"ceilFirst\": false") !=
                        std::string::npos &&
                    json.find("\"bins\"") != std::string::npos &&
                    json.find("\"fit\"") != std::string::npos,
                "JSON export should identify the rounding mode and schema.");
    }
}

void test_alternating_rounding() {
    bell::Parameters parameters;
    parameters.mean = 0.23;
    parameters.sigma = 0.8;
    parameters.bin_width = 0.2;
    parameters.grain_size = 0.02;
    const bell::Histogram ceil_first = bell::discretise(parameters);
    parameters.ceil_first = false;
    const bell::Histogram floor_first = bell::discretise(parameters);
    require(ceil_first.bins.size() > 2 && ceil_first.bins.size() == floor_first.bins.size(),
            "Both modes must share the same finite floor-based support.");
    require(ceil_first.bins.front().index < 0,
            "The alternating pattern should be anchored at the first bin, not index zero.");
    for (std::size_t i = 1; i + 1 < ceil_first.bins.size(); ++i) {
        const bell::Bin& a = ceil_first.bins[i];
        const bell::Bin& b = floor_first.bins[i];
        const double ratio = a.probability / parameters.grain_size;
        const auto lower = static_cast<std::uint64_t>(std::floor(ratio));
        const auto upper = static_cast<std::uint64_t>(std::ceil(ratio));
        require(a.index == b.index && a.grains == (i % 2 == 1 ? upper : lower) &&
                    b.grains == (i % 2 == 1 ? lower : upper),
                "Modes must alternate ceil and floor from the first supported bin.");
    }
    require(bell::discretise(parameters).bins[1].grains == floor_first.bins[1].grains,
            "Recalculating must not automatically flip the selected mode.");

    parameters.mean = 0.5;
    parameters.sigma = 0.1;
    parameters.bin_width = 1.0;
    parameters.grain_size = bell::bin_probability(0.0, 1.0, parameters.mean, parameters.sigma);
    parameters.ceil_first = true;
    const bell::Histogram exact = bell::discretise(parameters);
    require(exact.bins.size() == 3 && exact.bins[1].grains == 1,
            "Ceil must leave an exact integer grain count unchanged.");

    parameters.grain_size = 2.0;
    require(bell::discretise(parameters).bins.empty(),
            "Even ceil-first mode must return empty when floor-based support is empty.");
}

void test_invalid_inputs() {
    bell::Parameters parameters;
    parameters.sigma = 0.0;
    bool rejected = false;
    try {
        (void)bell::discretise(parameters);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Non-positive sigma should be rejected.");

    bell::Histogram histogram = bell::discretise({});
    histogram.bins.front().grains = 1;
    rejected = false;
    try {
        (void)bell::estimate_parameters(histogram);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Parameter estimation must reject a missing zero boundary.");
}

}  // namespace

int main() {
    try {
        test_probability_and_density();
        test_histogram_support_and_alignment();
        test_alternating_rounding();
        test_parameter_estimation();
        test_invalid_inputs();
        std::cout << "All core tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

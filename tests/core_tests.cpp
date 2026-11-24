#include "bell_discretiser.h"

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
    require(bell::bin_grains(histogram.bins.front().lower - parameters.bin_width,
                             histogram.bins.front().lower, parameters) == 0,
            "The bin just before visible support should have zero grains.");
    require(bell::bin_grains(histogram.bins.back().upper,
                             histogram.bins.back().upper + parameters.bin_width,
                             parameters) == 0,
            "The bin just after visible support should have zero grains.");
}

void test_parameter_estimation() {
    bell::Parameters parameters;
    parameters.mean = 0.73;
    parameters.sigma = 1.15;
    parameters.bin_width = 0.2;
    parameters.grain_size = 0.002;
    parameters.bin_origin = 0.13;
    const bell::Histogram histogram = bell::discretise(parameters);
    const bell::FitResult fit = bell::estimate_parameters(histogram);
    require(std::abs(fit.mean - parameters.mean) < 0.08,
            "Parameter estimation should recover the Gaussian mean with an offset grid.");
    require(std::abs(fit.sigma - parameters.sigma) < 0.12,
            "Parameter estimation should recover the Gaussian standard deviation.");

    const std::string json = bell::to_json(histogram, fit);
    require(json.find("\"schemaVersion\": 1") != std::string::npos &&
                json.find("\"bins\"") != std::string::npos &&
                json.find("\"fit\"") != std::string::npos,
            "JSON export should contain the documented interchange fields.");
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
}

}  // namespace

int main() {
    try {
        test_probability_and_density();
        test_histogram_support_and_alignment();
        test_parameter_estimation();
        test_invalid_inputs();
        std::cout << "All core tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

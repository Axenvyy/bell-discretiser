#ifndef BELL_DISCRETISER_H
#define BELL_DISCRETISER_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bell {

struct Parameters {
    double mean = 0.0;
    double sigma = 1.0;
    double bin_width = 0.25;
    double grain_size = 0.01;
    double bin_origin = 0.0;
    bool ceil_first = true;
};

struct Bin {
    std::int64_t index = 0;
    double lower = 0.0;
    double upper = 0.0;
    std::uint64_t grains = 0;
    double probability = 0.0;
};

struct Histogram {
    Parameters parameters;
    std::vector<Bin> bins;
};

struct FitResult {
    double mean = 0.0;
    double sigma = 0.0;
    double objective = 0.0;
    std::size_t bins_used = 0;
};

double normal_density(double x, double mean, double sigma);
double bin_probability(double lower, double upper, double mean, double sigma);
// Floor-based count used to determine the finite histogram support.
std::uint64_t bin_grains(double lower, double upper, const Parameters& parameters);
Histogram discretise(const Parameters& parameters);
FitResult estimate_parameters(const Histogram& histogram);
std::string to_json(const Histogram& histogram,
                    const std::optional<FitResult>& fit = std::nullopt);

}  // namespace bell

#endif

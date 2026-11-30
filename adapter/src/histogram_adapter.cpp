#include "histogram_adapter.h"

#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace adapter {
namespace {

engine::Histogram to_engine(const bell::Histogram& histogram) {
    engine::Histogram result;
    if (histogram.bins.size() < 3) {
        throw std::invalid_argument("The histogram needs nonzero bins between two zero boundary bins.");
    }
    result.first_index = histogram.bins.front().index;
    result.bin_origin = histogram.parameters.bin_origin;
    result.bin_width = histogram.parameters.bin_width;
    result.grain_size = histogram.parameters.grain_size;
    result.ceil_first = histogram.parameters.ceil_first;
    result.grains.reserve(histogram.bins.size());
    for (const bell::Bin& bin : histogram.bins) {
        result.grains.push_back(bin.grains);
    }
    return result;
}

bool same_histogram(const engine::Histogram& a, const engine::Histogram& b) {
    return a.first_index == b.first_index && a.bin_origin == b.bin_origin &&
           a.bin_width == b.bin_width && a.grain_size == b.grain_size &&
           a.ceil_first == b.ceil_first && a.grains == b.grains;
}

bell::Histogram to_bell(const engine::Histogram& input, const bell::Parameters& previous) {
    if (input.grains.size() < 3 || input.grains.front() != 0 || input.grains.back() != 0 ||
        input.grains[1] == 0 || input.grains[input.grains.size() - 2] == 0) {
        throw std::invalid_argument("Engine output needs two zero boundary bins and a nonzero interior.");
    }
    if (!std::isfinite(input.bin_origin) || !std::isfinite(input.bin_width) ||
        !std::isfinite(input.grain_size) || input.bin_width <= 0.0 || input.grain_size <= 0.0) {
        throw std::invalid_argument("Engine grid origin, bin width and grain size must be finite and valid.");
    }
    const std::uint64_t offset = static_cast<std::uint64_t>(input.grains.size() - 1);
    if (offset > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
        input.first_index > std::numeric_limits<std::int64_t>::max() -
                                static_cast<std::int64_t>(offset)) {
        throw std::overflow_error("Engine output bin indices exceed the supported range.");
    }
    bell::Histogram result;
    result.parameters = previous;
    result.parameters.bin_origin = input.bin_origin;
    result.parameters.bin_width = input.bin_width;
    result.parameters.grain_size = input.grain_size;
    result.parameters.ceil_first = input.ceil_first;
    result.bins.reserve(input.grains.size());
    for (std::size_t i = 0; i < input.grains.size(); ++i) {
        const auto index = input.first_index + static_cast<std::int64_t>(i);
        const double lower = input.bin_origin + static_cast<double>(index) * input.bin_width;
        const double upper = lower + input.bin_width;
        if (!std::isfinite(lower) || !std::isfinite(upper) || upper <= lower) {
            throw std::invalid_argument("Engine output bin edges are not representable.");
        }
        result.bins.push_back({index, lower, upper, input.grains[i], 0.0});
    }
    return result;
}

}  // namespace

History run(const bell::Histogram& initial, const engine::Transformation& transformation,
            std::size_t iterations) {
    engine::Histogram current = to_engine(initial);
    if (!std::isfinite(initial.parameters.mean) || !std::isfinite(initial.parameters.sigma) ||
        initial.parameters.sigma <= 0.0) {
        throw std::invalid_argument("Initial Gaussian mean and sigma must be finite, with positive sigma.");
    }
    bell::Histogram canonical = to_bell(current, initial.parameters);
    for (std::size_t i = 0; i < initial.bins.size(); ++i) {
        if (initial.bins[i].index != canonical.bins[i].index) {
            throw std::invalid_argument("Initial histogram bin indices must be consecutive.");
        }
        canonical.bins[i].probability =
            bell::bin_probability(canonical.bins[i].lower, canonical.bins[i].upper,
                                  initial.parameters.mean, initial.parameters.sigma);
    }

    History history;
    history.iterations.push_back({0, std::move(canonical), std::nullopt});
    bell::Parameters previous = initial.parameters;
    for (std::size_t iteration = 0; iteration < iterations; ++iteration) {
        engine::Histogram transformed = transformation.apply(current, iteration + 1);
        bell::Histogram histogram = to_bell(transformed, previous);
        const bell::FitResult fit = bell::estimate_parameters(histogram);
        if (!same_histogram(current, transformed)) {
            histogram.parameters.mean = fit.mean;
            histogram.parameters.sigma = fit.sigma;
        }
        for (bell::Bin& bin : histogram.bins) {
            bin.probability = bell::bin_probability(bin.lower, bin.upper,
                                                    histogram.parameters.mean,
                                                    histogram.parameters.sigma);
        }
        previous = histogram.parameters;
        history.iterations.push_back({iteration + 1, std::move(histogram), fit});
        current = std::move(transformed);
    }
    return history;
}

std::string to_json(const History& history) {
    std::ostringstream output;
    output << "{\n  \"schemaVersion\": 1,\n"
           << "  \"model\": \"histogram-iteration-history\",\n"
           << "  \"iterations\": [";
    for (std::size_t i = 0; i < history.iterations.size(); ++i) {
        const Iteration& iteration = history.iterations[i];
        output << (i == 0 ? "\n" : ",\n") << "    {\"iteration\": " << iteration.number
               << ", \"histogram\": " << bell::to_json(iteration.histogram, iteration.fit)
               << "    }";
    }
    if (!history.iterations.empty()) {
        output << '\n';
    }
    output << "  ]\n}\n";
    return output.str();
}

}  // namespace adapter

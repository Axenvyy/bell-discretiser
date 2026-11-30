#include "bell_discretiser.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace bell {
namespace {

constexpr std::size_t kMaximumSupportBins = 100000;

void validate_parameters(const Parameters& parameters) {
    if (!std::isfinite(parameters.mean) || !std::isfinite(parameters.sigma) ||
        !std::isfinite(parameters.bin_width) || !std::isfinite(parameters.grain_size) ||
        !std::isfinite(parameters.bin_origin) || parameters.sigma <= 0.0 ||
        parameters.bin_width <= 0.0 || parameters.grain_size <= 0.0) {
        throw std::invalid_argument("Gaussian parameters, bin width, and grain size must be finite; "
                                    "sigma, bin width, and grain size must be positive.");
    }
}

double cdf(double x, double mean, double sigma) {
    return 0.5 * std::erfc(-(x - mean) / (sigma * std::sqrt(2.0)));
}

std::uint64_t grain_count(double probability, double grain_size, bool round_up) {
    const double ratio = probability / grain_size;
    const double count = round_up ? std::ceil(ratio) : std::floor(ratio);
    if (!std::isfinite(count) || count >= std::ldexp(1.0, 64)) {
        throw std::overflow_error("The grain count for a bin exceeds the supported range.");
    }
    return count > 0.0 ? static_cast<std::uint64_t>(count) : 0;
}

Bin make_bin(std::int64_t index, const Parameters& parameters) {
    const double lower = parameters.bin_origin +
                         static_cast<double>(index) * parameters.bin_width;
    const double upper = lower + parameters.bin_width;
    const double probability =
        bin_probability(lower, upper, parameters.mean, parameters.sigma);
    return {index, lower, upper, grain_count(probability, parameters.grain_size, false),
            probability};
}

struct Sample {
    std::int64_t index;
    std::uint64_t grains;
    bool round_up;
};

double objective(double mean, double log_sigma, double width, double grain, double origin,
                 const std::vector<Sample>& samples) {
    const double sigma = std::exp(log_sigma);
    if (!std::isfinite(mean) || !std::isfinite(sigma) || sigma <= 0.0) {
        return std::numeric_limits<double>::infinity();
    }

    double sum = 0.0;
    for (const Sample& sample : samples) {
        const double lower = origin + static_cast<double>(sample.index) * width;
        const double probability = bin_probability(lower, lower + width, mean, sigma);
        const double midpoint_grains = sample.round_up
            ? (sample.grains == 0 ? 0.0
                                  : std::max(1.0, static_cast<double>(sample.grains) - 0.5))
            : static_cast<double>(sample.grains) + 0.5;
        const double midpoint_mass = midpoint_grains * grain;
        const double residual = (probability - midpoint_mass) / grain;
        sum += residual * residual;
    }
    return sum;
}

struct Point {
    double mean;
    double log_sigma;
    double score;
};

}  // namespace

double normal_density(double x, double mean, double sigma) {
    if (!std::isfinite(x) || !std::isfinite(mean) || !std::isfinite(sigma) ||
        sigma <= 0.0) {
        throw std::invalid_argument("Density arguments must be finite and sigma must be positive.");
    }
    const double z = (x - mean) / sigma;
    return std::exp(-0.5 * z * z) / (sigma * std::sqrt(2.0 * std::acos(-1.0)));
}

double bin_probability(double lower, double upper, double mean, double sigma) {
    if (!std::isfinite(lower) || !std::isfinite(upper) || !std::isfinite(mean) ||
        !std::isfinite(sigma) || upper <= lower || sigma <= 0.0) {
        throw std::invalid_argument("Bin bounds and Gaussian parameters must be finite and valid.");
    }
    const double scale = sigma * std::sqrt(2.0);
    const double lower_z = (lower - mean) / scale;
    const double upper_z = (upper - mean) / scale;
    if (lower_z >= 0.0) {
        return std::max(0.0, 0.5 * (std::erfc(lower_z) - std::erfc(upper_z)));
    }
    if (upper_z <= 0.0) {
        return std::max(0.0, 0.5 * (std::erfc(-upper_z) - std::erfc(-lower_z)));
    }
    return std::max(0.0, cdf(upper, mean, sigma) - cdf(lower, mean, sigma));
}

std::uint64_t bin_grains(double lower, double upper, const Parameters& parameters) {
    validate_parameters(parameters);
    const double probability = bin_probability(lower, upper, parameters.mean, parameters.sigma);
    return grain_count(probability, parameters.grain_size, false);
}

Histogram discretise(const Parameters& parameters) {
    validate_parameters(parameters);

    const double peak_position =
        (parameters.mean - parameters.bin_origin) / parameters.bin_width;
    if (peak_position < -std::ldexp(1.0, 63) || peak_position >= std::ldexp(1.0, 63)) {
        throw std::overflow_error("The mean is too far from the bin origin.");
    }
    const auto peak_index = static_cast<std::int64_t>(std::floor(peak_position));
    const Bin peak = make_bin(peak_index, parameters);
    if (peak.grains == 0) {
        return {parameters, {}};
    }

    std::vector<Bin> left;
    std::int64_t index = peak_index;
    while (true) {
        if (index == std::numeric_limits<std::int64_t>::min()) {
            break;
        }
        const Bin candidate = make_bin(index - 1, parameters);
        if (candidate.grains == 0) {
            break;
        }
        if (left.size() + 1 >= kMaximumSupportBins) {
            throw std::length_error("The histogram support exceeds 100,000 bins.");
        }
        left.push_back(candidate);
        --index;
    }

    std::vector<Bin> bins;
    bins.reserve(left.size() + 1);
    for (auto it = left.rbegin(); it != left.rend(); ++it) {
        bins.push_back(*it);
    }
    bins.push_back(peak);

    index = peak_index;
    for (std::size_t count = 0; count < kMaximumSupportBins; ++count) {
        if (index == std::numeric_limits<std::int64_t>::max()) {
            break;
        }
        const Bin candidate = make_bin(index + 1, parameters);
        if (candidate.grains == 0) {
            if (bins.front().index == std::numeric_limits<std::int64_t>::min()) {
                throw std::overflow_error("The histogram has no representable left boundary bin.");
            }
            for (std::size_t i = 0; i < bins.size(); ++i) {
                const bool round_up = (i % 2 == 0) == parameters.ceil_first;
                if (round_up) {
                    bins[i].grains = grain_count(bins[i].probability, parameters.grain_size, true);
                }
            }
            bins.insert(bins.begin(), make_bin(bins.front().index - 1, parameters));
            bins.push_back(candidate);
            return {parameters, std::move(bins)};
        }
        if (bins.size() == kMaximumSupportBins) {
            throw std::length_error("The histogram support exceeds 100,000 bins.");
        }
        bins.push_back(candidate);
        ++index;
    }
    throw std::length_error("The histogram support exceeds 100,000 bins.");
}

FitResult estimate_parameters(const Histogram& histogram) {
    const Parameters& parameters = histogram.parameters;
    validate_parameters(parameters);
    if (histogram.bins.size() < 3 || histogram.bins.front().grains != 0 ||
        histogram.bins.back().grains != 0 || histogram.bins[1].grains == 0 ||
        histogram.bins[histogram.bins.size() - 2].grains == 0) {
        throw std::invalid_argument("A histogram must have nonzero bins between two zero boundary bins.");
    }

    std::vector<Sample> samples;
    samples.reserve(histogram.bins.size() + 2);
    double weight_sum = 0.0;
    double weighted_center_sum = 0.0;
    std::int64_t previous_index = histogram.bins.front().index;
    for (std::size_t i = 0; i < histogram.bins.size(); ++i) {
        const Bin& bin = histogram.bins[i];
        const bool boundary = i == 0 || i + 1 == histogram.bins.size();
        if (i != 0 &&
             (previous_index == std::numeric_limits<std::int64_t>::max() ||
              bin.index != previous_index + 1)) {
            throw std::invalid_argument("Histogram bin indices must be consecutive.");
        }
        const bool round_up = !boundary && ((i - 1) % 2 == 0) == parameters.ceil_first;
        samples.push_back({bin.index, bin.grains, round_up});
        if (!boundary) {
            const double weight = static_cast<double>(bin.grains);
            const double center = parameters.bin_origin +
                                  (static_cast<double>(bin.index) + 0.5) * parameters.bin_width;
            weight_sum += weight;
            weighted_center_sum += weight * center;
        }
        previous_index = bin.index;
    }

    const double initial_mean = weighted_center_sum / weight_sum;
    double variance = 0.0;
    for (const Bin& bin : histogram.bins) {
        const double center = parameters.bin_origin +
                              (static_cast<double>(bin.index) + 0.5) * parameters.bin_width;
        const double difference = center - initial_mean;
        variance += static_cast<double>(bin.grains) *
                    (difference * difference +
                     parameters.bin_width * parameters.bin_width / 12.0);
    }
    const double initial_sigma =
        std::max(parameters.bin_width * 0.2, std::sqrt(variance / weight_sum));

    const double mean_step = std::max(parameters.bin_width * 0.25, initial_sigma * 0.1);
    const double log_sigma = std::log(initial_sigma);
    std::vector<Point> simplex = {
        {initial_mean, log_sigma, 0.0},
        {initial_mean + mean_step, log_sigma, 0.0},
        {initial_mean, log_sigma + 0.12, 0.0},
    };
    const auto evaluate = [&](Point& point) {
        point.score = objective(point.mean, point.log_sigma, parameters.bin_width,
                                parameters.grain_size, parameters.bin_origin, samples);
    };
    for (Point& point : simplex) {
        evaluate(point);
    }

    for (std::size_t iteration = 0; iteration < 3000; ++iteration) {
        std::sort(simplex.begin(), simplex.end(),
                  [](const Point& a, const Point& b) { return a.score < b.score; });
        const Point& best = simplex[0];
        const Point& worst = simplex[2];
        const double mean_span = std::abs(simplex[1].mean - best.mean) +
                                 std::abs(worst.mean - best.mean);
        const double sigma_span = std::abs(simplex[1].log_sigma - best.log_sigma) +
                                  std::abs(worst.log_sigma - best.log_sigma);
        if (mean_span < 1e-9 * (1.0 + std::abs(best.mean)) && sigma_span < 1e-9) {
            break;
        }

        const double center_mean = (simplex[0].mean + simplex[1].mean) * 0.5;
        const double center_log_sigma =
            (simplex[0].log_sigma + simplex[1].log_sigma) * 0.5;
        Point reflected{2.0 * center_mean - worst.mean,
                        2.0 * center_log_sigma - worst.log_sigma, 0.0};
        evaluate(reflected);
        if (reflected.score < simplex[0].score) {
            Point expanded{center_mean + 2.0 * (reflected.mean - center_mean),
                           center_log_sigma +
                               2.0 * (reflected.log_sigma - center_log_sigma),
                           0.0};
            evaluate(expanded);
            simplex[2] = expanded.score < reflected.score ? expanded : reflected;
        } else if (reflected.score < simplex[1].score) {
            simplex[2] = reflected;
        } else {
            const bool outside = reflected.score < simplex[2].score;
            Point contracted{
                center_mean + (outside ? 0.5 : -0.5) *
                                  (outside ? reflected.mean - center_mean
                                           : center_mean - worst.mean),
                center_log_sigma + (outside ? 0.5 : -0.5) *
                                       (outside ? reflected.log_sigma - center_log_sigma
                                                : center_log_sigma - worst.log_sigma),
                0.0};
            evaluate(contracted);
            if (contracted.score < (outside ? reflected.score : simplex[2].score)) {
                simplex[2] = contracted;
            } else {
                for (std::size_t i = 1; i < simplex.size(); ++i) {
                    simplex[i].mean = simplex[0].mean +
                                      0.5 * (simplex[i].mean - simplex[0].mean);
                    simplex[i].log_sigma =
                        simplex[0].log_sigma +
                        0.5 * (simplex[i].log_sigma - simplex[0].log_sigma);
                    evaluate(simplex[i]);
                }
            }
        }
    }

    const Point best = *std::min_element(
        simplex.begin(), simplex.end(),
        [](const Point& a, const Point& b) { return a.score < b.score; });
    return {best.mean, std::exp(best.log_sigma), best.score, samples.size()};
}

std::string to_json(const Histogram& histogram, const std::optional<FitResult>& fit) {
    std::ostringstream output;
    output << std::setprecision(17);
    output << "{\n  \"schemaVersion\": 3,\n"
           << "  \"model\": \"normal-gaussian-grain-histogram\",\n"
           << "  \"parameters\": {\n"
           << "    \"mean\": " << histogram.parameters.mean << ",\n"
           << "    \"sigma\": " << histogram.parameters.sigma << ",\n"
           << "    \"binWidth\": " << histogram.parameters.bin_width << ",\n"
           << "    \"grainSize\": " << histogram.parameters.grain_size << ",\n"
           << "    \"binOrigin\": " << histogram.parameters.bin_origin << ",\n"
           << "    \"ceilFirst\": " << (histogram.parameters.ceil_first ? "true" : "false") << "\n"
           << "  },\n  \"bins\": [";
    for (std::size_t i = 0; i < histogram.bins.size(); ++i) {
        const Bin& bin = histogram.bins[i];
        output << (i == 0 ? "\n" : ",\n") << "    {\"index\": " << bin.index
               << ", \"lower\": " << bin.lower << ", \"upper\": " << bin.upper
               << ", \"grains\": " << bin.grains << ", \"mass\": "
               << static_cast<double>(bin.grains) * histogram.parameters.grain_size << "}";
    }
    if (!histogram.bins.empty()) {
        output << '\n';
    }
    output << "  ]";
    if (fit.has_value()) {
        output << ",\n  \"fit\": {\n"
               << "    \"mean\": " << fit->mean << ",\n"
               << "    \"sigma\": " << fit->sigma << ",\n"
               << "    \"objective\": " << fit->objective << ",\n"
               << "    \"binsUsed\": " << fit->bins_used << "\n"
               << "  }";
    }
    output << "\n}\n";
    return output.str();
}

}  // namespace bell

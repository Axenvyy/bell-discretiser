#include "histogram_engine.h"

#include "bell_discretiser.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace engine {
namespace {

// Finest grain the rule works at. Grains stay below 2^53, so doubles hold them exactly.
constexpr double kTargetGrainSize = 1e-12;

std::uint64_t to_grains(long double value) {
    const long double rounded = std::round(value);
    if (!(rounded >= 0.0L) || rounded >= 9007199254740992.0L) {
        throw std::overflow_error("Convolved grain count is outside the supported range.");
    }
    return static_cast<std::uint64_t>(rounded);
}

}  // namespace

KernelConvolution::KernelConvolution(std::vector<std::int64_t> kernel)
    : kernel_(std::move(kernel)) {
    if (kernel_.empty() || kernel_.size() % 2 == 0) {
        throw std::invalid_argument("The kernel must have an odd, nonzero length.");
    }
    std::int64_t sum = 0;
    for (const std::int64_t weight : kernel_) {
        if (weight < 0) {
            throw std::invalid_argument("Kernel entries must not be negative.");
        }
        if (weight > (std::numeric_limits<std::int64_t>::max() - sum)) {
            throw std::overflow_error("The kernel sum is too large.");
        }
        sum += weight;
    }
    if (sum == 0) {
        throw std::invalid_argument("The kernel must have a positive sum.");
    }
    sum_ = sum;
}

Histogram KernelConvolution::apply(const Histogram& input, std::size_t) const {
    if (input.grains.size() < 3 || input.grains.front() != 0 || input.grains.back() != 0) {
        throw std::invalid_argument("Histogram needs zero boundary bins.");
    }
    if (!std::isfinite(input.grain_size) || input.grain_size <= 0.0) {
        throw std::invalid_argument("Grain size must be finite and positive.");
    }

    // Work at the existing granularity, or a finer one so that tiny parameter changes register.
    const double grain_size = std::min(input.grain_size, kTargetGrainSize);
    const long double refine = static_cast<long double>(input.grain_size) / grain_size;
    const long double kernel_sum = static_cast<long double>(sum_);
    const std::size_t half = kernel_.size() / 2;

    std::vector<long double> convolved(input.grains.size() + kernel_.size() - 1, 0.0L);
    for (std::size_t i = 0; i < input.grains.size(); ++i) {
        if (input.grains[i] == 0) {
            continue;
        }
        const long double mass = static_cast<long double>(input.grains[i]) * refine;
        for (std::size_t j = 0; j < kernel_.size(); ++j) {
            convolved[i + j] += mass * static_cast<long double>(kernel_[j]);
        }
    }

    std::vector<std::uint64_t> grains;
    grains.reserve(convolved.size() + 2);
    for (const long double value : convolved) {
        grains.push_back(to_grains(value / kernel_sum));
    }
    const auto first = std::find_if(grains.begin(), grains.end(), [](auto g) { return g != 0; });
    if (first == grains.end()) {
        throw std::runtime_error("The convolved histogram is empty.");
    }
    const auto last = std::find_if(grains.rbegin(), grains.rend(), [](auto g) { return g != 0; });
    const std::int64_t lead = static_cast<std::int64_t>(first - grains.begin());
    std::vector<std::uint64_t> trimmed(1, 0);
    trimmed.insert(trimmed.end(), first, last.base());
    trimmed.push_back(0);

    // The kernel is centred, so output position j corresponds to input bin j - half.
    const std::int64_t first_index =
        input.first_index - static_cast<std::int64_t>(half) + lead - 1;

    bell::Histogram fitted;
    fitted.parameters.bin_origin = input.bin_origin;
    fitted.parameters.bin_width = input.bin_width;
    fitted.parameters.grain_size = grain_size;
    fitted.parameters.ceil_first = input.ceil_first;
    for (std::size_t i = 0; i < trimmed.size(); ++i) {
        const std::int64_t index = first_index + static_cast<std::int64_t>(i);
        const double lower = input.bin_origin + static_cast<double>(index) * input.bin_width;
        fitted.bins.push_back({index, lower, lower + input.bin_width, trimmed[i], 0.0});
    }

    // Re-estimate the bell curve and rebuild the histogram from it at this granularity.
    const bell::FitResult fit = bell::estimate_parameters(fitted);
    fitted.parameters.mean = fit.mean;
    fitted.parameters.sigma = fit.sigma;
    const bell::Histogram rebuilt = bell::discretise(fitted.parameters);
    if (rebuilt.bins.size() < 3) {
        throw std::runtime_error("The fitted curve produced no histogram.");
    }

    Histogram result;
    result.first_index = rebuilt.bins.front().index;
    result.bin_origin = input.bin_origin;
    result.bin_width = input.bin_width;
    result.grain_size = grain_size;
    result.ceil_first = input.ceil_first;
    result.grains.reserve(rebuilt.bins.size());
    for (const bell::Bin& bin : rebuilt.bins) {
        result.grains.push_back(bin.grains);
    }
    return result;
}

void append_kernel_convolution_engines(std::vector<EngineOption>& options) {
    static const KernelConvolution presets[] = {
        KernelConvolution({1, 1, 1}),
        KernelConvolution({1, 2, 1}),
        KernelConvolution({1, 4, 6, 4, 1}),
        KernelConvolution({1, 0, 0, 0, 1}),
        KernelConvolution({1, 1000, 1}),
        KernelConvolution({1, 100000, 1}),
    };
    static const wchar_t* const names[] = {
        L"Convolve [1 1 1]",
        L"Convolve [1 2 1]",
        L"Convolve [1 4 6 4 1]",
        L"Convolve [1 0 0 0 1]",
        L"Convolve [1 1000 1] (small step)",
        L"Convolve [1 100000 1] (tiny step)",
    };
    for (std::size_t i = 0; i < std::size(presets); ++i) {
        options.push_back({names[i], &presets[i]});
    }
}

}  // namespace engine

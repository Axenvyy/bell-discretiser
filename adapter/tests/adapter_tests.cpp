#include "histogram_adapter.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

class ExpandingEngine final : public engine::Transformation {
public:
    engine::Histogram apply(const engine::Histogram& input, std::size_t iteration) const override {
        engine::Histogram result = input;
        result.grains.insert(result.grains.begin() + 1, 1);
        result.grains.insert(result.grains.end() - 1, 1);
        --result.first_index;
        result.bin_width *= 1.0 + 0.01 * iteration;
        result.grain_size *= 0.95;
        result.bin_origin += 0.05;
        result.ceil_first = !result.ceil_first;
        return result;
    }
};

class InvalidEngine final : public engine::Transformation {
public:
    engine::Histogram apply(const engine::Histogram& input, std::size_t) const override {
        engine::Histogram result = input;
        result.grains.front() = 1;
        return result;
    }
};

class GapEngine final : public engine::Transformation {
public:
    engine::Histogram apply(const engine::Histogram& input, std::size_t) const override {
        engine::Histogram result = input;
        result.grains[result.grains.size() / 2] = 0;
        return result;
    }
};

class ChangeOnceEngine final : public engine::Transformation {
public:
    engine::Histogram apply(const engine::Histogram& input, std::size_t iteration) const override {
        engine::Histogram result = input;
        if (iteration == 1) {
            ++result.grains[result.grains.size() / 2];
        }
        return result;
    }
};

class ChangeGridEngine final : public engine::Transformation {
public:
    engine::Histogram apply(const engine::Histogram& input, std::size_t) const override {
        engine::Histogram result = input;
        result.bin_width *= 1.1;
        return result;
    }
};

void test_identity() {
    bell::Parameters parameters;
    parameters.mean = 0.7;
    parameters.sigma = 1.2;
    parameters.grain_size = 0.002;
    const bell::Histogram initial = bell::discretise(parameters);
    const engine::Identity engine;
    const adapter::History history = adapter::run(initial, engine, 3);
    require(history.iterations.size() == 4 && !history.iterations.front().fit.has_value(),
            "History must include the initial histogram and every iteration.");
    for (std::size_t i = 0; i < history.iterations.size(); ++i) {
        const auto& item = history.iterations[i];
        require(item.number == i && item.histogram.bins.size() == initial.bins.size(),
                "Identity must preserve the histogram length.");
        for (std::size_t j = 0; j < initial.bins.size(); ++j) {
            require(item.histogram.bins[j].index == initial.bins[j].index &&
                        item.histogram.bins[j].grains == initial.bins[j].grains &&
                        item.histogram.bins[j].probability == initial.bins[j].probability,
                    "Identity must preserve counts, indices and Gaussian bin probabilities.");
        }
        if (i > 0) {
            require(item.fit.has_value() &&
                        item.histogram.parameters.mean == parameters.mean &&
                        item.histogram.parameters.sigma == parameters.sigma,
                    "Identity must preserve the known Gaussian parameters exactly.");
            const bell::FitResult independent_fit = bell::estimate_parameters(initial);
            require(item.fit->mean == independent_fit.mean && item.fit->sigma == independent_fit.sigma,
                    "The independent histogram fit must still be recorded.");
        }
    }
    const adapter::History zero = adapter::run(initial, engine, 0);
    require(zero.iterations.size() == 1, "Zero iterations should retain the initial histogram.");
}

void test_noop_after_change() {
    const bell::Histogram initial = bell::discretise({});
    const ChangeOnceEngine engine;
    const adapter::History history = adapter::run(initial, engine, 2);
    const auto& changed = history.iterations[1];
    const auto& unchanged = history.iterations[2];
    require(changed.fit.has_value() && unchanged.fit.has_value() &&
                changed.histogram.parameters.mean == changed.fit->mean &&
                changed.histogram.parameters.sigma == changed.fit->sigma &&
                unchanged.histogram.parameters.mean == changed.histogram.parameters.mean &&
                unchanged.histogram.parameters.sigma == changed.histogram.parameters.sigma,
            "A no-op after a real change should retain the previously fitted Gaussian.");
}

void test_grid_change_is_not_noop() {
    const bell::Histogram initial = bell::discretise({});
    const ChangeGridEngine engine;
    const adapter::History history = adapter::run(initial, engine, 1);
    const auto& changed = history.iterations[1];
    require(changed.fit.has_value() &&
                changed.histogram.parameters.bin_width != initial.parameters.bin_width &&
                changed.histogram.parameters.mean == changed.fit->mean &&
                changed.histogram.parameters.sigma == changed.fit->sigma,
            "Changing grid metadata must fit a new Gaussian even if counts are unchanged.");
}

void test_dynamic_engine() {
    bell::Parameters parameters;
    parameters.grain_size = 0.005;
    const bell::Histogram initial = bell::discretise(parameters);
    const ExpandingEngine engine;
    const adapter::History history = adapter::run(initial, engine, 2);
    const auto& first = history.iterations[1].histogram;
    const auto& second = history.iterations[2].histogram;
    require(first.bins.size() == initial.bins.size() + 2 &&
                second.bins.size() == initial.bins.size() + 4 &&
                first.bins.front().index == initial.bins.front().index - 1 &&
                second.bins.front().index == initial.bins.front().index - 2,
            "Changed vector sizes and starting indices must propagate.");
    require(std::abs(second.parameters.bin_width - parameters.bin_width * 1.01 * 1.02) < 1e-12 &&
                std::abs(second.parameters.grain_size - parameters.grain_size * 0.95 * 0.95) < 1e-12 &&
                std::abs(second.parameters.bin_origin - 0.1) < 1e-12 &&
                second.parameters.ceil_first == parameters.ceil_first,
            "Iteration-dependent grid metadata must propagate.");
    require(first.bins.front().grains == 0 && first.bins.back().grains == 0 &&
                first.bins[1].grains == 1,
            "Engine output must retain boundary bins and newly inserted integer counts.");
}

void test_invalid_output() {
    const bell::Histogram initial = bell::discretise({});
    const InvalidEngine engine;
    bool rejected = false;
    try {
        (void)adapter::run(initial, engine, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "Nonzero boundary bins must be rejected explicitly.");

    bell::Parameters parameters;
    parameters.grain_size = 2.0;
    const engine::Identity identity;
    rejected = false;
    try {
        (void)adapter::run(bell::discretise(parameters), identity, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "An empty histogram cannot be used as an iteration input.");
}

void test_interior_zero() {
    const bell::Histogram initial = bell::discretise({});
    const GapEngine engine;
    const adapter::History history = adapter::run(initial, engine, 2);
    const std::size_t middle = initial.bins.size() / 2;
    require(history.iterations[1].histogram.bins[middle].grains == 0 &&
                history.iterations[2].histogram.bins[middle].grains == 0 &&
                std::isfinite(history.iterations[2].histogram.parameters.mean) &&
                std::isfinite(history.iterations[2].histogram.parameters.sigma),
            "Interior zero counts must be preserved and fitted approximately.");
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "--json") {
            const engine::Identity identity;
            std::cout << adapter::to_json(adapter::run(bell::discretise({}), identity, 2));
            return EXIT_SUCCESS;
        }
        test_identity();
        test_noop_after_change();
        test_grid_change_is_not_noop();
        test_dynamic_engine();
        test_invalid_output();
        test_interior_zero();
        std::cout << "Adapter tests passed.\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Adapter test failure: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

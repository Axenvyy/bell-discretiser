#ifndef HISTOGRAM_ADAPTER_H
#define HISTOGRAM_ADAPTER_H

#include "bell_discretiser.h"
#include "histogram_engine.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace adapter {

struct Iteration {
    std::size_t number = 0;
    // Unchanged engine output retains the previous Gaussian; fit is still recorded separately.
    bell::Histogram histogram;
    std::optional<bell::FitResult> fit;
};

struct History {
    std::vector<Iteration> iterations;
};

History run(const bell::Histogram& initial, const engine::Transformation& transformation,
            std::size_t iterations);
std::string to_json(const History& history);

}  // namespace adapter

#endif

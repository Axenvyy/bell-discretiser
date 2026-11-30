#ifndef HISTOGRAM_ENGINE_H
#define HISTOGRAM_ENGINE_H

#include <cstddef>
#include <cstdint>
#include <vector>

namespace engine {

struct Histogram {
    std::vector<std::uint64_t> grains;
    std::int64_t first_index = 0;
    double bin_origin = 0.0;
    double bin_width = 1.0;
    double grain_size = 1.0;
    bool ceil_first = true;
};

class Transformation {
public:
    virtual ~Transformation() = default;
    virtual Histogram apply(const Histogram& input, std::size_t iteration) const = 0;
};

class Identity final : public Transformation {
public:
    Histogram apply(const Histogram& input, std::size_t iteration) const override;
};

struct EngineOption {
    const wchar_t* name;
    const Transformation* transformation;
};

const std::vector<EngineOption>& available_engines();

}  // namespace engine

#endif

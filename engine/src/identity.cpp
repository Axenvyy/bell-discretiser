#include "histogram_engine.h"

namespace engine {

Histogram Identity::apply(const Histogram& input, std::size_t) const {
    return input;
}

const Transformation& identity_transformation() {
    static const Identity identity;
    return identity;
}

}  // namespace engine

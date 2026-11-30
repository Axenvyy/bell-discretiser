#include "histogram_engine.h"

namespace engine {

const Transformation& identity_transformation();

const std::vector<EngineOption>& available_engines() {
    static const std::vector<EngineOption> options = {
        {L"Identity", &identity_transformation()},
    };
    return options;
}

}  // namespace engine

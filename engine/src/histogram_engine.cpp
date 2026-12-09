#include "histogram_engine.h"

namespace engine {

const Transformation& identity_transformation();

void append_kernel_convolution_engines(std::vector<EngineOption>& options);

const std::vector<EngineOption>& available_engines() {
    static const std::vector<EngineOption> options = [] {
        std::vector<EngineOption> list = {
            {L"Identity", &identity_transformation()},
        };
        append_kernel_convolution_engines(list);
        return list;
    }();
    return options;
}

}  // namespace engine

add_library(histogram_engine
    src/histogram_engine.cpp
    src/identity.cpp
    src/kernel_convolution.cpp
)
target_include_directories(histogram_engine PUBLIC include)
target_link_libraries(histogram_engine PUBLIC bell_discretiser)

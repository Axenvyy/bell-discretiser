add_library(histogram_engine
    src/histogram_engine.cpp
    src/identity.cpp
)
target_include_directories(histogram_engine PUBLIC include)

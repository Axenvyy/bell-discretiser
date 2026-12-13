add_library(grid2d src/grid2d.cpp)
target_include_directories(grid2d PUBLIC include)
target_link_libraries(grid2d PUBLIC bell_discretiser)

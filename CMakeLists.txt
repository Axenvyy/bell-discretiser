cmake_minimum_required(VERSION 3.16)
project(BellDiscretiser VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(bell_discretiser src/bell_discretiser.cpp)
target_include_directories(bell_discretiser PUBLIC include)

add_subdirectory(engine)

add_library(histogram_adapter adapter/src/histogram_adapter.cpp)
target_include_directories(histogram_adapter PUBLIC adapter/include)
target_link_libraries(histogram_adapter PUBLIC bell_discretiser histogram_engine)

if(WIN32)
    add_executable(bell-discretiser WIN32 src/win32_app.cpp)
    target_link_libraries(bell-discretiser PRIVATE histogram_adapter comctl32 comdlg32 gdiplus gdi32 user32)
    if(MINGW)
        target_link_options(bell-discretiser PRIVATE -municode)
    endif()
endif()

enable_testing()
include(CTest)
add_executable(core_tests tests/core_tests.cpp)
target_link_libraries(core_tests PRIVATE bell_discretiser)
add_test(NAME bell-core COMMAND core_tests)

add_executable(adapter_tests adapter/tests/adapter_tests.cpp)
target_link_libraries(adapter_tests PRIVATE histogram_adapter)
add_test(NAME histogram-adapter COMMAND adapter_tests)

if(WIN32)
    add_executable(win32_zoom_tests tests/win32_zoom_tests.cpp)
    target_link_libraries(win32_zoom_tests PRIVATE histogram_adapter comctl32 comdlg32 gdiplus gdi32 user32)
    add_test(NAME bell-win32-zoom COMMAND win32_zoom_tests)
endif()

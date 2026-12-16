cmake_minimum_required(VERSION 3.22)
project(AAFiberPhotometryAnalysis VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Concurrent)
find_package(Eigen3 REQUIRED NO_MODULE)
find_package(nlohmann_json REQUIRED)
find_package(SQLite3 REQUIRED)

add_library(aafpa_core STATIC
    src/core/math_utils.cpp
    src/core/csv_io.cpp
    src/core/inper_db.cpp
    src/core/inper_transfer.cpp
    src/core/injection_finder.cpp
    src/core/fiber_pretreatment.cpp
    src/core/fiber_batch.cpp
    src/core/spont_events.cpp
)

target_include_directories(aafpa_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(aafpa_core PUBLIC
    Eigen3::Eigen
    nlohmann_json::nlohmann_json
    SQLite3::SQLite3
)

if (WIN32)
    target_compile_definitions(aafpa_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
endif()

add_library(aafpa_plotting STATIC
    src/plotting/sci_plot_widget.cpp
    src/plotting/figure_exporter.cpp
)

target_include_directories(aafpa_plotting PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(aafpa_plotting PUBLIC
    aafpa_core
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
)

add_executable(AAFiberPhotometryAnalysis
    src/main.cpp
    src/ui/theme.cpp
    src/ui/main_window.cpp
    src/ui/page_data_input.cpp
    src/ui/page_marker_check.cpp
    src/ui/page_data_qc.cpp
    src/ui/page_single_trace.cpp
    src/ui/page_spont_events.cpp
    src/ui/page_fiber_batch.cpp
)

target_link_libraries(AAFiberPhotometryAnalysis PRIVATE
    aafpa_core
    aafpa_plotting
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
    Qt6::Concurrent
)

if (WIN32)
    set_target_properties(AAFiberPhotometryAnalysis PROPERTIES WIN32_EXECUTABLE ON)
endif()

enable_testing()
add_executable(test_aafpa_core
    tests/test_aafpa_core.cpp
)
target_link_libraries(test_aafpa_core PRIVATE
    aafpa_core
    aafpa_plotting
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Svg
)
add_test(NAME test_aafpa_core COMMAND test_aafpa_core)

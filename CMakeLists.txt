cmake_minimum_required(VERSION 3.5)

set(TARGET_NAME quack_metrics)

set(EXTENSION_NAME ${TARGET_NAME}_extension)
set(LOADABLE_EXTENSION_NAME ${TARGET_NAME}_loadable_extension)

project(${TARGET_NAME})

set(CMAKE_CXX_STANDARD
    "17"
    CACHE STRING "C++ standard to enforce")
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(src/include)

set(EXTENSION_SOURCES
    src/quack_metrics_extension.cpp
    src/latency_histogram.cpp
    src/metrics_callback.cpp
    src/metrics_functions.cpp
    src/metrics_history.cpp
    src/metrics_labels.cpp
    src/metrics_registry.cpp
    src/prometheus_format.cpp
    src/query_metrics_state.cpp
    src/sql_util.cpp
    src/statement_class.cpp)

build_static_extension(${TARGET_NAME} ${EXTENSION_SOURCES})
build_loadable_extension(${TARGET_NAME} " " ${EXTENSION_SOURCES})

install(
  TARGETS ${EXTENSION_NAME}
  EXPORT "${DUCKDB_EXPORT_SET}"
  LIBRARY DESTINATION "${INSTALL_LIB_DIR}"
  ARCHIVE DESTINATION "${INSTALL_LIB_DIR}")

PROJ_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

# Configuration of extension
EXT_NAME=quack_metrics
EXT_CONFIG=${PROJ_DIR}extension_config.cmake

# Include the Makefile from extension-ci-tools
include extension-ci-tools/makefiles/duckdb_extension.Makefile

# format-fix covers src and test, with the style and clang-format version of the duckdb submodule
format-all: format-fix
	cmake-format -i CMakeLists.txt

.PHONY: format-all

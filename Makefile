PROJ_DIR := $(dir $(abspath $(lastword $(MAKEFILE_LIST))))

# Configuration of extension
EXT_NAME=quack_metrics
EXT_CONFIG=${PROJ_DIR}extension_config.cmake

# Include the Makefile from extension-ci-tools
include extension-ci-tools/makefiles/duckdb_extension.Makefile

# Loads build/release's quack_metrics into a release DuckDB CLI from an extension directory (see the script)
.PHONY: test_extension_dir
test_extension_dir:
	./scripts/test_load_from_extension_dir.sh

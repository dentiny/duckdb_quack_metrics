# This file is included by DuckDB's build system. It specifies which extension to load

# Extension from this repo
duckdb_extension_load(quack_metrics
    SOURCE_DIR ${CMAKE_CURRENT_LIST_DIR}
)

# quack_metrics loads quack, and the tests run a quack server and client in one process (quack's client needs
# httpfs). Both are pinned to the commits DuckDB v2.0.1 builds them from (.github/config/extensions/*.cmake); keep
# them in sync with the duckdb submodule. They are only linked into the test binaries - the quack_metrics loadable
# extension does not contain them.
duckdb_extension_load(quack
    GIT_URL https://github.com/duckdb/duckdb-quack
    GIT_TAG 3bc63c01f80a13d57ca02a721dd13908c1d934c1
    SUBMODULES extension-ci-tools
)

duckdb_extension_load(httpfs
    GIT_URL https://github.com/duckdb/duckdb-httpfs
    GIT_TAG f71cfdb4bff85b9e15b1f3b842d9aa395aff0167
)

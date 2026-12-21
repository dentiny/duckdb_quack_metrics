# quack_metrics

A DuckDB extension that adds query-level metrics (query counts, latency histograms, errors, transactions) to
[quack](https://github.com/duckdb/duckdb-quack) servers and clients, exported in Prometheus format.

Design: `ml-infra/docs/quack_metrics_design.md`. Targets DuckDB v2.0.1 and the quack build that ships with it.

## Status

Scaffold only (PR 1 in the design doc): `LOAD quack_metrics` loads quack, and nothing is measured yet.

```sql
-- replaces LOAD quack; must run before quack_serve
LOAD quack_metrics;
```

`quack_metrics_debug_connections()` lists the connections of the database and whether each one is a session opened
by `quack_serve`. It exists to test how quack_metrics recognizes server sessions and is not a stable interface.

## Building

```sh
git submodule update --init --recursive
GEN=ninja make
```

quack and httpfs are built into the test binaries (see `extension_config.cmake`), which needs their vcpkg
dependencies (OpenSSL, curl):

```sh
git clone https://github.com/Microsoft/vcpkg.git
./vcpkg/bootstrap-vcpkg.sh
export VCPKG_TOOLCHAIN_PATH=`pwd`/vcpkg/scripts/buildsystems/vcpkg.cmake
```

Outputs:

- `build/release/extension/quack_metrics/quack_metrics.duckdb_extension`: the loadable extension
- `build/release/test/unittest`: test runner with quack_metrics, quack and httpfs linked in
- `build/release/duckdb`: shell with the same extensions linked in

## Testing

SQL tests live in `test/sql`:

```sh
make test
```

## Loading the built extension

The binaries are unsigned, so DuckDB must run with `allow_unsigned_extensions` (`duckdb -unsigned`) to load them.

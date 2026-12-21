# quack_metrics

A DuckDB extension that adds query-level metrics (query counts, latency histograms, errors, transactions) to
[quack](https://github.com/duckdb/duckdb-quack) servers and clients, exported in Prometheus format.

Design: `ml-infra/docs/quack_metrics_design.md`. Targets DuckDB v2.0.1 and the quack build that ships with it.

## Status

`LOAD quack_metrics` loads quack and records query and transaction metrics for:

- every session `quack_serve` opens afterwards, as `role=server`;
- connections that opt in, under the role they pass.

Other connections are not tracked: on a server, the connection that runs `quack_serve`, health checks and metric
scrapes stays out of the numbers. Sessions opened before the load are not tracked either.

```sql
-- replaces LOAD quack; must run before quack_serve
LOAD quack_metrics;

-- client side: record the queries and transactions of this connection under role=client
CALL quack_metrics_track_current_connection(role := 'client');

-- one row per series: name, type, labels MAP(VARCHAR, VARCHAR), value
SELECT * FROM quack_metrics_stats();

-- the same series as Prometheus text exposition 0.0.4, for a scrape endpoint to return
SELECT quack_metrics_prometheus();
```

| Metric | Type | Labels |
| --- | --- | --- |
| `quack_queries_total` | counter | `role`, `stmt_class`, `status` (`ok` / `error`) |
| `quack_query_duration_seconds` | histogram (`_bucket`, `_sum`, `_count`) | `role`, `stmt_class`, `le` |
| `quack_active_queries` | gauge | `role` |
| `quack_open_connections` | gauge | `role` |
| `quack_transactions_total` | counter | `role`, `result` (`commit` / `rollback`), `kind` (`read` / `write`) |

On a server, `quack_open_connections{role="server"}` matches the rows of `quack_active_connections()`, except for a
session that has not run anything yet: quack registers a session only after its connection opens, so a session is
recognized at its first transaction.

Every statement counts once, including each statement of a multi-statement query. Parser errors are raised before
any hook runs and are not counted; binder and execution errors are counted with `status=error`. The duration runs
until the result is fully consumed and, in autocommit mode, includes the commit.

In autocommit mode every statement is its own transaction, so read-only transactions commit too: use `kind=write`
for write TPS. A transaction is a write once a statement that modifies an attached database starts executing,
whether or not it then succeeds; writes to temporary objects only count as read. A failed commit counts as a
rollback.

`CALL quack_metrics_reset()` zeroes the counters and histograms, for tests. Gauges are kept.

Two more functions exist for tests and are not a stable interface:

- `quack_metrics_debug_connections()` lists the connections of the database and whether each one is a session opened
  by `quack_serve`.
- `quack_metrics_classify(sql)` returns the `stmt_class` of a statement (`select`, `insert`, `update`, `delete`,
  `ddl`, `transaction`, `prepare`, `execute`, `deallocate`, `copy` or `other`), decided by its first keyword after
  leading whitespace, comments and opening parentheses.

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

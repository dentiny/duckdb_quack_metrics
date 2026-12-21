# quack_metrics

A DuckDB extension that adds query-level metrics (query counts, latency histograms, errors, transactions) to
[quack](https://github.com/duckdb/duckdb-quack) servers and clients, exported in Prometheus format.

Design: `ml-infra/docs/quack_metrics_design.md`. Targets DuckDB v2.0.1 and the quack build that ships with it.

## Usage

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

-- QPS, TPS and latency per role over the last minute
SELECT * FROM quack_metrics_summary();
```

## Metrics

All metrics are kept per database and cover the tracked connections only. Every series is present from the start,
with a value of 0 until something is recorded.

| Metric | Type | Labels | Meaning |
| --- | --- | --- | --- |
| `quack_queries_total` | counter | `role`, `stmt_class`, `status` | Statements that finished |
| `quack_query_duration_seconds` | histogram | `role`, `stmt_class` | Statement duration, in seconds |
| `quack_active_queries` | gauge | `role` | Statements running now |
| `quack_open_connections` | gauge | `role` | Tracked connections open now |
| `quack_transactions_total` | counter | `role`, `result`, `kind` | Transactions that finished |

The histogram is exposed as `_bucket` (cumulative, with an `le` label), `_sum` and `_count` series. Its bucket upper
bounds are 0.0005, 0.001, 0.0025, 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1, 2.5, 5, 10, 30 and 60 seconds, plus
`+Inf`.

### Labels

| Label | Values |
| --- | --- |
| `role` | `server` (sessions opened by `quack_serve`), `client` (connections that opted in with that role) |
| `status` | `ok`, `error` |
| `result` | `commit`, `rollback` |
| `kind` | `read`, `write` |
| `stmt_class` | see below |

`stmt_class` is decided by the first keyword of the statement, after leading whitespace, comments and opening
parentheses:

| `stmt_class` | First keyword |
| --- | --- |
| `select` | `SELECT`, `WITH`, `FROM`, `VALUES`, `TABLE`, `SUMMARIZE`, `DESCRIBE`, `SHOW`, `PIVOT`, `UNPIVOT` |
| `insert` | `INSERT` |
| `update` | `UPDATE` |
| `delete` | `DELETE`, `TRUNCATE` |
| `ddl` | `CREATE`, `DROP`, `ALTER` |
| `transaction` | `BEGIN`, `START`, `COMMIT`, `END`, `ROLLBACK`, `ABORT` |
| `prepare` | `PREPARE` |
| `execute` | `EXECUTE` |
| `deallocate` | `DEALLOCATE` |
| `copy` | `COPY`, `EXPORT`, `IMPORT` |
| `other` | anything else, e.g. `SET`, `PRAGMA`, `CALL`, `ATTACH`, `LOAD` |

### What is counted

- Every statement counts once, including each statement of a multi-statement query.
- Parser errors are raised before any hook runs and are not counted; binder and execution errors are counted with
  `status=error`.
- The duration runs until the result is fully consumed and, in autocommit mode, includes the commit. On a server,
  quack buffers results for the client with a size limit, so a client that fetches slowly makes server durations
  longer.
- In autocommit mode every statement is its own transaction, so read-only transactions commit too: use `kind=write`
  for write TPS. A transaction is a write once a statement that modifies an attached database starts executing,
  whether or not it then succeeds; writes to temporary objects only count as read. A failed commit counts as a
  rollback.
- On a server, `quack_open_connections{role="server"}` matches the rows of `quack_active_connections()`, except for a
  session that has not run anything yet: quack registers a session only after its connection opens, so a session is
  recognized at its first transaction.

The two sides see different statements for the same work, so their counts do not match one to one:

- A quack client sends `BEGIN TRANSACTION` and `COMMIT` around remote work, which the server counts as
  `stmt_class=transaction`. After `ATTACH` and DDL, the client also loads the remote catalog, which the server counts
  as `select`.
- Parameterized queries from `duckdb-objclient` run as `PREPARE`, `EXECUTE` and `DEALLOCATE` on the client; the server
  only sees the SQL quack pushes down.

### Common queries

```promql
# server QPS, without transaction control statements
sum(rate(quack_queries_total{role="server", stmt_class!="transaction"}[1m]))

# client QPS, counting each parameterized query once
sum(rate(quack_queries_total{role="client", stmt_class!~"prepare|deallocate"}[1m]))

# write TPS
sum(rate(quack_transactions_total{role="server", result="commit", kind="write"}[1m]))

# p99 latency
histogram_quantile(0.99,
  sum by (le) (rate(quack_query_duration_seconds_bucket{role="server", stmt_class!="transaction"}[5m])))

# error rate
sum(rate(quack_queries_total{role="server", status="error"}[5m]))
  / sum(rate(quack_queries_total{role="server"}[5m]))
```

## Functions

| Function | Returns |
| --- | --- |
| `quack_metrics_stats()` | Table, one row per series: `name VARCHAR, type VARCHAR, labels MAP(VARCHAR, VARCHAR), value DOUBLE` |
| `quack_metrics_prometheus()` | `VARCHAR`: every series in the Prometheus text exposition format 0.0.4 |
| `quack_metrics_summary(window_size := INTERVAL 60 SECONDS)` | Table, one row per role, over a recent window: see below |
| `quack_metrics_track_current_connection(role := 'client')` | Tracks the current connection under `role` (`client` or `server`) from its next statement on |
| `quack_metrics_reset()` | Zeroes the counters and histograms, for tests. Gauges are kept. |

### quack_metrics_summary

Without Prometheus, `quack_metrics_summary()` answers what the server or client is doing now. It covers the last
`window_size`, from 1 to 300 seconds; the window is shorter right after the load or a reset.

| Column | Type | Meaning |
| --- | --- | --- |
| `role` | `VARCHAR` | `server` or `client` |
| `window_seconds` | `DOUBLE` | Length of the window the rates are over |
| `qps` | `DOUBLE` | Statements per second |
| `error_rate` | `DOUBLE` | Share of statements that failed; NULL without statements |
| `avg_ms` | `DOUBLE` | Mean statement duration, in milliseconds; NULL without statements |
| `p50_ms`, `p95_ms`, `p99_ms` | `DOUBLE` | Estimated duration percentiles, in milliseconds; NULL without statements |
| `read_tps` | `DOUBLE` | Read-only transactions committed per second |
| `write_tps` | `DOUBLE` | Write transactions committed per second |
| `active_queries` | `BIGINT` | Statements running now |
| `open_connections` | `BIGINT` | Tracked connections open now |

- The statement columns leave out transaction control, `PREPARE` and `DEALLOCATE`: on a server the `BEGIN` and
  `COMMIT` a quack client sends around remote work, and on a client the wrapping of a parameterized query, which then
  counts once as its `EXECUTE`. The Prometheus series still count every statement.
- Percentiles are interpolated within the histogram buckets, like Prometheus' `histogram_quantile`, so they are as
  coarse as the buckets; durations over 60 seconds are reported as 60 seconds.
- The window is built from a snapshot of the totals taken at the start of each second in which a statement
  finishes, so it is exact to about a second. With concurrent statements, a statement finishing while a snapshot is
  taken can fall on either side of it.

Two more functions exist for tests and are not a stable interface:

- `quack_metrics_debug_connections()` lists the connections of the database and whether each one is a session opened
  by `quack_serve`.
- `quack_metrics_classify(sql)` returns the `stmt_class` of a statement.

## How it works

`LOAD quack_metrics` loads quack from the extension directory (it never installs it) and registers an extension
callback that owns the metrics registry of the database. Every connection opened afterwards gets a client context
state that DuckDB calls at the start and end of each statement and transaction:

- At its first statement or transaction, the state checks whether quack registered a session on the connection; if so
  it is tracked as `role=server`. Any other connection is tracked only once it calls
  `quack_metrics_track_current_connection`.
- At the start of a statement it reads `stmt_class` from the first keyword of the SQL text, without parsing or
  allocating, and takes the time. At the end it records the duration and whether the statement failed.
- At the end of a transaction it records whether it committed and whether it wrote to an attached database.

The registry holds one slot per combination of label values in fixed arrays, so a statement costs two clock reads
and a few relaxed atomic increments, with no lock and no allocation. Nothing runs in the background: the functions
read the registry when they are called.

`quack_metrics_summary` needs the totals as they were a while ago. The first statement to finish in each new second
copies the current totals into a ring of per-second snapshots, which takes a lock once per second; every other
statement only compares the second it finished in with the last one. The summary subtracts the snapshot at the
start of the window from the current totals.

| Source | Contents |
| --- | --- |
| `quack_metrics_extension.cpp` | Entry point: loads quack, registers the callback and the functions, test-only functions |
| `metrics_callback` | Owns the registry and attaches the per-connection state |
| `query_metrics_state` | The per-connection state and its statement and transaction hooks |
| `statement_class`, `sql_util` | `stmt_class` from the first keyword of a statement |
| `metrics_labels` | The `role`, `status`, `result` and `kind` label values |
| `metrics_registry` | The counters, gauges and histograms; `quack_metrics_stats` rows and summaries |
| `latency_histogram` | Fixed-bucket duration histogram |
| `metrics_history` | Per-second snapshots of the totals, for the summary |
| `prometheus_format` | Prometheus text exposition |
| `metrics_functions` | The SQL functions |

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

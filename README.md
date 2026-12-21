# quack_metrics

Query metrics for [quack](https://github.com/duckdb/duckdb-quack), the DuckDB extension that serves a database over
the network (`quack_serve`) and attaches remote ones (`ATTACH 'quack:...'`).

quack itself does not tell you how a server is doing: how many queries and transactions it runs per second, how long
they take, how many fail, how many clients are connected. `quack_metrics` records this on both sides of the
connection, for every statement and transaction, and makes it available two ways:

- as Prometheus metrics (counters, gauges and latency histograms), for dashboards and alerts in Grafana;
- as SQL functions, including a ready-made summary of QPS, TPS, error rate and latency percentiles over the last
  minute, for a quick look without any monitoring stack.

Recording costs two clock reads and a few atomic increments per statement, and runs no background threads.

## Installation

```sql
INSTALL quack;
FORCE INSTALL quack_metrics FROM community;
LOAD quack_metrics;
```

`LOAD quack_metrics` loads quack as well, so it replaces `LOAD quack`. It never installs quack, so that it also works
offline and on read-only file systems: install quack first. Requires DuckDB v2.0.1.

## Server side

Load the extension before starting the server:

```sql
LOAD quack_metrics;
CALL quack_serve('quack:0.0.0.0:9494', token = 'secret');
```

Every session `quack_serve` opens from then on is recorded with `role=server`. Nothing else is: the connection that
runs `quack_serve`, health checks and metric scrapes stay out of the numbers. Sessions opened before the load are not
recorded either, which is why the load must come first.

### Reading the metrics in SQL

From any connection to the server's database:

```sql
-- QPS, error rate, latency percentiles and TPS over the last minute, one row per role
SELECT qps, error_rate, p50_ms, p99_ms, write_tps, open_connections
FROM quack_metrics_summary()
WHERE role = 'server';

-- the same over the last 5 minutes
FROM quack_metrics_summary(window_size := INTERVAL 5 MINUTES);

-- every raw counter, gauge and histogram bucket, one row per series
FROM quack_metrics_stats();
```

A client can read them too, through quack:

```sql
FROM remote.query('FROM quack_metrics_summary() WHERE role = ''server''');
```

That query runs in a server session, so it is itself counted as a server statement.

### Exposing the metrics to Prometheus

`quack_metrics_prometheus()` returns every series in the Prometheus text exposition format 0.0.4. The extension does
not open a port: the process that hosts the server returns this value from an HTTP endpoint, typically `/metrics`,
with `Content-Type: text/plain; version=0.0.4`.

For example, a server hosted by a Python process:

```python
import duckdb
from http.server import BaseHTTPRequestHandler, HTTPServer

db = duckdb.connect("server.duckdb")
db.execute("LOAD quack_metrics")
db.execute("CALL quack_serve('quack:0.0.0.0:9494', token = 'secret')")


class MetricsHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != "/metrics":
            self.send_error(404)
            return
        # a connection of its own, opened after the load: scrapes are not counted
        with db.cursor() as con:
            body = con.execute("SELECT quack_metrics_prometheus()").fetchone()[0].encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/plain; version=0.0.4")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


HTTPServer(("0.0.0.0", 9495), MetricsHandler).serve_forever()
```

Then point Prometheus at it:

```yaml
scrape_configs:
  - job_name: quack
    scrape_interval: 30s
    static_configs:
      - targets: ["quack-server:9495"]
```

On Kubernetes, a `ServiceMonitor` or `PodMonitor` on the same port and path does the same.

Useful queries for a dashboard:

```promql
# QPS, without the transaction control statements quack clients send around remote work
sum(rate(quack_queries_total{role="server", stmt_class!="transaction"}[1m]))

# write TPS
sum(rate(quack_transactions_total{role="server", result="commit", kind="write"}[1m]))

# p99 latency
histogram_quantile(0.99,
  sum by (le) (rate(quack_query_duration_seconds_bucket{role="server", stmt_class!="transaction"}[5m])))

# error rate
sum(rate(quack_queries_total{role="server", status="error"}[5m]))
  / sum(rate(quack_queries_total{role="server"}[5m]))

# connected clients
sum(quack_open_connections{role="server"})
```

## Client side

On a client, connections opt in, so that only the ones talking to a quack server are recorded:

```sql
LOAD quack_metrics;
ATTACH 'quack:quack-server:9494' AS remote (TOKEN 'secret');
CALL quack_metrics_track_current_connection();
```

From then on, the statements and transactions of this connection are recorded with `role=client`, including the time
spent waiting for the server. Opting in is per connection: with a connection pool, call it on every connection when it
opens.

The client's metrics live in the client process and are read the same way as on the server, with
`quack_metrics_summary()`, `quack_metrics_stats()` or `quack_metrics_prometheus()`:

```sql
SELECT qps, p99_ms, error_rate FROM quack_metrics_summary() WHERE role = 'client';
```

To get them into Prometheus, expose `quack_metrics_prometheus()` from the client application like on the server. Each
client process keeps its own numbers; Prometheus adds them up with `sum(...)` across instances. The PromQL queries
above work with `role="client"`. For client QPS, also add `stmt_class!~"prepare|deallocate"`, so that a parameterized
query counts once, as its `execute`.

## Functions

| Function | Returns |
| --- | --- |
| `quack_metrics_summary(window_size := INTERVAL 60 SECONDS)` | Table, one row per role, over a recent window: see below |
| `quack_metrics_stats()` | Table, one row per series: `name VARCHAR, type VARCHAR, labels MAP(VARCHAR, VARCHAR), value DOUBLE` |
| `quack_metrics_prometheus()` | `VARCHAR`: every series in the Prometheus text exposition format 0.0.4 |
| `quack_metrics_track_current_connection(role := 'client')` | Records the current connection under `role` (`client` or `server`) from its next statement on |
| `quack_metrics_reset()` | Zeroes the counters and histograms, for tests. Gauges are kept. |

### quack_metrics_summary

Covers the last `window_size`, from 1 to 300 seconds; the window is shorter right after the load or a reset.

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
| `open_connections` | `BIGINT` | Recorded connections open now |

- The statement columns leave out transaction control, `PREPARE` and `DEALLOCATE`: on a server the `BEGIN` and
  `COMMIT` a quack client sends around remote work, and on a client the wrapping of a parameterized query, which then
  counts once as its `EXECUTE`. The Prometheus series still count every statement.
- Percentiles are interpolated within the histogram buckets, like Prometheus' `histogram_quantile`, so they are as
  coarse as the buckets; durations over 60 seconds are reported as 60 seconds.
- The window is exact to about a second.

## Metrics

All metrics are kept per database and cover the recorded connections only. Every series is present from the start,
with a value of 0 until something is recorded.

| Metric | Type | Labels | Meaning |
| --- | --- | --- | --- |
| `quack_queries_total` | counter | `role`, `stmt_class`, `status` | Statements that finished |
| `quack_query_duration_seconds` | histogram | `role`, `stmt_class` | Statement duration, in seconds |
| `quack_active_queries` | gauge | `role` | Statements running now |
| `quack_open_connections` | gauge | `role` | Recorded connections open now |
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
- Parameterized queries run as `PREPARE`, `EXECUTE` and `DEALLOCATE` on the client; the server only sees the SQL quack
  pushes down.

## How it works

`LOAD quack_metrics` loads quack and registers an extension callback that owns the metrics of the database. Every
connection opened afterwards gets a client context state that DuckDB calls at the start and end of each statement
and transaction:

- At its first statement or transaction, the state checks whether quack registered a session on the connection; if so
  it is recorded as `role=server`. Any other connection is recorded only once it calls
  `quack_metrics_track_current_connection`.
- At the start of a statement it reads `stmt_class` from the first keyword of the SQL text, without parsing or
  allocating, and takes the time. At the end it records the duration and whether the statement failed.
- At the end of a transaction it records whether it committed and whether it wrote to an attached database.

Each combination of label values is a slot in a fixed array, so a statement costs two clock reads and a few relaxed
atomic increments. For `quack_metrics_summary`, the first statement to finish in each new second also copies the
totals into a ring of per-second snapshots; the summary subtracts the snapshot at the start of the window from the
current totals.

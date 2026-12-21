#pragma once

#include "latency_histogram.hpp"
#include "metrics_history.hpp"
#include "metrics_labels.hpp"
#include "statement_class.hpp"

#include "duckdb/common/array.hpp"
#include "duckdb/common/atomic.hpp"
#include "duckdb/common/pair.hpp"
#include "duckdb/common/string.hpp"
#include "duckdb/common/vector.hpp"

#include <chrono>
#include <cstdint>

namespace duckdb {

//! One sample of a metric, as in the Prometheus text format: a histogram is flattened into its `_bucket` (cumulative,
//! with an `le` label), `_sum` and `_count` series.
struct MetricSample {
	string name;
	//! counter, gauge or histogram
	string type;
	vector<pair<string, string>> labels;
	double value;
};

//! What one role did over a recent window
struct RoleSummary {
	MetricsRole role;
	//! Length of the window, shorter than asked for when the metrics started or were reset within it
	double seconds;
	RoleTotals totals;
	int64_t active_queries;
	int64_t open_connections;
};

//! The metrics of one database. Every label is bounded, so each series is a slot in a fixed array, updated with
//! relaxed atomics and no locks.
class MetricsRegistry {
public:
	MetricsRegistry();

	void QueryStarted(MetricsRole role);
	//! `end` is when the statement finished
	void QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status, uint64_t duration_ns,
	                   std::chrono::steady_clock::time_point end);
	void TransactionFinished(MetricsRole role, TransactionResult result, TransactionKind kind);
	void ConnectionOpened(MetricsRole role);
	void ConnectionClosed(MetricsRole role);

	//! Zeroes counters and histograms. Gauges are kept: they count queries that are still running.
	void Reset();
	//! Every series, including the ones that are zero
	vector<MetricSample> Collect() const;
	//! One summary per role over the last `window_seconds`, at most MetricsHistory::MAX_WINDOW_SECONDS
	vector<RoleSummary> Summarize(idx_t window_seconds) const;

private:
	MetricsTotals Totals() const;

	//! quack_queries_total, one counter per (role, stmt_class, status), at
	//! (role * STATEMENT_CLASS_COUNT + stmt_class) * QUERY_STATUS_COUNT + status
	array<atomic<uint64_t>, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT * QUERY_STATUS_COUNT> queries_total {};
	//! quack_query_duration_seconds, one histogram per (role, stmt_class), at role * STATEMENT_CLASS_COUNT + stmt_class
	array<LatencyHistogram, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT> query_durations;
	//! quack_active_queries, one gauge per role: the queries between their QueryBegin and QueryEnd
	array<atomic<int64_t>, METRICS_ROLE_COUNT> active_queries {};
	//! quack_open_connections, one gauge per role: the tracked connections that are open
	array<atomic<int64_t>, METRICS_ROLE_COUNT> open_connections {};
	//! quack_transactions_total, one counter per (role, result, kind), at
	//! (role * TRANSACTION_RESULT_COUNT + result) * TRANSACTION_KIND_COUNT + kind
	array<atomic<uint64_t>, METRICS_ROLE_COUNT * TRANSACTION_RESULT_COUNT * TRANSACTION_KIND_COUNT>
	    transactions_total {};
	//! Snapshots of Totals(), for Summarize
	MetricsHistory history;
};

} // namespace duckdb

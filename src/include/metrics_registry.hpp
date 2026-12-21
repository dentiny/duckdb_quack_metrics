#pragma once

#include "latency_histogram.hpp"
#include "statement_class.hpp"

#include "duckdb/common/array.hpp"
#include "duckdb/common/atomic.hpp"
#include "duckdb/common/pair.hpp"
#include "duckdb/common/shared_ptr.hpp"
#include "duckdb/common/string.hpp"
#include "duckdb/common/vector.hpp"

#include <cstdint>

namespace duckdb {

class ClientContext;
class DatabaseInstance;

//! The side of quack a tracked connection is on. The values of the `role` metric label.
enum class MetricsRole : uint8_t {
	SERVER,
	CLIENT,
	//! Number of roles, not a role
	COUNT
};

constexpr idx_t METRICS_ROLE_COUNT = static_cast<idx_t>(MetricsRole::COUNT);

const char *MetricsRoleToString(MetricsRole role);
//! Parses a `role` argument, case-insensitively. Throws InvalidInputException for anything but server or client.
MetricsRole MetricsRoleFromString(const string &role);

//! How a query ended. The values of the `status` metric label.
enum class QueryStatus : uint8_t {
	OK,
	ERROR,
	//! Number of statuses, not a status
	COUNT
};

constexpr idx_t QUERY_STATUS_COUNT = static_cast<idx_t>(QueryStatus::COUNT);

const char *QueryStatusToString(QueryStatus status);

//! How a transaction ended. The values of the `result` metric label.
enum class TransactionResult : uint8_t {
	COMMIT,
	ROLLBACK,
	//! Number of results, not a result
	COUNT
};

constexpr idx_t TRANSACTION_RESULT_COUNT = static_cast<idx_t>(TransactionResult::COUNT);

const char *TransactionResultToString(TransactionResult result);

//! Whether a transaction wrote to an attached database. The values of the `kind` metric label. Writes to temporary
//! objects only are private to the connection and count as read.
enum class TransactionKind : uint8_t {
	READ,
	WRITE,
	//! Number of kinds, not a kind
	COUNT
};

constexpr idx_t TRANSACTION_KIND_COUNT = static_cast<idx_t>(TransactionKind::COUNT);

const char *TransactionKindToString(TransactionKind kind);

//! One sample of a metric, as in the Prometheus text format: a histogram is flattened into its `_bucket` (cumulative,
//! with an `le` label), `_sum` and `_count` series.
struct MetricSample {
	string name;
	//! counter, gauge or histogram
	string type;
	vector<pair<string, string>> labels;
	double value;
};

//! The metrics of one database. Every label is bounded, so each series is a slot in a fixed array, updated with
//! relaxed atomics and no locks.
class MetricsRegistry {
public:
	void QueryStarted(MetricsRole role);
	void QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status, uint64_t duration_ns);
	void TransactionFinished(MetricsRole role, TransactionResult result, TransactionKind kind);

	//! Zeroes counters and histograms. Gauges are kept: they count queries that are still running.
	void Reset();
	//! Every series, including the ones that are zero
	vector<MetricSample> Collect() const;

	//! Creates the registry of `db`. It is owned by an ExtensionCallback, so it lives as long as the database.
	static void Register(DatabaseInstance &db);
	static shared_ptr<MetricsRegistry> Get(ClientContext &context);

private:
	//! quack_queries_total, one counter per (role, stmt_class, status), at
	//! (role * STATEMENT_CLASS_COUNT + stmt_class) * QUERY_STATUS_COUNT + status
	array<atomic<uint64_t>, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT * QUERY_STATUS_COUNT> queries_total {};
	//! quack_query_duration_seconds, one histogram per (role, stmt_class), at role * STATEMENT_CLASS_COUNT + stmt_class
	array<LatencyHistogram, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT> query_durations;
	//! quack_active_queries, one gauge per role: the queries between their QueryBegin and QueryEnd
	array<atomic<int64_t>, METRICS_ROLE_COUNT> active_queries {};
	//! quack_transactions_total, one counter per (role, result, kind), at
	//! (role * TRANSACTION_RESULT_COUNT + result) * TRANSACTION_KIND_COUNT + kind
	array<atomic<uint64_t>, METRICS_ROLE_COUNT * TRANSACTION_RESULT_COUNT * TRANSACTION_KIND_COUNT> transactions_total {};
};

} // namespace duckdb

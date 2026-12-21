#pragma once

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

//! One sample of a metric, as in the Prometheus text format: a histogram is flattened into its `_bucket` (cumulative,
//! with an `le` label), `_sum` and `_count` series.
struct MetricSample {
	string name;
	//! counter, gauge or histogram
	string type;
	vector<pair<string, string>> labels;
	double value;
};

//! Latency histogram with fixed buckets, from 0.5ms to 60s
class LatencyHistogram {
public:
	//! Including the +Inf bucket
	static constexpr idx_t BUCKET_COUNT = 17;

	void Record(uint64_t duration_ns);
	void Reset();

	//! Number of durations that fell into each bucket, not cumulative
	array<uint64_t, BUCKET_COUNT> BucketCounts() const;
	uint64_t SumNanos() const;
	//! The `le` label of a bucket, e.g. "0.0005" or "+Inf"
	static const char *BucketLabel(idx_t bucket);

private:
	array<atomic<uint64_t>, BUCKET_COUNT> buckets {};
	atomic<uint64_t> sum_ns {0};
};

//! The metrics of one database. Every label is bounded, so each series is a slot in a fixed array, updated with
//! relaxed atomics and no locks.
class MetricsRegistry {
public:
	void QueryStarted(MetricsRole role);
	void QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status, uint64_t duration_ns);

	//! Zeroes counters and histograms. Gauges are kept: they count queries that are still running.
	void Reset();
	//! Every series, including the ones that are zero
	vector<MetricSample> Collect() const;

	//! Creates the registry of `db`. It is owned by an ExtensionCallback, so it lives as long as the database.
	static void Register(DatabaseInstance &db);
	static shared_ptr<MetricsRegistry> Get(ClientContext &context);

private:
	array<atomic<uint64_t>, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT * QUERY_STATUS_COUNT> queries_total {};
	array<LatencyHistogram, METRICS_ROLE_COUNT * STATEMENT_CLASS_COUNT> query_durations;
	array<atomic<int64_t>, METRICS_ROLE_COUNT> active_queries {};
};

} // namespace duckdb

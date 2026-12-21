#include "metrics_registry.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/planner/extension_callback.hpp"

namespace duckdb {

namespace {

//! Upper bounds of the buckets except +Inf: 0.0005, 0.001, 0.0025, 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1, 2.5,
//! 5, 10, 30 and 60 seconds
constexpr uint64_t BUCKET_BOUNDS_NS[] = {
    500000ULL,     1000000ULL,     2500000ULL,     5000000ULL,     10000000ULL,     25000000ULL,
    50000000ULL,   100000000ULL,   250000000ULL,   500000000ULL,   1000000000ULL,   2500000000ULL,
    5000000000ULL, 10000000000ULL, 30000000000ULL, 60000000000ULL,
};

constexpr const char *BUCKET_LABELS[] = {"0.0005", "0.001", "0.0025", "0.005", "0.01", "0.025",
                                         "0.05",   "0.1",   "0.25",   "0.5",   "1",    "2.5",
                                         "5",      "10",    "30",     "60",    "+Inf"};

static_assert(sizeof(BUCKET_BOUNDS_NS) / sizeof(BUCKET_BOUNDS_NS[0]) + 1 == LatencyHistogram::BUCKET_COUNT,
              "one bound per bucket except +Inf");
static_assert(sizeof(BUCKET_LABELS) / sizeof(BUCKET_LABELS[0]) == LatencyHistogram::BUCKET_COUNT,
              "one label per bucket");

constexpr double NANOS_PER_SECOND = 1e9;

idx_t SeriesIndex(MetricsRole role, StatementClass statement_class) {
	return static_cast<idx_t>(role) * STATEMENT_CLASS_COUNT + static_cast<idx_t>(statement_class);
}

idx_t QueriesTotalIndex(MetricsRole role, StatementClass statement_class, QueryStatus status) {
	return SeriesIndex(role, statement_class) * QUERY_STATUS_COUNT + static_cast<idx_t>(status);
}

class MetricsCallback : public ExtensionCallback {
public:
	shared_ptr<MetricsRegistry> registry = make_shared_ptr<MetricsRegistry>();
};

} // namespace

const char *MetricsRoleToString(MetricsRole role) {
	switch (role) {
	case MetricsRole::SERVER:
		return "server";
	case MetricsRole::CLIENT:
		return "client";
	case MetricsRole::COUNT:
		break;
	}
	throw InternalException("Unknown MetricsRole %d", static_cast<int>(role));
}

MetricsRole MetricsRoleFromString(const string &role) {
	auto lower = StringUtil::Lower(role);
	if (lower == "server") {
		return MetricsRole::SERVER;
	}
	if (lower == "client") {
		return MetricsRole::CLIENT;
	}
	throw InvalidInputException("role must be 'server' or 'client', not '%s'", role);
}

const char *QueryStatusToString(QueryStatus status) {
	switch (status) {
	case QueryStatus::OK:
		return "ok";
	case QueryStatus::ERROR:
		return "error";
	case QueryStatus::COUNT:
		break;
	}
	throw InternalException("Unknown QueryStatus %d", static_cast<int>(status));
}

//===--------------------------------------------------------------------===//
// LatencyHistogram
//===--------------------------------------------------------------------===//
void LatencyHistogram::Record(uint64_t duration_ns) {
	idx_t bucket = 0;
	while (bucket < BUCKET_COUNT - 1 && duration_ns > BUCKET_BOUNDS_NS[bucket]) {
		bucket++;
	}
	buckets[bucket].fetch_add(1, std::memory_order_relaxed);
	sum_ns.fetch_add(duration_ns, std::memory_order_relaxed);
}

void LatencyHistogram::Reset() {
	for (auto &bucket : buckets) {
		bucket.store(0, std::memory_order_relaxed);
	}
	sum_ns.store(0, std::memory_order_relaxed);
}

array<uint64_t, LatencyHistogram::BUCKET_COUNT> LatencyHistogram::BucketCounts() const {
	array<uint64_t, BUCKET_COUNT> result;
	for (idx_t bucket = 0; bucket < BUCKET_COUNT; bucket++) {
		result[bucket] = buckets[bucket].load(std::memory_order_relaxed);
	}
	return result;
}

uint64_t LatencyHistogram::SumNanos() const {
	return sum_ns.load(std::memory_order_relaxed);
}

const char *LatencyHistogram::BucketLabel(idx_t bucket) {
	return BUCKET_LABELS[bucket];
}

//===--------------------------------------------------------------------===//
// MetricsRegistry
//===--------------------------------------------------------------------===//
void MetricsRegistry::QueryStarted(MetricsRole role) {
	active_queries[static_cast<idx_t>(role)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status,
                                    uint64_t duration_ns) {
	query_durations[SeriesIndex(role, statement_class)].Record(duration_ns);
	queries_total[QueriesTotalIndex(role, statement_class, status)].fetch_add(1, std::memory_order_relaxed);
	active_queries[static_cast<idx_t>(role)].fetch_sub(1, std::memory_order_relaxed);
}

void MetricsRegistry::Reset() {
	for (auto &counter : queries_total) {
		counter.store(0, std::memory_order_relaxed);
	}
	for (auto &histogram : query_durations) {
		histogram.Reset();
	}
}

vector<MetricSample> MetricsRegistry::Collect() const {
	vector<MetricSample> samples;
	for (idx_t r = 0; r < METRICS_ROLE_COUNT; r++) {
		auto role = static_cast<MetricsRole>(r);
		string role_label = MetricsRoleToString(role);
		for (idx_t c = 0; c < STATEMENT_CLASS_COUNT; c++) {
			auto statement_class = static_cast<StatementClass>(c);
			string class_label = StatementClassToString(statement_class);
			for (idx_t s = 0; s < QUERY_STATUS_COUNT; s++) {
				auto status = static_cast<QueryStatus>(s);
				auto value = queries_total[QueriesTotalIndex(role, statement_class, status)].load(std::memory_order_relaxed);
				samples.push_back({"quack_queries_total",
				                   "counter",
				                   {{"role", role_label}, {"stmt_class", class_label}, {"status", QueryStatusToString(status)}},
				                   static_cast<double>(value)});
			}

			auto &histogram = query_durations[SeriesIndex(role, statement_class)];
			auto counts = histogram.BucketCounts();
			uint64_t cumulative = 0;
			for (idx_t bucket = 0; bucket < LatencyHistogram::BUCKET_COUNT; bucket++) {
				cumulative += counts[bucket];
				samples.push_back({"quack_query_duration_seconds_bucket",
				                   "histogram",
				                   {{"role", role_label},
				                    {"stmt_class", class_label},
				                    {"le", LatencyHistogram::BucketLabel(bucket)}},
				                   static_cast<double>(cumulative)});
			}
			samples.push_back({"quack_query_duration_seconds_sum",
			                   "histogram",
			                   {{"role", role_label}, {"stmt_class", class_label}},
			                   static_cast<double>(histogram.SumNanos()) / NANOS_PER_SECOND});
			samples.push_back({"quack_query_duration_seconds_count",
			                   "histogram",
			                   {{"role", role_label}, {"stmt_class", class_label}},
			                   static_cast<double>(cumulative)});
		}
		samples.push_back({"quack_active_queries",
		                   "gauge",
		                   {{"role", role_label}},
		                   static_cast<double>(active_queries[r].load(std::memory_order_relaxed))});
	}
	return samples;
}

void MetricsRegistry::Register(DatabaseInstance &db) {
	ExtensionCallback::Register(DBConfig::GetConfig(db), make_shared_ptr<MetricsCallback>());
}

shared_ptr<MetricsRegistry> MetricsRegistry::Get(ClientContext &context) {
	for (auto &callback : ExtensionCallback::Iterate(context)) {
		auto metrics_callback = dynamic_cast<MetricsCallback *>(callback.get());
		if (metrics_callback) {
			return metrics_callback->registry;
		}
	}
	throw InternalException("quack_metrics is loaded but its metrics registry is not registered");
}

} // namespace duckdb

#include "metrics_registry.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/planner/extension_callback.hpp"

namespace duckdb {

namespace {

constexpr double NANOS_PER_SECOND = 1e9;

idx_t SeriesIndex(MetricsRole role, StatementClass statement_class) {
	return static_cast<idx_t>(role) * STATEMENT_CLASS_COUNT + static_cast<idx_t>(statement_class);
}

idx_t QueriesTotalIndex(MetricsRole role, StatementClass statement_class, QueryStatus status) {
	return SeriesIndex(role, statement_class) * QUERY_STATUS_COUNT + static_cast<idx_t>(status);
}

idx_t TransactionsTotalIndex(MetricsRole role, TransactionResult result, TransactionKind kind) {
	return (static_cast<idx_t>(role) * TRANSACTION_RESULT_COUNT + static_cast<idx_t>(result)) *
	           TRANSACTION_KIND_COUNT +
	       static_cast<idx_t>(kind);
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

const char *TransactionResultToString(TransactionResult result) {
	switch (result) {
	case TransactionResult::COMMIT:
		return "commit";
	case TransactionResult::ROLLBACK:
		return "rollback";
	case TransactionResult::COUNT:
		break;
	}
	throw InternalException("Unknown TransactionResult %d", static_cast<int>(result));
}

const char *TransactionKindToString(TransactionKind kind) {
	switch (kind) {
	case TransactionKind::READ:
		return "read";
	case TransactionKind::WRITE:
		return "write";
	case TransactionKind::COUNT:
		break;
	}
	throw InternalException("Unknown TransactionKind %d", static_cast<int>(kind));
}

void MetricsRegistry::QueryStarted(MetricsRole role) {
	active_queries[static_cast<idx_t>(role)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status,
                                    uint64_t duration_ns) {
	query_durations[SeriesIndex(role, statement_class)].Record(duration_ns);
	queries_total[QueriesTotalIndex(role, statement_class, status)].fetch_add(1, std::memory_order_relaxed);
	active_queries[static_cast<idx_t>(role)].fetch_sub(1, std::memory_order_relaxed);
}

void MetricsRegistry::TransactionFinished(MetricsRole role, TransactionResult result, TransactionKind kind) {
	transactions_total[TransactionsTotalIndex(role, result, kind)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::Reset() {
	for (auto &counter : queries_total) {
		counter.store(0, std::memory_order_relaxed);
	}
	for (auto &counter : transactions_total) {
		counter.store(0, std::memory_order_relaxed);
	}
	for (auto &histogram : query_durations) {
		histogram.Reset();
	}
}

vector<MetricSample> MetricsRegistry::Collect() const {
	vector<MetricSample> samples;
	// per role: per stmt_class one counter per status plus the histogram's buckets, _sum and _count; then the gauge
	// and one counter per transaction result and kind
	samples.reserve(METRICS_ROLE_COUNT *
	                (STATEMENT_CLASS_COUNT * (QUERY_STATUS_COUNT + LatencyHistogram::BUCKET_COUNT + 2) + 1 +
	                 TRANSACTION_RESULT_COUNT * TRANSACTION_KIND_COUNT));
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
		for (idx_t t = 0; t < TRANSACTION_RESULT_COUNT; t++) {
			auto result = static_cast<TransactionResult>(t);
			for (idx_t k = 0; k < TRANSACTION_KIND_COUNT; k++) {
				auto kind = static_cast<TransactionKind>(k);
				auto value = transactions_total[TransactionsTotalIndex(role, result, kind)].load(std::memory_order_relaxed);
				samples.push_back({"quack_transactions_total",
				                   "counter",
				                   {{"role", role_label},
				                    {"result", TransactionResultToString(result)},
				                    {"kind", TransactionKindToString(kind)}},
				                   static_cast<double>(value)});
			}
		}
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

#include "metrics_registry.hpp"

#include "duckdb/common/assert.hpp"

#include <algorithm>

namespace duckdb {

namespace {

constexpr double NANOS_PER_SECOND = 1e9;

using SteadyTime = std::chrono::steady_clock::time_point;

//! The whole second of the steady clock that `time` falls in
int64_t SecondOf(SteadyTime time) {
	return std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
}

double SecondsOf(SteadyTime time) {
	return std::chrono::duration<double>(time.time_since_epoch()).count();
}

//! Whether a statement of `statement_class` is part of the summary. Transaction control (including the BEGIN and
//! COMMIT a quack client sends around remote work), PREPARE and DEALLOCATE wrap other statements, which are counted.
bool CountsAsWork(StatementClass statement_class) {
	return statement_class != StatementClass::TRANSACTION && statement_class != StatementClass::PREPARE &&
	       statement_class != StatementClass::DEALLOCATE;
}

idx_t SeriesIndex(MetricsRole role, StatementClass statement_class) {
	return static_cast<idx_t>(role) * STATEMENT_CLASS_COUNT + static_cast<idx_t>(statement_class);
}

idx_t QueriesTotalIndex(MetricsRole role, StatementClass statement_class, QueryStatus status) {
	return SeriesIndex(role, statement_class) * QUERY_STATUS_COUNT + static_cast<idx_t>(status);
}

idx_t TransactionsTotalIndex(MetricsRole role, TransactionResult result, TransactionKind kind) {
	return (static_cast<idx_t>(role) * TRANSACTION_RESULT_COUNT + static_cast<idx_t>(result)) * TRANSACTION_KIND_COUNT +
	       static_cast<idx_t>(kind);
}

} // namespace

MetricsRegistry::MetricsRegistry() : history(SecondOf(std::chrono::steady_clock::now())) {
}

void MetricsRegistry::QueryStarted(MetricsRole role) {
	active_queries[static_cast<idx_t>(role)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status,
                                    uint64_t duration_ns, SteadyTime end) {
	auto second = SecondOf(end);
	if (history.ClaimSecond(second)) {
		history.Record(second, Totals());
	}
	query_durations[SeriesIndex(role, statement_class)].Record(duration_ns);
	queries_total[QueriesTotalIndex(role, statement_class, status)].fetch_add(1, std::memory_order_relaxed);
	active_queries[static_cast<idx_t>(role)].fetch_sub(1, std::memory_order_relaxed);
}

void MetricsRegistry::TransactionFinished(MetricsRole role, TransactionResult result, TransactionKind kind) {
	transactions_total[TransactionsTotalIndex(role, result, kind)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::ConnectionOpened(MetricsRole role) {
	open_connections[static_cast<idx_t>(role)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::ConnectionClosed(MetricsRole role) {
	open_connections[static_cast<idx_t>(role)].fetch_sub(1, std::memory_order_relaxed);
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
	history.Reset(SecondOf(std::chrono::steady_clock::now()));
}

vector<MetricSample> MetricsRegistry::Collect() const {
	vector<MetricSample> samples;
	// per role: per stmt_class one counter per status plus the histogram's buckets, _sum and _count; then the two
	// gauges and one counter per transaction result and kind
	samples.reserve(METRICS_ROLE_COUNT *
	                (STATEMENT_CLASS_COUNT * (QUERY_STATUS_COUNT + LatencyHistogram::BUCKET_COUNT + 2) + 2 +
	                 TRANSACTION_RESULT_COUNT * TRANSACTION_KIND_COUNT));
	for (idx_t r = 0; r < METRICS_ROLE_COUNT; r++) {
		auto role = static_cast<MetricsRole>(r);
		string role_label(MetricsRoleToString(role));
		for (idx_t c = 0; c < STATEMENT_CLASS_COUNT; c++) {
			auto statement_class = static_cast<StatementClass>(c);
			string class_label(StatementClassToString(statement_class));
			for (idx_t s = 0; s < QUERY_STATUS_COUNT; s++) {
				auto status = static_cast<QueryStatus>(s);
				auto value =
				    queries_total[QueriesTotalIndex(role, statement_class, status)].load(std::memory_order_relaxed);
				samples.push_back({"quack_queries_total",
				                   "counter",
				                   {{"role", role_label},
				                    {"stmt_class", class_label},
				                    {"status", string(QueryStatusToString(status))}},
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
				                    {"le", string(LatencyHistogram::BucketLabel(bucket))}},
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
		samples.push_back({"quack_open_connections",
		                   "gauge",
		                   {{"role", role_label}},
		                   static_cast<double>(open_connections[r].load(std::memory_order_relaxed))});
		for (idx_t t = 0; t < TRANSACTION_RESULT_COUNT; t++) {
			auto result = static_cast<TransactionResult>(t);
			for (idx_t k = 0; k < TRANSACTION_KIND_COUNT; k++) {
				auto kind = static_cast<TransactionKind>(k);
				auto value =
				    transactions_total[TransactionsTotalIndex(role, result, kind)].load(std::memory_order_relaxed);
				samples.push_back({"quack_transactions_total",
				                   "counter",
				                   {{"role", role_label},
				                    {"result", string(TransactionResultToString(result))},
				                    {"kind", string(TransactionKindToString(kind))}},
				                   static_cast<double>(value)});
			}
		}
	}
	return samples;
}

vector<RoleSummary> MetricsRegistry::Summarize(idx_t window_seconds) const {
	D_ASSERT(window_seconds <= MetricsHistory::MAX_WINDOW_SECONDS);
	auto now = std::chrono::steady_clock::now();
	auto from_second = std::max(SecondOf(now) - static_cast<int64_t>(window_seconds), history.StartSecond());
	auto current = Totals();
	auto earlier = history.TotalsAt(from_second, current);
	// a rate over less than a second is mostly noise
	auto seconds = std::max(SecondsOf(now) - static_cast<double>(from_second), 1.0);

	vector<RoleSummary> summaries;
	summaries.reserve(METRICS_ROLE_COUNT);
	for (idx_t r = 0; r < METRICS_ROLE_COUNT; r++) {
		summaries.push_back({static_cast<MetricsRole>(r), seconds, current[r].Since(earlier[r]),
		                     active_queries[r].load(std::memory_order_relaxed),
		                     open_connections[r].load(std::memory_order_relaxed)});
	}
	return summaries;
}

MetricsTotals MetricsRegistry::Totals() const {
	MetricsTotals totals;
	for (idx_t r = 0; r < METRICS_ROLE_COUNT; r++) {
		auto role = static_cast<MetricsRole>(r);
		auto &role_totals = totals[r];
		for (idx_t c = 0; c < STATEMENT_CLASS_COUNT; c++) {
			auto statement_class = static_cast<StatementClass>(c);
			if (!CountsAsWork(statement_class)) {
				continue;
			}
			auto ok = queries_total[QueriesTotalIndex(role, statement_class, QueryStatus::OK)].load(
			    std::memory_order_relaxed);
			auto errors = queries_total[QueriesTotalIndex(role, statement_class, QueryStatus::ERROR)].load(
			    std::memory_order_relaxed);
			role_totals.queries += ok + errors;
			role_totals.errors += errors;

			auto &histogram = query_durations[SeriesIndex(role, statement_class)];
			auto counts = histogram.BucketCounts();
			for (idx_t bucket = 0; bucket < LatencyHistogram::BUCKET_COUNT; bucket++) {
				role_totals.buckets[bucket] += counts[bucket];
			}
			role_totals.duration_ns += histogram.SumNanos();
		}
		role_totals.read_commits =
		    transactions_total[TransactionsTotalIndex(role, TransactionResult::COMMIT, TransactionKind::READ)].load(
		        std::memory_order_relaxed);
		role_totals.write_commits =
		    transactions_total[TransactionsTotalIndex(role, TransactionResult::COMMIT, TransactionKind::WRITE)].load(
		        std::memory_order_relaxed);
	}
	return totals;
}

} // namespace duckdb

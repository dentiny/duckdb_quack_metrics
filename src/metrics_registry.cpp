#include "metrics_registry.hpp"

#include "duckdb/common/assert.hpp"

#include <algorithm>

namespace duckdb {

namespace {

constexpr double NANOS_PER_SECOND = 1e9;

using SteadyTime = std::chrono::steady_clock::time_point;

//! Position of a label value in the arrays of MetricsRegistry
template <class LABEL>
constexpr idx_t Index(LABEL value) {
	return static_cast<idx_t>(value);
}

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

} // namespace

MetricsRegistry::MetricsRegistry() : history(SecondOf(std::chrono::steady_clock::now())) {
}

void MetricsRegistry::QueryStarted(MetricsRole role) {
	roles[Index(role)].active_queries.fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::QueryFinished(MetricsRole role, StatementClass statement_class, QueryStatus status,
                                    uint64_t duration_ns, SteadyTime end) {
	auto second = SecondOf(end);
	if (history.ClaimSecond(second)) {
		history.Record(second, Totals());
	}
	auto &metrics = roles[Index(role)];
	metrics.query_durations[Index(statement_class)].Record(duration_ns);
	metrics.queries_total[Index(statement_class)][Index(status)].fetch_add(1, std::memory_order_relaxed);
	metrics.active_queries.fetch_sub(1, std::memory_order_relaxed);
}

void MetricsRegistry::TransactionFinished(MetricsRole role, TransactionResult result, TransactionKind kind) {
	roles[Index(role)].transactions_total[Index(result)][Index(kind)].fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::ConnectionOpened(MetricsRole role) {
	roles[Index(role)].open_connections.fetch_add(1, std::memory_order_relaxed);
}

void MetricsRegistry::ConnectionClosed(MetricsRole role) {
	roles[Index(role)].open_connections.fetch_sub(1, std::memory_order_relaxed);
}

void MetricsRegistry::Reset() {
	for (auto &metrics : roles) {
		for (auto &by_status : metrics.queries_total) {
			for (auto &counter : by_status) {
				counter.store(0, std::memory_order_relaxed);
			}
		}
		for (auto &histogram : metrics.query_durations) {
			histogram.Reset();
		}
		for (auto &by_kind : metrics.transactions_total) {
			for (auto &counter : by_kind) {
				counter.store(0, std::memory_order_relaxed);
			}
		}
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
		auto &metrics = roles[r];
		string role_label(MetricsRoleToString(static_cast<MetricsRole>(r)));
		for (idx_t c = 0; c < STATEMENT_CLASS_COUNT; c++) {
			string class_label(StatementClassToString(static_cast<StatementClass>(c)));
			for (idx_t s = 0; s < QUERY_STATUS_COUNT; s++) {
				samples.push_back({"quack_queries_total",
				                   "counter",
				                   {{"role", role_label},
				                    {"stmt_class", class_label},
				                    {"status", string(QueryStatusToString(static_cast<QueryStatus>(s)))}},
				                   static_cast<double>(metrics.queries_total[c][s].load(std::memory_order_relaxed))});
			}

			auto &histogram = metrics.query_durations[c];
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
		                   static_cast<double>(metrics.active_queries.load(std::memory_order_relaxed))});
		samples.push_back({"quack_open_connections",
		                   "gauge",
		                   {{"role", role_label}},
		                   static_cast<double>(metrics.open_connections.load(std::memory_order_relaxed))});
		for (idx_t t = 0; t < TRANSACTION_RESULT_COUNT; t++) {
			string result_label(TransactionResultToString(static_cast<TransactionResult>(t)));
			for (idx_t k = 0; k < TRANSACTION_KIND_COUNT; k++) {
				samples.push_back(
				    {"quack_transactions_total",
				     "counter",
				     {{"role", role_label},
				      {"result", result_label},
				      {"kind", string(TransactionKindToString(static_cast<TransactionKind>(k)))}},
				     static_cast<double>(metrics.transactions_total[t][k].load(std::memory_order_relaxed))});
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
		                     roles[r].active_queries.load(std::memory_order_relaxed),
		                     roles[r].open_connections.load(std::memory_order_relaxed)});
	}
	return summaries;
}

MetricsTotals MetricsRegistry::Totals() const {
	MetricsTotals totals;
	for (idx_t r = 0; r < METRICS_ROLE_COUNT; r++) {
		auto &metrics = roles[r];
		auto &role_totals = totals[r];
		for (idx_t c = 0; c < STATEMENT_CLASS_COUNT; c++) {
			if (!CountsAsWork(static_cast<StatementClass>(c))) {
				continue;
			}
			auto &by_status = metrics.queries_total[c];
			auto errors = by_status[Index(QueryStatus::ERROR)].load(std::memory_order_relaxed);
			role_totals.queries += by_status[Index(QueryStatus::OK)].load(std::memory_order_relaxed) + errors;
			role_totals.errors += errors;

			auto &histogram = metrics.query_durations[c];
			auto counts = histogram.BucketCounts();
			for (idx_t bucket = 0; bucket < LatencyHistogram::BUCKET_COUNT; bucket++) {
				role_totals.buckets[bucket] += counts[bucket];
			}
			role_totals.duration_ns += histogram.SumNanos();
		}
		auto &commits = metrics.transactions_total[Index(TransactionResult::COMMIT)];
		role_totals.read_commits = commits[Index(TransactionKind::READ)].load(std::memory_order_relaxed);
		role_totals.write_commits = commits[Index(TransactionKind::WRITE)].load(std::memory_order_relaxed);
	}
	return totals;
}

} // namespace duckdb

#include "metrics_history.hpp"

#include "duckdb/common/assert.hpp"

namespace duckdb {

namespace {

//! `later - earlier`, or 0 if a reset made the counter go back
uint64_t Delta(uint64_t later, uint64_t earlier) {
	return later >= earlier ? later - earlier : 0;
}

} // namespace

RoleTotals RoleTotals::Since(const RoleTotals &earlier) const {
	RoleTotals result;
	result.queries = Delta(queries, earlier.queries);
	result.errors = Delta(errors, earlier.errors);
	for (idx_t bucket = 0; bucket < LatencyHistogram::BUCKET_COUNT; bucket++) {
		result.buckets[bucket] = Delta(buckets[bucket], earlier.buckets[bucket]);
	}
	result.duration_ns = Delta(duration_ns, earlier.duration_ns);
	result.read_commits = Delta(read_commits, earlier.read_commits);
	result.write_commits = Delta(write_commits, earlier.write_commits);
	return result;
}

uint64_t RoleTotals::DurationCount() const {
	uint64_t count = 0;
	for (auto bucket_count : buckets) {
		count += bucket_count;
	}
	return count;
}

double RoleTotals::QuantileNanos(double quantile) const {
	auto count = DurationCount();
	D_ASSERT(count > 0);
	auto rank = quantile * static_cast<double>(count);
	uint64_t below = 0;
	for (idx_t bucket = 0; bucket < LatencyHistogram::BUCKET_COUNT - 1; bucket++) {
		auto in_bucket = buckets[bucket];
		if (in_bucket > 0 && static_cast<double>(below + in_bucket) >= rank) {
			double lower = bucket == 0 ? 0 : static_cast<double>(LatencyHistogram::BucketBoundNanos(bucket - 1));
			double upper = static_cast<double>(LatencyHistogram::BucketBoundNanos(bucket));
			return lower + (upper - lower) * (rank - static_cast<double>(below)) / static_cast<double>(in_bucket);
		}
		below += in_bucket;
	}
	return static_cast<double>(LatencyHistogram::BucketBoundNanos(LatencyHistogram::BUCKET_COUNT - 2));
}

MetricsHistory::MetricsHistory(int64_t second) : last_second(second), start_second(second) {
	Reset(second);
}

bool MetricsHistory::ClaimSecond(int64_t second) {
	auto last = last_second.load(std::memory_order_relaxed);
	return second > last && last_second.compare_exchange_strong(last, second, std::memory_order_relaxed);
}

void MetricsHistory::Record(int64_t second, const MetricsTotals &totals) {
	lock_guard<mutex> guard(lock);
	auto &slot = snapshots[static_cast<idx_t>(second) % SLOT_COUNT];
	slot.second = second;
	slot.totals = totals;
}

void MetricsHistory::Reset(int64_t second) {
	lock_guard<mutex> guard(lock);
	for (auto &slot : snapshots) {
		slot.second = -1;
	}
	auto &slot = snapshots[static_cast<idx_t>(second) % SLOT_COUNT];
	slot.second = second;
	slot.totals = MetricsTotals();
	start_second = second;
	last_second.store(second, std::memory_order_relaxed);
}

MetricsTotals MetricsHistory::TotalsAt(int64_t second, const MetricsTotals &current) const {
	lock_guard<mutex> guard(lock);
	const Snapshot *earliest = nullptr;
	for (auto &slot : snapshots) {
		if (slot.second >= second && (!earliest || slot.second < earliest->second)) {
			earliest = &slot;
		}
	}
	return earliest ? earliest->totals : current;
}

int64_t MetricsHistory::StartSecond() const {
	lock_guard<mutex> guard(lock);
	return start_second;
}

} // namespace duckdb

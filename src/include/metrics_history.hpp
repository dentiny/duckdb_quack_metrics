#pragma once

#include "latency_histogram.hpp"
#include "metrics_labels.hpp"

#include "duckdb/common/array.hpp"
#include "duckdb/common/atomic.hpp"
#include "duckdb/common/mutex.hpp"

#include <cstdint>

namespace duckdb {

//! The running totals a summary of one role is computed from
struct RoleTotals {
	//! Statements that do work: every statement but transaction control, PREPARE and DEALLOCATE
	uint64_t queries = 0;
	uint64_t errors = 0;
	//! Durations of those statements per LatencyHistogram bucket, not cumulative
	array<uint64_t, LatencyHistogram::BUCKET_COUNT> buckets {};
	uint64_t duration_ns = 0;
	uint64_t read_commits = 0;
	uint64_t write_commits = 0;

	//! What happened between `earlier` and these totals
	RoleTotals Since(const RoleTotals &earlier) const;
	//! Number of durations in the buckets
	uint64_t DurationCount() const;
	//! Estimated `quantile` of the durations, interpolated linearly within its bucket like Prometheus'
	//! histogram_quantile. Durations past the last finite bound are reported as that bound. Meaningless without
	//! durations.
	double QuantileNanos(double quantile) const;
};

using MetricsTotals = array<RoleTotals, METRICS_ROLE_COUNT>;

//! Snapshots of the totals at the start of every second in which a statement finished, which tells the totals at any
//! second of the last MAX_WINDOW_SECONDS: a second without a snapshot saw no statement finish, so its totals are those
//! of the next snapshot, or the current ones if there is none.
class MetricsHistory {
public:
	static constexpr idx_t MAX_WINDOW_SECONDS = 300;

	//! Starts with zero totals at `second`
	explicit MetricsHistory(int64_t second);

	//! Whether `second` is later than every second claimed so far. True for one caller per second, which must then
	//! Record the totals from before its statement. One relaxed load when the second is not new.
	bool ClaimSecond(int64_t second);
	void Record(int64_t second, const MetricsTotals &totals);
	//! Forgets every snapshot; the totals restart from zero at `second`
	void Reset(int64_t second);

	//! The totals at the start of `second`, given the `current` ones. `second` must be within MAX_WINDOW_SECONDS of
	//! now and not before StartSecond.
	MetricsTotals TotalsAt(int64_t second, const MetricsTotals &current) const;
	//! The second the totals started from zero
	int64_t StartSecond() const;

private:
	//! A window spans MAX_WINDOW_SECONDS plus the current second
	static constexpr idx_t SLOT_COUNT = MAX_WINDOW_SECONDS + 2;

	struct Snapshot {
		//! -1 when the slot is empty
		int64_t second = -1;
		MetricsTotals totals;
	};

	atomic<int64_t> last_second;
	mutable mutex lock;
	int64_t start_second;
	//! The snapshot of second s is at s % SLOT_COUNT, until a second SLOT_COUNT later replaces it
	array<Snapshot, SLOT_COUNT> snapshots;
};

} // namespace duckdb

#pragma once

#include "duckdb/common/array.hpp"
#include "duckdb/common/atomic.hpp"
#include "duckdb/common/typedefs.hpp"

#include <cstdint>
#include <string_view>

namespace duckdb {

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
	static std::string_view BucketLabel(idx_t bucket);
	//! Upper bound of a bucket other than +Inf, in nanoseconds
	static uint64_t BucketBoundNanos(idx_t bucket);

private:
	array<atomic<uint64_t>, BUCKET_COUNT> buckets {};
	atomic<uint64_t> sum_ns {0};
};

} // namespace duckdb

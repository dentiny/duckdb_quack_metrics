#include "latency_histogram.hpp"

#include "duckdb/common/assert.hpp"

namespace duckdb {

namespace {

//! Upper bounds of the buckets except +Inf: 0.0005, 0.001, 0.0025, 0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1, 2.5,
//! 5, 10, 30 and 60 seconds
constexpr uint64_t BUCKET_BOUNDS_NS[] = {
    500000ULL,     1000000ULL,     2500000ULL,     5000000ULL,     10000000ULL,   25000000ULL,
    50000000ULL,   100000000ULL,   250000000ULL,   500000000ULL,   1000000000ULL, 2500000000ULL,
    5000000000ULL, 10000000000ULL, 30000000000ULL, 60000000000ULL,
};

constexpr std::string_view BUCKET_LABELS[] = {"0.0005", "0.001", "0.0025", "0.005", "0.01", "0.025",
                                              "0.05",   "0.1",   "0.25",   "0.5",   "1",    "2.5",
                                              "5",      "10",    "30",     "60",    "+Inf"};

static_assert(sizeof(BUCKET_BOUNDS_NS) / sizeof(BUCKET_BOUNDS_NS[0]) + 1 == LatencyHistogram::BUCKET_COUNT,
              "one bound per bucket except +Inf");
static_assert(sizeof(BUCKET_LABELS) / sizeof(BUCKET_LABELS[0]) == LatencyHistogram::BUCKET_COUNT,
              "one label per bucket");

} // namespace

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

std::string_view LatencyHistogram::BucketLabel(idx_t bucket) {
	return BUCKET_LABELS[bucket];
}

uint64_t LatencyHistogram::BucketBoundNanos(idx_t bucket) {
	D_ASSERT(bucket < BUCKET_COUNT - 1);
	return BUCKET_BOUNDS_NS[bucket];
}

} // namespace duckdb

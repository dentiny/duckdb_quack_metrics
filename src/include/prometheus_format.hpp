#pragma once

#include "metrics_registry.hpp"

namespace duckdb {

//! Renders samples in the Prometheus text exposition format 0.0.4: a `# HELP` and `# TYPE` header per metric, then all
//! of its series. The series of a metric need not be adjacent in `samples`; their relative order is kept.
string RenderPrometheusText(const vector<MetricSample> &samples);

} // namespace duckdb

#pragma once

namespace duckdb {

class ExtensionLoader;

//! Registers quack_metrics_track_current_connection(), quack_metrics_stats() and quack_metrics_reset()
void RegisterMetricsFunctions(ExtensionLoader &loader);

} // namespace duckdb

#pragma once

#include "metrics_registry.hpp"

#include "duckdb/common/shared_ptr.hpp"
#include "duckdb/planner/extension_callback.hpp"

namespace duckdb {

//! Owns the metrics registry of a database, so that it lives as long as the database, and attaches a
//! QueryMetricsState to every connection opened after quack_metrics is loaded
class MetricsCallback : public ExtensionCallback {
public:
	void OnConnectionOpened(ClientContext &context) override;
	void OnConnectionClosed(ClientContext &context) override;

	static void Register(DatabaseInstance &db);
	static shared_ptr<MetricsRegistry> GetRegistry(ClientContext &context);

private:
	shared_ptr<MetricsRegistry> registry = make_shared_ptr<MetricsRegistry>();
};

} // namespace duckdb

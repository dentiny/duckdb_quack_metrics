#include "metrics_callback.hpp"

#include "query_metrics_state.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"

namespace duckdb {

// Both run with the ConnectionManager lock held, so they must not reach for other connections.
void MetricsCallback::OnConnectionOpened(ClientContext &context) {
	context.registered_state->Insert(QueryMetricsState::KEY, make_shared_ptr<QueryMetricsState>(registry));
}

void MetricsCallback::OnConnectionClosed(ClientContext &context) {
	auto state = context.registered_state->Get<QueryMetricsState>(QueryMetricsState::KEY);
	if (state) {
		state->ConnectionClosed();
	}
}

void MetricsCallback::Register(DatabaseInstance &db) {
	ExtensionCallback::Register(DBConfig::GetConfig(db), make_shared_ptr<MetricsCallback>());
}

shared_ptr<MetricsRegistry> MetricsCallback::GetRegistry(ClientContext &context) {
	for (auto &callback : ExtensionCallback::Iterate(context)) {
		auto metrics_callback = dynamic_cast<MetricsCallback *>(callback.get());
		if (metrics_callback) {
			return metrics_callback->registry;
		}
	}
	throw InternalException("quack_metrics is loaded but its metrics registry is not registered");
}

} // namespace duckdb

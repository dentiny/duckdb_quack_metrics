#include "metrics_callback.hpp"

#include "query_metrics_state.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/main/connection_manager.hpp"

namespace duckdb {

// Both run with the ConnectionManager lock held, so they must not reach for other connections.
void MetricsCallback::OnConnectionOpened(ClientContext &context) {
	context.registered_state->Insert(string(QueryMetricsState::KEY),
	                                 make_shared_ptr<QueryMetricsState>(registry, /*detect_quack_session=*/true));
}

void MetricsCallback::OnConnectionClosed(ClientContext &context) {
	auto state = context.registered_state->Get<QueryMetricsState>(string(QueryMetricsState::KEY));
	// runs in ~Connection, so a missing state cannot throw
	D_ASSERT(state);
	if (state) {
		state->ConnectionClosed();
	}
}

void MetricsCallback::Register(DatabaseInstance &db) {
	auto callback = make_shared_ptr<MetricsCallback>();
	ExtensionCallback::Register(DBConfig::GetConfig(db), callback);
	// Registered first, so a connection that opens meanwhile gets its state from OnConnectionOpened and Insert keeps
	// it. The connections already open, like the one loading quack_metrics, are only tracked once they opt in.
	for (auto &context : ConnectionManager::Get(db).GetConnectionList()) {
		context->registered_state->Insert(
		    string(QueryMetricsState::KEY),
		    make_shared_ptr<QueryMetricsState>(callback->registry, /*detect_quack_session=*/false));
	}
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

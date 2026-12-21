#include "query_metrics_state.hpp"

#include "duckdb/common/error_data.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/transaction/meta_transaction.hpp"

namespace duckdb {

QueryMetricsState::QueryMetricsState(shared_ptr<MetricsRegistry> registry_p, bool detect_quack_session)
    : registry(std::move(registry_p)), tracking(detect_quack_session ? Tracking::UNDECIDED : Tracking::UNTRACKED) {
}

void QueryMetricsState::Track(MetricsRole role_p) {
	if (tracking == Tracking::TRACKED) {
		if (role == role_p) {
			return;
		}
		registry->ConnectionClosed(role);
	}
	tracking = Tracking::TRACKED;
	role = role_p;
	registry->ConnectionOpened(role);
}

void QueryMetricsState::ConnectionClosed() {
	if (tracking == Tracking::TRACKED) {
		registry->ConnectionClosed(role);
	}
	tracking = Tracking::UNTRACKED;
}

bool QueryMetricsState::IsTracked(ClientContext &context) {
	if (tracking == Tracking::UNDECIDED) {
		if (context.registered_state->Get<ClientContextState>(QUACK_SESSION_STATE_KEY)) {
			Track(MetricsRole::SERVER);
		} else {
			tracking = Tracking::UNTRACKED;
		}
	}
	return tracking == Tracking::TRACKED;
}

void QueryMetricsState::QueryBegin(ClientContext &context) {
	if (!IsTracked(context)) {
		return;
	}
	auto &query = context.GetCurrentQuery();
	query_class = ClassifyStatement(query.c_str(), query.size());
	query_role = role;
	query_start = std::chrono::steady_clock::now();
	in_query = true;
	registry->QueryStarted(query_role);
}

void QueryMetricsState::QueryEnd(ClientContext &context, optional_ptr<ErrorData> error) {
	if (!in_query) {
		return;
	}
	in_query = false;
	auto elapsed = std::chrono::steady_clock::now() - query_start;
	auto duration_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
	auto status = error && error->HasError() ? QueryStatus::ERROR : QueryStatus::OK;
	registry->QueryFinished(query_role, query_class, status, static_cast<uint64_t>(duration_ns));
}

void QueryMetricsState::TransactionBegin(MetaTransaction &transaction, ClientContext &context) {
	if (!IsTracked(context)) {
		return;
	}
	transaction_role = role;
	in_transaction = true;
}

void QueryMetricsState::TransactionCommit(MetaTransaction &transaction, ClientContext &context) {
	TransactionFinished(transaction, TransactionResult::COMMIT);
}

void QueryMetricsState::TransactionRollback(MetaTransaction &transaction, ClientContext &context,
                                            optional_ptr<ErrorData> error) {
	TransactionFinished(transaction, TransactionResult::ROLLBACK);
}

void QueryMetricsState::TransactionFinished(MetaTransaction &transaction, TransactionResult result) {
	if (!in_transaction) {
		return;
	}
	in_transaction = false;
	auto kind = transaction.ModifiedDatabase() ? TransactionKind::WRITE : TransactionKind::READ;
	registry->TransactionFinished(transaction_role, result, kind);
}

} // namespace duckdb

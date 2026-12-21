#include "query_metrics_state.hpp"

#include "duckdb/common/error_data.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/transaction/meta_transaction.hpp"

namespace duckdb {

QueryMetricsState::QueryMetricsState(shared_ptr<MetricsRegistry> registry_p, MetricsRole role_p)
    : registry(std::move(registry_p)), role(role_p) {
}

void QueryMetricsState::SetRole(MetricsRole role_p) {
	role = role_p;
}

void QueryMetricsState::QueryBegin(ClientContext &context) {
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

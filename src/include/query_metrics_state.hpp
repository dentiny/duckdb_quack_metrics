#pragma once

#include "metrics_registry.hpp"
#include "statement_class.hpp"

#include "duckdb/main/client_context_state.hpp"

#include <chrono>

namespace duckdb {

//! Records every statement and transaction of one tracked connection into the registry of its database
class QueryMetricsState : public ClientContextState {
public:
	//! Key of this state in ClientContext::registered_state
	static constexpr const char *KEY = "quack_metrics";

	QueryMetricsState(shared_ptr<MetricsRegistry> registry, MetricsRole role);

	void SetRole(MetricsRole role);

	using ClientContextState::QueryEnd;
	void QueryBegin(ClientContext &context) override;
	void QueryEnd(ClientContext &context, optional_ptr<ErrorData> error) override;

	using ClientContextState::TransactionRollback;
	void TransactionBegin(MetaTransaction &transaction, ClientContext &context) override;
	void TransactionCommit(MetaTransaction &transaction, ClientContext &context) override;
	void TransactionRollback(MetaTransaction &transaction, ClientContext &context,
	                         optional_ptr<ErrorData> error) override;

private:
	void TransactionFinished(MetaTransaction &transaction, TransactionResult result);

	shared_ptr<MetricsRegistry> registry;
	MetricsRole role;

	//! Whether QueryBegin ran for the current query. A state registered while a query runs only sees its QueryEnd.
	bool in_query = false;
	//! Taken at QueryBegin, so that the query is recorded under the role it started with
	MetricsRole query_role = MetricsRole::CLIENT;
	StatementClass query_class = StatementClass::OTHER;
	std::chrono::steady_clock::time_point query_start;

	//! Whether TransactionBegin ran for the current transaction. In autocommit mode the transaction of the call that
	//! registers this state began before it.
	bool in_transaction = false;
	//! Taken at TransactionBegin, like query_role
	MetricsRole transaction_role = MetricsRole::CLIENT;
};

} // namespace duckdb

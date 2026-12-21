#pragma once

#include "metrics_registry.hpp"
#include "statement_class.hpp"

#include "duckdb/common/shared_ptr.hpp"
#include "duckdb/main/client_context_state.hpp"

#include <chrono>

namespace duckdb {

//! Key of the QuackSessionState that quack registers on the context of every server-side session it opens
constexpr const char *QUACK_SESSION_STATE_KEY = "quack_session";

//! Records every statement and transaction of one tracked connection into the registry of its database
class QueryMetricsState : public ClientContextState {
public:
	//! Key of this state in ClientContext::registered_state
	static constexpr const char *KEY = "quack_metrics";

	//! The connection is tracked as a server if it turns out to be a quack session, and not tracked otherwise. quack
	//! registers its session state after the connection opens, so this is decided at the first transaction or query.
	explicit QueryMetricsState(shared_ptr<MetricsRegistry> registry);

	//! Tracks the connection under `role`, from its next transaction and query on
	void Track(MetricsRole role);
	//! Called when the connection closes
	void ConnectionClosed();

	using ClientContextState::QueryEnd;
	void QueryBegin(ClientContext &context) override;
	void QueryEnd(ClientContext &context, optional_ptr<ErrorData> error) override;

	using ClientContextState::TransactionRollback;
	void TransactionBegin(MetaTransaction &transaction, ClientContext &context) override;
	void TransactionCommit(MetaTransaction &transaction, ClientContext &context) override;
	void TransactionRollback(MetaTransaction &transaction, ClientContext &context,
	                         optional_ptr<ErrorData> error) override;

private:
	enum class Tracking : uint8_t { UNDECIDED, TRACKED, UNTRACKED };

	//! Decides an UNDECIDED connection, then returns whether it is tracked
	bool IsTracked(ClientContext &context);
	void TransactionFinished(MetaTransaction &transaction, TransactionResult result);

	shared_ptr<MetricsRegistry> registry;
	Tracking tracking = Tracking::UNDECIDED;
	//! Only meaningful when TRACKED
	MetricsRole role = MetricsRole::CLIENT;

	//! Whether QueryBegin recorded the current query. A connection that becomes tracked while a query runs only sees
	//! its QueryEnd.
	bool in_query = false;
	//! Taken at QueryBegin, so that the query is recorded under the role it started with
	MetricsRole query_role = MetricsRole::CLIENT;
	StatementClass query_class = StatementClass::OTHER;
	std::chrono::steady_clock::time_point query_start;

	//! Whether TransactionBegin recorded the current transaction, like in_query
	bool in_transaction = false;
	//! Taken at TransactionBegin, like query_role
	MetricsRole transaction_role = MetricsRole::CLIENT;
};

} // namespace duckdb

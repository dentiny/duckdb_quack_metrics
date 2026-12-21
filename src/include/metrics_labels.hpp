#pragma once

#include "duckdb/common/string.hpp"
#include "duckdb/common/typedefs.hpp"

#include <cstdint>
#include <string_view>

namespace duckdb {

//! The side of quack a tracked connection is on. The values of the `role` metric label.
enum class MetricsRole : uint8_t {
	SERVER,
	CLIENT,
	//! Number of roles, not a role
	COUNT
};

constexpr idx_t METRICS_ROLE_COUNT = static_cast<idx_t>(MetricsRole::COUNT);

std::string_view MetricsRoleToString(MetricsRole role);
//! Parses a `role` argument, case-insensitively. Throws InvalidInputException for anything but server or client.
MetricsRole MetricsRoleFromString(const string &role);

//! How a query ended. The values of the `status` metric label.
enum class QueryStatus : uint8_t {
	OK,
	ERROR,
	//! Number of statuses, not a status
	COUNT
};

constexpr idx_t QUERY_STATUS_COUNT = static_cast<idx_t>(QueryStatus::COUNT);

std::string_view QueryStatusToString(QueryStatus status);

//! How a transaction ended. The values of the `result` metric label.
enum class TransactionResult : uint8_t {
	COMMIT,
	ROLLBACK,
	//! Number of results, not a result
	COUNT
};

constexpr idx_t TRANSACTION_RESULT_COUNT = static_cast<idx_t>(TransactionResult::COUNT);

std::string_view TransactionResultToString(TransactionResult result);

//! Whether a transaction wrote to an attached database. The values of the `kind` metric label. Writes to temporary
//! objects only are private to the connection and count as read.
enum class TransactionKind : uint8_t {
	READ,
	WRITE,
	//! Number of kinds, not a kind
	COUNT
};

constexpr idx_t TRANSACTION_KIND_COUNT = static_cast<idx_t>(TransactionKind::COUNT);

std::string_view TransactionKindToString(TransactionKind kind);

} // namespace duckdb

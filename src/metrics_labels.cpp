#include "metrics_labels.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"

namespace duckdb {

std::string_view MetricsRoleToString(MetricsRole role) {
	switch (role) {
	case MetricsRole::SERVER:
		return "server";
	case MetricsRole::CLIENT:
		return "client";
	case MetricsRole::COUNT:
		break;
	}
	throw InternalException("Unknown MetricsRole %d", static_cast<int>(role));
}

MetricsRole MetricsRoleFromString(const string &role) {
	auto lower = StringUtil::Lower(role);
	if (lower == "server") {
		return MetricsRole::SERVER;
	}
	if (lower == "client") {
		return MetricsRole::CLIENT;
	}
	throw InvalidInputException("role must be 'server' or 'client', not '%s'", role);
}

std::string_view QueryStatusToString(QueryStatus status) {
	switch (status) {
	case QueryStatus::OK:
		return "ok";
	case QueryStatus::ERROR:
		return "error";
	case QueryStatus::COUNT:
		break;
	}
	throw InternalException("Unknown QueryStatus %d", static_cast<int>(status));
}

std::string_view TransactionResultToString(TransactionResult result) {
	switch (result) {
	case TransactionResult::COMMIT:
		return "commit";
	case TransactionResult::ROLLBACK:
		return "rollback";
	case TransactionResult::COUNT:
		break;
	}
	throw InternalException("Unknown TransactionResult %d", static_cast<int>(result));
}

std::string_view TransactionKindToString(TransactionKind kind) {
	switch (kind) {
	case TransactionKind::READ:
		return "read";
	case TransactionKind::WRITE:
		return "write";
	case TransactionKind::COUNT:
		break;
	}
	throw InternalException("Unknown TransactionKind %d", static_cast<int>(kind));
}

} // namespace duckdb

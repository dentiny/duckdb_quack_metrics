#pragma once

#include "duckdb/common/typedefs.hpp"

#include <cstdint>
#include <string_view>

namespace duckdb {

//! Coarse kind of a statement, decided by its first keyword. The values of the `stmt_class` metric label.
enum class StatementClass : uint8_t {
	SELECT,
	INSERT,
	UPDATE,
	DELETE,
	DDL,
	TRANSACTION,
	PREPARE,
	EXECUTE,
	DEALLOCATE,
	COPY,
	OTHER,
	//! Number of classes, not a class
	COUNT
};

constexpr idx_t STATEMENT_CLASS_COUNT = static_cast<idx_t>(StatementClass::COUNT);

//! Classifies `sql` by its first keyword, after leading whitespace, comments and opening parentheses. Runs on every
//! query, so it must not allocate.
StatementClass ClassifyStatement(std::string_view sql);

//! The `stmt_class` label value, e.g. "select".
std::string_view StatementClassToString(StatementClass statement_class);

} // namespace duckdb

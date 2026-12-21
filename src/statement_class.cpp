#include "statement_class.hpp"

#include "sql_util.hpp"

#include "duckdb/common/exception.hpp"

namespace duckdb {

namespace {

struct KeywordClass {
	//! Upper case
	std::string_view keyword;
	StatementClass statement_class;
};

// clang-format off
constexpr KeywordClass KEYWORD_CLASSES[] = {
    {"SELECT", StatementClass::SELECT},
    {"WITH", StatementClass::SELECT},
    {"FROM", StatementClass::SELECT},
    {"VALUES", StatementClass::SELECT},
    {"TABLE", StatementClass::SELECT},
    {"SUMMARIZE", StatementClass::SELECT},
    {"DESCRIBE", StatementClass::SELECT},
    {"SHOW", StatementClass::SELECT},
    {"PIVOT", StatementClass::SELECT},
    {"UNPIVOT", StatementClass::SELECT},
    {"INSERT", StatementClass::INSERT},
    {"UPDATE", StatementClass::UPDATE},
    {"DELETE", StatementClass::DELETE},
    {"TRUNCATE", StatementClass::DELETE},
    {"CREATE", StatementClass::DDL},
    {"DROP", StatementClass::DDL},
    {"ALTER", StatementClass::DDL},
    {"BEGIN", StatementClass::TRANSACTION},
    {"START", StatementClass::TRANSACTION},
    {"COMMIT", StatementClass::TRANSACTION},
    {"END", StatementClass::TRANSACTION},
    {"ROLLBACK", StatementClass::TRANSACTION},
    {"ABORT", StatementClass::TRANSACTION},
    {"PREPARE", StatementClass::PREPARE},
    {"EXECUTE", StatementClass::EXECUTE},
    {"DEALLOCATE", StatementClass::DEALLOCATE},
    {"COPY", StatementClass::COPY},
    {"EXPORT", StatementClass::COPY},
    {"IMPORT", StatementClass::COPY},
};
// clang-format on

} // namespace

StatementClass ClassifyStatement(std::string_view sql) {
	auto start = SqlUtil::SkipToFirstKeyword(sql);
	auto end = SqlUtil::WordEnd(sql, start);
	if (end == start) {
		return StatementClass::OTHER;
	}
	auto word = sql.substr(start, end - start);
	for (auto &entry : KEYWORD_CLASSES) {
		if (SqlUtil::IsKeyword(word, entry.keyword)) {
			return entry.statement_class;
		}
	}
	return StatementClass::OTHER;
}

std::string_view StatementClassToString(StatementClass statement_class) {
	switch (statement_class) {
	case StatementClass::SELECT:
		return "select";
	case StatementClass::INSERT:
		return "insert";
	case StatementClass::UPDATE:
		return "update";
	case StatementClass::DELETE:
		return "delete";
	case StatementClass::DDL:
		return "ddl";
	case StatementClass::TRANSACTION:
		return "transaction";
	case StatementClass::PREPARE:
		return "prepare";
	case StatementClass::EXECUTE:
		return "execute";
	case StatementClass::DEALLOCATE:
		return "deallocate";
	case StatementClass::COPY:
		return "copy";
	case StatementClass::OTHER:
		return "other";
	case StatementClass::COUNT:
		break;
	}
	throw InternalException("Unknown StatementClass %d", static_cast<int>(statement_class));
}

} // namespace duckdb

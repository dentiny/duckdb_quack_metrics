#include "statement_class.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"

namespace duckdb {

namespace {

struct KeywordClass {
	//! Upper case
	const char *keyword;
	StatementClass statement_class;
};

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

bool HasPrefixAt(const char *sql, idx_t size, idx_t pos, char first, char second) {
	return pos + 1 < size && sql[pos] == first && sql[pos + 1] == second;
}

//! Position of the first character that is not whitespace, part of a comment or an opening parenthesis
idx_t SkipToFirstKeyword(const char *sql, idx_t size) {
	idx_t pos = 0;
	while (pos < size) {
		if (StringUtil::CharacterIsSpace(sql[pos]) || sql[pos] == '(') {
			pos++;
		} else if (HasPrefixAt(sql, size, pos, '-', '-')) {
			while (pos < size && sql[pos] != '\n') {
				pos++;
			}
		} else if (HasPrefixAt(sql, size, pos, '/', '*')) {
			// block comments nest, as in DuckDB's tokenizer; an unterminated one runs to the end
			idx_t depth = 0;
			do {
				if (HasPrefixAt(sql, size, pos, '/', '*')) {
					depth++;
					pos += 2;
				} else if (HasPrefixAt(sql, size, pos, '*', '/')) {
					depth--;
					pos += 2;
				} else {
					pos++;
				}
			} while (pos < size && depth > 0);
		} else {
			break;
		}
	}
	return pos;
}

bool IsWordCharacter(char c) {
	return StringUtil::CharacterIsAlphaNumeric(c) || c == '_';
}

//! Whether `word` (of `length` characters, any case) is `keyword`
bool MatchesKeyword(const char *keyword, const char *word, idx_t length) {
	for (idx_t i = 0; i < length; i++) {
		if (keyword[i] == '\0' || keyword[i] != StringUtil::CharacterToUpper(word[i])) {
			return false;
		}
	}
	return keyword[length] == '\0';
}

} // namespace

StatementClass ClassifyStatement(const char *sql, idx_t size) {
	auto start = SkipToFirstKeyword(sql, size);
	auto end = start;
	while (end < size && IsWordCharacter(sql[end])) {
		end++;
	}
	if (end == start) {
		return StatementClass::OTHER;
	}
	for (auto &entry : KEYWORD_CLASSES) {
		if (MatchesKeyword(entry.keyword, sql + start, end - start)) {
			return entry.statement_class;
		}
	}
	return StatementClass::OTHER;
}

const char *StatementClassToString(StatementClass statement_class) {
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
	}
	throw InternalException("Unknown StatementClass %d", static_cast<int>(statement_class));
}

} // namespace duckdb

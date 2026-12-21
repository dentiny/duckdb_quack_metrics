#include "sql_util.hpp"

#include "duckdb/common/string_util.hpp"

namespace duckdb {

namespace {

bool HasPrefixAt(std::string_view sql, idx_t pos, char first, char second) {
	return pos + 1 < sql.size() && sql[pos] == first && sql[pos + 1] == second;
}

bool IsWordCharacter(char c) {
	return StringUtil::CharacterIsAlphaNumeric(c) || c == '_';
}

} // namespace

idx_t SqlUtil::SkipToFirstKeyword(std::string_view sql, idx_t pos) {
	while (pos < sql.size()) {
		if (StringUtil::CharacterIsSpace(sql[pos]) || sql[pos] == '(') {
			pos++;
		} else if (HasPrefixAt(sql, pos, '-', '-')) {
			while (pos < sql.size() && sql[pos] != '\n') {
				pos++;
			}
		} else if (HasPrefixAt(sql, pos, '/', '*')) {
			idx_t depth = 0;
			do {
				if (HasPrefixAt(sql, pos, '/', '*')) {
					depth++;
					pos += 2;
				} else if (HasPrefixAt(sql, pos, '*', '/')) {
					depth--;
					pos += 2;
				} else {
					pos++;
				}
			} while (pos < sql.size() && depth > 0);
		} else {
			break;
		}
	}
	return pos;
}

idx_t SqlUtil::WordEnd(std::string_view sql, idx_t pos) {
	while (pos < sql.size() && IsWordCharacter(sql[pos])) {
		pos++;
	}
	return pos;
}

bool SqlUtil::IsKeyword(std::string_view word, std::string_view keyword) {
	if (word.size() != keyword.size()) {
		return false;
	}
	for (idx_t i = 0; i < word.size(); i++) {
		if (keyword[i] != StringUtil::CharacterToUpper(word[i])) {
			return false;
		}
	}
	return true;
}

} // namespace duckdb

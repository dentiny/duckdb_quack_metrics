#include "sql_util.hpp"

#include "duckdb/common/string_util.hpp"

namespace duckdb {

namespace {

bool HasPrefixAt(const char *sql, idx_t size, idx_t pos, char first, char second) {
	return pos + 1 < size && sql[pos] == first && sql[pos + 1] == second;
}

bool IsWordCharacter(char c) {
	return StringUtil::CharacterIsAlphaNumeric(c) || c == '_';
}

} // namespace

idx_t SqlUtil::SkipToFirstKeyword(const char *sql, idx_t size, idx_t pos) {
	while (pos < size) {
		if (StringUtil::CharacterIsSpace(sql[pos]) || sql[pos] == '(') {
			pos++;
		} else if (HasPrefixAt(sql, size, pos, '-', '-')) {
			while (pos < size && sql[pos] != '\n') {
				pos++;
			}
		} else if (HasPrefixAt(sql, size, pos, '/', '*')) {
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

idx_t SqlUtil::WordEnd(const char *sql, idx_t size, idx_t pos) {
	while (pos < size && IsWordCharacter(sql[pos])) {
		pos++;
	}
	return pos;
}

bool SqlUtil::IsKeyword(const char *word, idx_t length, const char *keyword) {
	for (idx_t i = 0; i < length; i++) {
		if (keyword[i] == '\0' || keyword[i] != StringUtil::CharacterToUpper(word[i])) {
			return false;
		}
	}
	return keyword[length] == '\0';
}

} // namespace duckdb

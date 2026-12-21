#pragma once

#include "duckdb/common/typedefs.hpp"

#include <string_view>

namespace duckdb {

//! Scanning helpers over raw SQL text. They run on every query, so none of them allocates.
class SqlUtil {
public:
	//! Position of the first character at or after `pos` that is not whitespace, part of a `--` or `/* */` comment, or
	//! an opening parenthesis. Block comments nest, as in DuckDB's tokenizer; an unterminated one runs to the end.
	static idx_t SkipToFirstKeyword(std::string_view sql, idx_t pos = 0);
	//! Position just past the word (letters, digits and `_`) starting at `pos`; `pos` itself if there is none
	static idx_t WordEnd(std::string_view sql, idx_t pos);
	//! Whether `word` (any case) is `keyword`, which must be upper case
	static bool IsKeyword(std::string_view word, std::string_view keyword);
};

} // namespace duckdb

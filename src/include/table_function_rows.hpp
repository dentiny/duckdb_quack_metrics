#pragma once

#include "duckdb/common/unique_ptr.hpp"
#include "duckdb/common/vector.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb {

//! Global state of a table function whose rows are all computed at init
template <class ROW>
struct RowsState : public GlobalTableFunctionState {
	vector<ROW> rows;
	//! The next row to emit
	idx_t offset = 0;
};

template <class ROW>
unique_ptr<GlobalTableFunctionState> MakeRowsState(vector<ROW> rows) {
	auto result = make_uniq<RowsState<ROW>>();
	result->rows = std::move(rows);
	return std::move(result);
}

//! Emits the next rows of a RowsState<ROW>, up to a vector's worth, appending each to the output with `write_row(row)`
template <class ROW, class WRITE_ROW>
void EmitRows(TableFunctionInput &data_p, WRITE_ROW &&write_row) {
	auto &state = data_p.global_state->Cast<RowsState<ROW>>();
	for (idx_t count = 0; count < STANDARD_VECTOR_SIZE && state.offset < state.rows.size(); count++) {
		write_row(state.rows[state.offset++]);
	}
}

} // namespace duckdb

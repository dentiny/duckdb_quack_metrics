#include "metrics_functions.hpp"

#include "metrics_callback.hpp"
#include "metrics_registry.hpp"
#include "prometheus_format.hpp"
#include "query_metrics_state.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/types/interval.hpp"
#include "duckdb/execution/expression_executor.hpp"
#include "duckdb/function/scalar_function.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/extension/extension_loader.hpp"

namespace duckdb {

namespace {

//! Global state of a table function that produces a single row
struct SingleRowState : public GlobalTableFunctionState {
	bool finished = false;
};

unique_ptr<GlobalTableFunctionState> SingleRowInit(ClientContext &context, TableFunctionInitInput &input) {
	return make_uniq<SingleRowState>();
}

//! Whether the single row was produced already; marks it produced otherwise
bool SingleRowFinished(TableFunctionInput &data_p) {
	auto &state = data_p.global_state->Cast<SingleRowState>();
	if (state.finished) {
		return true;
	}
	state.finished = true;
	return false;
}

//===--------------------------------------------------------------------===//
// quack_metrics_track_current_connection(role := 'client')
//===--------------------------------------------------------------------===//
struct TrackConnectionData : public TableFunctionData {
	explicit TrackConnectionData(MetricsRole role) : role(role) {
	}

	MetricsRole role;

	unique_ptr<FunctionData> Copy() const override {
		return make_uniq<TrackConnectionData>(role);
	}
	bool Equals(const FunctionData &other) const override {
		return role == other.Cast<TrackConnectionData>().role;
	}
};

unique_ptr<FunctionData> TrackConnectionBind(ClientContext &context, TableFunctionBindInput &input,
                                             vector<LogicalType> &return_types, vector<Identifier> &names) {
	D_ASSERT(return_types.empty());
	D_ASSERT(names.empty());
	auto &role = input.named_parameters["role"];
	if (role.IsNull()) {
		throw InvalidInputException("quack_metrics_track_current_connection: role must not be NULL");
	}
	names.emplace_back("role");
	return_types.emplace_back(LogicalType::VARCHAR);
	return make_uniq<TrackConnectionData>(MetricsRoleFromString(role.GetValue<string>()));
}

void TrackConnectionFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	if (SingleRowFinished(data_p)) {
		return;
	}
	auto role = data_p.bind_data->Cast<TrackConnectionData>().role;
	auto state = context.registered_state->Get<QueryMetricsState>(string(QueryMetricsState::KEY));
	if (!state) {
		throw InternalException("quack_metrics_track_current_connection: connection %d has no QueryMetricsState",
		                        context.GetConnectionId());
	}
	state->Track(role);
	output.data[0].Append(Value(MetricsRoleToString(role)));
}

//===--------------------------------------------------------------------===//
// quack_metrics_stats()
//===--------------------------------------------------------------------===//
struct StatsData : public GlobalTableFunctionState {
	vector<MetricSample> samples;
	idx_t offset = 0;
};

unique_ptr<FunctionData> StatsBind(ClientContext &context, TableFunctionBindInput &input,
                                   vector<LogicalType> &return_types, vector<Identifier> &names) {
	D_ASSERT(return_types.empty());
	D_ASSERT(names.empty());
	names.emplace_back("name");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("type");
	return_types.emplace_back(LogicalType::VARCHAR);

	names.emplace_back("labels");
	return_types.emplace_back(LogicalType::MAP(LogicalType::VARCHAR, LogicalType::VARCHAR));

	names.emplace_back("value");
	return_types.emplace_back(LogicalType::DOUBLE);

	return nullptr;
}

unique_ptr<GlobalTableFunctionState> StatsInit(ClientContext &context, TableFunctionInitInput &input) {
	auto result = make_uniq<StatsData>();
	result->samples = MetricsCallback::GetRegistry(context)->Collect();
	return std::move(result);
}

void StatsFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &data = data_p.global_state->Cast<StatsData>();
	idx_t count = 0;
	while (data.offset < data.samples.size() && count < STANDARD_VECTOR_SIZE) {
		auto &sample = data.samples[data.offset];
		vector<Value> label_names;
		vector<Value> label_values;
		label_names.reserve(sample.labels.size());
		label_values.reserve(sample.labels.size());
		for (auto &label : sample.labels) {
			label_names.emplace_back(label.first);
			label_values.emplace_back(label.second);
		}
		output.data[0].Append(Value(sample.name));
		output.data[1].Append(Value(sample.type));
		output.data[2].Append(
		    Value::MAP(LogicalType::VARCHAR, LogicalType::VARCHAR, std::move(label_names), std::move(label_values)));
		output.data[3].Append(Value::DOUBLE(sample.value));
		data.offset++;
		count++;
	}
}

//===--------------------------------------------------------------------===//
// quack_metrics_prometheus()
//===--------------------------------------------------------------------===//
void PrometheusFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	auto &context = state.GetContext();
	Value text(RenderPrometheusText(MetricsCallback::GetRegistry(context)->Collect()));
	result.Reference(text, count_t(args.size()));
}

//===--------------------------------------------------------------------===//
// quack_metrics_summary(window_size := INTERVAL 60 SECONDS)
//===--------------------------------------------------------------------===//
constexpr int64_t DEFAULT_SUMMARY_WINDOW_SECONDS = 60;
constexpr double NANOS_PER_MILLI = 1e6;

//! Columns after `role`, in the order SummaryFunction writes them
constexpr std::string_view SUMMARY_DOUBLE_COLUMNS[] = {"window_seconds", "qps",    "error_rate", "avg_ms",   "p50_ms",
                                                       "p95_ms",         "p99_ms", "read_tps",   "write_tps"};
constexpr std::string_view SUMMARY_BIGINT_COLUMNS[] = {"active_queries", "open_connections"};
//! The quantiles of the p50_ms, p95_ms and p99_ms columns
constexpr double SUMMARY_QUANTILES[] = {0.5, 0.95, 0.99};

struct SummaryBindData : public TableFunctionData {
	explicit SummaryBindData(idx_t window_seconds) : window_seconds(window_seconds) {
	}

	idx_t window_seconds;

	unique_ptr<FunctionData> Copy() const override {
		return make_uniq<SummaryBindData>(window_seconds);
	}
	bool Equals(const FunctionData &other) const override {
		return window_seconds == other.Cast<SummaryBindData>().window_seconds;
	}
};

struct SummaryData : public GlobalTableFunctionState {
	vector<RoleSummary> summaries;
	idx_t offset = 0;
};

unique_ptr<FunctionData> SummaryBind(ClientContext &context, TableFunctionBindInput &input,
                                     vector<LogicalType> &return_types, vector<Identifier> &names) {
	D_ASSERT(return_types.empty());
	D_ASSERT(names.empty());
	auto &window_size = input.named_parameters["window_size"];
	if (window_size.IsNull()) {
		throw InvalidInputException("quack_metrics_summary: window_size must not be NULL");
	}
	auto micros = Interval::GetMicro(window_size.GetValue<interval_t>());
	auto max_micros = static_cast<int64_t>(MetricsHistory::MAX_WINDOW_SECONDS) * Interval::MICROS_PER_SEC;
	if (micros < Interval::MICROS_PER_SEC || micros > max_micros) {
		throw InvalidInputException("quack_metrics_summary: window_size must be between 1 and %d seconds",
		                            MetricsHistory::MAX_WINDOW_SECONDS);
	}

	names.emplace_back("role");
	return_types.emplace_back(LogicalType::VARCHAR);
	for (auto name : SUMMARY_DOUBLE_COLUMNS) {
		names.emplace_back(name);
		return_types.emplace_back(LogicalType::DOUBLE);
	}
	for (auto name : SUMMARY_BIGINT_COLUMNS) {
		names.emplace_back(name);
		return_types.emplace_back(LogicalType::BIGINT);
	}
	return make_uniq<SummaryBindData>(static_cast<idx_t>(micros / Interval::MICROS_PER_SEC));
}

unique_ptr<GlobalTableFunctionState> SummaryInit(ClientContext &context, TableFunctionInitInput &input) {
	auto window_seconds = input.bind_data->Cast<SummaryBindData>().window_seconds;
	auto result = make_uniq<SummaryData>();
	result->summaries = MetricsCallback::GetRegistry(context)->Summarize(window_seconds);
	return std::move(result);
}

//! `value` as a DOUBLE, or NULL when there is nothing to compute it from
Value DoubleOrNull(bool defined, double value) {
	return defined ? Value::DOUBLE(value) : Value(LogicalType::DOUBLE);
}

void SummaryFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &data = data_p.global_state->Cast<SummaryData>();
	idx_t count = 0;
	while (data.offset < data.summaries.size() && count < STANDARD_VECTOR_SIZE) {
		auto &summary = data.summaries[data.offset];
		auto &totals = summary.totals;
		auto queries = static_cast<double>(totals.queries);
		auto durations = totals.DurationCount();

		idx_t column = 0;
		output.data[column++].Append(Value(MetricsRoleToString(summary.role)));
		output.data[column++].Append(Value::DOUBLE(summary.seconds));
		output.data[column++].Append(Value::DOUBLE(queries / summary.seconds));
		output.data[column++].Append(DoubleOrNull(totals.queries > 0, static_cast<double>(totals.errors) / queries));
		output.data[column++].Append(DoubleOrNull(durations > 0, static_cast<double>(totals.duration_ns) /
		                                                             static_cast<double>(durations) / NANOS_PER_MILLI));
		for (auto quantile : SUMMARY_QUANTILES) {
			auto &quantile_column = output.data[column++];
			if (durations > 0) {
				quantile_column.Append(Value::DOUBLE(totals.QuantileNanos(quantile) / NANOS_PER_MILLI));
			} else {
				quantile_column.Append(Value(LogicalType::DOUBLE));
			}
		}
		output.data[column++].Append(Value::DOUBLE(static_cast<double>(totals.read_commits) / summary.seconds));
		output.data[column++].Append(Value::DOUBLE(static_cast<double>(totals.write_commits) / summary.seconds));
		output.data[column++].Append(Value::BIGINT(summary.active_queries));
		output.data[column++].Append(Value::BIGINT(summary.open_connections));
		D_ASSERT(column == output.ColumnCount());

		data.offset++;
		count++;
	}
}

//===--------------------------------------------------------------------===//
// quack_metrics_reset()
//===--------------------------------------------------------------------===//
unique_ptr<FunctionData> ResetBind(ClientContext &context, TableFunctionBindInput &input,
                                   vector<LogicalType> &return_types, vector<Identifier> &names) {
	D_ASSERT(return_types.empty());
	D_ASSERT(names.empty());
	names.emplace_back("success");
	return_types.emplace_back(LogicalType::BOOLEAN);
	return nullptr;
}

void ResetFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	if (SingleRowFinished(data_p)) {
		return;
	}
	MetricsCallback::GetRegistry(context)->Reset();
	output.data[0].Append(Value::BOOLEAN(true));
}

} // namespace

void RegisterMetricsFunctions(ExtensionLoader &loader) {
	TableFunction track_connection("quack_metrics_track_current_connection", {}, TrackConnectionFunction,
	                               TrackConnectionBind, SingleRowInit);
	track_connection.GetSignature().AddKeywordOnly("role", LogicalType::VARCHAR, Value("client"));
	loader.RegisterFunction(track_connection);

	loader.RegisterFunction(TableFunction("quack_metrics_stats", {}, StatsFunction, StatsBind, StatsInit));

	TableFunction summary("quack_metrics_summary", {}, SummaryFunction, SummaryBind, SummaryInit);
	summary.GetSignature().AddKeywordOnly(
	    "window_size", LogicalType::INTERVAL,
	    Value::INTERVAL(0, 0, DEFAULT_SUMMARY_WINDOW_SECONDS * Interval::MICROS_PER_SEC));
	loader.RegisterFunction(summary);

	ScalarFunction prometheus("quack_metrics_prometheus", {}, LogicalType::VARCHAR, PrometheusFunction);
	// a snapshot per call, never folded into a constant
	prometheus.SetStability(FunctionStability::VOLATILE);
	loader.RegisterFunction(prometheus);
	loader.RegisterFunction(TableFunction("quack_metrics_reset", {}, ResetFunction, ResetBind, SingleRowInit));
}

} // namespace duckdb

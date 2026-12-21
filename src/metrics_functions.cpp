#include "metrics_functions.hpp"

#include "metrics_callback.hpp"
#include "metrics_registry.hpp"
#include "query_metrics_state.hpp"

#include "duckdb/common/exception.hpp"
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
	// connections opened before quack_metrics was loaded have no state yet
	auto state = context.registered_state->GetOrCreate<QueryMetricsState>(QueryMetricsState::KEY,
	                                                                      MetricsCallback::GetRegistry(context));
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
		output.data[2].Append(Value::MAP(LogicalType::VARCHAR, LogicalType::VARCHAR, std::move(label_names),
		                                 std::move(label_values)));
		output.data[3].Append(Value::DOUBLE(sample.value));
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
	loader.RegisterFunction(TableFunction("quack_metrics_reset", {}, ResetFunction, ResetBind, SingleRowInit));
}

} // namespace duckdb

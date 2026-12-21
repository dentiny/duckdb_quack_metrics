#define DUCKDB_EXTENSION_MAIN

#include "quack_metrics_extension.hpp"
#include "metrics_callback.hpp"
#include "metrics_functions.hpp"
#include "query_metrics_state.hpp"
#include "statement_class.hpp"
#include "table_function_rows.hpp"

#include "duckdb/common/error_data.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/file_system.hpp"
#include "duckdb/common/vector_operations/unary_executor.hpp"
#include "duckdb/function/scalar_function.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/client_context_state.hpp"
#include "duckdb/main/connection_manager.hpp"
#include "duckdb/main/database.hpp"
#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/main/extension_helper.hpp"
#include "duckdb/main/extension_load_options.hpp"

namespace duckdb {

namespace {

constexpr std::string_view QUACK_EXTENSION_NAME = "quack";

//! Loads quack from the extension directory (or the copy linked into this binary). Never installs: the objserver
//! image has a read-only root filesystem and no network access to an extension repository at runtime.
void LoadQuack(DatabaseInstance &db) {
	auto &fs = FileSystem::GetFileSystem(db);
	try {
		ExtensionHelper::LoadExternalExtension(db, fs, ExtensionLoadOptions(string(QUACK_EXTENSION_NAME)));
	} catch (std::exception &ex) {
		ErrorData error(ex);
		throw InvalidInputException("quack_metrics requires the quack extension, which failed to load: %s",
		                            error.RawMessage());
	}
}

//===--------------------------------------------------------------------===//
// quack_metrics_debug_connections()
//===--------------------------------------------------------------------===//
struct DebugConnectionEntry {
	connection_t connection_id;
	bool is_quack_session;
};

unique_ptr<FunctionData> DebugConnectionsBind(ClientContext &context, TableFunctionBindInput &input,
                                              vector<LogicalType> &return_types, vector<Identifier> &names) {
	D_ASSERT(return_types.empty());
	D_ASSERT(names.empty());
	names.emplace_back("connection_id");
	return_types.emplace_back(LogicalType::UBIGINT);

	names.emplace_back("is_quack_session");
	return_types.emplace_back(LogicalType::BOOLEAN);

	return nullptr;
}

unique_ptr<GlobalTableFunctionState> DebugConnectionsInit(ClientContext &context, TableFunctionInitInput &input) {
	auto connections = ConnectionManager::Get(context).GetConnectionList();
	vector<DebugConnectionEntry> entries;
	entries.reserve(connections.size());
	for (auto &connection : connections) {
		entries.push_back({connection->GetConnectionId(), connection->registered_state->Get<ClientContextState>(
		                                                      string(QUACK_SESSION_STATE_KEY)) != nullptr});
	}
	return MakeRowsState(std::move(entries));
}

void DebugConnectionsFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	EmitRows<DebugConnectionEntry>(data_p, [&](const DebugConnectionEntry &entry) {
		output.data[0].Append(Value::UBIGINT(entry.connection_id));
		output.data[1].Append(Value::BOOLEAN(entry.is_quack_session));
	});
}

//===--------------------------------------------------------------------===//
// quack_metrics_classify(sql)
//===--------------------------------------------------------------------===//
void ClassifyFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	UnaryExecutor::Execute<string_t, string_t>(args.data[0], result, args.size(), [&](string_t sql) {
		auto statement_class = ClassifyStatement(std::string_view(sql.GetData(), sql.GetSize()));
		auto label = StatementClassToString(statement_class);
		return StringVector::AddString(result, label.data(), label.size());
	});
}

void LoadInternal(ExtensionLoader &loader) {
	LoadQuack(loader.GetDatabaseInstance());
	MetricsCallback::Register(loader.GetDatabaseInstance());

	RegisterMetricsFunctions(loader);
	loader.RegisterFunction(TableFunction("quack_metrics_debug_connections", {}, DebugConnectionsFunction,
	                                      DebugConnectionsBind, DebugConnectionsInit));
	loader.RegisterFunction(
	    ScalarFunction("quack_metrics_classify", {LogicalType::VARCHAR}, LogicalType::VARCHAR, ClassifyFunction));
}

} // namespace

void QuackMetricsExtension::Load(ExtensionLoader &loader) {
	LoadInternal(loader);
}

std::string QuackMetricsExtension::Name() {
	return "quack_metrics";
}

std::string QuackMetricsExtension::Version() const {
#ifdef EXT_VERSION_QUACK_METRICS
	return EXT_VERSION_QUACK_METRICS;
#else
	return "";
#endif
}

} // namespace duckdb

extern "C" {

DUCKDB_CPP_EXTENSION_ENTRY(quack_metrics, loader) {
	duckdb::LoadInternal(loader);
}
}

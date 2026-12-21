#define DUCKDB_EXTENSION_MAIN

#include "quack_metrics_extension.hpp"
#include "metrics_functions.hpp"
#include "metrics_registry.hpp"
#include "statement_class.hpp"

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

constexpr const char *QUACK_EXTENSION_NAME = "quack";
//! Key of the QuackSessionState that quack registers on the context of every server-side session it opens
constexpr const char *QUACK_SESSION_STATE_KEY = "quack_session";

//! Loads quack from the extension directory (or the copy linked into this binary). Never installs: the objserver
//! image has a read-only root filesystem and no network access to an extension repository at runtime.
void LoadQuack(DatabaseInstance &db) {
	auto &fs = FileSystem::GetFileSystem(db);
	try {
		ExtensionHelper::LoadExternalExtension(db, fs, ExtensionLoadOptions(QUACK_EXTENSION_NAME));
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

struct DebugConnectionsData : public GlobalTableFunctionState {
	vector<DebugConnectionEntry> entries;
	idx_t offset = 0;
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
	auto result = make_uniq<DebugConnectionsData>();
	for (auto &connection : ConnectionManager::Get(context).GetConnectionList()) {
		DebugConnectionEntry entry;
		entry.connection_id = connection->GetConnectionId();
		entry.is_quack_session =
		    connection->registered_state->Get<ClientContextState>(QUACK_SESSION_STATE_KEY) != nullptr;
		result->entries.push_back(entry);
	}
	return std::move(result);
}

void DebugConnectionsFunction(ClientContext &context, TableFunctionInput &data_p, DataChunk &output) {
	auto &data = data_p.global_state->Cast<DebugConnectionsData>();
	auto &connection_id = output.data[0];
	auto &is_quack_session = output.data[1];

	idx_t count = 0;
	while (data.offset < data.entries.size() && count < STANDARD_VECTOR_SIZE) {
		auto &entry = data.entries[data.offset];
		connection_id.Append(Value::UBIGINT(entry.connection_id));
		is_quack_session.Append(Value::BOOLEAN(entry.is_quack_session));
		data.offset++;
		count++;
	}
}

//===--------------------------------------------------------------------===//
// quack_metrics_classify(sql)
//===--------------------------------------------------------------------===//
void ClassifyFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	UnaryExecutor::Execute<string_t, string_t>(args.data[0], result, args.size(), [&](string_t sql) {
		auto statement_class = ClassifyStatement(sql.GetData(), sql.GetSize());
		return StringVector::AddString(result, StatementClassToString(statement_class));
	});
}

void LoadInternal(ExtensionLoader &loader) {
	LoadQuack(loader.GetDatabaseInstance());
	MetricsRegistry::Register(loader.GetDatabaseInstance());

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

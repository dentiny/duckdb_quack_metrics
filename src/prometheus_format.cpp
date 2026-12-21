#include "prometheus_format.hpp"

#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/common/unordered_map.hpp"

#include <cmath>
#include <string_view>

namespace duckdb {

namespace {

struct MetricHelp {
	std::string_view name;
	std::string_view help;
};

//! The `# HELP` text of every metric MetricsRegistry::Collect emits
constexpr MetricHelp METRIC_HELP[] = {
    {"quack_queries_total", "Statements finished, by role, statement class and status."},
    {"quack_query_duration_seconds", "Statement duration in seconds, until the result is fully consumed."},
    {"quack_active_queries", "Statements running now."},
    {"quack_open_connections", "Tracked connections open now."},
    {"quack_transactions_total", "Transactions finished, by role, result and kind."},
};

//! The series of a histogram are named after it with one of these suffixes
constexpr std::string_view HISTOGRAM_SUFFIXES[] = {"_bucket", "_sum", "_count"};

//! Doubles represent every integer up to this magnitude exactly
constexpr double MAX_EXACT_INTEGER = 9007199254740992.0;

string MetricName(const MetricSample &sample) {
	if (sample.type != "histogram") {
		return sample.name;
	}
	std::string_view name = sample.name;
	for (auto suffix : HISTOGRAM_SUFFIXES) {
		if (name.size() > suffix.size() && name.substr(name.size() - suffix.size()) == suffix) {
			return string(name.substr(0, name.size() - suffix.size()));
		}
	}
	throw InternalException("histogram series %s has no _bucket, _sum or _count suffix", sample.name);
}

std::string_view MetricHelpText(const string &name) {
	for (auto &metric : METRIC_HELP) {
		if (name == metric.name) {
			return metric.help;
		}
	}
	throw InternalException("metric %s has no help text", name);
}

string EscapeLabelValue(const string &value) {
	// backslashes first, so that the ones added for quotes and newlines are not escaped again
	auto result = StringUtil::Replace(value, "\\", "\\\\");
	result = StringUtil::Replace(result, "\"", "\\\"");
	return StringUtil::Replace(result, "\n", "\\n");
}

//! Whole numbers are written without a fraction, so a counter reads `3` rather than `3.0`
string FormatValue(double value) {
	if (std::trunc(value) == value && std::fabs(value) <= MAX_EXACT_INTEGER) {
		return std::to_string(static_cast<int64_t>(value));
	}
	return Value::DOUBLE(value).ToString();
}

//! One series line, e.g. `quack_active_queries{role="server"} 0`
string FormatSeries(const MetricSample &sample) {
	string labels;
	if (!sample.labels.empty()) {
		auto label_list = StringUtil::Join(sample.labels, ",", [](const pair<string, string> &label) {
			return StringUtil::Format("%s=\"%s\"", label.first, EscapeLabelValue(label.second));
		});
		labels = StringUtil::Format("{%s}", label_list);
	}
	return StringUtil::Format("%s%s %s\n", sample.name, labels, FormatValue(sample.value));
}

} // namespace

string RenderPrometheusText(const vector<MetricSample> &samples) {
	// metric names in order of first appearance, and the positions of each metric's samples
	vector<string> names;
	unordered_map<string, vector<idx_t>> series;
	for (idx_t i = 0; i < samples.size(); i++) {
		auto name = MetricName(samples[i]);
		auto entry = series.find(name);
		if (entry == series.end()) {
			names.push_back(name);
			entry = series.emplace(std::move(name), vector<idx_t>()).first;
		}
		entry->second.push_back(i);
	}

	string out;
	for (auto &name : names) {
		auto &indexes = series[name];
		out += StringUtil::Format("# HELP %s %s\n", name, string(MetricHelpText(name)));
		out += StringUtil::Format("# TYPE %s %s\n", name, samples[indexes[0]].type);
		for (auto index : indexes) {
			out += FormatSeries(samples[index]);
		}
	}
	return out;
}

} // namespace duckdb

#!/usr/bin/env bash
#
# Loads the built quack_metrics into a release DuckDB CLI the way duckdb-objserver does: both extensions come from
# a pre-populated extension directory, with autoinstall and autoload turned off.
#
# The unittest binary cannot cover this: quack is linked into it, so loading quack never touches the extension
# directory there.
#
# Environment:
#   DUCKDB                   release CLI of the DuckDB version the extension is built for (default: duckdb)
#   QUACK_METRICS_EXTENSION  built quack_metrics (default: build/release/extension/quack_metrics/quack_metrics.duckdb_extension)
#   QUACK_EXTENSION          official quack for that version (default: ~/.duckdb/extensions/<version>/<platform>/quack.duckdb_extension)

set -euo pipefail

DUCKDB=${DUCKDB:-duckdb}
# -no-agent: keep plain list output when this runs under a coding agent
DUCKDB_FLAGS=(-no-agent -noheader -list)
QUACK_METRICS_EXTENSION=${QUACK_METRICS_EXTENSION:-build/release/extension/quack_metrics/quack_metrics.duckdb_extension}

version=$("$DUCKDB" "${DUCKDB_FLAGS[@]}" -c "SELECT library_version FROM pragma_version();")
platform=$("$DUCKDB" "${DUCKDB_FLAGS[@]}" -c "SELECT platform FROM pragma_platform();")
QUACK_EXTENSION=${QUACK_EXTENSION:-$HOME/.duckdb/extensions/$version/$platform/quack.duckdb_extension}

for file in "$QUACK_METRICS_EXTENSION" "$QUACK_EXTENSION"; do
	if [[ ! -f "$file" ]]; then
		echo "missing $file" >&2
		exit 1
	fi
done

workdir=$(mktemp -d)
trap 'rm -rf "$workdir"' EXIT

# run_duckdb <extension_dir> <sql>
run_duckdb() {
	"$DUCKDB" -unsigned "${DUCKDB_FLAGS[@]}" -c "
SET autoinstall_known_extensions = false;
SET autoload_known_extensions = false;
SET extension_directories = ['$1'];
$2"
}

failures=0
fail() {
	echo "FAIL: $1" >&2
	failures=$((failures + 1))
}

# quack and quack_metrics both installed
with_quack="$workdir/with_quack"
mkdir -p "$with_quack/$version/$platform"
cp "$QUACK_METRICS_EXTENSION" "$with_quack/$version/$platform/quack_metrics.duckdb_extension"
cp "$QUACK_EXTENSION" "$with_quack/$version/$platform/quack.duckdb_extension"
if [[ -f "$QUACK_EXTENSION.info" ]]; then
	cp "$QUACK_EXTENSION.info" "$with_quack/$version/$platform/quack.duckdb_extension.info"
fi

if output=$(run_duckdb "$with_quack" "
LOAD quack_metrics;
SELECT loaded FROM duckdb_extensions() WHERE extension_name = 'quack';
SELECT count(*) > 0 FROM duckdb_functions() WHERE function_name = 'quack_serve';" 2>&1); then
	if [[ "$output" != $'true\ntrue' ]]; then
		fail "LOAD quack_metrics did not load quack: $output"
	fi
else
	fail "LOAD quack_metrics failed with quack installed: $output"
fi

# quack missing: loading quack_metrics fails and says why
without_quack="$workdir/without_quack"
mkdir -p "$without_quack/$version/$platform"
cp "$QUACK_METRICS_EXTENSION" "$without_quack/$version/$platform/quack_metrics.duckdb_extension"

if output=$(run_duckdb "$without_quack" "LOAD quack_metrics;" 2>&1); then
	fail "LOAD quack_metrics succeeded without quack installed"
elif [[ "$output" != *"quack_metrics requires the quack extension"* ]]; then
	fail "unexpected error without quack installed: $output"
fi

if [[ $failures -ne 0 ]]; then
	exit 1
fi
echo "OK ($version, $platform)"

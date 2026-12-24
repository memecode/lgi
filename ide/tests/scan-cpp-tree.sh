#!/usr/bin/env bash
set -u

if [ "$#" -ne 2 ] || [ ! -x "$1" ] || [ ! -d "$2" ]; then
	echo "Usage: bash scan-cpp-tree.sh <cpp-parser-harness> <source-tree>" >&2
	exit 2
fi

harness=$1
tree=$2
files=$(mktemp) || exit 2
errors=$(mktemp) || { rm -f "$files"; exit 2; }
trap 'rm -f "$files" "$errors"' EXIT

if ! find "$tree" \( -name .git -o -name build -o -name Debug -o -name Release -o -name deps \) -prune -o \
	-type f \( -name '*.c' -o -name '*.cpp' -o -name '*.cxx' -o -name '*.h' -o -name '*.hpp' -o -name '*.hxx' -o -name '*.hh' \) \
	-print0 > "$files"; then
	echo "Failed to enumerate $tree" >&2
	exit 2
fi

total=0
failed=0
while IFS= read -r -d '' file; do
	total=$((total + 1))
	timeout 3s "$harness" "$file" > /dev/null 2> "$errors"
	status=$?
	if [ "$status" -ne 0 ]; then
		failed=$((failed + 1))
		printf 'FAIL (exit %s): %s\n' "$status" "$file" >&2
		cat "$errors" >&2
	fi
done < "$files"
printf 'Scanned %s files; %s failed\n' "$total" "$failed"
[ "$failed" -eq 0 ]

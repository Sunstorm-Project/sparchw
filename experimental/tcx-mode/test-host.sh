#!/bin/sh
set -eu
script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/tcx-mode-test.XXXXXX")
trap 'rm -rf "$test_dir"' EXIT HUP INT TERM
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -Werror -O2 "$script_dir/tcx_switch.c" "$script_dir/test_switch.c" -o "$test_dir/test_switch"
"$test_dir/test_switch"
"${CC:-cc}" -std=c89 -pedantic -Wall -Wextra -Werror -O2 "$script_dir/tcx_readonly.c" -o "$test_dir/tcx_readonly"
"$test_dir/tcx_readonly" --selftest
"$test_dir/tcx_readonly"

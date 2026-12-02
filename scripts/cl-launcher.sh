#!/usr/bin/env bash
# CMake compiler launcher for msvc-wine: runs cl with its stderr held back until stdout is done.
# msvc-wine pipes cl's stdout and stderr through separate seds, so a warning on stderr (e.g. D9025) can be
# spliced into a /showIncludes line; Ninja then records that text as a dependency that never exists and
# rebuilds the file on every run.
err="$(mktemp)"
trap 'rm -f "$err"' EXIT
"$@" 2>"$err"
rc=$?
cat "$err" >&2
exit $rc

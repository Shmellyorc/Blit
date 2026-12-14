#!/usr/bin/env bash
set -euo pipefail

if "$1" --probe-device 2>&1 | tee "$2"; then
    echo "available=true" >> "$GITHUB_OUTPUT"
else
    status=$?
    if [[ "$status" != 77 ]]; then
        exit "$status"
    fi
    echo "available=false" >> "$GITHUB_OUTPUT"
    echo "::notice::No SDL GPU device is available. Graphics are untested on this runner."
fi

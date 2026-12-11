#!/bin/bash
# Snapshot all test .wasm outputs for binary comparison
set -e
cd "$(dirname "$0")/.."
mkdir -p test/baseline

for f in test/*.c ../wasm/examples/*.c; do
    [ -f "$f" ] || continue
    base=$(basename "$f" .c)
    # Skip reject tests (they should fail), and predefined_macros: it holds
    # __DATE__ and __TIME__, so no snapshot of it can match (make verify
    # skips it too)
    case "$base" in reject_*|predefined_macros) continue;; esac
    if echo "$f" | grep -q "examples/"; then
        ./c2wasm "$f" -o "test/baseline/ex_${base}.wasm" >/dev/null 2>&1
        echo "  examples/$base"
    else
        ./c2wasm "$f" -o "test/baseline/${base}.wasm" >/dev/null 2>&1
        echo "  $base"
    fi
done
echo "Baseline created in test/baseline/"

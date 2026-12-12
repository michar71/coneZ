#!/bin/bash
# bas2wasm test runner
# Compiles all test .bas files and validates the output WASM.
# reject_*.bas files are expected to produce errors (nonzero exit).

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BAS2WASM="$SCRIPT_DIR/../bas2wasm"
TMPDIR=$(mktemp -d)
trap "rm -rf $TMPDIR" EXIT

pass=0
fail=0

GREEN='\033[0;32m'
RED='\033[0;31m'
NC='\033[0m'

if [ ! -x "$BAS2WASM" ]; then
    echo "bas2wasm not found at $BAS2WASM — run 'make' first"
    exit 1
fi

VALIDATE=""
if command -v wasm-validate &>/dev/null; then
    VALIDATE="wasm-validate"
fi

echo "=== bas2wasm test suite ==="
echo ""

# --- Positive tests: should compile and validate ---
for src in "$SCRIPT_DIR"/*.bas; do
    [ -f "$src" ] || continue
    name=$(basename "$src" .bas)

    case "$name" in
        reject_*) continue ;;
    esac

    wasm="$TMPDIR/${name}.wasm"
    out=$("$BAS2WASM" "$src" -o "$wasm" 2>&1)
    rc=$?

    if [ $rc -ne 0 ]; then
        echo -e "  ${RED}FAIL${NC}  $name  (compile error, exit $rc)"
        [ -n "$out" ] && echo "        $out" | head -5
        fail=$((fail + 1))
        continue
    fi

    if [ ! -f "$wasm" ]; then
        echo -e "  ${RED}FAIL${NC}  $name  (no output file)"
        fail=$((fail + 1))
        continue
    fi

    size=$(stat -c%s "$wasm" 2>/dev/null || stat -f%z "$wasm" 2>/dev/null)

    if [ -n "$VALIDATE" ]; then
        vout=$($VALIDATE "$wasm" 2>&1)
        vrc=$?
        if [ $vrc -ne 0 ]; then
            echo -e "  ${RED}FAIL${NC}  $name  (wasm-validate failed)"
            echo "        $vout" | head -5
            fail=$((fail + 1))
            continue
        fi
    fi

    echo -e "  ${GREEN}PASS${NC}  $name  (${size} bytes)"
    pass=$((pass + 1))
done

echo ""

# --- Negative tests: should fail to compile ---
for src in "$SCRIPT_DIR"/reject_*.bas; do
    [ -f "$src" ] || continue
    name=$(basename "$src" .bas)
    wasm="$TMPDIR/${name}.wasm"

    out=$("$BAS2WASM" "$src" -o "$wasm" 2>&1)
    rc=$?

    if [ $rc -ne 0 ]; then
        err=$(echo "$out" | grep -m1 -i "error" || echo "$out" | head -1)
        echo -e "  ${GREEN}PASS${NC}  $name  (rejected: $err)"
        pass=$((pass + 1))
    else
        echo -e "  ${RED}FAIL${NC}  $name  (should have been rejected but compiled OK)"
        fail=$((fail + 1))
    fi
done

echo ""

# --- Also compile the firmware/data/*.bas production examples ---
echo "--- examples ---"
EXAMPLES_DIR="$SCRIPT_DIR/../../../firmware/data"
if [ -d "$EXAMPLES_DIR" ]; then
    for src in "$EXAMPLES_DIR"/*.bas; do
        [ -f "$src" ] || continue
        name=$(basename "$src" .bas)
        wasm="$TMPDIR/${name}.wasm"

        out=$("$BAS2WASM" "$src" -o "$wasm" 2>&1)
        rc=$?

        if [ $rc -ne 0 ]; then
            echo -e "  ${RED}FAIL${NC}  examples/$name  (compile error, exit $rc)"
            [ -n "$out" ] && echo "        $out" | head -5
            fail=$((fail + 1))
            continue
        fi

        size=$(stat -c%s "$wasm" 2>/dev/null || stat -f%z "$wasm" 2>/dev/null)

        if [ -n "$VALIDATE" ]; then
            vout=$($VALIDATE "$wasm" 2>&1)
            vrc=$?
            if [ $vrc -ne 0 ]; then
                echo -e "  ${RED}FAIL${NC}  examples/$name  (wasm-validate failed)"
                echo "        $vout" | head -5
                fail=$((fail + 1))
                continue
            fi
        fi

        echo -e "  ${GREEN}PASS${NC}  examples/$name  (${size} bytes)"
        pass=$((pass + 1))
    done
fi

echo ""
echo "--- names the embedded build exports ---"
# The firmware and the simulator link the compiler into one program with
# c2wasm, lwIP or Qt and the libraries Qt loads: an external name without
# the prefix can take the place of someone else's function (c2wasm's
# unprefixed `accept` did, in the simulator). Built as the embed wrappers
# build it, with and without the firmware's PSRAM option. See
# bas2wasm_platform.h.
if command -v nm >/dev/null 2>&1; then
    printf '#include "bas2wasm_platform.c"\n#include "buf.c"\n#include "imports.c"\n#include "lexer.c"\n#include "expr.c"\n#include "stmt.c"\n#include "assemble.c"\n#include "main.c"\n' > "$TMPDIR/all.c"
    strip_us=cat; [ "$(uname)" = Darwin ] && strip_us="sed s/^_//"
    for opt in "" "-DBAS2WASM_USE_PSRAM"; do
        what="embedded build${opt:+ with PSRAM}"
        if ${CC:-cc} -c -O1 -w -DBAS2WASM_EMBEDDED $opt -I"$SCRIPT_DIR/.." \
               -o "$TMPDIR/all.o" "$TMPDIR/all.c" >"$TMPDIR/cc.txt" 2>&1; then
            un=$(nm -g --defined-only "$TMPDIR/all.o" | awk '{print $3}' | $strip_us | grep -v '^bw_\|^bas2wasm_' | tr '\n' ' ')
            n=$(nm -g --defined-only "$TMPDIR/all.o" | wc -l | tr -d ' ')
            if [ -z "$un" ]; then
                echo -e "  ${GREEN}PASS${NC}  $what: all $n external names have the bw_ or bas2wasm_ prefix"
                pass=$((pass + 1))
            else
                echo -e "  ${RED}FAIL${NC}  $what: external names without the bw_ prefix (add them to bas2wasm_platform.h)"
                echo "        $un"
                fail=$((fail + 1))
            fi
        else
            echo -e "  ${RED}FAIL${NC}  $what: cannot build the embedded object"
            head -5 "$TMPDIR/cc.txt" | sed 's/^/        /'
            fail=$((fail + 1))
        fi
    done
else
    echo "  SKIP  nm not installed"
fi

echo ""
echo "=== Results: $pass passed, $fail failed ==="

[ $fail -eq 0 ] && exit 0 || exit 1

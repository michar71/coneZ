#!/bin/bash
# c2wasm test runner
# Compiles all test .c files and validates the output WASM.
#
# reject_*.c files must fail to compile, with exit status 1 (anything else is
# a crash) and with the message(s) their `// ERROR:` lines name:
#   // ERROR: 9: undefined variable 'x'    stderr has "<file>:9: error: undefined variable 'x'"
#   // ERROR: some text                    stderr contains "some text" (messages with no line)
# The lines go at the end of the file, so that adding one moves no other line.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
C2WASM="$SCRIPT_DIR/../c2wasm"
TMPDIR=$(mktemp -d)
trap "rm -rf $TMPDIR" EXIT

pass=0
fail=0
skip=0

GREEN='\033[0;32m'
RED='\033[0;31m'
YELLOW='\033[0;33m'
NC='\033[0m'

# Check compiler exists
if [ ! -x "$C2WASM" ]; then
    echo "c2wasm not found at $C2WASM — run 'make' first"
    exit 1
fi

# Check for wasm-validate
VALIDATE=""
if command -v wasm-validate &>/dev/null; then
    VALIDATE="wasm-validate"
fi

echo "=== c2wasm test suite ==="
echo ""

# --- Positive tests: should compile and validate ---
for src in "$SCRIPT_DIR"/*.c; do
    name=$(basename "$src" .c)

    # Skip reject_* tests in this pass
    case "$name" in
        reject_*) continue ;;
    esac

    wasm="$TMPDIR/${name}.wasm"
    out=$("$C2WASM" "$src" -o "$wasm" 2>&1)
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

    # Validate WASM if tool is available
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
for src in "$SCRIPT_DIR"/reject_*.c; do
    [ -f "$src" ] || continue
    name=$(basename "$src" .c)
    wasm="$TMPDIR/${name}.wasm"

    out=$("$C2WASM" "$src" -o "$wasm" 2>&1)
    rc=$?
    want=$(sed -n 's|^// ERROR: *||p' "$src")

    if [ $rc -eq 0 ]; then
        echo -e "  ${RED}FAIL${NC}  $name  (should have been rejected but compiled OK)"
        fail=$((fail + 1))
        continue
    fi
    if [ $rc -ne 1 ] || grep -qE "runtime error|AddressSanitizer|LeakSanitizer" <<< "$out"; then
        echo -e "  ${RED}FAIL${NC}  $name  (exit $rc: the compiler crashed rather than reporting an error)"
        echo "$out" | head -5 | sed 's/^/        /'
        fail=$((fail + 1))
        continue
    fi
    if [ -z "$want" ]; then
        echo -e "  ${RED}FAIL${NC}  $name  (no // ERROR: line naming the expected message)"
        fail=$((fail + 1))
        continue
    fi
    missing=""
    while IFS= read -r w; do
        if [[ $w =~ ^([0-9]+):\ (.*)$ ]]; then
            pat="$name.c:${BASH_REMATCH[1]}: error: ${BASH_REMATCH[2]}"
        else
            pat="$w"
        fi
        grep -qF -- "$pat" <<< "$out" || missing="$missing    expected: $pat"$'\n'
    done <<< "$want"
    if [ -z "$missing" ]; then
        echo -e "  ${GREEN}PASS${NC}  $name  (rejected: $(head -1 <<< "$want"))"
        pass=$((pass + 1))
    else
        echo -e "  ${RED}FAIL${NC}  $name  (not the expected message)"
        printf "%s" "$missing"
        echo "$out" | grep -v "compilation failed" | head -3 | sed 's/^/    got:      /'
        fail=$((fail + 1))
    fi
done

echo ""

# --- Also compile the examples from tools/wasm/examples/ ---
echo "--- examples ---"
EXAMPLES_DIR="$SCRIPT_DIR/../../wasm/examples"
if [ -d "$EXAMPLES_DIR" ]; then
    for src in "$EXAMPLES_DIR"/*.c; do
        [ -f "$src" ] || continue
        name=$(basename "$src" .c)
        wasm="$TMPDIR/${name}.wasm"

        out=$("$C2WASM" "$src" -o "$wasm" 2>&1)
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

# --- The command line (review R124, R132) ---
echo ""
echo "--- command line ---"
cli_ok()  { echo -e "  ${GREEN}PASS${NC}  $1"; pass=$((pass + 1)); }
cli_bad() { echo -e "  ${RED}FAIL${NC}  $1"; [ -n "${2:-}" ] && echo "$2" | head -3 | sed 's/^/        /'; fail=$((fail + 1)); }
C="$TMPDIR/cli"
mkdir -p "$C"
printf '#include <conez_api.h>\nvoid setup(void) { print_i32(1); }\n' > "$C/ok.c"
printf 'void setup(void) { x }\n' > "$C/bad.c"

cp "$C/ok.c" "$C/same.c"
out=$("$C2WASM" "$C/same.c" -o "$C/same.c" 2>&1); rc=$?
if [ $rc -eq 1 ] && cmp -s "$C/ok.c" "$C/same.c"; then cli_ok "an output that is the input is refused, the source is untouched"
else cli_bad "output = input (exit $rc)" "$out"; fi

out=$("$C2WASM" "$C/ok.c" "$C/bad.c" 2>&1); rc=$?
if [ $rc -eq 1 ] && grep -q "one input file at a time" <<< "$out"; then cli_ok "two input files are refused"
else cli_bad "two input files (exit $rc)" "$out"; fi

out=$("$C2WASM" "$C/ok.c" -o 2>&1); rc=$?
if [ $rc -eq 1 ] && grep -q -- "-o needs a file name" <<< "$out"; then cli_ok "-o without a name is explained"
else cli_bad "-o without a name (exit $rc)" "$out"; fi

out=$("$C2WASM" --help 2>&1); rc=$?
if [ $rc -eq 0 ] && grep -q "^Usage: c2wasm" <<< "$out"; then cli_ok "--help prints the usage"
else cli_bad "--help (exit $rc)" "$out"; fi

"$C2WASM" "$C/ok.c" -o "$C/bad.wasm" >/dev/null 2>&1
"$C2WASM" "$C/bad.c" >/dev/null 2>&1; rc=$?
if [ $rc -eq 1 ] && [ ! -e "$C/bad.wasm" ]; then cli_ok "a failed compile leaves no module behind (not even an older one)"
else cli_bad "stale module after a failed compile (exit $rc)"; fi

long="$C/$(printf 'd%.0s' $(seq 1 120))/$(printf 'e%.0s' $(seq 1 120))/$(printf 'f%.0s' $(seq 1 40))"
mkdir -p "$long"
cp "$C/ok.c" "$long/prog.c"
cp "$C/ok.c" "$long/noext"
"$C2WASM" "$long/prog.c" >/dev/null 2>&1; rc1=$?
"$C2WASM" "$long/noext" >/dev/null 2>&1; rc2=$?
if [ $rc1 -eq 0 ] && [ -s "$long/prog.wasm" ] && [ $rc2 -eq 0 ] && [ -s "$long/noext.wasm" ] && cmp -s "$C/ok.c" "$long/noext"
then cli_ok "default output name of a path over 255 characters: prog.wasm, noext.wasm"
else cli_bad "long path default name (exit $rc1, $rc2)"; fi

if [ -w /dev/full ]; then
    out=$("$C2WASM" "$C/ok.c" -o /dev/full 2>&1); rc=$?
    if [ $rc -eq 1 ] && grep -q "write error" <<< "$out"; then cli_ok "a write error is reported (/dev/full)"
    else cli_bad "write error (exit $rc)" "$out"; fi
fi

echo ""
echo "=== Results: $pass passed, $fail failed ==="

[ $fail -eq 0 ] && exit 0 || exit 1

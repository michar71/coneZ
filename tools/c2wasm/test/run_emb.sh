#!/bin/bash
# Tests of the firmware configuration of the compiler (C2WASM_EMBEDDED),
# built for the desktop as ./c2wasm-emb (`make c2wasm-emb`).
#
#  1. Every program of the test suite: what the embedded build compiles
#     must be byte-for-byte what the standalone build produces; what it
#     refuses, it must refuse with a message that names a limit.
#  2. One program at each limit of the device build, and one just past it:
#     the first must compile, the second must fail with a message that
#     states the limit.
#  3. Compiling the same source twice in one process gives the same result
#     (nothing is left over from the first run).
#
# With the sanitizer build (the default for c2wasm-emb) any leak, overflow
# or undefined behaviour in a compile fails the test.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
EMB="$SCRIPT_DIR/../c2wasm-emb"
STD="$SCRIPT_DIR/../c2wasm"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
GREEN='\033[0;32m'; RED='\033[0;31m'; NC='\033[0m'

[ -x "$EMB" ] || { echo "c2wasm-emb not found: run 'make c2wasm-emb'"; exit 1; }
[ -x "$STD" ] || { echo "c2wasm not found: run 'make'"; exit 1; }

ok()  { echo -e "  ${GREEN}PASS${NC}  $1"; pass=$((pass + 1)); }
bad() { echo -e "  ${RED}FAIL${NC}  $1"; [ -n "${2:-}" ] && echo "$2" | head -6 | sed 's/^/        /'; fail=$((fail + 1)); }
sanitizer_line() { grep -E "runtime error|AddressSanitizer|LeakSanitizer" "$1" | head -3; }

echo "=== c2wasm embedded-configuration tests ==="
echo ""
echo "--- the test suite, embedded build against standalone ---"
for src in "$SCRIPT_DIR"/*.c; do
    name=$(basename "$src" .c)
    "$EMB" "$src" -o "$T/e.wasm" -n 2 >"$T/e.txt" 2>&1; erc=$?
    "$STD" "$src" -o "$T/s.wasm" >"$T/s.txt" 2>&1; src_rc=$?
    san=$(sanitizer_line "$T/e.txt")
    if [ -n "$san" ]; then bad "$name  (sanitizer)" "$san"; continue; fi
    case "$name" in
    reject_*)
        if [ $erc -ne 0 ]; then ok "$name  (rejected)"; else bad "$name  (should have been rejected)"; fi
        continue ;;
    esac
    if [ $erc -eq 0 ]; then
        # __DATE__ / __TIME__ / __COUNTER__ programs differ run to run
        if [ $src_rc -ne 0 ]; then bad "$name  (embedded compiles, standalone does not)"
        elif [ "$name" = predefined_macros ] || cmp -s "$T/e.wasm" "$T/s.wasm"; then ok "$name"
        else bad "$name  (embedded and standalone modules differ)"; fi
    elif grep -q "limit" "$T/e.txt"; then
        ok "$name  (over a device limit: $(grep -m1 -o 'error: .*' "$T/e.txt" | cut -c1-70))"
    else
        bad "$name  (embedded build fails without naming a limit)" "$(cat "$T/e.txt")"
    fi
done

echo ""
echo "--- limits of the device build ---"
# limit NAME "expected message text" FILE_AT_LIMIT FILE_OVER_LIMIT
limit() {
    local name="$1" want="$2" at="$3" over="$4"
    "$EMB" "$at" -o "$T/l.wasm" -n 2 >"$T/l.txt" 2>&1; local rc_at=$?
    local san; san=$(sanitizer_line "$T/l.txt")
    "$EMB" "$over" -o "$T/l2.wasm" -n 2 >"$T/l2.txt" 2>&1; local rc_over=$?
    san="$san$(sanitizer_line "$T/l2.txt")"
    if [ -n "$san" ]; then bad "$name  (sanitizer)" "$san"
    elif [ $rc_at -ne 0 ]; then bad "$name  (at the limit: should compile)" "$(cat "$T/l.txt")"
    elif [ $rc_over -eq 0 ]; then bad "$name  (over the limit: should fail)"
    elif ! grep -qF -- "$want" "$T/l2.txt"; then bad "$name  (message should contain: $want)" "$(cat "$T/l2.txt")"
    elif [ "$(grep -cF -- "$want" "$T/l2.txt")" -ne 2 ]; then bad "$name  (message should appear once per compile)" "$(cat "$T/l2.txt")"
    else ok "$name  ($want)"; fi
}
H='#include <conez_api.h>'
# rep N 'text': the text N times, with @ replaced by 0, 1, 2, ... and \n by a newline
rep() { local n=$1 i; for ((i = 0; i < n; i++)); do printf '%b' "${2//@/$i}"; done; }

gen_funcs()  { { echo "$H"; rep $(($1 - 1)) 'int f@(int x) { return x + @; }\n'; echo 'void setup(void) { print_i32(f0(1)); }'; } > "$2"; }
gen_funcs 16 "$T/a.c"; gen_funcs 17 "$T/o.c"
limit "functions" "too many functions (limit 16)" "$T/a.c" "$T/o.c"

# the globals, setup and the one API function used
gen_syms()   { { echo "$H"; rep $(($1 - 2)) 'int g@;\n'; echo 'void setup(void) { print_i32(g0); }'; } > "$2"; }
gen_syms 256 "$T/a.c"; gen_syms 257 "$T/o.c"
limit "symbols" "too many symbols (limit 256)" "$T/a.c" "$T/o.c"

gen_locals() { { echo "$H"; echo 'void setup(void) {'; rep $1 '    int v@ = @;\n'; echo '    print_i32(v0); }'; } > "$2"; }
gen_locals 64 "$T/a.c"; gen_locals 65 "$T/o.c"
limit "locals in one function" "too many local variables in one function (limit 64)" "$T/a.c" "$T/o.c"

gen_calls()  { { echo "$H"; echo 'void setup(void) {'; rep $1 '    print_i32(@);\n'; echo '}'; } > "$2"; }
gen_calls 128 "$T/a.c"; gen_calls 129 "$T/o.c"
limit "calls in one function" "too many function calls in one function (limit 128)" "$T/a.c" "$T/o.c"

gen_loops()  { { echo "$H"; echo 'void setup(void) { int n = 0;'; rep $1 'while (n < @)\n'; echo 'n++;'; echo 'print_i32(n); }'; } > "$2"; }
gen_loops 32 "$T/a.c"; gen_loops 33 "$T/o.c"
limit "nested loops" "loops and switches nested too deeply (limit 32)" "$T/a.c" "$T/o.c"

gen_structs() { { echo "$H"; rep $1 'struct S@ { int a; };\n'; echo 'void setup(void) { struct S0 s; s.a = 1; print_i32(s.a); }'; } > "$2"; }
gen_structs 8 "$T/a.c"; gen_structs 9 "$T/o.c"
limit "struct types" "too many struct types (limit 8)" "$T/a.c" "$T/o.c"

gen_fields() { { echo "$H"; echo 'struct S {'; rep $1 '    int f@;\n'; echo '};'; echo 'void setup(void) { struct S s; s.f0 = 1; print_i32(s.f0); }'; } > "$2"; }
gen_fields 8 "$T/a.c"; gen_fields 9 "$T/o.c"
limit "struct fields" "too many fields in struct S (limit 8)" "$T/a.c" "$T/o.c"

gen_data()   { { echo "$H"; echo "char big[$1];"; echo 'void setup(void) { big[0] = 1; print_i32(big[0]); }'; } > "$2"; }
gen_data 4000 "$T/a.c"; gen_data 4200 "$T/o.c"
limit "global data" "global data is full" "$T/a.c" "$T/o.c"

gen_expr()   { { echo "$H"; echo 'void setup(void) { int x = 1;'; printf 'print_i32('; rep $1 '(x + '; printf 'x'; rep $1 ')'; echo '); }'; } > "$2"; }
gen_expr 10 "$T/a.c"; gen_expr 30 "$T/o.c"
limit "expression nesting" "expression nested too deeply (limit 24)" "$T/a.c" "$T/o.c"

gen_blocks() { { echo "$H"; echo 'void setup(void) { int n = 0;'; rep $1 '{\n'; echo 'n++;'; rep $1 '}\n'; echo 'print_i32(n); }'; } > "$2"; }
gen_blocks 38 "$T/a.c"; gen_blocks 41 "$T/o.c"
limit "statement nesting" "statements nested too deeply (limit 40)" "$T/a.c" "$T/o.c"

gen_macros() { { echo "$H"; echo '#define M0 7'; local i; for ((i = 1; i <= $1; i++)); do echo "#define M$i M$((i - 1))"; done; echo "void setup(void) { print_i32(M$1); }"; } > "$2"; }
gen_macros 30 "$T/a.c"; gen_macros 33 "$T/o.c"
limit "macro nesting" "macros nested too deeply (limit 32)" "$T/a.c" "$T/o.c"

gen_ifs()    { { echo "$H"; rep $1 '#if 1\n'; echo 'void setup(void) { print_i32(1); }'; rep $1 '#endif\n'; } > "$2"; }
gen_ifs 32 "$T/a.c"; gen_ifs 33 "$T/o.c"
limit "#if nesting" "#if nested too deeply (limit 32)" "$T/a.c" "$T/o.c"

gen_params() { { echo "$H"; printf 'int f(int p'; rep $(($1 - 1)) ', int q@'; echo ') { return p; }'; echo 'void setup(void) { print_i32(1); }'; } > "$2"; }
gen_params 8 "$T/a.c"; gen_params 9 "$T/o.c"
limit "parameters" "too many function parameters (the limit is 8)" "$T/a.c" "$T/o.c"

gen_printf() { { echo "$H"; printf 'void setup(void) { printf("x"'; rep $1 ', @'; echo '); }'; } > "$2"; }
gen_printf 16 "$T/a.c"; gen_printf 17 "$T/o.c"
limit "printf arguments" "too many printf arguments (limit 16)" "$T/a.c" "$T/o.c"

gen_str()    { { echo "$H"; printf 'void setup(void) { print("'; head -c $1 /dev/zero | tr '\0' 'a'; echo '"); }'; } > "$2"; }
gen_str 1021 "$T/a.c"; gen_str 1022 "$T/o.c"
limit "string literal" "string literal too long (the limit is 1021 characters)" "$T/a.c" "$T/o.c"

gen_ident()  { { echo "$H"; local id; id=$(head -c $1 /dev/zero | tr '\0' 'v'); echo "void setup(void) { int $id = 1; print_i32(1); }"; } > "$2"; }
gen_ident 63 "$T/a.c"; gen_ident 64 "$T/o.c"
limit "identifier length" "identifier too long (64 characters, the limit is 63)" "$T/a.c" "$T/o.c"

gen_dims()   { { echo "$H"; printf 'int a'; rep $1 '[2]'; echo ';'; echo 'void setup(void) { print_i32(sizeof(a)); }'; } > "$2"; }
gen_dims 3 "$T/a.c"; gen_dims 4 "$T/o.c"
limit "array dimensions" "too many array dimensions (limit 3)" "$T/a.c" "$T/o.c"

echo ""
echo "--- what the device's WASM runtime takes ---"
# On the device wasm3 compiles a function with fixed tables (128 entries,
# 256 value slots). The compiler works out what each function needs and
# refuses one that would not fit; before that such a module compiled and
# then failed on the cone ("compiling function overran its stack height
# limit"). The other half: what the compiler accepts has to run on a wasm3
# with the device's limits, which is tools/fwhost/fwhost-dev.

# 8 double parameters, N double locals, three nested 8-argument calls
gen_big() { { echo "$H"
    echo 'double g8(double a, double b, double c, double d, double e, double f, double g, double h) { return a + b + c + d + e + f + g + h; }'
    echo 'double big(double p0, double p1, double p2, double p3, double p4, double p5, double p6, double p7) {'
    rep $1 '    double v@ = @ + p0;\n'
    echo '    return g8(v0, v1, v2, v3, v4, v5, v6, g8(p0, p1, p2, p3, p4, p5, p6, g8(v1, v2, v3, v4, v5, v6, v7, p7)))'
    printf '        '; rep $1 ' + v@'; echo ';'
    echo '}'
    echo 'void setup(void) { print_i32((int)big(1, 2, 3, 4, 5, 6, 7, 8)); }'; } > "$2"; }
gen_big 61 "$T/a.c"; gen_big 62 "$T/o.c"
limit "function size" "it needs 129 entries of the WASM runtime's stack (limit 128)" "$T/a.c" "$T/o.c"

# The compiler's number has to be the firmware's.
cw_h=$(sed -n 's/^#define CW_M3_STACK_HEIGHT  *\([0-9][0-9]*\).*/\1/p' "$SCRIPT_DIR/../c2wasm.h")
fw_h=$(sed -n 's/^[[:space:]]*-D d_m3MaxFunctionStackHeight=\([0-9][0-9]*\).*/\1/p' "$SCRIPT_DIR/../../../firmware/platformio.ini")
if [ -n "$cw_h" ] && [ "$cw_h" = "$fw_h" ]; then ok "the limit is the firmware's  ($cw_h)"
else bad "CW_M3_STACK_HEIGHT ($cw_h) is not the firmware's d_m3MaxFunctionStackHeight ($fw_h)"; fi

FWDEV="$SCRIPT_DIR/../../fwhost/fwhost-dev"
if [ ! -x "$FWDEV" ]; then
    echo "  SKIP  running with the device's limits (needs tools/fwhost: make -C ../fwhost)"
else
    # dev NAME EXPECTED_LINE FILE: the device build compiles it, and it runs
    # with the device's wasm3 limits
    dev() {
        local name="$1" want="$2" src="$3" out
        mkdir -p "$T/dev"
        if ! "$EMB" "$src" -o "$T/dev/prog.wasm" >"$T/dev.txt" 2>&1; then
            bad "$name  (should compile)" "$(cat "$T/dev.txt")"; return
        fi
        out=$("$FWDEV" "$T/dev" /prog.wasm 2>&1)
        if echo "$out" | grep -q "cannot compile\|stack height\|no entry point"; then bad "$name  (the device's wasm3 refuses it)" "$out"
        elif ! echo "$out" | grep -qxF -- "$want"; then bad "$name  (expected a line: $want)" "$out"
        else ok "$name  (runs with the device's limits)"; fi
    }
    # N locals of one type, printed as their sum
    gen_sum() { { echo "$H"; echo 'void setup(void) {'; rep $2 "    $1 v@ = @;\n"; printf '    print_i32((int)(0'; rep $2 ' + v@'; echo ')); }'; } > "$3"; }
    gen_sum int 64 "$T/d.c";         dev "64 int locals" 2016 "$T/d.c"
    # (one fewer: converting the sum takes a temporary)
    gen_sum double 63 "$T/d.c";      dev "63 double locals" 1953 "$T/d.c"
    gen_sum "long long" 63 "$T/d.c"; dev "63 long long locals" 1953 "$T/d.c"
    gen_big 61 "$T/d.c";             dev "the largest function the compiler accepts" 1990 "$T/d.c"

    { echo "$H"; echo 'int f8(int p0, int p1, int p2, int p3, int p4, int p5, int p6, int p7) { return p0 + p7; }'
      echo 'void setup(void) {'; rep 64 '    int v@ = @;\n'; echo '    print_i32(f8(v0, v1, v2, v3, v4, v5, v6, v7)); }'; } > "$T/d.c"
    dev "64 locals and an 8-argument call" 7 "$T/d.c"

    { echo "$H"; echo 'int f8(int p0, int p1, int p2, int p3, int p4, int p5, int p6, int p7) { return p0 + p7; }'
      echo 'void setup(void) { int v0 = 1;'; printf '    int r = '; rep 11 'f8(v0, v0, v0, v0, v0, v0, v0, '; printf 'v0'; rep 11 ')'; echo ';'
      echo '    print_i32(r); }'; } > "$T/d.c"
    dev "8-argument calls nested 11 deep" 12 "$T/d.c"

    { echo "$H"; echo 'void setup(void) {'; rep 47 '    double v@ = @;\n'
      printf '    printf("%%.0f'; rep 15 ' %.0f'; printf '\\n"'; rep 16 ', v@'; echo '); }'; } > "$T/d.c"
    dev "printf with 16 double arguments and 47 locals" "0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15" "$T/d.c"

    # the two programs of the review's report
    { echo "$H"; echo 'void setup(void) { int a[16];'
      for ((k = 0; k < 30; k++)); do echo "    a[$((k % 16))] = $((k + 1));"; done
      echo '    print_i32(a[0] + a[15]); }'; } > "$T/d.c"
    dev "30 array stores in setup" 33 "$T/d.c"

    { echo "$H"; echo 'void setup(void) { float x = 1.5f;'; rep 31 '    printf("%f\\n", x + @.25f);\n'; echo '}'; } > "$T/d.c"
    dev "31 printf calls with a float argument" "31.750000" "$T/d.c"
fi

echo ""
echo "--- #include from an embedder ---"
# The firmware names the script "/demo.c" and the simulator "demo.c";
# neither is a path the header can be opened by. cw_include_root says
# where the files are; messages keep the short names.
mkdir -p "$T/fs/lib"
printf '#pragma once\nint twice(int v) { return 2 * v; }\n' > "$T/fs/defs.h"
printf '#include "../defs.h"\nint four(void) { return twice(2); }\n' > "$T/fs/lib/more.h"
printf '#include <conez_api.h>\n#include "defs.h"\n#include "lib/more.h"\nvoid setup(void) { print_i32(twice(four())); }\n' > "$T/fs/demo.c"
printf '#include <conez_api.h>\n#include "nope.h"\nvoid setup(void) { }\n' > "$T/fs/missing.c"
"$STD" "$T/fs/demo.c" -o "$T/s.wasm" >/dev/null 2>&1
inc_ok() {      # name, file name given to the compiler, include root
    if "$EMB" "$T/fs/demo.c" -o "$T/e.wasm" -n 2 -f "$2" -r "$3" >"$T/e.txt" 2>&1 && cmp -s "$T/e.wasm" "$T/s.wasm" &&
       [ -z "$(sanitizer_line "$T/e.txt")" ]; then ok "$1"; else bad "$1" "$(cat "$T/e.txt")"; fi
}
inc_ok "header next to the script, firmware style (/demo.c under a mount point)" "/demo.c" "$T/fs"
inc_ok "header next to the script, simulator style (bare name, directory as root)" "demo.c" "$T/fs/"
"$EMB" "$T/fs/missing.c" -o "$T/e.wasm" -f "/missing.c" -r "$T/fs" >"$T/e.txt" 2>&1
if grep -qF "/missing.c:2: error: cannot open header file '/nope.h'" "$T/e.txt"; then ok "missing header: the message shows the script's own names"
else bad "missing header message" "$(cat "$T/e.txt")"; fi
if "$EMB" "$T/fs/demo.c" -o "$T/e.wasm" -f "/demo.c" >"$T/e.txt" 2>&1; then bad "without a root the header must not be found"
else ok "without a root the header is not found (as before)"; fi

echo ""
echo "--- names the embedded build exports ---"
# The firmware and the simulator link the compiler into one program with
# bas2wasm, lwIP or Qt and the libraries Qt loads: an external name without
# the prefix can take the place of someone else's function (an unprefixed
# `accept` in lexer.c did, in the simulator). See c2wasm_platform.h.
if command -v nm >/dev/null 2>&1; then
    printf '#include "c2wasm_platform.c"\n#include "c2wasm_all.c"\n' > "$T/all.c"
    if ${CC:-cc} -c -O1 -w -DC2WASM_EMBEDDED -I"$SCRIPT_DIR/.." -I"$SCRIPT_DIR/../../../firmware/src/wasm" \
           -o "$T/all.o" "$T/all.c" >"$T/cc.txt" 2>&1; then
        strip_us=cat; [ "$(uname)" = Darwin ] && strip_us="sed s/^_//"
        un=$(nm -g --defined-only "$T/all.o" | awk '{print $3}' | $strip_us | grep -v '^cw_\|^c2wasm_' | tr '\n' ' ')
        n=$(nm -g --defined-only "$T/all.o" | wc -l)
        if [ -z "$un" ]; then ok "all $n external names have the cw_ or c2wasm_ prefix"
        else bad "external names without the cw_ prefix (add them to c2wasm_platform.h)" "$un"; fi
    else
        bad "cannot build the embedded object" "$(cat "$T/cc.txt")"
    fi
else
    echo "  SKIP  nm not installed"
fi

echo ""
echo "=== Embedded results: $pass passed, $fail failed ==="
[ $fail -eq 0 ]

#!/bin/sh
# Build each test/*.c with clang and run it on every host given as an argument;
# the output must match the test's .expected file. Called by `make test`.
# A host that is not built is skipped, as is everything without clang.
cd "$(dirname "$0")" || exit 1
CLANG=${CLANG:-clang}
if ! command -v "$CLANG" >/dev/null 2>&1; then
    echo "C module tests: SKIPPED ($CLANG not found)"
    exit 0
fi
fail=0
for src in *.c; do
    t=${src%.c}
    mkdir -p "out/$t"
    # The flags of tools/wasm/Makefile (the documented way to build a C
    # module), so this is also the check that a module built that way loads
    # at all. Without -fno-builtin clang turns the constant printf() calls at
    # the top of format.c into puts()/putchar() calls, which either become
    # imports that no host provides or print the wrong text (the first line
    # comes out as "puts line").
    # -Wno-format: format.c passes odd formats on purpose.
    if ! "$CLANG" --target=wasm32 -mbulk-memory -O2 -fno-builtin -nostdlib -I ../../wasm \
            -Wno-format -Wno-format-invalid-specifier \
            -Wl,--no-entry -Wl,--export=setup -Wl,--allow-undefined -Wl,-z,stack-size=8192 \
            -o "out/$t/prog.wasm" "$src"; then
        echo "$t: FAILED to build (clang needs the wasm32 target and wasm-ld)"
        fail=1
        continue
    fi
    for host in "$@"; do
        name=$(basename "$host")
        if [ ! -x "$host" ]; then
            echo "$t on $name: SKIPPED (not built)"
            continue
        fi
        "$host" "$PWD/out/$t" /prog.wasm > "out/$t/$name.raw" 2> "out/$t/$name.err" < /dev/null
        status=$?
        # Drop the host's own first and last lines; keep what the module printed.
        sed -e '/^wasm: running /d' -e '/^wasm: DONE$/d' "out/$t/$name.raw" > "out/$t/$name.txt"
        if [ $status -ne 0 ] || [ -s "out/$t/$name.err" ]; then
            echo "$t on $name: FAILED (exit $status)"
            cat "out/$t/$name.err"
            fail=1
        elif ! diff -a "$t.expected" "out/$t/$name.txt" > "out/$t/$name.diff"; then
            echo "$t on $name: FAILED (expected < > got)"
            cat -v "out/$t/$name.diff"
            fail=1
        else
            echo "$t on $name: passed"
        fi
    done
done
exit $fail

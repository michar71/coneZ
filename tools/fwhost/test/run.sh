#!/bin/sh
# Build test/format.c with clang and run it on each host given as an argument;
# the output must match test/format.expected. Called by `make test`.
# A host that is not built is skipped, as is the whole test without clang.
cd "$(dirname "$0")" || exit 1
CLANG=${CLANG:-clang}
if ! command -v "$CLANG" >/dev/null 2>&1; then
    echo "format test: SKIPPED ($CLANG not found)"
    exit 0
fi
mkdir -p out
# The flags of tools/wasm/Makefile (the documented way to build a C module),
# so this is also the check that a module built that way loads at all:
# without -fno-builtin clang turns the constant printf() calls at the top of
# format.c into puts()/putchar() calls, which either become imports that no
# host provides or print the wrong text (the first line comes out as
# "puts line").
# -Wno-format: the test passes odd formats on purpose.
if ! "$CLANG" --target=wasm32 -mbulk-memory -O2 -fno-builtin -nostdlib -I ../../wasm \
        -Wno-format -Wno-format-invalid-specifier \
        -Wl,--no-entry -Wl,--export=setup -Wl,--allow-undefined -Wl,-z,stack-size=8192 \
        -o out/prog.wasm format.c; then
    echo "format test: FAILED to build (clang needs the wasm32 target and wasm-ld)"
    exit 1
fi
fail=0
for host in "$@"; do
    name=$(basename "$host")
    if [ ! -x "$host" ]; then
        echo "format test on $name: SKIPPED (not built)"
        continue
    fi
    "$host" "$PWD/out" /prog.wasm > "out/$name.raw" 2> "out/$name.err" < /dev/null
    status=$?
    # Drop the host's own first and last lines; keep what the module printed.
    sed -e '/^wasm: running /d' -e '/^wasm: DONE$/d' "out/$name.raw" > "out/$name.txt"
    if [ $status -ne 0 ] || [ -s "out/$name.err" ]; then
        echo "format test on $name: FAILED (exit $status)"
        cat "out/$name.err"
        fail=1
    elif ! diff -a format.expected "out/$name.txt" > "out/$name.diff"; then
        echo "format test on $name: FAILED (expected < > got)"
        cat -v "out/$name.diff"
        fail=1
    else
        echo "format test on $name: passed"
    fi
done
exit $fail

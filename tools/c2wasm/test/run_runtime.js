#!/usr/bin/env node
// c2wasm runtime tests: compile each test program, run it, and compare what it
// prints with the `// EXPECTED:` block at the top of the file.
//
//   // EXPECTED:
//   // 42
//   // 3.14
//   #include <conez_api.h>
//   void setup(void) { print_i32(42); print_f32(3.14f); }
//
// A run is what the device does with the module: setup(), then loop() -- once
// here, where the device calls it until the script is stopped (and not at all
// if setup() has set param 0 to 1, as on the device). A trap ends the run and
// is part of the output, as a last line "TRAP: <V8's text>".
//
// Two ways to run:
//
//   node run_runtime.js                 this file's JavaScript imports, which
//                                       reproduce the firmware's (below)
//   node run_runtime.js --host <bin>    the real host code: tools/fwhost/
//                                       fwhost-dram or -psram (the firmware's
//                                       own wasm3 and imports, built for this
//                                       machine) or the simulator's
//                                       conez-wasm-run; `make test-host`,
//                                       `make test-sim`
//
// The EXPECTED blocks are what the firmware prints: they were taken from
// fwhost, and the same programs built with clang agree (run_differential.js).
// Every test that is not a reject_* test must have one -- a test that checks
// nothing is reported as a failure, as is a run that cannot start.
//
// "// HOSTS: <kinds> (why)" limits a test to some hosts: node, fwhost, sim;
// "real" means fwhost and sim.
//
// --update a,b    rewrite the EXPECTED blocks of the named tests with what this
//                 run printed (also with --host). For deliberate changes only:
//                 read the diff.
// --generate      add an EXPECTED block to each test that has none, from what
//                 this run prints (use it with --host).
//
// The JavaScript imports follow firmware/src/wasm: the printf formatter
// (wasm_format.cpp), the print, file, math and curve imports, the two-tier
// allocator (wasm_imports_string.cpp), params and random_int. The hardware
// imports (LEDs, sensors, clock, GPIO, compression) return the same fixed
// values as fwhost's stubs (tools/fwhost/fwhost.cpp). Files live in a fresh
// directory per test, which also holds the module as /prog.wasm, as on the
// real hosts.

const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync, spawnSync } = require('child_process');

const testDir = __dirname;
const c2wasm = path.resolve(testDir, '..', 'c2wasm');
const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'c2wasm_runtime_'));
process.on('exit', () => fs.rmSync(tmpDir, { recursive: true, force: true }));

const GREEN = '\x1b[0;32m', RED = '\x1b[0;31m', NC = '\x1b[0m';

function parseExpected(src) {
    const m = src.match(/^\/\/\s*EXPECTED:\s*\n((?:\/\/.*\n)+)/m);
    if (!m) return null;
    return m[1].split('\n')
        .filter(l => l.startsWith('//'))
        .map(l => l.replace(/^\/\/\s?/, ''))
        .join('\n').trim();
}

// ===========================================================================
//  C's printf conversions, as the hosts' C libraries do them
// ===========================================================================
// Floating point is formatted from the exact binary value with ties rounded
// to even, as glibc and newlib do: JavaScript's toFixed()/toExponential()
// round ties up, so they cannot be used.

const pow10 = n => 10n ** BigInt(n);

// |v| as N / 10^k, exactly (v finite).
function exactDecimal(v) {
    const dv = new DataView(new ArrayBuffer(8));
    dv.setFloat64(0, Math.abs(v));
    const hi = dv.getUint32(0), lo = dv.getUint32(4);
    const bexp = (hi >>> 20) & 0x7ff;
    let mant = (BigInt(hi & 0xfffff) << 32n) | BigInt(lo);
    let e;
    if (bexp === 0) e = -1074; else { mant |= 1n << 52n; e = bexp - 1075; }
    if (e >= 0) return { N: mant << BigInt(e), k: 0 };
    return { N: mant * (5n ** BigInt(-e)), k: -e };
}

// round(N / 10^k * 10^s), ties to even.
function roundScaled(N, k, s) {
    const sh = s - k;
    if (sh >= 0) return N * pow10(sh);
    const d = pow10(-sh);
    const q = N / d, r2 = 2n * (N % d);
    return (r2 > d || (r2 === d && (q & 1n))) ? q + 1n : q;
}

function digitsFixed(x, p) {                // %.<p>f of the magnitude
    const s = roundScaled(x.N, x.k, p).toString();
    if (p === 0) return s;
    const t = s.padStart(p + 1, '0');
    return t.slice(0, t.length - p) + '.' + t.slice(t.length - p);
}

function digitsExp(x, p) {                  // %.<p>e of the magnitude: mantissa and exponent
    let X = 0, Q = 0n;
    if (x.N !== 0n) {
        X = x.N.toString().length - 1 - x.k;
        Q = roundScaled(x.N, x.k, p - X);
        if (Q === pow10(p + 1)) { X += 1; Q = pow10(p); }
    }
    const s = Q.toString().padStart(p + 1, '0');
    return { m: s[0] + (p > 0 ? '.' + s.slice(1) : ''), X };
}

const expText = (X, upper) => (upper ? 'E' : 'e') + (X < 0 ? '-' : '+') + String(Math.abs(X)).padStart(2, '0');

function signBit(v) {
    const dv = new DataView(new ArrayBuffer(8));
    dv.setFloat64(0, v);
    return (dv.getUint32(0) >>> 31) === 1;
}

// snprintf(buf, big, spec, value) for one complete conversion spec as the
// formatter builds it ("%-08.3f", "%lld", ...). kind: 'int', 'uint', 'char'
// or 'double'; value is a Number or, for the 64-bit ones, a BigInt.
function fmtOne(spec, kind, value) {
    const m = /^%([-0 +#]*)(\d*)(?:\.(\d*))?(ll)?([diuxXocfeEgG])$/.exec(spec);
    if (!m) throw new Error('formatter model: unexpected spec ' + JSON.stringify(spec));
    const [, flags, w, p, , conv] = m;
    const left = flags.includes('-'), zero = flags.includes('0') && !left;
    const plus = flags.includes('+'), space = flags.includes(' '), alt = flags.includes('#');
    const width = w ? Math.min(parseInt(w, 10), 100000) : 0;
    const prec = p === undefined ? -1 : (p === '' ? 0 : Math.min(parseInt(p, 10), 100000));
    const field = (prefix, body, zeroPad) => {
        const n = width - prefix.length - body.length;
        if (n <= 0) return prefix + body;
        if (left) return prefix + body + ' '.repeat(n);
        if (zeroPad) return prefix + '0'.repeat(n) + body;
        return ' '.repeat(n) + prefix + body;
    };
    if (kind === 'int') {
        let v = BigInt(value);
        const neg = v < 0n;
        if (neg) v = -v;
        let body = (prec === 0 && v === 0n) ? '' : v.toString();
        if (prec > body.length) body = body.padStart(prec, '0');
        return field(neg ? '-' : plus ? '+' : space ? ' ' : '', body, zero && prec < 0);
    }
    if (kind === 'uint') {
        const v = BigInt(value);
        let body = (prec === 0 && v === 0n) ? '' : v.toString(conv === 'u' ? 10 : conv === 'o' ? 8 : 16);
        if (conv === 'X') body = body.toUpperCase();
        if (prec > body.length) body = body.padStart(prec, '0');
        if (alt && conv === 'o' && !body.startsWith('0')) body = '0' + body;
        const prefix = (alt && v !== 0n && conv === 'x') ? '0x' : (alt && v !== 0n && conv === 'X') ? '0X' : '';
        return field(prefix, body, zero && prec < 0);
    }
    if (kind === 'char')                    // glibc pads %c with spaces even with the 0 flag
        return field('', String.fromCharCode(value & 0xff), false);
    // double
    const v = value, upper = conv === 'E' || conv === 'G';
    const prefix = signBit(v) ? '-' : plus ? '+' : space ? ' ' : '';
    if (!isFinite(v)) {
        const t = Number.isNaN(v) ? 'nan' : 'inf';
        return field(prefix, upper ? t.toUpperCase() : t, false);
    }
    const x = exactDecimal(v);
    let body;
    if (conv === 'f') {
        body = digitsFixed(x, prec < 0 ? 6 : prec);
        if (alt && !body.includes('.')) body += '.';
    } else if (conv === 'e' || conv === 'E') {
        const e = digitsExp(x, prec < 0 ? 6 : prec);
        body = e.m + (alt && !e.m.includes('.') ? '.' : '') + expText(e.X, upper);
    } else {                                // %g: P significant digits
        const P = prec < 0 ? 6 : prec === 0 ? 1 : prec;
        const e = digitsExp(x, P - 1);
        let s, ex = '';
        if (P > e.X && e.X >= -4) s = digitsFixed(x, P - 1 - e.X);
        else { s = e.m; ex = expText(e.X, upper); }
        // glibc: with '#', a value whose rounding carries it from the fixed
        // form into the exponent form (999999.5 -> 1e+06) keeps no zeros:
        // "1.e+06", where "1.00000e+06" would be expected.
        if (alt && ex && e.X === P && x.N.toString().length - 1 - x.k === P - 1) s = '1.';
        if (!alt && s.includes('.')) s = s.replace(/0+$/, '').replace(/\.$/, '');
        if (alt && !s.includes('.')) s += '.';
        body = s + ex;
    }
    return field(prefix, body, zero);
}

// printf("%g", v): print_f32 and print_f64.
const fmtG = v => fmtOne('%g', 'double', v);

// ===========================================================================
//  The firmware's host imports, for one run
// ===========================================================================

const STR_POOL_START = 0x8000;      // wasm_imports_string.cpp
const STR_POOL_END   = 0xF000;
const MAX_OPEN = 4;                 // wasm_imports_file.cpp
const MAX_PATH = 128;

// Every import the compiler can emit, with its result type, from imports.c:
// the hardware ones become fixed-value stubs.
const IMPORT_RESULT = (() => {
    const src = fs.readFileSync(path.join(testDir, '..', 'imports.c'), 'utf8');
    const t = {};
    for (const m of src.matchAll(/\{"(\w+)",\s*\d+,\{[^}]*\},\s*(\d),\{([^}]*)\}\}/g))
        t[m[1]] = m[2] === '0' ? 'void' : m[3].trim();
    return t;
})();

function newState(fsRoot) {
    return { output: '', instance: null, pool: null, low: null, problems: [], fsRoot,
             files: new Array(MAX_OPEN).fill(null), dirs: new Array(MAX_OPEN).fill(null),
             rng: 12345, params: new Array(16).fill(0) };
}

function makeImports(state) {
    const buf = () => state.instance.exports.memory.buffer;
    const memU8 = () => new Uint8Array(buf());
    const memDV = () => new DataView(buf());
    const memSize = () => buf().byteLength;
    const check = (off, len) => (off >>> 0) + len <= memSize();     // wasm_mem_check
    const out = s => { state.output += s; };                         // printfnl()
    const trap = msg => { throw new WebAssembly.RuntimeError(msg); };

    // wasm_mem_strlen: -1 when out of bounds or unterminated
    const strlen = (p) => {
        p >>>= 0;
        const mem = memU8();
        if (p >= mem.length) return -1;
        let q = p;
        while (q < mem.length && mem[q] !== 0) q++;
        return q < mem.length ? q - p : -1;
    };
    // wasm_mem_read_str: up to max-1 bytes, stopping at a NUL or the end of memory
    const readStr = (p, max) => {
        p >>>= 0;
        const mem = memU8();
        let s = '';
        while (p < mem.length && s.length < max - 1 && mem[p] !== 0) s += String.fromCharCode(mem[p++]);
        return s;
    };
    const writeBytes = (p, s) => { const mem = memU8(); for (let i = 0; i < s.length; i++) mem[p + i] = s.charCodeAt(i) & 0xff; };

    // ---- Allocators: a model of wasm_imports_string.cpp ----
    // Block tables with first-fit, splitting and coalescing: the string pool
    // [0x8000, 0xF000) with 128 records, the low heap [_heap_ptr, 0x8000)
    // with 32. malloc/calloc try the low heap first, then the pool. Freed
    // bytes are poisoned here (not on the device), so use after free shows;
    // a free of something that is not allocated fails the test.
    const mkTable = (max, lo, hi) => ({ a: [], max, bump: lo, lo, hi });
    if (!state.pool) state.pool = mkTable(128, STR_POOL_START, STR_POOL_END);
    const spare = (t) => {
        for (let i = 0; i < t.a.length; i++) if (!t.a[i].in_use && t.a[i].size === 0) return i;
        if (t.a.length < t.max) { t.a.push({ offset: 0, size: 0, in_use: false }); return t.a.length - 1; }
        return -1;
    };
    const talloc = (t, size) => {
        if (t.lo === 0) return 0;                       // low heap disabled (no _heap_ptr)
        if (size <= 0) size = 1;
        if (size > t.hi - t.lo) return 0;
        size = (size + 3) & ~3;
        for (let i = 0; i < t.a.length; i++) {
            const r = t.a[i];
            if (!r.in_use && r.size >= size) {
                const rest = r.size - size;
                r.in_use = true;
                if (rest >= 4) {
                    const sl = spare(t);
                    if (sl >= 0) { t.a[sl] = { offset: r.offset + size, size: rest, in_use: false }; r.size = size; }
                }
                memU8().fill(0, r.offset, r.offset + size);
                return r.offset;
            }
        }
        if (t.bump + size > t.hi) return 0;
        const sl = spare(t);
        if (sl < 0) return 0;
        const off = t.bump; t.bump += size;
        t.a[sl] = { offset: off, size, in_use: true };
        memU8().fill(0, off, off + size);
        return off;
    };
    const tsize = (t, p) => { const r = t.a.find(r => r.offset === p && r.in_use); return r ? r.size : 0; };
    const tfree = (t, ptr, what) => {
        let idx = t.a.findIndex(r => r.offset === ptr && r.in_use);
        if (idx < 0) { state.problems.push(`${what}(0x${ptr.toString(16)}): not an allocated block (double or invalid free)`); return; }
        memU8().fill(0x23, ptr, ptr + t.a[idx].size);
        t.a[idx].in_use = false;
        for (let i = 0; i < t.a.length; i++) if (i !== idx && !t.a[i].in_use && t.a[i].size > 0 && t.a[idx].offset + t.a[idx].size === t.a[i].offset) { t.a[idx].size += t.a[i].size; t.a[i].size = 0; break; }
        for (let i = 0; i < t.a.length; i++) if (i !== idx && !t.a[i].in_use && t.a[i].size > 0 && t.a[i].offset + t.a[i].size === t.a[idx].offset) { t.a[i].size += t.a[idx].size; t.a[idx].size = 0; idx = i; break; }
        if (t.a[idx].offset + t.a[idx].size === t.bump) { t.bump = t.a[idx].offset; t.a[idx].size = 0; }
        while (t.a.length > 0 && t.a[t.a.length - 1].size === 0) t.a.pop();
    };
    const lowHeap = () => {
        if (!state.low) {
            const hp = state.instance.exports._heap_ptr;
            state.low = mkTable(32, hp ? hp.value >>> 0 : 0, STR_POOL_START);
        }
        return state.low;
    };
    const anyAlloc = (size) => talloc(lowHeap(), size) || talloc(state.pool, size);
    const tableOf = (p) => (p < STR_POOL_START) ? lowHeap() : state.pool;
    const trealloc = (t, ptr, size) => {         // low_heap_realloc / pool_realloc
        if (size <= 0) { tfree(t, ptr, 'realloc'); return 0; }
        size = (size + 3) & ~3;
        const old = tsize(t, ptr);
        if (old === 0) return 0;
        if (old >= size) return ptr;
        const np = talloc(t, size);
        if (np === 0) return 0;
        memU8().copyWithin(np, ptr, ptr + Math.min(old, size));
        tfree(t, ptr, 'realloc');
        return np;
    };

    // ---- printf / snprintf: wasm_format.cpp, step by step ----
    function vformat(fmtOff, argsOff, outSize) {
        fmtOff >>>= 0;
        if (fmtOff >= memSize()) return { r: -1, text: '' };
        const fmt = readStr(fmtOff, 512);
        const dv = memDV();
        let aoff = argsOff >>> 0, pos = 0, err = false;
        const res = [];
        const put = ch => { if (pos < outSize - 1) res.push(ch); pos++; };
        for (let i = 0; i < fmt.length && !err; i++) {
            if (fmt[i] !== '%') { put(fmt[i]); continue; }
            i++;
            if (i >= fmt.length) break;
            if (fmt[i] === '%') { put('%'); continue; }
            const spec = ['%'];             // char spec[32], built as the firmware builds it
            let sp = 1, left = false, width = 0, prec = -1;
            const specNum = (n) => {        // snprintf(spec + sp, sizeof(spec) - sp, "%d", n)
                const t = String(n);
                for (let j = 0; j < t.length && sp + j < 31; j++) spec[sp + j] = t[j];
                sp += t.length;
            };
            while (i < fmt.length && '-0 +#'.includes(fmt[i])) {
                if (fmt[i] === '-') left = true;
                if (sp < 28) spec[sp++] = fmt[i];
                i++;
            }
            if (i < fmt.length && fmt[i] === '*') {
                if (!check(aoff, 4)) { err = true; break; }
                let w = dv.getInt32(aoff, true); aoff += 4;
                w = Math.max(-999, Math.min(999, w));
                if (w < 0) { left = true; width = -w; } else width = w;
                if (sp < 31) specNum(w);
                i++;
            } else {
                while (i < fmt.length && fmt[i] >= '0' && fmt[i] <= '9') {
                    if (sp < 28) spec[sp++] = fmt[i];
                    if (width < 999) width = width * 10 + (fmt.charCodeAt(i) - 48);
                    i++;
                }
                if (width > 999) width = 999;
            }
            if (i < fmt.length && fmt[i] === '.') {
                if (sp < 28) spec[sp++] = '.';
                i++;
                if (i < fmt.length && fmt[i] === '*') {
                    if (!check(aoff, 4)) { err = true; break; }
                    let p = dv.getInt32(aoff, true); aoff += 4;
                    p = Math.max(0, Math.min(999, p));
                    prec = p;
                    if (sp < 31) specNum(p);
                    i++;
                } else {
                    prec = 0;
                    while (i < fmt.length && fmt[i] >= '0' && fmt[i] <= '9') {
                        if (sp < 28) spec[sp++] = fmt[i];
                        if (prec < 999) prec = prec * 10 + (fmt.charCodeAt(i) - 48);
                        i++;
                    }
                    if (prec > 999) prec = 999;
                }
            }
            let lcount = 0;
            while (i < fmt.length && 'lhzjt'.includes(fmt[i])) { if (fmt[i] === 'l') lcount++; i++; }
            const isLL = lcount >= 2;
            if (i >= fmt.length) break;
            const conv = fmt[i];
            if (sp > 28) sp = 28;
            const specStr = (...tail) => spec.slice(0, sp).join('') + tail.join('');
            let tmp = '';
            switch (conv) {
            case 'd': case 'i':
            case 'u': case 'x': case 'X': case 'o': {
                const signed = conv === 'd' || conv === 'i';
                if (isLL) {
                    aoff = (aoff + 7) & ~7;
                    if (!check(aoff, 8)) { err = true; break; }
                    const v = signed ? dv.getBigInt64(aoff, true) : dv.getBigUint64(aoff, true); aoff += 8;
                    tmp = fmtOne(specStr('ll', conv), signed ? 'int' : 'uint', v);
                } else {
                    if (!check(aoff, 4)) { err = true; break; }
                    const v = signed ? dv.getInt32(aoff, true) : dv.getUint32(aoff, true); aoff += 4;
                    tmp = fmtOne(specStr(conv), signed ? 'int' : 'uint', v);
                }
                break;
            }
            case 'c':
                if (!check(aoff, 4)) { err = true; break; }
                tmp = fmtOne(specStr('c'), 'char', dv.getInt32(aoff, true)); aoff += 4;
                break;
            case 'f': case 'e': case 'g': case 'E': case 'G':
                aoff = (aoff + 7) & ~7;
                if (!check(aoff, 8)) { err = true; break; }
                tmp = fmtOne(specStr(conv), 'double', dv.getFloat64(aoff, true)); aoff += 8;
                break;
            case 's': {                     // straight from guest memory; "(null)" if bad
                if (!check(aoff, 4)) { err = true; break; }
                const sptr = dv.getUint32(aoff, true); aoff += 4;
                let slen = strlen(sptr), s;
                if (slen < 0) { s = '(null)'; slen = 6; }
                if (prec >= 0 && slen > prec) slen = prec;
                s = (s === undefined) ? readStr(sptr, slen + 1) : s.slice(0, slen);
                const pad = width > slen ? ' '.repeat(width - slen) : '';
                for (const ch of left ? s + pad : pad + s) put(ch);
                break;
            }
            case 'p':
                if (!check(aoff, 4)) { err = true; break; }
                tmp = '0x' + dv.getUint32(aoff, true).toString(16); aoff += 4;
                break;
            default:
                tmp = '%' + conv;
            }
            if (err) break;
            for (const ch of tmp.slice(0, 191)) put(ch);    // char tmp[192]
        }
        return { r: err ? -1 : pos, text: res.join('') };
    }

    // ---- sscanf: wasm_format.cpp, one C sscanf per field ----
    // The fields are parsed here as glibc parses them, for decimal, octal and
    // hex integers (with %i's base prefixes) and decimal floats, inf and nan.
    function vsscanf(strOff, fmtOff, argsOff) {
        if ((strOff >>> 0) >= memSize() || (fmtOff >>> 0) >= memSize()) return -1;
        const str = readStr(strOff, 512), fmt = readStr(fmtOff, 256);
        const dv = memDV();
        let aoff = argsOff >>> 0, matches = 0, spos = 0;
        const ws = c => c === ' ' || c === '\t' || c === '\n';
        const cws = c => ' \t\n\v\f\r'.includes(c) && c !== '';      // C isspace
        const ch = i => i < str.length ? str[i] : '';
        const dest = (n) => {
            if (!check(aoff, 4)) return -1;
            const d = dv.getUint32(aoff, true); aoff += 4;
            return check(d, n) ? d : -1;
        };
        // An integer field in base 0/8/10/16 of at most `max` characters:
        // { len, v (BigInt) } or null if there are no digits.
        const scanInt = (s, base, max) => {
            let i = 0, neg = false;
            while (i < s.length && cws(s[i])) i++;
            const lim = i + max;
            if (i < lim && (s[i] === '+' || s[i] === '-')) { neg = s[i] === '-'; i++; }
            if ((base === 0 || base === 16) && i + 1 < lim && s[i] === '0' && (s[i + 1] === 'x' || s[i + 1] === 'X') &&
                i + 2 < Math.min(lim, s.length) && /[0-9a-fA-F]/.test(s[i + 2])) { base = 16; i += 2; }
            else if (base === 0) base = (i < lim && s[i] === '0') ? 8 : 10;
            const digits = base === 16 ? /[0-9a-fA-F]/ : base === 8 ? /[0-7]/ : /[0-9]/;
            let j = i;
            while (j < Math.min(lim, s.length) && digits.test(s[j])) j++;
            if (j === i) return null;
            let v = BigInt(base === 16 ? '0x' + s.slice(i, j) : base === 8 ? '0o' + s.slice(i, j) : s.slice(i, j));
            return { len: j, v: neg ? -v : v };
        };
        const scanFloat = (s, max) => {
            let i = 0;
            while (i < s.length && cws(s[i])) i++;
            const t = s.slice(i, i + max);
            const m = /^[+-]?(?:inf(?:inity)?|nan|(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?)/i.exec(t);
            if (!m) return null;
            let v = m[0].replace(/^([+-]?)inf(inity)?$/i, '$1Infinity');
            v = /nan$/i.test(v) ? NaN : Number(v);
            return { len: i + m[0].length, v };
        };
        for (let i = 0; i < fmt.length; i++) {
            if (fmt[i] !== '%') {
                if (ws(fmt[i])) { while (ws(ch(spos))) spos++; }
                else { if (ch(spos) !== fmt[i]) return matches; spos++; }
                continue;
            }
            i++;
            if (i >= fmt.length) break;
            if (fmt[i] === '%') { if (ch(spos) !== '%') return matches; spos++; continue; }
            let suppress = false;
            if (fmt[i] === '*') { suppress = true; i++; }
            let wstr = '';
            while (i < fmt.length && fmt[i] >= '0' && fmt[i] <= '9') { if (wstr.length < 14) wstr += fmt[i]; i++; }
            const width = wstr ? parseInt(wstr, 10) : 0;
            const max = width > 0 ? width : Infinity;
            let lmod = 0;
            if (fmt[i] === 'h') { i++; lmod = 1; if (fmt[i] === 'h') { i++; lmod = 2; } }
            else if (fmt[i] === 'l') { i++; lmod = 3; if (fmt[i] === 'l') { i++; lmod = 4; } }
            else if (fmt[i] === 'z') { i++; }
            if (i >= fmt.length) break;
            const conv = fmt[i];
            if (conv !== 'c' && conv !== 'n') while (ws(ch(spos))) spos++;
            if (spos >= str.length && conv !== 'n') return matches;
            const rest = str.slice(spos);
            switch (conv) {
            case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
                const base = conv === 'i' ? 0 : (conv === 'x' || conv === 'X') ? 16 : conv === 'o' ? 8 : 10;
                const r = scanInt(rest, base, max);
                if (!r) return matches;
                spos += r.len;
                if (!suppress) {
                    const n = lmod === 4 ? 8 : lmod === 2 ? 1 : lmod === 1 ? 2 : 4;
                    const d = dest(n);
                    if (d < 0) return matches;
                    const v = BigInt.asIntN(64, r.v);
                    if (n === 8) dv.setBigInt64(d, v, true);
                    else if (n === 4) dv.setInt32(d, Number(BigInt.asIntN(32, v)), true);
                    else if (n === 2) dv.setInt16(d, Number(BigInt.asIntN(16, v)), true);
                    else dv.setUint8(d, Number(BigInt.asUintN(8, v)));
                    matches++;
                }
                break;
            }
            case 'f': case 'e': case 'g': case 'E': case 'G': {
                const r = scanFloat(rest, max);
                if (!r) return matches;
                spos += r.len;
                if (!suppress) {
                    const d = dest(lmod >= 3 ? 8 : 4);
                    if (d < 0) return matches;
                    if (lmod >= 3) dv.setFloat64(d, r.v, true); else dv.setFloat32(d, r.v, true);
                    matches++;
                }
                break;
            }
            case 's': {
                const lim = Math.min(width > 0 ? width : 255, 255);
                let j = 0;
                while (j < rest.length && cws(rest[j])) j++;
                const k0 = j;
                while (j < rest.length && j - k0 < lim && !cws(rest[j])) j++;
                if (j === k0) return matches;
                spos += j;
                if (!suppress) {
                    const s = rest.slice(k0, j);
                    const d = dest(s.length + 1);
                    if (d < 0) return matches;
                    writeBytes(d, s + '\0');
                    matches++;
                }
                break;
            }
            case 'c':
                if (spos >= str.length) return matches;
                if (!suppress) {
                    const d = dest(1);
                    if (d < 0) return matches;
                    memU8()[d] = str.charCodeAt(spos) & 0xff;
                    matches++;
                }
                spos++;
                break;
            case 'n':
                if (!suppress) {
                    const d = dest(4);
                    if (d < 0) return matches;
                    dv.setInt32(d, spos, true);
                }
                break;
            default:
                return matches;
            }
        }
        return matches;
    }

    // ---- Files: wasm_imports_file.cpp over this test's directory ----
    // The C stdio behaviour the firmware relies on is modelled per handle: a
    // position, the end-of-file flag (sticky, as glibc's), append mode.
    const MODES = [{ f: 'r', r: 1, w: 0 }, { f: 'w', r: 0, w: 1 }, { f: 'a', r: 0, w: 1 },
                   { f: 'r+', r: 1, w: 1 }, { f: 'w+', r: 1, w: 1 }, { f: 'a+', r: 1, w: 1 }];
    const pathArg = (ptr) => {                  // wasm_extract_path_z + wasm_path_ok
        if (ptr === 0) return null;
        const len = strlen(ptr);
        if (len <= 0 || len >= MAX_PATH) return null;
        const p = readStr(ptr, len + 1);
        if (p[0] !== '/' || p.includes('..') || p.slice(p.lastIndexOf('/') + 1) === 'config.ini') return null;
        return state.fsRoot + p;
    };
    const fh = (h) => (h >= 0 && h < MAX_OPEN) ? state.files[h] : null;
    const fsize = (f) => fs.fstatSync(f.fd).size;
    const getc = (f) => {                       // fgetc(): a byte, or -1
        if (f.eof || !f.r) return -1;
        const b = Buffer.alloc(1);
        if (fs.readSync(f.fd, b, 0, 1, f.pos) !== 1) { f.eof = true; return -1; }
        f.pos++;
        return b[0];
    };
    const readln = (f, cap) => {                // readln_into()
        let s = '';
        const first = getc(f);
        if (first < 0) return s;
        if (first !== 10) {
            s += String.fromCharCode(first);
            while (s.length < cap) {
                const c = getc(f);
                if (c < 0 || c === 10) break;
                s += String.fromCharCode(c);
            }
        }
        if (s.endsWith('\r')) s = s.slice(0, -1);
        return s;
    };
    const fwrite = (f, data) => {               // fwrite(): bytes written
        if (!f.w || data.length === 0) return 0;
        if (f.append) { fs.writeSync(f.fd, data, 0, data.length, null); f.pos = fsize(f); }
        else { fs.writeSync(f.fd, data, 0, data.length, f.pos); f.pos += data.length; }
        return data.length;
    };
    const guestBytes = (p, n) => Buffer.from(memU8().slice(p >>> 0, (p >>> 0) + n));

    const files = {
        file_open: (pathPtr, mode) => {
            const p = pathArg(pathPtr);
            if (!p || mode < 0 || mode > 5) return -1;
            const h = state.files.indexOf(null);
            if (h < 0) return -1;
            let fd;
            try { fd = fs.openSync(p, MODES[mode].f); } catch (e) { return -1; }
            const f = { fd, r: MODES[mode].r, w: MODES[mode].w, append: mode === 2 || mode === 5, pos: 0, eof: false };
            if (mode === 2) f.pos = fsize(f);   // glibc: "a" starts at the end, "a+" at 0
            state.files[h] = f;
            return h;
        },
        file_close: (h) => { const f = fh(h); if (f) { fs.closeSync(f.fd); state.files[h] = null; } },
        file_read: (h, bufPtr, maxLen) => {
            const f = fh(h);
            if (!f || maxLen <= 0 || !check(bufPtr, maxLen)) return -1;
            if (f.eof || !f.r) return 0;
            const n = fs.readSync(f.fd, memU8(), bufPtr >>> 0, maxLen, f.pos);
            f.pos += n;
            if (n < maxLen) f.eof = true;
            return n;
        },
        file_write: (h, bufPtr, len) => {
            const f = fh(h);
            if (!f || len <= 0 || !check(bufPtr, len)) return -1;
            return fwrite(f, guestBytes(bufPtr, len));
        },
        file_size: (h) => { const f = fh(h); if (!f) return -1; f.eof = false; return fsize(f); },
        file_seek: (h, offset, whence) => {
            const f = fh(h);
            if (!f || whence < 0 || whence > 2) return -1;
            const size = fsize(f);
            const target = whence === 0 ? offset : whence === 1 ? f.pos + offset : size + offset;
            if (target < 0 || target > size) return -1;
            f.pos = target; f.eof = false;
            return 0;
        },
        file_tell: (h) => { const f = fh(h); return f ? f.pos : -1; },
        file_eof: (h) => {
            const f = fh(h);
            if (!f || f.eof || !f.r) return 1;
            if (f.pos >= fsize(f)) { f.eof = true; return 1; }
            return 0;
        },
        file_truncate: (h, length) => {
            const f = fh(h);
            if (!f || length < 0) return -1;
            try { fs.ftruncateSync(f.fd, length); return 0; } catch (e) { return -1; }
        },
        file_flush: (h) => fh(h) ? 0 : -1,
        file_readln: (h, bufPtr, bufLen) => {
            const f = fh(h);
            if (!f) return -1;
            if (bufLen < 1 || !check(bufPtr, bufLen)) return -1;
            const s = readln(f, Math.min(bufLen - 1, 255));
            writeBytes(bufPtr >>> 0, s + '\0');
            return s.length;
        },
        file_readln_str: (h) => {
            const f = fh(h);
            if (!f) return 0;
            const s = readln(f, 255);
            if (s.length === 0 && f.eof) return 0;
            const p = talloc(state.pool, s.length + 1);
            if (p) writeBytes(p, s + '\0');
            return p;
        },
        file_writeln: (h, strPtr) => {
            const f = fh(h);
            if (!f) return -1;
            const len = strlen(strPtr);
            if (len < 0) return -1;
            if (len > 0 && fwrite(f, guestBytes(strPtr, len)) !== len) return -1;
            return fwrite(f, Buffer.from('\n')) === 1 ? 0 : -1;
        },
        file_stat: (pathPtr, outPtr) => {
            const p = pathArg(pathPtr);
            if (!p || !check(outPtr, 12)) return -1;
            let st;
            try { st = fs.statSync(p); } catch (e) { return -1; }
            const dv = memDV(), o = outPtr >>> 0, dir = st.isDirectory();
            dv.setInt32(o, dir ? 0 : st.size, true);
            dv.setInt32(o + 4, dir ? 1 : st.isFile() ? 0 : -1, true);
            dv.setInt32(o + 8, Math.floor(st.mtimeMs / 1000) | 0, true);
            return 0;
        },
        file_delete: (p) => { p = pathArg(p); try { if (!p) return -1; fs.unlinkSync(p); return 0; } catch (e) { return -1; } },
        file_rename: (a, b) => {
            a = pathArg(a); b = pathArg(b);
            try { if (!a || !b) return -1; fs.renameSync(a, b); return 0; } catch (e) { return -1; }
        },
        file_mkdir: (p) => { p = pathArg(p); try { if (!p) return -1; fs.mkdirSync(p, 0o755); return 0; } catch (e) { return -1; } },
        file_rmdir: (p) => { p = pathArg(p); try { if (!p) return -1; fs.rmdirSync(p); return 0; } catch (e) { return -1; } },
        dir_open: (pathPtr) => {
            const p = pathArg(pathPtr);
            if (!p) return -1;
            const h = state.dirs.indexOf(null);
            if (h < 0) return -1;
            try { state.dirs[h] = { dir: fs.opendirSync(p), path: p }; } catch (e) { return -1; }
            return h;
        },
        dir_read: (h, outPtr) => {
            const d = (h >= 0 && h < MAX_OPEN) ? state.dirs[h] : null;
            if (!d || !check(outPtr, 260)) return -1;
            const ent = d.dir.readSync();       // readdir() order, without . and ..
            if (!ent) return 0;
            let type = -1;
            try { const st = fs.statSync(d.path + '/' + ent.name); type = st.isDirectory() ? 1 : st.isFile() ? 0 : -1; } catch (e) { }
            memDV().setInt32(outPtr >>> 0, type, true);
            writeBytes((outPtr >>> 0) + 4, ent.name.slice(0, 255) + '\0');
            return 1;
        },
        dir_close: (h) => {
            const d = (h >= 0 && h < MAX_OPEN) ? state.dirs[h] : null;
            if (d) { d.dir.closeSync(); state.dirs[h] = null; }
        },
    };

    // ---- Curves: firmware/src/util/curve.cpp, in float arithmetic ----
    const f = Math.fround;
    const roundf = x => Math.sign(x) * Math.floor(Math.abs(x) + 0.5);
    const lerp = (a, b, t) => f(a + f(t * f(b - a)));
    const clamp01 = t => t < 0 ? 0 : t > 1 ? 1 : t;
    const LARP_MAX_SAMPLES = 4096;
    const larp = (xPos, xMin, xMax, minV, maxV, offset, window, stride) => {
        if (xMin === xMax) return minV;
        const range = (xMax - xMin) | 0;
        const offsetInt = Math.trunc(Math.imul(Math.trunc(range / 2), offset) / 100);
        const windowInt = Math.trunc(Math.imul(offsetInt, window) / 100);
        if (stride < 1) stride = 1;
        let sum = 0, count = 0;
        const half = Math.trunc(windowInt / 2), lo = xPos - half, hi = xPos + half;
        let istride = stride;
        if (hi >= lo && Math.trunc((hi - lo) / istride) >= LARP_MAX_SAMPLES) istride = Math.trunc((hi - lo) / (LARP_MAX_SAMPLES - 1)) + 1;
        for (let i = lo; i <= hi; i += istride) {
            if (i < xMin) sum = f(sum + minV);
            else if (i > xMax) sum = f(sum + maxV);
            else {
                const aMin = (xMin + offsetInt) | 0, aMax = (xMax - offsetInt) | 0;
                const t = clamp01(f(f(i - aMin) / f((aMax - aMin) | 0)));
                sum = f(sum + lerp(f(minV), f(maxV), t));
            }
            count++;
        }
        return count > 0 ? roundf(f(sum / count)) | 0 : minV;
    };
    const larpf = (xPos, xMin, xMax, minV, maxV, offset, window, stride) => {
        if (xMin === xMax) return minV;
        const range = f(xMax - xMin);
        const offsetF = f(f(f(range / 2) * offset) / 100);
        const windowF = f(f(offsetF * window) / 100);
        if (stride < 1) stride = 1;
        let step = f(windowF / stride);
        if (step < 0.001) step = 1;
        let sum = 0, count = 0, n = 0;
        if (windowF >= 0) {
            const q = f(windowF / step);
            if (q >= LARP_MAX_SAMPLES - 1) { n = LARP_MAX_SAMPLES; step = f(windowF / (LARP_MAX_SAMPLES - 1)); }
            else n = Math.trunc(q) + 1;
        }
        const start = f(xPos - f(windowF / 2));
        for (let k = 0; k < n; k++) {
            const s = f(start + f(k * step));
            if (s < xMin) sum = f(sum + minV);
            else if (s > xMax) sum = f(sum + maxV);
            else {
                const aMin = f(xMin + offsetF), aMax = f(xMax - offsetF);
                const t = clamp01(f(f(s - aMin) / f(aMax - aMin)));
                sum = f(sum + lerp(minV, maxV, t));
            }
            count++;
        }
        return count > 0 ? f(sum / count) : minV;
    };

    const param = id => (id >= 0 && id < 16) ? state.params[id] : 0;

    const env = {
        // ---- Output: wasm_imports_io.cpp ----
        print_i32: n => out((n | 0) + '\n'),
        print_i64: l => out(l.toString() + '\n'),
        print_f32: v => out(fmtG(v) + '\n'),
        print_f64: v => out(fmtG(v) + '\n'),
        print_str: (p, len) => {
            if (len < 0 || !check(p, len)) trap('print_str: out of bounds');
            const mem = memU8();
            for (let k = 0; k < len; k += 255) {          // printed 255 bytes at a time, each up to a NUL
                let s = '';
                for (let j = k; j < Math.min(len, k + 255) && mem[(p >>> 0) + j] !== 0; j++) s += String.fromCharCode(mem[(p >>> 0) + j]);
                out(s);
            }
        },
        host_printf: (fmtPtr, argsPtr) => {
            const { r, text } = vformat(fmtPtr, argsPtr, 256);
            if (r > 0) out(text.split('\0')[0]);            // printfnl("%s", buf)
            return r >= 0 ? r : 0;
        },
        host_snprintf: (bufPtr, bufSize, fmtPtr, argsPtr) => {
            const { r, text } = vformat(fmtPtr, argsPtr, 512);
            if (r < 0) return -1;
            const memLen = memSize();
            bufPtr >>>= 0;
            if (bufSize > 0 && bufPtr < memLen) {
                if (bufSize > memLen - bufPtr) bufSize = memLen - bufPtr;
                const copy = Math.min(r, 511, bufSize - 1);
                writeBytes(bufPtr, text.slice(0, copy));
                memU8()[bufPtr + copy] = 0;
            }
            return r;
        },
        host_sscanf: vsscanf,

        // ---- Memory: wasm_imports_string.cpp ----
        malloc: size => anyAlloc(size),
        calloc: (n, size) => {
            if (n <= 0 || size <= 0) return 0;
            const total = n * size;
            if (total > 0x7FFFFFFF) return 0;
            return anyAlloc(total);
        },
        realloc: (p, size) => {
            p >>>= 0;
            if (p === 0) return anyAlloc(size);
            if (p < STR_POOL_START) {
                let r = trealloc(lowHeap(), p, size);
                if (r === 0 && size > 0) {          // moved to the pool, as malloc's fallback
                    const old = tsize(lowHeap(), p);
                    if (old > 0) {
                        const np = talloc(state.pool, size);
                        if (np) { memU8().copyWithin(np, p, p + Math.min(old, size)); tfree(lowHeap(), p, 'realloc'); r = np; }
                    }
                }
                return r;
            }
            if (p >= STR_POOL_END) return 0;
            return trealloc(state.pool, p, size);
        },
        free: (p) => {
            p >>>= 0;
            if (p === 0) return;
            if (p < STR_POOL_START) tfree(lowHeap(), p, 'free');
            else if (p < STR_POOL_END) tfree(state.pool, p, 'free');
        },

        // ---- Math: wasm_imports_math.cpp (C library functions) ----
        sinf: Math.sin, cosf: Math.cos, tanf: Math.tan, asinf: Math.asin, acosf: Math.acos,
        atanf: Math.atan, atan2f: Math.atan2, powf: Math.pow, expf: Math.exp, logf: Math.log,
        log2f: Math.log2, fmodf: (a, b) => a % b,
        sin: Math.sin, cos: Math.cos, tan: Math.tan, asin: Math.asin, acos: Math.acos,
        atan: Math.atan, atan2: Math.atan2, pow: Math.pow, exp: Math.exp, log: Math.log,
        log2: Math.log2, fmod: (a, b) => a % b,
        lerp, larp, larpf,

        // ---- System: wasm_imports_system.cpp (with fwhost's shims) ----
        get_param: param,
        set_param: (id, v) => { if (id >= 0 && id < 16) state.params[id] = v | 0; },
        should_stop: () => param(0) === 1 ? 1 : 0,
        cue_playing: () => 0, cue_elapsed: () => 0n,
        random_int: (min, max) => {                 // esp_random() as fwhost's
            if (min >= max) return min;
            state.rng = (Math.imul(state.rng, 1103515245) + 12345) >>> 0;
            return (min + ((state.rng >>> 8) % ((max - min) >>> 0))) | 0;
        },
        wait_pps: () => -1,                         // no GPS
        // Nothing else runs, so a param that does not match now never will:
        // 0 once the timeout has passed; with no timeout the device would wait
        // for ever.
        wait_param: (id, cond, value, timeout) => {
            const p = param(id);
            if ([p > value, p < value, p === value, p !== value][cond]) return 1;
            if (param(0) === 1) return 0;
            if (timeout <= 0) state.problems.push('wait_param() with no timeout would never return');
            return 0;
        },
        // LUTs: no LUT files (fwhost's shim)
        lut_load: () => 0, lut_get: () => 0, lut_size: () => 0, lut_set: () => {},
        lut_save: () => 0, lut_check: () => -1,
        ...files,
    };

    // The hardware: fixed values, as fwhost's stubs.
    const special = { led_gamma8: v => v & 0xff, imu_present: () => 1, pin_read: p => p & 1 };
    for (const [name, res] of Object.entries(IMPORT_RESULT)) {
        if (env[name]) continue;
        env[name] = special[name] || (res === 'WASM_I64' ? () => 0n : () => 0);
    }
    return { env };
}

// The firmware's run sequence (wasm_wrapper.cpp) with loop() called once.
function runModule(bytes, fsRoot) {
    const state = newState(fsRoot);
    try {
        const module = new WebAssembly.Module(bytes);
        const inst = new WebAssembly.Instance(module, makeImports(state));
        state.instance = inst;
        const ex = inst.exports;
        try {
            if (ex.setup && ex.loop) { ex.setup(); if (state.params[0] !== 1) ex.loop(); }
            else if (ex._start || ex.main) (ex._start || ex.main)();
            else if (ex.loop) ex.loop();
            else if (ex.setup) ex.setup();
            else return { error: 'no entry point (setup/loop/_start/main)' };
        } catch (e) {
            let why;
            if (e instanceof WebAssembly.RuntimeError) why = e.message;
            else if (e instanceof RangeError && /call stack/.test(e.message)) why = 'stack overflow';
            else throw e;
            state.output += (state.output && !state.output.endsWith('\n') ? '\n' : '') + 'TRAP: ' + why + '\n';
        }
    } catch (e) {
        return { error: 'run error: ' + e.message };
    } finally {
        for (const f of state.files) if (f) fs.closeSync(f.fd);
        for (const d of state.dirs) if (d) d.dir.closeSync();
    }
    if (state.problems.length)
        return { error: 'host: ' + [...new Set(state.problems)].join('; ') };
    return { ok: true, output: state.output.trim() };
}

// For run_differential.js: a module built elsewhere, in an empty directory.
function runWasmBytes(bytes) {
    const fsRoot = fs.mkdtempSync(path.join(tmpDir, 'fs_'));
    fs.writeFileSync(path.join(fsRoot, 'prog.wasm'), bytes);
    return runModule(bytes, fsRoot);
}

module.exports = { makeImports, runWasmBytes, fmtOne, fmtG, parseExpected };

if (require.main !== module) return;

if (!fs.existsSync(c2wasm)) {
    console.error(`c2wasm not found at ${c2wasm} -- run 'make' first`);
    process.exit(1);
}

// --host <binary>: tools/fwhost/fwhost-dram|-psram or conez-wasm-run, called
// as `<binary> --loops 1 <fs-root> /prog.wasm`.
const hostArg = process.argv.indexOf('--host');
const hostBin = hostArg >= 0 ? path.resolve(process.argv[hostArg + 1] || '') : null;
if (hostArg >= 0 && !fs.existsSync(hostBin)) {
    console.error(`host binary not found: ${process.argv[hostArg + 1]}`);
    process.exit(1);
}
const hostKind = !hostBin ? 'node' : /wasm-run/.test(path.basename(hostBin)) ? 'sim' : 'fwhost';

// wasm3's trap text -> V8's (which the EXPECTED blocks record)
const TRAP_TEXT = {
    '[trap] unreachable executed': 'unreachable',
    '[trap] integer overflow': 'divide result unrepresentable',
    '[trap] integer divide by zero': 'divide by zero',
    '[trap] out of bounds memory access': 'memory access out of bounds',
    '[trap] invalid conversion to integer': 'float unrepresentable in integer range',
    '[trap] indirect call type mismatch': 'null function or function signature mismatch',
    '[trap] undefined element': 'table index is out of bounds',
    '[trap] stack overflow': 'stack overflow',
};

function compile(fullpath, name) {
    const fsRoot = path.join(tmpDir, 'fs_' + name);
    fs.mkdirSync(fsRoot);
    try {
        execFileSync(c2wasm, [fullpath, '-o', path.join(fsRoot, 'prog.wasm')], { stdio: 'pipe' });
    } catch (e) {
        return { error: 'compile error: ' + String(e.stderr || '').split('\n').filter(Boolean).slice(0, 2).join(' | ') };
    }
    return { fsRoot };
}

function runFile(fullpath, name) {
    const c = compile(fullpath, name);
    if (c.error) return c;
    if (!hostBin) return runModule(fs.readFileSync(path.join(c.fsRoot, 'prog.wasm')), c.fsRoot);

    const r = spawnSync(hostBin, ['--loops', '1', c.fsRoot, '/prog.wasm'],
        { encoding: 'latin1', timeout: 20000, maxBuffer: 16 << 20 });
    if (r.error) return { error: 'host: ' + (r.error.code === 'ETIMEDOUT' ? 'timed out (20 s)' : r.error.message) };
    if (r.status !== 0 || r.stderr) {
        const why = (r.stderr || '').split('\n').filter(l => l.trim()).slice(0, 4).join(' | ');
        return { error: `host exited ${r.status === null ? 'on ' + r.signal : r.status}: ${why}` };
    }
    let out = r.stdout;
    const head = out.match(/^wasm: running [^\n]*\n/);
    if (!head) return { error: 'host: no "wasm: running" line: ' + JSON.stringify(out.slice(0, 120)) };
    out = out.slice(head[0].length);
    const tail = out.match(/wasm: (?:DONE|stopped)\n$/);
    if (!tail) return { error: 'host: no "wasm: DONE" line: ' + JSON.stringify(out.slice(-120)) };
    out = out.slice(0, out.length - tail[0].length);
    // "wasm: setup() error: [trap] ... (line N)" -> "TRAP: ..." on a line of its own
    out = out.replace(/(^|\n|[^\n])wasm: \S+ error: (.*?)(?: \(line \d+\))?\n$/,
        (m, pre, msg) => (pre === '' || pre === '\n' ? pre : pre + '\n') + 'TRAP: ' + (TRAP_TEXT[msg] || msg) + '\n');
    return { ok: true, output: out.trim() };
}

const expectedBlock = output => '// EXPECTED:\n' + output.split('\n').map(l => l === '' ? '//' : '// ' + l).join('\n') + '\n';

const updArg = process.argv.indexOf('--update');
const updNames = updArg >= 0 ? new Set((process.argv[updArg + 1] || '').split(',').filter(Boolean)) : null;
const generate = process.argv.includes('--generate');

let pass = 0, fail = 0, skip = 0, gen = 0;
console.log(hostBin ? `=== c2wasm runtime tests on ${path.basename(hostBin)} ===\n`
                    : '=== c2wasm runtime test suite ===\n');

const files = fs.readdirSync(testDir).filter(f => f.endsWith('.c')).sort();
for (const file of files) {
    if (file.startsWith('reject_')) continue;           // run_tests.sh checks those
    const name = path.basename(file, '.c');
    const fullpath = path.join(testDir, file);
    const src = fs.readFileSync(fullpath, 'utf8');
    const hm = src.match(/^\/\/\s*HOSTS:\s*([^(\n]+)/m);
    if (hm) {
        const kinds = new Set(hm[1].trim().split(/[\s,]+/).flatMap(k => k === 'real' ? ['fwhost', 'sim'] : [k]));
        if (!kinds.has(hostKind)) { skip++; continue; }
    }
    const expected = parseExpected(src);
    if (expected === null && !generate) {
        console.log(`  ${RED}FAIL${NC}  ${name}  (no EXPECTED block: the test checks nothing)`);
        fail++;
        continue;
    }
    const r = runFile(fullpath, name);
    if (r.error) {
        console.log(`  ${RED}FAIL${NC}  ${name}  (${r.error})`);
        fail++;
        continue;
    }
    if (expected === null) {                            // --generate
        if (!r.output) { console.log(`  ${RED}FAIL${NC}  ${name}  (prints nothing: nothing to check)`); fail++; continue; }
        const inc = src.search(/^#include /m);
        const block = expectedBlock(r.output);
        fs.writeFileSync(fullpath, inc >= 0 ? src.slice(0, inc) + block + src.slice(inc) : block + src);
        console.log(`  ${GREEN}gen${NC}   ${name}`);
        gen++;
        continue;
    }
    if (r.output === expected) {
        console.log(`  ${GREEN}PASS${NC}  ${name}`);
        pass++;
    } else if (updNames && updNames.has(name)) {
        fs.writeFileSync(fullpath, src.replace(/^\/\/\s*EXPECTED:\s*\n((?:\/\/.*\n)+)/m, () => expectedBlock(r.output)));
        console.log(`  ${GREEN}upd${NC}   ${name}`);
        pass++;
    } else {
        console.log(`  ${RED}FAIL${NC}  ${name}`);
        console.log(`    expected: ${JSON.stringify(expected)}`);
        console.log(`    got:      ${JSON.stringify(r.output)}`);
        fail++;
    }
}

console.log(`\n=== Runtime results: ${pass} passed, ${fail} failed, ${skip} skipped (other hosts)` +
            (gen ? `, ${gen} generated` : '') + ' ===');
process.exit(fail === 0 ? 0 : 1);

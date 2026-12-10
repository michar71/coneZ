#ifdef INCLUDE_WASM

#include "wasm_internal.h"
#include "printManager.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

// NOTE: this file is also compiled, unchanged, into the desktop simulator
// (simulator/conez/CMakeLists.txt, fw-wasm-shared) and into tools/fwhost. Keep
// it to wasm_internal.h, printManager.h and the C library: no ESP-IDF or
// FreeRTOS headers, and WASM memory only through the wasm_mem_* helpers.
// After changing it, build the simulator as well as both firmware targets.

// ---- String Pool ----
// Host-managed free-list allocator operating on WASM linear memory.
// Pool region: 0x8000 .. 0xF000 (28KB)

#define STR_POOL_START  0x8000
#define STR_POOL_END    0xF000
#define STR_MAX_ALLOCS  128

struct StrAlloc {
    uint32_t offset;
    uint32_t size;
    bool in_use;
};

static StrAlloc str_allocs[STR_MAX_ALLOCS];
static int str_nallocs = 0;
static uint32_t str_bump = STR_POOL_START;

// Bounded strlen in WASM memory (legacy — used by wasm_format.cpp via old API)
int wasm_strlen(const uint8_t *mem, uint32_t mem_size, uint32_t ptr)
{
    if (ptr == 0 || ptr >= mem_size) return 0;
    int len = 0;
    while (ptr + len < mem_size && mem[ptr + len] != 0 && len < 4096)
        len++;
    return len;
}

// ---- Shared block-table helpers (string pool and low heap use the same
// record layout and the same first-fit / coalesce scheme) ----
//
// A record with size 0 and !in_use is DEAD: its space was merged into a
// neighbour or returned to the bump pointer. Dead records are skipped by every
// lookup, and are reused here -- they used to be reclaimed only when they
// happened to be last in the table, so a long-running program filled the table
// with them and allocation failed with most of the region free.

// Index of a record that can hold a new block: a dead one, else a fresh one at
// the end of the table. -1 if the table is full of live records.
static int alloc_spare_slot(StrAlloc *tbl, int *n, int max)
{
    for (int i = 0; i < *n; i++)
        if (!tbl[i].in_use && tbl[i].size == 0) return i;
    if (*n < max) return (*n)++;
    return -1;
}

// Hand out `size` bytes of free block `idx`. Any remainder is split off as its
// own free block, so a 4-byte request can no longer swallow a multi-KB block
// that coalescing produced. If no record is available for the remainder the
// whole block is handed out, as before.
static void alloc_take(StrAlloc *tbl, int *n, int max, int idx, uint32_t size)
{
    uint32_t rest = tbl[idx].size - size;
    tbl[idx].in_use = true;         // before alloc_spare_slot: idx is not "dead"
    if (rest >= 4) {
        int slot = alloc_spare_slot(tbl, n, max);
        if (slot >= 0) {
            tbl[slot].offset = tbl[idx].offset + size;
            tbl[slot].size   = rest;
            tbl[slot].in_use = false;
            tbl[idx].size    = size;
        }
    }
}

uint32_t pool_alloc(IM3Runtime runtime, int size)
{
    if (size <= 0) size = 1;
    // Reject before rounding: (size + 3) overflows near INT_MAX and wrapped to
    // a tiny block (MID$ with a huge count got 4 bytes for a 2 GB request).
    if (size > (int)(STR_POOL_END - STR_POOL_START)) return 0;
    size = (size + 3) & ~3;  // 4-byte align

    // First-fit scan of freed blocks
    for (int i = 0; i < str_nallocs; i++) {
        if (!str_allocs[i].in_use && str_allocs[i].size >= (uint32_t)size) {
            alloc_take(str_allocs, &str_nallocs, STR_MAX_ALLOCS, i, (uint32_t)size);
            wasm_mem_set(runtime, str_allocs[i].offset, 0, size);
            return str_allocs[i].offset;
        }
    }

    // Bump allocate
    if (str_bump + size > STR_POOL_END) return 0;  // out of pool
    int slot = alloc_spare_slot(str_allocs, &str_nallocs, STR_MAX_ALLOCS);
    if (slot < 0) return 0;                         // too many allocs

    uint32_t off = str_bump;
    str_bump += size;

    str_allocs[slot].offset = off;
    str_allocs[slot].size = size;
    str_allocs[slot].in_use = true;

    wasm_mem_set(runtime, off, 0, size);
    return off;
}

static void pool_free(uint32_t ptr)
{
    if (ptr < STR_POOL_START || ptr >= STR_POOL_END) return;  // outside pool (constant or null)

    int idx = -1;
    for (int i = 0; i < str_nallocs; i++) {
        if (str_allocs[i].offset == ptr && str_allocs[i].in_use) { idx = i; break; }
    }
    if (idx < 0) return;
    str_allocs[idx].in_use = false;

    // Coalesce adjacent free blocks so long-lived modules don't fragment.
    // Dead slots are marked size=0 — first-fit skips them (min alloc is 4).

    // Forward: merge a free successor into us
    for (int i = 0; i < str_nallocs; i++) {
        if (i != idx && !str_allocs[i].in_use && str_allocs[i].size > 0
            && str_allocs[idx].offset + str_allocs[idx].size == str_allocs[i].offset) {
            str_allocs[idx].size += str_allocs[i].size;
            str_allocs[i].size = 0;
            break;
        }
    }
    // Backward: absorb us into a free predecessor
    for (int i = 0; i < str_nallocs; i++) {
        if (i != idx && !str_allocs[i].in_use && str_allocs[i].size > 0
            && str_allocs[i].offset + str_allocs[i].size == str_allocs[idx].offset) {
            str_allocs[i].size += str_allocs[idx].size;
            str_allocs[idx].size = 0;
            idx = i;
            break;
        }
    }

    // Shrink bump if the coalesced block is at the top
    if (str_allocs[idx].offset + str_allocs[idx].size == str_bump) {
        str_bump = str_allocs[idx].offset;
        str_allocs[idx].size = 0;
    }

    // Prune trailing dead records
    while (str_nallocs > 0 && str_allocs[str_nallocs - 1].size == 0)
        str_nallocs--;
}

static uint32_t pool_size(uint32_t ptr)
{
    for (int i = 0; i < str_nallocs; i++) {
        if (str_allocs[i].offset == ptr && str_allocs[i].in_use)
            return str_allocs[i].size;
    }
    return 0;
}

static uint32_t pool_realloc(IM3Runtime runtime, uint32_t ptr, int size)
{
    if (ptr == 0) return pool_alloc(runtime, size);
    if (size <= 0) {
        pool_free(ptr);
        return 0;
    }

    size = (size + 3) & ~3;
    uint32_t old_size = pool_size(ptr);
    if (old_size == 0) return 0;
    if (old_size >= (uint32_t)size) return ptr;

    uint32_t nptr = pool_alloc(runtime, size);
    if (nptr == 0) return 0;

    wasm_mem_copy(runtime, nptr, ptr, old_size);
    pool_free(ptr);
    return nptr;
}

void wasm_string_pool_reset(void)
{
    str_nallocs = 0;
    str_bump = STR_POOL_START;
}


// ---- Low Heap (DIM arrays, user malloc/calloc) ----
// Grows upward from _heap_ptr toward STR_POOL_START (0x8000).
// Falls in the DRAM window (first 4KB) for small programs, giving
// near-DRAM speed on PSRAM-backed linear memory.

#define LOW_HEAP_MAX_ALLOCS 32

static StrAlloc low_allocs[LOW_HEAP_MAX_ALLOCS];
static int low_nallocs = 0;
static uint32_t low_heap_start = 0;
static uint32_t low_heap_bump = 0;

void low_heap_init(uint32_t start)
{
    low_nallocs = 0;
    low_heap_start = start;
    low_heap_bump = start;
}

void low_heap_reset(void)
{
    low_nallocs = 0;
    low_heap_bump = low_heap_start;
}

static uint32_t low_heap_alloc(IM3Runtime runtime, int size)
{
    if (low_heap_start == 0) return 0;  // disabled (old binary, no _heap_ptr export)
    if (size <= 0) size = 1;
    if (size > (int)STR_POOL_START) return 0;   // can't fit; also keeps (size + 3) from overflowing
    size = (size + 3) & ~3;  // 4-byte align

    // First-fit scan of freed blocks
    for (int i = 0; i < low_nallocs; i++) {
        if (!low_allocs[i].in_use && low_allocs[i].size >= (uint32_t)size) {
            alloc_take(low_allocs, &low_nallocs, LOW_HEAP_MAX_ALLOCS, i, (uint32_t)size);
            wasm_mem_set(runtime, low_allocs[i].offset, 0, size);
            return low_allocs[i].offset;
        }
    }

    // Bump allocate — stop before string pool
    if (low_heap_bump + size > STR_POOL_START) return 0;
    int slot = alloc_spare_slot(low_allocs, &low_nallocs, LOW_HEAP_MAX_ALLOCS);
    if (slot < 0) return 0;

    uint32_t off = low_heap_bump;
    low_heap_bump += size;

    low_allocs[slot].offset = off;
    low_allocs[slot].size = size;
    low_allocs[slot].in_use = true;

    wasm_mem_set(runtime, off, 0, size);
    return off;
}

static void low_heap_free(uint32_t ptr)
{
    int idx = -1;
    for (int i = 0; i < low_nallocs; i++) {
        if (low_allocs[i].offset == ptr && low_allocs[i].in_use) { idx = i; break; }
    }
    if (idx < 0) return;
    low_allocs[idx].in_use = false;

    // Coalesce forward
    for (int i = 0; i < low_nallocs; i++) {
        if (i != idx && !low_allocs[i].in_use && low_allocs[i].size > 0
            && low_allocs[idx].offset + low_allocs[idx].size == low_allocs[i].offset) {
            low_allocs[idx].size += low_allocs[i].size;
            low_allocs[i].size = 0;
            break;
        }
    }
    // Coalesce backward
    for (int i = 0; i < low_nallocs; i++) {
        if (i != idx && !low_allocs[i].in_use && low_allocs[i].size > 0
            && low_allocs[i].offset + low_allocs[i].size == low_allocs[idx].offset) {
            low_allocs[i].size += low_allocs[idx].size;
            low_allocs[idx].size = 0;
            idx = i;
            break;
        }
    }

    if (low_allocs[idx].offset + low_allocs[idx].size == low_heap_bump) {
        low_heap_bump = low_allocs[idx].offset;
        low_allocs[idx].size = 0;
    }

    while (low_nallocs > 0 && low_allocs[low_nallocs - 1].size == 0)
        low_nallocs--;
}

static uint32_t low_heap_size(uint32_t ptr)
{
    for (int i = 0; i < low_nallocs; i++) {
        if (low_allocs[i].offset == ptr && low_allocs[i].in_use)
            return low_allocs[i].size;
    }
    return 0;
}

static uint32_t low_heap_realloc(IM3Runtime runtime, uint32_t ptr, int size)
{
    if (ptr == 0) return low_heap_alloc(runtime, size);
    if (size <= 0) {
        low_heap_free(ptr);
        return 0;
    }

    size = (size + 3) & ~3;
    uint32_t old_size = low_heap_size(ptr);
    if (old_size == 0) return 0;
    if (old_size >= (uint32_t)size) return ptr;

    uint32_t nptr = low_heap_alloc(runtime, size);
    if (nptr == 0) return 0;

    uint32_t copy_size = old_size < (uint32_t)size ? old_size : (uint32_t)size;
    wasm_mem_copy(runtime, nptr, ptr, copy_size);
    low_heap_free(ptr);
    return nptr;
}


// ---- Host imports ----

// Length of a guest string, with pointer 0 meaning "no string" (empty) -- which
// is what an unassigned BASIC string variable holds. wasm_mem_strlen(0) instead
// scans real memory at offset 0, where the module's data segment begins, so an
// unassigned string read as whatever literal happened to be first. bas2wasm
// reserves address 0 (DATA_NULL_PAD) so no literal can live there; a module
// from an older compiler may have its first literal at 0, and that literal
// reads as empty here (as it already did in str_copy/mid/left/...). The
// simulator's wasm_strlen() has the same pointer-0 rule.
static int str_len0(IM3Runtime runtime, uint32_t ptr)
{
    if (ptr == 0) return 0;
    int len = wasm_mem_strlen(runtime, ptr);
    return len < 0 ? 0 : len;
}

// i32 str_alloc(i32 size) -> pool pointer or 0
m3ApiRawFunction(m3_str_alloc)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, size);
    m3ApiReturn((int32_t)pool_alloc(runtime, size));
}

// void str_free(i32 ptr)
m3ApiRawFunction(m3_str_free)
{
    m3ApiGetArg(int32_t, ptr);
    pool_free((uint32_t)ptr);
    m3ApiSuccess();
}

// i32 malloc(i32 size) -> low heap or pool pointer, 0 on failure
m3ApiRawFunction(m3_malloc)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, size);
    uint32_t ptr = low_heap_alloc(runtime, size);
    if (ptr == 0) ptr = pool_alloc(runtime, size);
    m3ApiReturn((int32_t)ptr);
}

// void free(i32 ptr) — dispatch by address range
m3ApiRawFunction(m3_free)
{
    m3ApiGetArg(int32_t, ptr);
    if ((uint32_t)ptr < STR_POOL_START)
        low_heap_free((uint32_t)ptr);
    else
        pool_free((uint32_t)ptr);
    m3ApiSuccess();
}

// i32 calloc(i32 nmemb, i32 size) -> low heap or pool pointer, 0 on failure
m3ApiRawFunction(m3_calloc)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, nmemb);
    m3ApiGetArg(int32_t, size);
    if (nmemb <= 0 || size <= 0) m3ApiReturn(0);
    int64_t total = (int64_t)nmemb * (int64_t)size;
    if (total <= 0 || total > 0x7FFFFFFF) m3ApiReturn(0);
    uint32_t ptr = low_heap_alloc(runtime, (int)total);
    if (ptr == 0) ptr = pool_alloc(runtime, (int)total);
    m3ApiReturn((int32_t)ptr);
}

// i32 realloc(i32 ptr, i32 size) -> low heap or pool pointer, 0 on failure
m3ApiRawFunction(m3_realloc)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, ptr);
    m3ApiGetArg(int32_t, size);
    uint32_t result;
    if (ptr == 0) {
        // realloc(NULL, n) is malloc(n): low heap first, then the string pool.
        // It used to go to the low heap only, so it failed whenever the low
        // heap was disabled, full or out of records -- where malloc succeeds.
        result = low_heap_alloc(runtime, size);
        if (result == 0) result = pool_alloc(runtime, size);
    } else if ((uint32_t)ptr < STR_POOL_START) {
        result = low_heap_realloc(runtime, (uint32_t)ptr, size);
        if (result == 0 && size > 0) {
            // The low heap couldn't grow the block. Move it to the pool, the
            // same fallback malloc/calloc use; the caller's data moves with it.
            uint32_t old_size = low_heap_size((uint32_t)ptr);
            if (old_size > 0) {
                uint32_t nptr = pool_alloc(runtime, size);
                if (nptr != 0) {
                    uint32_t copy = old_size < (uint32_t)size ? old_size : (uint32_t)size;
                    wasm_mem_copy(runtime, nptr, (uint32_t)ptr, copy);
                    low_heap_free((uint32_t)ptr);
                    result = nptr;
                }
            }
        }
    } else {
        result = pool_realloc(runtime, (uint32_t)ptr, size);
    }
    m3ApiReturn((int32_t)result);
}

// i32 str_len(i32 ptr) -> length
m3ApiRawFunction(m3_str_len)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, ptr);
    m3ApiReturn(str_len0(runtime, (uint32_t)ptr));
}

// i32 str_copy(i32 src) -> new pool string
m3ApiRawFunction(m3_str_copy)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int len = wasm_mem_strlen(runtime, (uint32_t)src);
    if (len < 0) len = 0;
    uint32_t dst = pool_alloc(runtime, len + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src, len);
    wasm_mem_write8(runtime, dst + len, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_concat(i32 a, i32 b) -> new pool string
m3ApiRawFunction(m3_str_concat)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, a);
    m3ApiGetArg(int32_t, b);
    int la = str_len0(runtime, (uint32_t)a);
    int lb = str_len0(runtime, (uint32_t)b);
    uint32_t dst = pool_alloc(runtime, la + lb + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)a, la);
    wasm_mem_copy(runtime, dst + la, (uint32_t)b, lb);
    wasm_mem_write8(runtime, dst + la + lb, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_cmp(i32 a, i32 b) -> <0, 0, >0 (like strcmp)
m3ApiRawFunction(m3_str_cmp)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, a);
    m3ApiGetArg(int32_t, b);
    char sa[256] = "", sb[256] = "";
    if (a) wasm_mem_read_str(runtime, (uint32_t)a, sa, sizeof(sa));
    if (b) wasm_mem_read_str(runtime, (uint32_t)b, sb, sizeof(sb));
    m3ApiReturn(strcmp(sa, sb));
}

// i32 str_mid(i32 src, i32 start, i32 len) -> new pool string
// start is 1-based (BASIC convention)
m3ApiRawFunction(m3_str_mid)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    m3ApiGetArg(int32_t, start);
    m3ApiGetArg(int32_t, count);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen < 0) slen = 0;
    int s = start - 1;  // convert to 0-based
    if (s < 0) s = 0;
    if (s >= slen) {
        uint32_t dst = pool_alloc(runtime, 1);
        m3ApiReturn((int32_t)dst);
    }
    int n = count;
    if (n < 0) n = 0;
    // NOT "s + n > slen": that overflows for a huge count (MID$(A$, 3,
    // 2147483647) = "rest of string"), so n went unclamped -- an empty result
    // with PSRAM, a wild host write without it. s < slen here.
    if (n > slen - s) n = slen - s;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src + s, n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_left(i32 src, i32 n) -> new pool string
m3ApiRawFunction(m3_str_left)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    m3ApiGetArg(int32_t, n);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen < 0) slen = 0;
    if (n < 0) n = 0;
    if (n > slen) n = slen;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src, n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_right(i32 src, i32 n) -> new pool string
m3ApiRawFunction(m3_str_right)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    m3ApiGetArg(int32_t, n);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen < 0) slen = 0;
    if (n < 0) n = 0;
    if (n > slen) n = slen;
    int s = slen - n;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src + s, n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_chr(i32 code) -> new 1-char pool string
m3ApiRawFunction(m3_str_chr)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, code);
    uint32_t dst = pool_alloc(runtime, 4);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write8(runtime, dst, (uint8_t)(code & 0xFF));
    wasm_mem_write8(runtime, dst + 1, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_asc(i32 ptr) -> ASCII code of first char (0 if empty)
m3ApiRawFunction(m3_str_asc)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, ptr);
    if (ptr == 0 || !wasm_mem_check(runtime, (uint32_t)ptr, 1)) m3ApiReturn(0);
    m3ApiReturn((int32_t)wasm_mem_read8(runtime, (uint32_t)ptr));
}

// i32 str_from_int(i32 val) -> new pool string
m3ApiRawFunction(m3_str_from_int)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, val);
    char buf[16];
    int n = snprintf(buf, sizeof(buf), "%ld", (long)val);
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write(runtime, dst, buf, n + 1);
    m3ApiReturn((int32_t)dst);
}

// i32 str_from_i64(i64 val) -> new pool string
m3ApiRawFunction(m3_str_from_i64)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int64_t, val);
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%lld", (long long)val);
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write(runtime, dst, buf, n + 1);
    m3ApiReturn((int32_t)dst);
}

// i32 str_from_float(f32 val) -> new pool string
m3ApiRawFunction(m3_str_from_float)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(float, val);
    char buf[32];
    int n = snprintf(buf, sizeof(buf), "%g", val);
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write(runtime, dst, buf, n + 1);
    m3ApiReturn((int32_t)dst);
}

// i32 str_to_int(i32 ptr) -> integer value
m3ApiRawFunction(m3_str_to_int)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, ptr);
    if (ptr == 0) m3ApiReturn(0);
    char buf[32];
    wasm_mem_read_str(runtime, (uint32_t)ptr, buf, sizeof(buf));
    m3ApiReturn((int32_t)strtol(buf, NULL, 0));
}

// i64 str_to_i64(i32 ptr) -> integer value
m3ApiRawFunction(m3_str_to_i64)
{
    m3ApiReturnType(int64_t);
    m3ApiGetArg(int32_t, ptr);
    if (ptr == 0) m3ApiReturn((int64_t)0);
    char buf[32];
    wasm_mem_read_str(runtime, (uint32_t)ptr, buf, sizeof(buf));
    m3ApiReturn((int64_t)strtoll(buf, NULL, 0));
}

// f32 str_to_float(i32 ptr) -> float value
m3ApiRawFunction(m3_str_to_float)
{
    m3ApiReturnType(float);
    m3ApiGetArg(int32_t, ptr);
    if (ptr == 0) m3ApiReturn(0.0f);
    char buf[32];
    wasm_mem_read_str(runtime, (uint32_t)ptr, buf, sizeof(buf));
    m3ApiReturn(strtof(buf, NULL));
}

// i32 str_upper(i32 src) -> new pool string (uppercased)
m3ApiRawFunction(m3_str_upper)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen < 0) slen = 0;
    uint32_t dst = pool_alloc(runtime, slen + 1);
    if (dst == 0) m3ApiReturn(0);
    for (int i = 0; i < slen; i++)
        wasm_mem_write8(runtime, dst + i, toupper(wasm_mem_read8(runtime, (uint32_t)src + i)));
    wasm_mem_write8(runtime, dst + slen, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_lower(i32 src) -> new pool string (lowercased)
m3ApiRawFunction(m3_str_lower)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen < 0) slen = 0;
    uint32_t dst = pool_alloc(runtime, slen + 1);
    if (dst == 0) m3ApiReturn(0);
    for (int i = 0; i < slen; i++)
        wasm_mem_write8(runtime, dst + i, tolower(wasm_mem_read8(runtime, (uint32_t)src + i)));
    wasm_mem_write8(runtime, dst + slen, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 str_instr(i32 haystack, i32 needle, i32 start) -> 1-based position or 0
// start is 1-based
m3ApiRawFunction(m3_str_instr)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, haystack);
    m3ApiGetArg(int32_t, needle);
    m3ApiGetArg(int32_t, start);
    if (haystack == 0 || needle == 0) m3ApiReturn(0);
    char h[256], n[128];
    wasm_mem_read_str(runtime, (uint32_t)haystack, h, sizeof(h));
    wasm_mem_read_str(runtime, (uint32_t)needle, n, sizeof(n));
    int hlen = (int)strlen(h);
    int s = start - 1;  // convert to 0-based
    if (s < 0) s = 0;
    if (s >= hlen) m3ApiReturn(0);
    const char *found = strstr(h + s, n);
    if (!found) m3ApiReturn(0);
    m3ApiReturn((int32_t)(found - h) + 1);  // 1-based result
}

// i32 basic_str_trim(i32 src) -> new pool string (whitespace trimmed both sides)
m3ApiRawFunction(m3_str_trim)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen <= 0) {
        uint32_t dst = pool_alloc(runtime, 1);
        m3ApiReturn((int32_t)dst);
    }
    // Scan leading whitespace
    int st = 0;
    while (st < slen && isspace(wasm_mem_read8(runtime, (uint32_t)src + st))) st++;
    // Scan trailing whitespace
    int end = slen;
    while (end > st && isspace(wasm_mem_read8(runtime, (uint32_t)src + end - 1))) end--;
    int n = end - st;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src + st, n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 basic_str_ltrim(i32 src) -> new pool string (leading whitespace trimmed)
m3ApiRawFunction(m3_str_ltrim)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen <= 0) {
        uint32_t dst = pool_alloc(runtime, 1);
        m3ApiReturn((int32_t)dst);
    }
    int st = 0;
    while (st < slen && isspace(wasm_mem_read8(runtime, (uint32_t)src + st))) st++;
    int n = slen - st;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src + st, n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 basic_str_rtrim(i32 src) -> new pool string (trailing whitespace trimmed)
m3ApiRawFunction(m3_str_rtrim)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, src);
    if (src == 0) m3ApiReturn(0);
    int slen = wasm_mem_strlen(runtime, (uint32_t)src);
    if (slen <= 0) {
        uint32_t dst = pool_alloc(runtime, 1);
        m3ApiReturn((int32_t)dst);
    }
    int end = slen;
    while (end > 0 && isspace(wasm_mem_read8(runtime, (uint32_t)src + end - 1))) end--;
    uint32_t dst = pool_alloc(runtime, end + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, dst, (uint32_t)src, end);
    wasm_mem_write8(runtime, dst + end, 0);
    m3ApiReturn((int32_t)dst);
}


// i32 basic_str_repeat(i32 n, i32 char_code) -> new pool string of n copies of char
m3ApiRawFunction(m3_str_repeat)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, n);
    m3ApiGetArg(int32_t, char_code);
    if (n < 0) n = 0;
    if (n > 4096) n = 4096;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_set(runtime, dst, (uint8_t)(char_code & 0xFF), n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 basic_str_space(i32 n) -> new pool string of n spaces
m3ApiRawFunction(m3_str_space)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, n);
    if (n < 0) n = 0;
    if (n > 4096) n = 4096;
    uint32_t dst = pool_alloc(runtime, n + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_set(runtime, dst, ' ', n);
    wasm_mem_write8(runtime, dst + n, 0);
    m3ApiReturn((int32_t)dst);
}

// i32 basic_str_hex(i32 val) -> new pool string with hex representation
m3ApiRawFunction(m3_str_hex)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, val);
    char buf[16];
    int len = snprintf(buf, sizeof(buf), "%X", (unsigned int)val);
    uint32_t dst = pool_alloc(runtime, len + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write(runtime, dst, buf, len + 1);
    m3ApiReturn((int32_t)dst);
}

// i32 basic_str_oct(i32 val) -> new pool string with octal representation
m3ApiRawFunction(m3_str_oct)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, val);
    char buf[16];
    int len = snprintf(buf, sizeof(buf), "%o", (unsigned int)val);
    uint32_t dst = pool_alloc(runtime, len + 1);
    if (dst == 0) m3ApiReturn(0);
    wasm_mem_write(runtime, dst, buf, len + 1);
    m3ApiReturn((int32_t)dst);
}


// i32 str_mid_assign(i32 dst, i32 start, i32 count, i32 src) -> i32
// Returns NEW pool string = dst with chars [start..start+n-1] replaced by src
// start is 1-based (BASIC convention)
m3ApiRawFunction(m3_str_mid_assign)
{
    m3ApiReturnType(int32_t);
    m3ApiGetArg(int32_t, dst);
    m3ApiGetArg(int32_t, start);
    m3ApiGetArg(int32_t, count);
    m3ApiGetArg(int32_t, src);
    if (dst == 0) m3ApiReturn(0);
    int dlen = wasm_mem_strlen(runtime, (uint32_t)dst);
    int slen = str_len0(runtime, (uint32_t)src);
    if (dlen < 0) dlen = 0;
    int s = start - 1;  // convert to 0-based
    if (s < 0) s = 0;
    if (s >= dlen) {
        // start beyond string — return copy of original
        uint32_t r = pool_alloc(runtime, dlen + 1);
        if (r == 0) m3ApiReturn(0);
        wasm_mem_copy(runtime, r, (uint32_t)dst, dlen);
        wasm_mem_write8(runtime, r + dlen, 0);
        m3ApiReturn((int32_t)r);
    }
    int n = count;
    if (n < 0) n = 0;
    if (n > slen) n = slen;          // replace at most LEN(src) chars
    if (s + n > dlen) n = dlen - s;  // don't extend past original length
    // Allocate new string same length as dst
    uint32_t r = pool_alloc(runtime, dlen + 1);
    if (r == 0) m3ApiReturn(0);
    wasm_mem_copy(runtime, r, (uint32_t)dst, dlen);       // copy original
    wasm_mem_copy(runtime, r + s, (uint32_t)src, n);       // overlay replacement
    wasm_mem_write8(runtime, r + dlen, 0);
    m3ApiReturn((int32_t)r);
}


// ---- Link string imports ----

M3Result link_string_imports(IM3Module module)
{
    M3Result result;

#define LINK(name, sig, fn) \
    result = m3_LinkRawFunction(module, "env", name, sig, fn); \
    if (result && result != m3Err_functionLookupFailed) return result;

    LINK("basic_str_alloc",      "i(i)",   m3_str_alloc);
    LINK("basic_str_free",       "v(i)",   m3_str_free);
    LINK("malloc",               "i(i)",   m3_malloc);
    LINK("free",                 "v(i)",   m3_free);
    LINK("calloc",               "i(ii)",  m3_calloc);
    LINK("realloc",              "i(ii)",  m3_realloc);
    LINK("basic_str_len",        "i(i)",   m3_str_len);
    LINK("basic_str_copy",       "i(i)",   m3_str_copy);
    LINK("basic_str_concat",     "i(ii)",  m3_str_concat);
    LINK("basic_str_cmp",        "i(ii)",  m3_str_cmp);
    LINK("basic_str_mid",        "i(iii)", m3_str_mid);
    LINK("basic_str_left",       "i(ii)",  m3_str_left);
    LINK("basic_str_right",      "i(ii)",  m3_str_right);
    LINK("basic_str_chr",        "i(i)",   m3_str_chr);
    LINK("basic_str_asc",        "i(i)",   m3_str_asc);
    LINK("basic_str_from_int",   "i(i)",   m3_str_from_int);
    LINK("basic_str_from_i64",   "i(I)",   m3_str_from_i64);
    LINK("basic_str_from_float", "i(f)",   m3_str_from_float);
    LINK("basic_str_to_int",     "i(i)",   m3_str_to_int);
    LINK("basic_str_to_i64",     "I(i)",   m3_str_to_i64);
    LINK("basic_str_to_float",   "f(i)",   m3_str_to_float);
    LINK("basic_str_upper",      "i(i)",   m3_str_upper);
    LINK("basic_str_lower",      "i(i)",   m3_str_lower);
    LINK("basic_str_instr",      "i(iii)", m3_str_instr);
    LINK("basic_str_trim",       "i(i)",   m3_str_trim);
    LINK("basic_str_ltrim",      "i(i)",   m3_str_ltrim);
    LINK("basic_str_rtrim",      "i(i)",   m3_str_rtrim);
    LINK("basic_str_repeat",     "i(ii)",  m3_str_repeat);
    LINK("basic_str_space",      "i(i)",   m3_str_space);
    LINK("basic_str_hex",        "i(i)",   m3_str_hex);
    LINK("basic_str_oct",        "i(i)",   m3_str_oct);
    LINK("basic_str_mid_assign", "i(iiii)",m3_str_mid_assign);

#undef LINK

    return m3Err_none;
}

#endif // INCLUDE_WASM

/*
 * assemble.c — WASM module assembly (adapted from bas2wasm)
 */
#include "c2wasm.h"

/* Function type deduplication */
typedef struct { int np; uint8_t p[8]; int nr; uint8_t r[2]; } FType;
static FType ftypes[128];
static int nftypes;

static int find_or_add_ftype(int np, const uint8_t *p, int nr, const uint8_t *r) {
    for (int i = 0; i < nftypes; i++) {
        if (ftypes[i].np != np || ftypes[i].nr != nr) continue;
        int match = 1;
        for (int j = 0; j < np && match; j++) if (ftypes[i].p[j] != p[j]) match = 0;
        for (int j = 0; j < nr && match; j++) if (ftypes[i].r[j] != r[j]) match = 0;
        if (match) return i;
    }
    if (nftypes >= 128) { cw_fatal("too many function types\n"); }
    ftypes[nftypes].np = np;
    if (np > 0) memcpy(ftypes[nftypes].p, p, np);   /* p / r may be NULL when the count is 0 */
    ftypes[nftypes].nr = nr;
    if (nr > 0) memcpy(ftypes[nftypes].r, r, nr);
    return nftypes++;
}

/* Find the function index for a named function (for export) */
static int find_func_by_name(const char *name) {
    for (int i = 0; i < nfuncs; i++)
        if (func_bufs[i].name && strcmp(func_bufs[i].name, name) == 0)
            return i;
    return -1;
}

static void sort_fixups(FuncCtx *f) {
    /* by code position: a for-loop's increment is appended after the body,
     * so the entries are not always in order */
    for (int a = 1; a < f->ncall_fixups; a++) {
        int v = f->call_fixups[a], b = a - 1;
        while (b >= 0 && f->call_fixups[b] > v) { f->call_fixups[b + 1] = f->call_fixups[b]; b--; }
        f->call_fixups[b + 1] = v;
    }
}

/* The stack pointer for the frames of recursive functions is the wasm
 * global after the fixed ones and the program's own. */
#define GLOBAL_SP (CW_NUM_GLOBALS + cw_nuser_globals)

/* Give every function's frame (its arrays, structs and address-taken
 * variables) a place in memory and add the code that loads the frame
 * pointer.
 *
 * A function that cannot be active twice at once gets a fixed region right
 * after the data: its frame pointer is a constant, there is nothing to
 * undo on return, and the memory sits low in the address space where the
 * device's page cache is fastest. A function on a call cycle (recursion)
 * needs a frame per activation: those come off a stack that grows down
 * from *sp_top, with a check that traps instead of running into the data.
 *
 * Returns the first free address after everything laid out. */
static int layout_frames(int *uses_sp, int *sp_top) {
    *uses_sp = 0;
    *sp_top = 0;

    /* which functions can reach themselves: transitive closure of the call graph */
    for (int k = 0; k < nfuncs; k++)
        for (int i = 0; i < nfuncs; i++)
            if (cw_callgraph[i][k >> 3] & (1 << (k & 7)))
                for (int w = 0; w < (int)sizeof(cw_callgraph[0]); w++)
                    cw_callgraph[i][w] |= cw_callgraph[k][w];

    int pos = (data_len + 7) & ~7;
    int rec_bytes = 0;
    int base[MAX_FUNCS];
    for (int i = 0; i < nfuncs; i++) {
        FuncCtx *f = &func_bufs[i];
        base[i] = -1;
        if (f->frame_size <= 0 || f->fp_local < 0) continue;
        int fsz = (f->frame_size + 7) & ~7;
        if (cw_callgraph[i][i >> 3] & (1 << (i & 7))) {
            rec_bytes += fsz;           /* recursive: on the stack */
        } else {
            base[i] = pos;
            pos += fsz;
        }
    }

    int stack_base = pos;
    if (rec_bytes > 0) {
        /* Every byte of it comes out of the script's heap, so it is sized
         * for a moderate depth, not for the worst case; running out is a
         * trap (the check in the prologue below), not a corrupted global. */
        int want = rec_bytes * CW_RECURSION_DEPTH;
        if (want < CW_STACK_MIN) want = CW_STACK_MIN;
        if (want > CW_STACK_MAX) want = CW_STACK_MAX;
        if (want < rec_bytes * 2) want = rec_bytes * 2;
        if (pos + want > CW_MEM_LIMIT && pos + rec_bytes * 2 <= CW_MEM_LIMIT)
            want = (CW_MEM_LIMIT - pos) & ~7;
        pos += want;
        *uses_sp = 1;
        *sp_top = pos;
    }
    if (pos > CW_MEM_LIMIT) {
        cw_error("%s: error: globals and local arrays need %d bytes of memory, the limit is %d\n",
                 src_file ? src_file : "<input>", pos, CW_MEM_LIMIT);
        had_error = 1;
        return pos;
    }

    for (int i = 0; i < nfuncs; i++) {
        FuncCtx *f = &func_bufs[i];
        if (f->frame_size <= 0 || f->fp_local < 0) continue;
        int fsz = (f->frame_size + 7) & ~7;
        int dynamic = (base[i] < 0);
        Buf nc; buf_init(&nc);

        if (!dynamic) {
            buf_byte(&nc, OP_I32_CONST); buf_sleb(&nc, base[i]);
            buf_byte(&nc, OP_LOCAL_SET); buf_uleb(&nc, f->fp_local);
        } else {
            /* fp = sp - size; if (fp < stack_base) trap; sp = fp.
             * The comparison is signed: with little data in front of the
             * stack, sp - size goes below zero (all the values involved
             * are under CW_MEM_LIMIT, so signed is exact). */
            buf_byte(&nc, OP_GLOBAL_GET); buf_uleb(&nc, GLOBAL_SP);
            buf_byte(&nc, OP_I32_CONST); buf_sleb(&nc, fsz);
            buf_byte(&nc, OP_I32_SUB);
            buf_byte(&nc, OP_LOCAL_TEE); buf_uleb(&nc, f->fp_local);
            buf_byte(&nc, OP_I32_CONST); buf_sleb(&nc, stack_base);
            buf_byte(&nc, OP_I32_LT_S);
            buf_byte(&nc, OP_IF); buf_byte(&nc, WASM_VOID);
            buf_byte(&nc, OP_UNREACHABLE);
            buf_byte(&nc, OP_END);
            buf_byte(&nc, OP_LOCAL_GET); buf_uleb(&nc, f->fp_local);
            buf_byte(&nc, OP_GLOBAL_SET); buf_uleb(&nc, GLOBAL_SP);
        }

        /* copy the body; a recursive function gives its frame back in front
         * of every return (the value being returned is already on the wasm
         * stack and is not disturbed) */
        sort_fixups(f);
        int fix = 0, rs = 0, from = 0;
        while (from < f->code.len || rs < f->nret_sites) {
            int upto = (dynamic && rs < f->nret_sites) ? f->ret_sites[rs] : f->code.len;
            if (upto > f->code.len) upto = f->code.len;
            int shift = nc.len - from;
            while (fix < f->ncall_fixups && f->call_fixups[fix] < upto)
                f->call_fixups[fix++] += shift;
            buf_bytes(&nc, f->code.data + from, upto - from);
            from = upto;
            if (dynamic && rs < f->nret_sites) {
                buf_byte(&nc, OP_LOCAL_GET); buf_uleb(&nc, f->fp_local);
                buf_byte(&nc, OP_I32_CONST); buf_sleb(&nc, fsz);
                buf_byte(&nc, OP_I32_ADD);
                buf_byte(&nc, OP_GLOBAL_SET); buf_uleb(&nc, GLOBAL_SP);
                rs++;
            } else if (from >= f->code.len) {
                break;
            }
        }
        cw_free(f->code.data);
        f->code = nc;
        f->nret_sites = 0;
    }
    return pos;
}

static int n_wasm_globals;

Buf assemble_to_buf(void) {
    nftypes = 0;
    Buf out; buf_init(&out);

    /* --- Frames: must come first, it adds code --- */
    int uses_sp = 0, sp_top = 0;
    int mem_end = layout_frames(&uses_sp, &sp_top);
    n_wasm_globals = CW_NUM_GLOBALS + cw_nuser_globals + (uses_sp ? 1 : 0);
    if (had_error) return out;

    /* WASM magic + version */
    buf_bytes(&out, "\0asm", 4);
    uint8_t ver[4] = {1,0,0,0};
    buf_bytes(&out, ver, 4);

    /* --- Build import remap table --- */
    int imp_remap[IMP_COUNT];
    int num_used_imports = 0;
    for (int i = 0; i < IMP_COUNT; i++) {
        if (imp_used[i]) imp_remap[i] = num_used_imports++;
        else imp_remap[i] = -1;
    }

    /* --- Patch call targets in all code buffers --- */
    for (int i = 0; i < nfuncs; i++) {
        FuncCtx *f = &func_bufs[i];
        if (f->ncall_fixups == 0) continue;
        sort_fixups(f);
        Buf nc; buf_init(&nc);
        int fix = 0;
        for (int pos = 0; pos < f->code.len; ) {
            if (fix < f->ncall_fixups && pos == f->call_fixups[fix]) {
                uint32_t old_idx = 0; int shift = 0; uint8_t b;
                do {
                    b = f->code.data[pos++];
                    old_idx |= (uint32_t)(b & 0x7F) << shift;
                    shift += 7;
                } while (b & 0x80);
                uint32_t new_idx;
                if ((int)old_idx < IMP_COUNT)
                    new_idx = imp_remap[old_idx];
                else
                    new_idx = num_used_imports + (old_idx - IMP_COUNT);
                buf_uleb(&nc, new_idx);
                fix++;
            } else {
                buf_byte(&nc, f->code.data[pos++]);
            }
        }
        if (fix != f->ncall_fixups) {
            cw_fatal("c2wasm: BUG: %d call fixups unconsumed in %s\n",
                    f->ncall_fixups - fix, f->name ? f->name : "?");
        }
        cw_free(f->code.data);
        f->code = nc;
        f->ncall_fixups = 0;
    }

    /* --- Collect type indices for used imports --- */
    int imp_type_idx[IMP_COUNT];
    for (int i = 0; i < IMP_COUNT; i++) {
        if (!imp_used[i]) continue;
        const ImportDef *d = &imp_defs[i];
        imp_type_idx[i] = find_or_add_ftype(d->np, d->p, d->nr, d->r);
    }

    /* Local function types */
    int local_type_idx[MAX_FUNCS];
    for (int i = 0; i < nfuncs; i++) {
        FuncCtx *f = &func_bufs[i];
        uint8_t ret_wasm = ctype_to_wasm(f->return_type);
        if (f->return_type == CT_VOID) {
            local_type_idx[i] = find_or_add_ftype(f->nparams, f->param_wasm_types, 0, NULL);
        } else {
            local_type_idx[i] = find_or_add_ftype(f->nparams, f->param_wasm_types, 1, &ret_wasm);
        }
    }

    /* --- Type Section (1) --- */
    {
        Buf sec; buf_init(&sec);
        buf_uleb(&sec, nftypes);
        for (int i = 0; i < nftypes; i++) {
            buf_byte(&sec, 0x60);
            buf_uleb(&sec, ftypes[i].np);
            buf_bytes(&sec, ftypes[i].p, ftypes[i].np);
            buf_uleb(&sec, ftypes[i].nr);
            buf_bytes(&sec, ftypes[i].r, ftypes[i].nr);
        }
        buf_section(&out, 1, &sec);
        buf_free(&sec);
    }

    /* --- Import Section (2) --- */
    {
        Buf sec; buf_init(&sec);
        buf_uleb(&sec, num_used_imports);
        for (int i = 0; i < IMP_COUNT; i++) {
            if (!imp_used[i]) continue;
            buf_str(&sec, "env");
            buf_str(&sec, imp_defs[i].name);
            buf_byte(&sec, 0x00);
            buf_uleb(&sec, imp_type_idx[i]);
        }
        buf_section(&out, 2, &sec);
        buf_free(&sec);
    }

    /* --- Function Section (3) --- */
    {
        Buf sec; buf_init(&sec);
        buf_uleb(&sec, nfuncs);
        for (int i = 0; i < nfuncs; i++)
            buf_uleb(&sec, local_type_idx[i]);
        buf_section(&out, 3, &sec);
        buf_free(&sec);
    }

    /* --- Memory Section (5) --- */
    {
        /* Calculate minimum pages needed for data + FMT_BUF + some heap */
        int min_bytes = FMT_BUF_ADDR + 256;  /* printf buffer area + margin */
        if (mem_end > min_bytes) min_bytes = mem_end;
        int min_pages = (min_bytes + 0xFFFF) >> 16;
        if (min_pages < 1) min_pages = 1;

        Buf sec; buf_init(&sec);
        buf_uleb(&sec, 1);
        buf_byte(&sec, 0x00);
        buf_uleb(&sec, min_pages);
        buf_section(&out, 5, &sec);
        buf_free(&sec);
    }

    /* --- Global Section (6) --- */
    {
        /* The host's allocator starts above everything the compiler laid
         * out. Never 0: that would switch the low heap off. */
        int heap_start = (mem_end + 7) & ~7;

        Buf sec; buf_init(&sec);
        buf_uleb(&sec, n_wasm_globals);

        /* Global 0: _heap_ptr */
        buf_byte(&sec, WASM_I32); buf_byte(&sec, 0x01);
        buf_byte(&sec, OP_I32_CONST); buf_sleb(&sec, heap_start); buf_byte(&sec, OP_END);

        /* Global 1: __line */
        buf_byte(&sec, WASM_I32); buf_byte(&sec, 0x01);
        buf_byte(&sec, OP_I32_CONST); buf_sleb(&sec, 0); buf_byte(&sec, OP_END);

        /* The program's scalar globals (ST_GLOBAL), in index order: the
         * symbol table keeps file-scope symbols in the order they were
         * declared. */
        {
            int emitted = 0;
            for (int i = 0; i < nsym; i++) {
                Symbol *g = &syms[i];
                if (g->kind != SYM_GLOBAL || g->storage != ST_GLOBAL) continue;
                if (g->idx != CW_NUM_GLOBALS + emitted)
                    cw_fatal("c2wasm: BUG: global '%s' out of order\n", g->name);
                emitted++;
                buf_byte(&sec, ctype_to_wasm(g->ctype)); buf_byte(&sec, 0x01);
                if (g->ctype == CT_DOUBLE) {
                    buf_byte(&sec, OP_F64_CONST); buf_f64(&sec, g->cval_f);
                } else if (g->ctype == CT_FLOAT) {
                    buf_byte(&sec, OP_F32_CONST); buf_f32(&sec, (float)g->cval_f);
                } else if (ctype_is_i64(g->ctype)) {
                    buf_byte(&sec, OP_I64_CONST); buf_sleb64(&sec, g->cval_i);
                } else {
                    buf_byte(&sec, OP_I32_CONST); buf_sleb(&sec, (int32_t)g->cval_i);
                }
                buf_byte(&sec, OP_END);
            }
            if (emitted != cw_nuser_globals)
                cw_fatal("c2wasm: BUG: %d of %d globals found\n", emitted, cw_nuser_globals);
        }

        /* Last: stack pointer, only when a recursive function has a frame. */
        if (uses_sp) {
            buf_byte(&sec, WASM_I32); buf_byte(&sec, 0x01);
            buf_byte(&sec, OP_I32_CONST); buf_sleb(&sec, sp_top); buf_byte(&sec, OP_END);
        }

        buf_section(&out, 6, &sec);
        buf_free(&sec);
    }

    /* --- Export Section (7) --- */
    {
        Buf sec; buf_init(&sec);
        int nexports = 3; /* memory + __line + _heap_ptr always exported */
        int setup_idx = find_func_by_name("setup");
        int loop_idx = find_func_by_name("loop");
        if (setup_idx >= 0) nexports++;
        if (loop_idx >= 0) nexports++;

        buf_uleb(&sec, nexports);

        if (setup_idx >= 0) {
            buf_str(&sec, "setup");
            buf_byte(&sec, 0x00);
            buf_uleb(&sec, num_used_imports + setup_idx);
        }
        if (loop_idx >= 0) {
            buf_str(&sec, "loop");
            buf_byte(&sec, 0x00);
            buf_uleb(&sec, num_used_imports + loop_idx);
        }

        buf_str(&sec, "memory");
        buf_byte(&sec, 0x02);
        buf_uleb(&sec, 0);

        buf_str(&sec, "__line");
        buf_byte(&sec, 0x03);
        buf_uleb(&sec, GLOBAL_LINE);

        buf_str(&sec, "_heap_ptr");
        buf_byte(&sec, 0x03);
        buf_uleb(&sec, GLOBAL_HEAP_PTR);

        buf_section(&out, 7, &sec);
        buf_free(&sec);
    }

    /* --- Code Section (10) --- */
    {
        Buf sec; buf_init(&sec);
        buf_uleb(&sec, nfuncs);
        for (int i = 0; i < nfuncs; i++) {
            FuncCtx *f = &func_bufs[i];
            Buf body; buf_init(&body);

            if (f->nlocals == 0) {
                buf_uleb(&body, 0);
            } else {
                int ngroups = 0;
                int counts[CW_MAX_LOCALS]; uint8_t types[CW_MAX_LOCALS];
                int j = 0;
                while (j < f->nlocals) {
                    uint8_t t = f->local_types[j];
                    int c = 0;
                    while (j < f->nlocals && f->local_types[j] == t) { c++; j++; }
                    counts[ngroups] = c;
                    types[ngroups] = t;
                    ngroups++;
                }
                buf_uleb(&body, ngroups);
                for (int g = 0; g < ngroups; g++) {
                    buf_uleb(&body, counts[g]);
                    buf_byte(&body, types[g]);
                }
            }

            buf_bytes(&body, f->code.data, f->code.len);

            buf_uleb(&sec, body.len);
            buf_bytes(&sec, body.data, body.len);
            buf_free(&body);
        }
        buf_section(&out, 10, &sec);
        buf_free(&sec);
    }

    /* --- Data Section (11) --- */
    /* The first CW_DATA_BASE bytes of memory are left alone, so that no
     * object has address 0. Zero bytes are written too: the host may reuse
     * a memory block from an earlier run. */
    if (data_len > CW_DATA_BASE) {
        Buf sec; buf_init(&sec);
        buf_uleb(&sec, 1);
        buf_byte(&sec, 0x00);
        buf_byte(&sec, OP_I32_CONST); buf_sleb(&sec, CW_DATA_BASE); buf_byte(&sec, OP_END);
        buf_uleb(&sec, data_len - CW_DATA_BASE);
        buf_bytes(&sec, data_buf + CW_DATA_BASE, data_len - CW_DATA_BASE);
        buf_section(&out, 11, &sec);
        buf_free(&sec);
    }

    return out;
}

void assemble(const char *outpath) {
    Buf out = assemble_to_buf();
    if (had_error) { buf_free(&out); return; }

    FILE *fp = fopen(outpath, "wb");
    if (!fp) { cw_fatal("Cannot open %s for writing\n", outpath); }
    if ((int)fwrite(out.data, 1, out.len, fp) != out.len) {
        fclose(fp);
        buf_free(&out);
        cw_fatal("Write error on %s\n", outpath);
    }
    fclose(fp);
    cw_info("Wrote %d bytes to %s\n", out.len, outpath);

    /* Count used imports for info message */
    int num_imp = 0;
    for (int i = 0; i < IMP_COUNT; i++)
        if (imp_used[i]) num_imp++;
    cw_info("  %d imports, %d functions, %d globals, %d bytes data\n",
           num_imp, nfuncs, n_wasm_globals, data_len - CW_DATA_BASE);
    buf_free(&out);
}

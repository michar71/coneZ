/*
 * assemble.c — WASM module assembly (adapted from bas2wasm)
 */
#include "c2wasm.h"

/* The buffers a module is built in. They are file-scope, not locals, so
 * that c2wasm_reset() can free them when an error ends the compile in the
 * middle of the assembly (cw_fatal's longjmp). Each is empty outside the
 * few lines that use it. */
static Buf asm_out, asm_nc, asm_sec, asm_body, asm_ctl;

void assemble_reset(void) {
    buf_free(&asm_out);
    buf_free(&asm_nc);
    buf_free(&asm_sec);
    buf_free(&asm_body);
    buf_free(&asm_ctl);
}

/* Hand a finished buffer over to the caller. */
static Buf asm_take(Buf *b) {
    Buf r = *b;
    buf_init(b);
    return r;
}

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
    if (nftypes >= 128)
        cw_fatal("%s: error: too many different function signatures (limit 128)\n",
                 src_file ? src_file : "<input>");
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
    /* by code position: a for-loop's increment is appended after the asm_body,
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
        buf_free(&asm_nc);

        if (!dynamic) {
            buf_byte(&asm_nc, OP_I32_CONST); buf_sleb(&asm_nc, base[i]);
            buf_byte(&asm_nc, OP_LOCAL_SET); buf_uleb(&asm_nc, f->fp_local);
        } else {
            /* fp = sp - size; if (fp < stack_base) trap; sp = fp.
             * The comparison is signed: with little data in front of the
             * stack, sp - size goes below zero (all the values involved
             * are under CW_MEM_LIMIT, so signed is exact). */
            buf_byte(&asm_nc, OP_GLOBAL_GET); buf_uleb(&asm_nc, GLOBAL_SP);
            buf_byte(&asm_nc, OP_I32_CONST); buf_sleb(&asm_nc, fsz);
            buf_byte(&asm_nc, OP_I32_SUB);
            buf_byte(&asm_nc, OP_LOCAL_TEE); buf_uleb(&asm_nc, f->fp_local);
            buf_byte(&asm_nc, OP_I32_CONST); buf_sleb(&asm_nc, stack_base);
            buf_byte(&asm_nc, OP_I32_LT_S);
            buf_byte(&asm_nc, OP_IF); buf_byte(&asm_nc, WASM_VOID);
            buf_byte(&asm_nc, OP_UNREACHABLE);
            buf_byte(&asm_nc, OP_END);
            buf_byte(&asm_nc, OP_LOCAL_GET); buf_uleb(&asm_nc, f->fp_local);
            buf_byte(&asm_nc, OP_GLOBAL_SET); buf_uleb(&asm_nc, GLOBAL_SP);
        }

        /* copy the asm_body; a recursive function gives its frame back in front
         * of every return (the value being returned is already on the wasm
         * stack and is not disturbed) */
        sort_fixups(f);
        int fix = 0, rs = 0, from = 0;
        while (from < f->code.len || rs < f->nret_sites) {
            int upto = (dynamic && rs < f->nret_sites) ? f->ret_sites[rs] : f->code.len;
            if (upto > f->code.len) upto = f->code.len;
            int shift = asm_nc.len - from;
            while (fix < f->ncall_fixups && f->call_fixups[fix] < upto)
                f->call_fixups[fix++] += shift;
            buf_bytes(&asm_nc, f->code.data + from, upto - from);
            from = upto;
            if (dynamic && rs < f->nret_sites) {
                buf_byte(&asm_nc, OP_LOCAL_GET); buf_uleb(&asm_nc, f->fp_local);
                buf_byte(&asm_nc, OP_I32_CONST); buf_sleb(&asm_nc, fsz);
                buf_byte(&asm_nc, OP_I32_ADD);
                buf_byte(&asm_nc, OP_GLOBAL_SET); buf_uleb(&asm_nc, GLOBAL_SP);
                rs++;
            } else if (from >= f->code.len) {
                break;
            }
        }
        cw_free(f->code.data);
        f->code = asm_take(&asm_nc);
        f->nret_sites = 0;
    }
    return pos;
}

/* ------------------------------------------------------------------------
 * Will the device's wasm3 compile this function?
 *
 * wasm3 keeps two fixed tables while it compiles a function (m3_compile.h):
 * a stack of CW_M3_STACK_HEIGHT entries -- one for each parameter, each
 * local, each operand, and each open block that has a result -- and
 * 2 * CW_M3_STACK_HEIGHT value slots: two for the return value, two for
 * each parameter, one or two for each local (64-bit ones take two, on an
 * even slot), then the constants it found in the code (up to
 * CW_M3_CONST_TABLE), then whatever the operands need at the worst moment.
 *
 * m3_check() walks the finished code once, with nothing but a count of the
 * operands and of the open blocks, and returns the stack height this
 * function needs at most. The slot part is a bound, not wasm3's allocator:
 *   - an operand is taken to need two slots;
 *   - the result of a call goes above everything in use, so the bound
 *     climbs by two with every call that returns a value, until the operand
 *     stack is empty again.
 * It was compared with wasm3 itself, built with the device's limits, over
 * the test programs and 32,000 generated functions around the limit: it
 * never came out below what wasm3 needed, and at most 33 above.
 * ------------------------------------------------------------------------ */

typedef struct {
    const uint8_t *p, *end;
    int bad;                    /* ran off the end, or an opcode nobody taught us */
} M3Rd;

static uint32_t m3_uleb(M3Rd *r) {
    uint32_t v = 0; int shift = 0; uint8_t b;
    do {
        if (r->p >= r->end) { r->bad = 1; return 0; }
        b = *r->p++;
        if (shift < 32) v |= (uint32_t)(b & 0x7F) << shift;
        shift += 7;
    } while (b & 0x80);
    return v;
}

static void m3_skip(M3Rd *r, int n) {
    if (r->end - r->p < n) { r->bad = 1; r->p = r->end; }
    else r->p += n;
}

/* The walk's state: E operands, B open blocks with a result, T the running
 * bound on the slots the operands take. */
typedef struct {
    int e, b, t;
    int max_eb, max_t;
    int floor;                  /* operands that belong to the enclosing blocks */
} M3St;

static void m3_push(M3St *s) {
    s->e++;
    if (s->e + s->b > s->max_eb) s->max_eb = s->e + s->b;
    if (2 * s->e > s->t) s->t = 2 * s->e;
    if (s->t > s->max_t) s->max_t = s->t;
}

/* After a br or return the code up to the block's end is dead and may pop
 * what was never pushed: wasm3 and the validator let it, so does this. */
static void m3_pop(M3St *s) {
    if (s->e > s->floor) {
        s->e--;
        if (s->e == 0) s->t = 0;
    }
}

static void m3_cut(M3St *s, int h) {
    if (s->e > h) s->e = h;
    if (s->e == 0) s->t = 0;
}

/* Parameters and results of the function a `call` names, after the call
 * targets were patched: imports first, in the order of imp_remap. */
static int m3_callee(uint32_t idx, const int *imp_remap, int num_used_imports,
                     int *np, int *nr) {
    if (idx < (uint32_t)num_used_imports) {
        for (int i = 0; i < IMP_COUNT; i++) {
            if (imp_remap[i] == (int)idx) {
                *np = imp_defs[i].np; *nr = imp_defs[i].nr;
                return 1;
            }
        }
        return 0;
    }
    idx -= (uint32_t)num_used_imports;
    if (idx >= (uint32_t)nfuncs) return 0;
    *np = func_bufs[idx].nparams;
    *nr = func_bufs[idx].return_type == CT_VOID ? 0 : 1;
    return 1;
}

/* Returns the stack height the function needs, or -1 when the code could
 * not be followed (a compiler bug: every opcode c2wasm emits is here). */
static int m3_check(const FuncCtx *f, const int *imp_remap, int num_used_imports) {
    M3Rd r = { f->code.data, f->code.data + f->code.len, 0 };
    M3St s = { 0, 0, 0, 0, 0, 0 };
    int done = 0;

    /* A block is one int on asm_ctl: the operand count when it was entered,
     * twice, plus one if it has a result. */
    buf_free(&asm_ctl);

    while (!done && !r.bad && r.p < r.end) {
        uint8_t op = *r.p++;
        switch (op) {
        case OP_UNREACHABLE: case OP_RETURN:
            m3_cut(&s, s.floor);
            break;
        case OP_NOP:
            break;
        case OP_BLOCK: case OP_LOOP: case OP_IF: {
            if (op == OP_IF) m3_pop(&s);
            if (r.p >= r.end) { r.bad = 1; break; }
            uint8_t bt = *r.p++;
            int has = (bt != WASM_VOID);
            if (has && bt != WASM_I32 && bt != WASM_I64 && bt != WASM_F32 && bt != WASM_F64) {
                r.bad = 1; break;
            }
            int rec = s.e * 2 + has;
            buf_bytes(&asm_ctl, &rec, (int)sizeof rec);
            s.floor = s.e;
            if (has) {
                /* wasm3 takes the result's slot when the block starts */
                s.b++;
                if (2 * (s.e + 1) > s.max_t) s.max_t = 2 * (s.e + 1);
            }
            if (s.e + s.b > s.max_eb) s.max_eb = s.e + s.b;
            break;
        }
        case OP_ELSE:
            if (asm_ctl.len == 0) { r.bad = 1; break; }
            m3_cut(&s, s.floor);
            break;
        case OP_END: {
            if (asm_ctl.len == 0) { done = 1; break; }     /* the function's own end */
            int rec;
            asm_ctl.len -= (int)sizeof rec;
            memcpy(&rec, asm_ctl.data + asm_ctl.len, sizeof rec);
            m3_cut(&s, rec >> 1);
            s.floor = 0;
            if (asm_ctl.len > 0) {
                int outer;
                memcpy(&outer, asm_ctl.data + asm_ctl.len - (int)sizeof outer, sizeof outer);
                s.floor = outer >> 1;
            }
            if (rec & 1) { s.b--; m3_push(&s); }
            break;
        }
        case OP_BR:
            (void)m3_uleb(&r);
            m3_cut(&s, s.floor);
            break;
        case OP_BR_IF:
            (void)m3_uleb(&r);
            m3_pop(&s);
            break;
        case OP_CALL: {
            int np = 0, nr = 0;
            uint32_t idx = m3_uleb(&r);
            if (r.bad || !m3_callee(idx, imp_remap, num_used_imports, &np, &nr)) { r.bad = 1; break; }
            int t0 = (s.t + 1) & ~1;        /* before the arguments go */
            for (int i = 0; i < np; i++) m3_pop(&s);
            if (nr) {
                s.t = t0 + 2;
                if (s.t > s.max_t) s.max_t = s.t;
                m3_push(&s);
            }
            break;
        }
        case OP_DROP:
            m3_pop(&s);
            break;
        case OP_SELECT:
            m3_pop(&s); m3_pop(&s); m3_pop(&s); m3_push(&s);
            break;
        case OP_LOCAL_GET: case OP_GLOBAL_GET:
            (void)m3_uleb(&r); m3_push(&s);
            break;
        case OP_LOCAL_SET: case OP_GLOBAL_SET:
            (void)m3_uleb(&r); m3_pop(&s);
            break;
        case OP_LOCAL_TEE:
            (void)m3_uleb(&r); m3_pop(&s); m3_push(&s);
            break;
        case OP_I32_CONST: case OP_I64_CONST:
            (void)m3_uleb(&r);              /* signed, but only its length matters */
            m3_push(&s);
            break;
        case OP_F32_CONST:
            m3_skip(&r, 4); m3_push(&s);
            break;
        case OP_F64_CONST:
            m3_skip(&r, 8); m3_push(&s);
            break;
        case 0xFC: {
            uint32_t sub = m3_uleb(&r);
            if (sub == 0x0A)      { m3_skip(&r, 2); m3_pop(&s); m3_pop(&s); m3_pop(&s); }   /* memory.copy */
            else if (sub == 0x0B) { m3_skip(&r, 1); m3_pop(&s); m3_pop(&s); m3_pop(&s); }   /* memory.fill */
            else r.bad = 1;
            break;
        }
        default:
            if (op >= OP_I32_LOAD && op <= 0x35) {              /* loads */
                (void)m3_uleb(&r); (void)m3_uleb(&r); m3_pop(&s); m3_push(&s);
            } else if (op >= OP_I32_STORE && op <= 0x3E) {      /* stores */
                (void)m3_uleb(&r); (void)m3_uleb(&r); m3_pop(&s); m3_pop(&s);
            } else if (op == OP_I32_EQZ || op == OP_I64_EQZ ||
                       (op >= 0x67 && op <= 0x69) || (op >= 0x79 && op <= 0x7B) ||
                       (op >= 0x8B && op <= 0x91) || (op >= 0x99 && op <= 0x9F) ||
                       (op >= 0xA7 && op <= 0xC4)) {            /* one operand */
                m3_pop(&s); m3_push(&s);
            } else if ((op >= OP_I32_EQ && op <= OP_F64_GE) ||
                       (op >= OP_I32_ADD && op <= 0x78) || (op >= OP_I64_ADD && op <= 0x8A) ||
                       (op >= OP_F32_ADD && op <= 0x98) || (op >= OP_F64_ADD && op <= 0xA6)) {
                m3_pop(&s); m3_pop(&s); m3_push(&s);            /* two operands */
            } else {
                r.bad = 1;
            }
            break;
        }
    }
    buf_free(&asm_ctl);
    if (r.bad || !done || r.p != r.end) return -1;

    /* The slots that are taken before the first operand. */
    int nret = f->return_type == CT_VOID ? 0 : 1;
    int top = 2 * nret + 2 * f->nparams, hole = 0;
    for (int i = 0; i < f->nlocals; i++) {
        uint8_t t = f->local_types[i];
        if (t == WASM_I64 || t == WASM_F64) {
            if (top & 1) { hole = 1; top++; }       /* 64-bit values start on an even slot */
            top += 2;
        } else if (hole) {
            hole = 0;                               /* the first free slot is the gap */
        } else {
            top++;
        }
    }
    /* wasm3 counts every byte that looks like a constant opcode, and stops
     * once its table is full. */
    int nconst = 0;
    for (int i = 0; i < f->code.len && nconst < CW_M3_CONST_TABLE; i++) {
        uint8_t c = f->code.data[i];
        if (c == OP_I32_CONST || c == OP_F32_CONST) nconst++;
        else if (c == OP_I64_CONST || c == OP_F64_CONST) nconst += 2;
    }
    nconst = (nconst + 1) & ~1;

    int entries = f->nparams + f->nlocals + s.max_eb;
    int slots = top + nconst + (s.max_t > 1 ? s.max_t : 1);
    int need = (slots + 1) / 2;
    return entries > need ? entries : need;
}

static int n_wasm_globals;
/* The function that needs most of the device's stack, for the summary. */
static int asm_need;
static const char *asm_need_name;

Buf assemble_to_buf(void) {
    nftypes = 0;
    asm_need = 0;
    asm_need_name = NULL;
    buf_free(&asm_out);

    /* --- Frames: must come first, it adds code --- */
    int uses_sp = 0, sp_top = 0;
    int mem_end = layout_frames(&uses_sp, &sp_top);
    n_wasm_globals = CW_NUM_GLOBALS + cw_nuser_globals + (uses_sp ? 1 : 0);
    if (had_error) return asm_take(&asm_out);

    /* WASM magic + version */
    buf_bytes(&asm_out, "\0asm", 4);
    uint8_t ver[4] = {1,0,0,0};
    buf_bytes(&asm_out, ver, 4);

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
        buf_free(&asm_nc);
        int fix = 0;
        for (int pos = 0; pos < f->code.len; ) {
            if (fix < f->ncall_fixups && pos == f->call_fixups[fix]) {
                /* A recorded call site: the function index after a `call`
                 * opcode. Everything about it is checked -- a wrong record
                 * (a compiler bug) must end in a message, not in a module
                 * that calls the wrong function. */
                uint32_t old_idx = 0; int shift = 0; uint8_t b;
                int bad = (pos < 1 || f->code.data[pos - 1] != OP_CALL);
                do {
                    if (pos >= f->code.len || shift > 28) { bad = 1; break; }
                    b = f->code.data[pos++];
                    old_idx |= (uint32_t)(b & 0x7F) << shift;
                    shift += 7;
                } while (b & 0x80);
                uint32_t new_idx = 0;
                if (bad) {
                    /* reported below */
                } else if (old_idx < (uint32_t)IMP_COUNT) {
                    if (imp_remap[old_idx] < 0) bad = 1;
                    else new_idx = (uint32_t)imp_remap[old_idx];
                } else if (old_idx - (uint32_t)IMP_COUNT < (uint32_t)nfuncs) {
                    new_idx = (uint32_t)num_used_imports + (old_idx - (uint32_t)IMP_COUNT);
                } else {
                    bad = 1;
                }
                if (bad)
                    cw_fatal("c2wasm: internal error: bad call site record %d of %d in %s "
                             "(offset %d of %d, target %u)\n", fix + 1, f->ncall_fixups,
                             f->name ? f->name : "?", f->call_fixups[fix], f->code.len,
                             (unsigned)old_idx);
                buf_uleb(&asm_nc, new_idx);
                fix++;
            } else {
                buf_byte(&asm_nc, f->code.data[pos++]);
            }
        }
        if (fix != f->ncall_fixups) {
            cw_fatal("c2wasm: internal error: %d of %d call site records of %s do not "
                     "point into its code (next: offset %d of %d)\n",
                     f->ncall_fixups - fix, f->ncall_fixups, f->name ? f->name : "?",
                     f->call_fixups[fix], f->code.len);
        }
        cw_free(f->code.data);
        f->code = asm_take(&asm_nc);
        f->ncall_fixups = 0;
    }

    /* --- Functions the device could not run --- */
    for (int i = 0; i < nfuncs; i++) {
        FuncCtx *f = &func_bufs[i];
        int need = m3_check(f, imp_remap, num_used_imports);
        if (need < 0)
            cw_fatal("c2wasm: internal error: the code of %s cannot be followed\n",
                     f->name ? f->name : "?");
        if (need > asm_need) { asm_need = need; asm_need_name = f->name; }
        if (need > CW_M3_STACK_HEIGHT) {
            /* short: the device cuts a message at 256 characters */
            cw_error("%s: error: function '%s' is too large for the device: it needs %d "
                     "entries of the WASM runtime's stack (limit %d). Use fewer variables "
                     "in it, or split it up\n",
                     src_file ? src_file : "<input>", f->name ? f->name : "?",
                     need, CW_M3_STACK_HEIGHT);
            had_error = 1;
        }
    }
    if (had_error) return asm_take(&asm_out);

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
        buf_free(&asm_sec);
        buf_uleb(&asm_sec, nftypes);
        for (int i = 0; i < nftypes; i++) {
            buf_byte(&asm_sec, 0x60);
            buf_uleb(&asm_sec, ftypes[i].np);
            buf_bytes(&asm_sec, ftypes[i].p, ftypes[i].np);
            buf_uleb(&asm_sec, ftypes[i].nr);
            buf_bytes(&asm_sec, ftypes[i].r, ftypes[i].nr);
        }
        buf_section(&asm_out, 1, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Import Section (2) --- */
    {
        buf_free(&asm_sec);
        buf_uleb(&asm_sec, num_used_imports);
        for (int i = 0; i < IMP_COUNT; i++) {
            if (!imp_used[i]) continue;
            buf_str(&asm_sec, "env");
            buf_str(&asm_sec, imp_defs[i].name);
            buf_byte(&asm_sec, 0x00);
            buf_uleb(&asm_sec, imp_type_idx[i]);
        }
        buf_section(&asm_out, 2, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Function Section (3) --- */
    {
        buf_free(&asm_sec);
        buf_uleb(&asm_sec, nfuncs);
        for (int i = 0; i < nfuncs; i++)
            buf_uleb(&asm_sec, local_type_idx[i]);
        buf_section(&asm_out, 3, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Memory Section (5) --- */
    {
        /* Calculate minimum pages needed for data + FMT_BUF + some heap */
        int min_bytes = FMT_BUF_ADDR + 256;  /* printf buffer area + margin */
        if (mem_end > min_bytes) min_bytes = mem_end;
        int min_pages = (min_bytes + 0xFFFF) >> 16;
        if (min_pages < 1) min_pages = 1;

        buf_free(&asm_sec);
        buf_uleb(&asm_sec, 1);
        buf_byte(&asm_sec, 0x00);
        buf_uleb(&asm_sec, min_pages);
        buf_section(&asm_out, 5, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Global Section (6) --- */
    {
        /* The host's allocator starts above everything the compiler laid
         * out. Never 0: that would switch the low heap off. */
        int heap_start = (mem_end + 7) & ~7;

        buf_free(&asm_sec);
        buf_uleb(&asm_sec, n_wasm_globals);

        /* Global 0: _heap_ptr */
        buf_byte(&asm_sec, WASM_I32); buf_byte(&asm_sec, 0x01);
        buf_byte(&asm_sec, OP_I32_CONST); buf_sleb(&asm_sec, heap_start); buf_byte(&asm_sec, OP_END);

        /* Global 1: __line */
        buf_byte(&asm_sec, WASM_I32); buf_byte(&asm_sec, 0x01);
        buf_byte(&asm_sec, OP_I32_CONST); buf_sleb(&asm_sec, 0); buf_byte(&asm_sec, OP_END);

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
                buf_byte(&asm_sec, ctype_to_wasm(g->ctype)); buf_byte(&asm_sec, 0x01);
                if (g->ctype == CT_DOUBLE) {
                    buf_byte(&asm_sec, OP_F64_CONST); buf_f64(&asm_sec, g->cval_f);
                } else if (g->ctype == CT_FLOAT) {
                    buf_byte(&asm_sec, OP_F32_CONST); buf_f32(&asm_sec, (float)g->cval_f);
                } else if (ctype_is_i64(g->ctype)) {
                    buf_byte(&asm_sec, OP_I64_CONST); buf_sleb64(&asm_sec, g->cval_i);
                } else {
                    buf_byte(&asm_sec, OP_I32_CONST); buf_sleb(&asm_sec, (int32_t)g->cval_i);
                }
                buf_byte(&asm_sec, OP_END);
            }
            if (emitted != cw_nuser_globals)
                cw_fatal("c2wasm: BUG: %d of %d globals found\n", emitted, cw_nuser_globals);
        }

        /* Last: stack pointer, only when a recursive function has a frame. */
        if (uses_sp) {
            buf_byte(&asm_sec, WASM_I32); buf_byte(&asm_sec, 0x01);
            buf_byte(&asm_sec, OP_I32_CONST); buf_sleb(&asm_sec, sp_top); buf_byte(&asm_sec, OP_END);
        }

        buf_section(&asm_out, 6, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Export Section (7) --- */
    {
        buf_free(&asm_sec);
        int nexports = 3; /* memory + __line + _heap_ptr always exported */
        int setup_idx = find_func_by_name("setup");
        int loop_idx = find_func_by_name("loop");
        if (setup_idx >= 0) nexports++;
        if (loop_idx >= 0) nexports++;

        buf_uleb(&asm_sec, nexports);

        if (setup_idx >= 0) {
            buf_str(&asm_sec, "setup");
            buf_byte(&asm_sec, 0x00);
            buf_uleb(&asm_sec, num_used_imports + setup_idx);
        }
        if (loop_idx >= 0) {
            buf_str(&asm_sec, "loop");
            buf_byte(&asm_sec, 0x00);
            buf_uleb(&asm_sec, num_used_imports + loop_idx);
        }

        buf_str(&asm_sec, "memory");
        buf_byte(&asm_sec, 0x02);
        buf_uleb(&asm_sec, 0);

        buf_str(&asm_sec, "__line");
        buf_byte(&asm_sec, 0x03);
        buf_uleb(&asm_sec, GLOBAL_LINE);

        buf_str(&asm_sec, "_heap_ptr");
        buf_byte(&asm_sec, 0x03);
        buf_uleb(&asm_sec, GLOBAL_HEAP_PTR);

        buf_section(&asm_out, 7, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Code Section (10) --- */
    {
        buf_free(&asm_sec);
        buf_uleb(&asm_sec, nfuncs);
        for (int i = 0; i < nfuncs; i++) {
            FuncCtx *f = &func_bufs[i];
            buf_free(&asm_body);

            if (f->nlocals == 0) {
                buf_uleb(&asm_body, 0);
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
                buf_uleb(&asm_body, ngroups);
                for (int g = 0; g < ngroups; g++) {
                    buf_uleb(&asm_body, counts[g]);
                    buf_byte(&asm_body, types[g]);
                }
            }

            buf_bytes(&asm_body, f->code.data, f->code.len);

            buf_uleb(&asm_sec, asm_body.len);
            buf_bytes(&asm_sec, asm_body.data, asm_body.len);
            buf_free(&asm_body);
        }
        buf_section(&asm_out, 10, &asm_sec);
        buf_free(&asm_sec);
    }

    /* --- Data Section (11) --- */
    /* The first CW_DATA_BASE bytes of memory are left alone, so that no
     * object has address 0. Zero bytes are written too: the host may reuse
     * a memory block from an earlier run. */
    if (data_len > CW_DATA_BASE) {
        buf_free(&asm_sec);
        buf_uleb(&asm_sec, 1);
        buf_byte(&asm_sec, 0x00);
        buf_byte(&asm_sec, OP_I32_CONST); buf_sleb(&asm_sec, CW_DATA_BASE); buf_byte(&asm_sec, OP_END);
        buf_uleb(&asm_sec, data_len - CW_DATA_BASE);
        buf_bytes(&asm_sec, data_buf + CW_DATA_BASE, data_len - CW_DATA_BASE);
        buf_section(&asm_out, 11, &asm_sec);
        buf_free(&asm_sec);
    }

    return asm_take(&asm_out);
}

void assemble(const char *outpath) {
    Buf out = assemble_to_buf();
    if (had_error) { buf_free(&out); return; }

    /* A failure sets had_error: main() then removes what was written. */
    FILE *fp = fopen(outpath, "wb");
    if (!fp) {
        buf_free(&out);
        cw_error("c2wasm: cannot open '%s' for writing\n", outpath);
        had_error = 1;
        return;
    }
    int wrote = (int)fwrite(out.data, 1, out.len, fp) == out.len;
    if (fclose(fp) != 0) wrote = 0;     /* a full disk may show only here */
    if (!wrote) {
        buf_free(&out);
        cw_error("c2wasm: write error on '%s'\n", outpath);
        had_error = 1;
        return;
    }
    cw_info("Wrote %d bytes to %s\n", out.len, outpath);

    /* Count used imports for info message */
    int num_imp = 0;
    for (int i = 0; i < IMP_COUNT; i++)
        if (imp_used[i]) num_imp++;
    cw_info("  %d imports, %d functions, %d globals, %d bytes data\n",
           num_imp, nfuncs, n_wasm_globals, data_len - CW_DATA_BASE);
    if (asm_need_name)
        cw_info("  largest function: %s, %d of the device's %d stack entries\n",
                asm_need_name, asm_need, CW_M3_STACK_HEIGHT);
    buf_free(&out);
}

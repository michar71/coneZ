/*
 * stmt.c — statement and declaration parser for c2wasm
 */
#include "c2wasm.h"

static void parse_local_decl(void);

static int stmt_depth;
/* The case values of the switches that are open, innermost last, eight
 * bytes each: a label is compared with the others of its own switch. */
static Buf sw_cases;

void stmt_init(void) {
    stmt_depth = 0;
    buf_free(&sw_cases);
}

/* ================================================================
 *  Initializers
 *
 *  One recursive walk over the declared type handles every initializer:
 *  scalars, arrays, structs, arrays of structs, with [i] = and .field =
 *  designators and the usual brace elision. What differs is where the
 *  values go:
 *    static  — the object is in the data section (globals, static
 *              locals): every value must be a constant expression and is
 *              written into data_buf;
 *    dynamic — the object is in the function's frame: code is generated
 *              that stores each value.
 * ================================================================ */

static struct {
    int is_static;
    int base;           /* static: address. dynamic: offset in the frame */
    int nstores;        /* scalars initialised so far */
    int designated;     /* a designator was used: nstores is not a coverage count */
    ConstVal last;      /* static: the last scalar written */
} ictx;

static int is_struct_value(TypeInfo t) {
    return t.depth == 0 && t.base == CT_STRUCT;
}

static int is_aggregate(TypeInfo t) {
    return type_is_array(t) || is_struct_value(t);
}

static int is_char_array(TypeInfo t) {
    return t.depth == 1 && t.kinds[0] == TYPE_ARRAY && (t.base == CT_CHAR || t.base == CT_UCHAR);
}

/* Number of scalar objects in a type. */
static int count_scalars(TypeInfo t) {
    if (type_is_array(t)) return t.sizes[0] * count_scalars(type_deref(t));
    if (is_struct_value(t)) {
        int n = 0;
        if (t.struct_id < 0) return 0;
        StructType *st = &struct_types[t.struct_id];
        for (int i = 0; i < st->nfields; i++) n += count_scalars(st->fields[i].type);
        return n;
    }
    return 1;
}

static void data_write(int addr, CType ct, const ConstVal *v) {
    int size = ctype_sizeof(ct);
    if (addr < CW_DATA_BASE || addr > data_len - size) return;   /* after an earlier error */
    if (ct == CT_CHAR || ct == CT_UCHAR) {
        data_buf[addr] = (char)v->i;
    } else if (ct == CT_SHORT || ct == CT_USHORT) {
        int16_t i16v = (int16_t)v->i;
        memcpy(data_buf + addr, &i16v, 2);
    } else if (ct == CT_FLOAT) {
        float f = (float)v->f;
        memcpy(data_buf + addr, &f, 4);
    } else if (ct == CT_DOUBLE) {
        memcpy(data_buf + addr, &v->f, 8);
    } else if (ct == CT_LONG_LONG || ct == CT_ULONG_LONG) {
        memcpy(data_buf + addr, &v->i, 8);
    } else {
        int32_t i32v = (int32_t)v->i;
        memcpy(data_buf + addr, &i32v, 4);
    }
}

static void init_scalar(TypeInfo t, int off) {
    CType vt = type_value_ctype(t);
    if (ictx.is_static) {
        ConstVal v;
        if (!cw_parse_const(&v, vt)) {
            error_at("initializer must be a constant expression");
            return;
        }
        data_write(ictx.base + off, vt, &v);
        ictx.last = v;
    } else {
        emit_local_get(cw_fp_local());
        CType rhs = assignment_expr();
        cw_coerce(rhs, vt);
        emit_store(vt, ictx.base + off);
        cw_code_swapped();
    }
    ictx.nstores++;
}

/* char array = "string": tok is the string literal. */
static void init_string(TypeInfo t, int off) {
    int n = t.sizes[0];
    int len = tok_slen;
    if (len > n) {
        error_fmt("initializer string is too long for the array (%d characters, array of %d)", len, n);
        len = n;
    }
    int ncopy = (len < n) ? len + 1 : n;        /* the terminator, if it fits */
    if (ictx.is_static) {
        int addr = ictx.base + off;
        if (addr >= CW_DATA_BASE && addr <= data_len - len)
            memcpy(data_buf + addr, tok_sval, (size_t)len);
    } else {
        int saddr = add_string(tok_sval, len);
        emit_local_get(cw_fp_local());
        emit_i32_raw(ictx.base + off);
        emit_op(OP_I32_ADD);
        emit_i32_raw(saddr);
        emit_i32_raw(ncopy);
        emit_memory_copy();
        cw_code_swapped();
    }
    ictx.nstores += ncopy;
    next_token();
}

static void init_elem(TypeInfo t, int off);

/* A list of initializers for an array or struct: `braced` when it is
 * enclosed in its own { } (the '{' already consumed), otherwise the
 * elements come from the enclosing list (brace elision). */
static void init_list(TypeInfo t, int off, int braced) {
    if (cw_stack_tight(CW_STACK_RESERVE)) cw_stack_fatal();
    int is_arr = type_is_array(t);
    StructType *st = NULL;
    TypeInfo elem = t;
    int n, esize = 0;
    if (is_arr) {
        elem = type_deref(t);
        esize = type_sizeof(elem);
        n = t.sizes[0];
    } else {
        if (t.struct_id < 0 || !struct_types[t.struct_id].complete) {
            error_at("initializer for an incomplete struct");
            return;
        }
        st = &struct_types[t.struct_id];
        n = st->nfields;
    }

    int idx = 0;
    for (;;) {
        if (tok == TOK_EOF) break;
        if (tok == TOK_RBRACE) break;
        if (braced && is_arr && tok == TOK_LBRACKET) {
            int64_t d = 0;
            next_token();
            (void)cw_parse_const_int("array designator", &d);
            expect(TOK_RBRACKET);
            expect(TOK_ASSIGN);
            if (d < 0 || d >= n) {
                error_fmt("array designator %lld is outside the array (size %d)", (long long)d, n);
                d = 0;
            }
            idx = (int)d;
            ictx.designated = 1;
        } else if (braced && !is_arr && tok == TOK_DOT) {
            next_token();
            int f = (tok == TOK_NAME) ? struct_find_field(t.struct_id, tok_sval) : -1;
            if (f < 0) {
                error_fmt("struct %s has no field '%s'", st->tag, tok == TOK_NAME ? tok_sval : "?");
                f = 0;
            }
            if (tok == TOK_NAME) next_token();
            expect(TOK_ASSIGN);
            idx = f;
            ictx.designated = 1;
        }
        if (idx >= n) {
            if (braced) {
                error_fmt("too many initializers (%s has %d %s)", is_arr ? "the array" : "the struct",
                          n, is_arr ? "elements" : "fields");
                /* consume the rest of this list */
                int depth = 0;
                while (tok != TOK_EOF && !(tok == TOK_RBRACE && depth == 0) && tok != TOK_SEMI) {
                    if (tok == TOK_LBRACE) depth++;
                    else if (tok == TOK_RBRACE) depth--;
                    next_token();
                }
            }
            break;
        }
        if (is_arr) init_elem(elem, off + idx * esize);
        else init_elem(st->fields[idx].type, off + st->fields[idx].offset);
        idx++;
        if (!braced && idx >= n) break;     /* full: the enclosing list goes on */
        if (tok != TOK_COMMA) break;
        next_token();
    }
    if (braced) expect(TOK_RBRACE);
}

static void init_elem(TypeInfo t, int off) {
    if (is_aggregate(t)) {
        if (is_char_array(t) && tok == TOK_STR_LIT) {
            init_string(t, off);
        } else if (tok == TOK_LBRACE) {
            next_token();
            if (is_char_array(t) && tok == TOK_STR_LIT) {
                init_string(t, off);
                (void)accept(TOK_COMMA);
                expect(TOK_RBRACE);
            } else {
                init_list(t, off, 1);
            }
        } else {
            init_list(t, off, 0);
        }
        return;
    }
    if (tok == TOK_LBRACE) {
        /* a scalar may be written in braces */
        next_token();
        init_scalar(t, off);
        (void)accept(TOK_COMMA);
        expect(TOK_RBRACE);
        return;
    }
    init_scalar(t, off);
}

/* `= initializer` for a variable in memory; tok is after the '='.
 * Returns 1 if the initializer was a single constant (in ictx.last). */
static int parse_initializer(Symbol *s, int is_static) {
    TypeInfo t = s->type_info;
    ictx.is_static = is_static;
    ictx.base = s->mem_off;
    ictx.nstores = 0;
    ictx.designated = 0;

    if (!is_aggregate(t)) {
        init_elem(t, 0);
        return is_static && ictx.nstores == 1 && !had_error;
    }
    if (tok != TOK_LBRACE && !(is_char_array(t) && tok == TOK_STR_LIT)) {
        error_fmt("the initializer of '%s' must be in braces (an array or struct cannot be "
                  "initialized from an expression)", s->name);
        cw_discard(assignment_expr());
        return 0;
    }
    if (is_static) {
        init_elem(t, 0);
        return 0;
    }

    /* In a frame the rest of the object is not zero already: clear it
     * first, as C requires for a partly initialized aggregate. */
    FuncCtx *f = &func_bufs[cur_func];
    int size = type_sizeof(t);
    int fill_start = f->code.len;
    int fx_mark = f->ncall_fixups;
    emit_local_get(cw_fp_local());
    emit_i32_raw(s->mem_off);
    emit_op(OP_I32_ADD);
    emit_i32_raw(0);
    emit_i32_raw(size);
    emit_memory_fill();
    int fill_len = f->code.len - fill_start;
    cw_code_swapped();
    init_elem(t, 0);
    if (!ictx.designated && ictx.nstores >= count_scalars(t)) {
        /* every element was given a value: the clearing is not needed */
        cw_code_delete(fill_start, fill_len, fx_mark);
    }
    return 0;
}

/* ================================================================
 *  Declarations
 * ================================================================ */

/* The [N][M]... after a declared name. *incomplete is set when the first
 * dimension is empty ([]): the size then comes from the initializer. */
TypeInfo cw_parse_array_dims(TypeInfo elem, int *incomplete) {
    int dims[MAX_TYPE_DEPTH];
    int nd = 0;
    *incomplete = 0;
    while (tok == TOK_LBRACKET) {
        int64_t n = 1;
        next_token();
        if (tok == TOK_RBRACKET) {
            if (nd == 0) *incomplete = 1;
            else error_at("only the first array dimension may be left out");
        } else if (!cw_parse_const_int("array size", &n)) {
            n = 1;
        } else if (n <= 0 || n > CW_MAX_OBJECT) {
            error_fmt("array size %lld is not valid (1 to %d)", (long long)n, CW_MAX_OBJECT);
            n = 1;
        }
        expect(TOK_RBRACKET);
        if (nd >= MAX_TYPE_DEPTH - 1) {
            if (nd == MAX_TYPE_DEPTH - 1)
                error_fmt("too many array dimensions (limit %d)", MAX_TYPE_DEPTH - 1);
            nd = MAX_TYPE_DEPTH;    /* report once; the rest is still parsed */
            continue;
        }
        dims[nd++] = (int)n;
    }
    if (nd > MAX_TYPE_DEPTH - 1) nd = MAX_TYPE_DEPTH - 1;
    if (nd > 0 && elem.depth == 0 && elem.base == CT_VOID) {
        error_at("an array cannot have elements of type void");
        elem = type_base(CT_CHAR);
    }
    /* the whole object has to fit, not just each dimension */
    long long total = type_sizeof(elem);
    for (int d = 0; d < nd && total <= CW_MAX_OBJECT; d++) total *= dims[d];
    if (total > CW_MAX_OBJECT) {
        error_fmt("array is too large (the limit is %d bytes)", CW_MAX_OBJECT);
        for (int d = 0; d < nd; d++) dims[d] = 1;   /* carry on with a small one */
    }
    for (int d = nd - 1; d >= 0; d--)
        elem = type_array(elem, dims[d]);
    return elem;
}

enum { VAR_LOCAL, VAR_STATIC_LOCAL, VAR_GLOBAL };

/* Finish declaring variable `s`: tok is just after its name, `t` is the
 * type from the specifiers and '*'s. Parses the array dimensions and the
 * initializer, and gives the variable its storage. `prev` is an earlier
 * file-scope declaration of the same name (a tentative definition). */
static void declare_variable(Symbol *s, TypeInfo t, int is_const, int kind,
                             int addr_taken, int prev) {
    int incomplete;
    int have_init = 0;
    t = cw_parse_array_dims(t, &incomplete);

    if (t.depth == 0 && t.base == CT_VOID) {
        error_fmt("variable '%s' has type void", s->name);
        t = type_base(CT_INT);
    }
    if (t.base == CT_STRUCT && (t.depth == 0 || t.kinds[t.depth - 1] != TYPE_POINTER) &&
        (t.struct_id < 0 || !struct_types[t.struct_id].complete)) {
        error_fmt("variable '%s' has incomplete struct type", s->name);
        t = type_base(CT_INT);
    }
    if (incomplete) {
        /* char name[] = "string": the string gives the size */
        if (tok == TOK_ASSIGN) { next_token(); have_init = 1; }
        if (have_init && tok == TOK_STR_LIT && is_char_array(t)) {
            t.sizes[0] = tok_slen + 1;
        } else {
            error_fmt("array '%s' needs a size (only char name[] = \"...\" may leave it out)", s->name);
        }
    }

    int size = type_sizeof(t);
    int align = type_alignof(t);
    CType vt = type_value_ctype(t);

    if (prev) {
        /* int x; ... int x = 5; at file scope is one variable */
        if (!type_compatible(s->type_info, t))
            error_fmt("conflicting types for '%s'", s->name);
    } else {
        s->type_info = t;
        s->ctype = vt;
        s->is_const = (uint8_t)is_const;
        s->is_static = (kind != VAR_LOCAL);
        if (kind == VAR_GLOBAL && !is_aggregate(t) && !addr_taken) {
            /* A file-scope scalar nobody takes the address of is a wasm
             * global: reading and writing it touches no linear memory,
             * which on a PSRAM board is the slow part. Its initial value
             * (cval) goes into the global section. */
            s->storage = ST_GLOBAL;
            s->idx = CW_NUM_GLOBALS + cw_nuser_globals++;
            s->cval_i = 0;
            s->cval_f = 0;
        } else if (kind != VAR_LOCAL) {
            s->storage = ST_ABS;
            s->mem_off = add_data_zeros(size, align);
        } else if (is_aggregate(t) || addr_taken) {
            s->storage = ST_FRAME;
            s->mem_off = cw_frame_alloc(size, align);
        } else {
            s->storage = ST_LOCAL;
            s->idx = alloc_local(ctype_to_wasm(vt));
        }
    }

    if (!have_init && tok == TOK_ASSIGN) { next_token(); have_init = 1; }
    if (!have_init) {
        if (is_const && kind == VAR_LOCAL && !is_aggregate(t))
            warn_fmt("const variable '%s' without initializer", s->name);
        return;
    }
    if (kind == VAR_GLOBAL) {
        if (s->is_defined) error_fmt("redefinition of '%s'", s->name);
        s->is_defined = 1;
    }

    if (s->storage == ST_GLOBAL) {
        ConstVal v;
        if (!cw_parse_const(&v, vt)) {
            error_at("initializer must be a constant expression");
            return;
        }
        s->cval_i = v.i;
        s->cval_f = v.f;
        if (is_const) s->has_cval = 1;      /* a const is used as its value */
        return;
    }
    if (s->storage == ST_LOCAL) {
        ConstVal v;
        int start = func_bufs[cur_func].code.len;
        cw_coerce(assignment_expr(), vt);
        if (is_const && cw_tail_const(start, vt, &v)) {
            s->has_cval = 1;
            s->cval_i = v.i;
            s->cval_f = v.f;
        }
        emit_local_set(s->idx);
        cw_code_swapped();
        return;
    }
    if (s->storage == ST_FRAME && !is_aggregate(t)) {
        ConstVal v;
        emit_local_get(cw_fp_local());
        int start = func_bufs[cur_func].code.len;
        cw_coerce(assignment_expr(), vt);
        if (is_const && cw_tail_const(start, vt, &v)) {
            s->has_cval = 1;
            s->cval_i = v.i;
            s->cval_f = v.f;
        }
        emit_store(vt, s->mem_off);
        cw_code_swapped();
        return;
    }
    if (parse_initializer(s, s->storage == ST_ABS) && s->is_const) {
        /* a const with a known value is used as that value */
        s->has_cval = 1;
        s->cval_i = ictx.last.i;
        s->cval_f = ictx.last.f;
    }
}

/* Local variable declaration(s); tok is the first token of the type. */
static CW_NOINLINE void parse_local_decl(void) {
    CType base = parse_type_spec();
    int is_static = cw_type_static;
    int base_const = type_had_const;
    TypeInfo base_type = type_from_spec(base);

    /* Stand-alone struct type declaration: `struct Foo { ... };` */
    if (base == CT_STRUCT && tok == TOK_SEMI) {
        next_token();
        return;
    }
    do {
        int obj_const = base_const;
        TypeInfo t = base_type;
        int nptr = parse_ptr_stars(&obj_const);
        for (int i = 0; i < nptr; i++) t = type_pointer(t);

        if (tok != TOK_NAME) {
            error_at("expected variable name");
            synchronize(1, 0, 0);  /* Skip to semicolon */
            return;
        }
        Symbol *prev = find_sym(tok_sval);
        if (prev && prev->kind == SYM_LOCAL && prev->scope == cur_scope)
            error_fmt("redeclaration of '%s'", tok_sval);
        int addr_taken = cw_addr_taken(tok_sval);
        Symbol *s = add_sym(tok_sval, SYM_LOCAL, CT_INT);
        next_token();
        declare_variable(s, t, obj_const, is_static ? VAR_STATIC_LOCAL : VAR_LOCAL, addr_taken, 0);
    } while (accept(TOK_COMMA));
    expect(TOK_SEMI);
}

/* ================================================================
 *  Statements
 * ================================================================ */

static void ctrl_push(int kind, int break_depth, int cont_depth) {
    if (ctrl_sp >= MAX_CTRL)
        cw_fatal("%s:%d: error: loops and switches nested too deeply (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, MAX_CTRL);
    ctrl_stk[ctrl_sp].kind = kind;
    ctrl_stk[ctrl_sp].break_depth = break_depth;
    ctrl_stk[ctrl_sp].cont_depth = cont_depth;
    ctrl_stk[ctrl_sp].incr_buf = NULL;
    ctrl_sp++;
}

/* A parenthesized condition, left on the stack as an i32 that is
 * non-zero exactly when the condition is true. */
static void parse_condition(void) {
    expect(TOK_LPAREN);
    cw_emit_truthy(expr());
    expect(TOK_RPAREN);
    cw_code_swapped();
}

static CW_NOINLINE void stmt_if(void) {
    /* An `else if` chain is handled in this one frame, however long it is:
     * as a statement inside a statement each link would count against the
     * nesting limit and the device's stack. */
    int nopen = 0;
    for (;;) {
        next_token();           /* the `if` */
        parse_condition();
        emit_if_void();
        nopen++;
        parse_stmt();
        if (tok != TOK_ELSE) break;
        next_token();
        emit_else();
        if (tok == TOK_IF) {
            emit_i32_raw(line_num);
            emit_global_set(GLOBAL_LINE);
            continue;
        }
        parse_stmt();
        break;
    }
    while (nopen-- > 0) emit_end();
}

static CW_NOINLINE void stmt_while(void) {
    next_token();
    /* block { loop { if !cond br 1; body; br 0 } } */
    emit_block();   /* break target */
    emit_loop();    /* continue target */
    ctrl_push(CTRL_WHILE, block_depth - 2, block_depth - 1);
    parse_condition();
    emit_op(OP_I32_EQZ);
    emit_br_if(1);  /* if !cond, break out of block */
    parse_stmt();
    emit_br(0);     /* continue loop */
    ctrl_sp--;
    emit_end();     /* end loop */
    emit_end();     /* end block */
}

static CW_NOINLINE void stmt_do(void) {
    next_token();
    /* block {              ;; break target
     *   loop {             ;; back edge
     *     block { body }   ;; continue lands after the body, at the condition
     *     cond; br_if 0
     *   }
     * } */
    emit_block();
    emit_loop();
    emit_block();
    ctrl_push(CTRL_DO, block_depth - 3, block_depth - 1);
    parse_stmt();
    ctrl_sp--;
    emit_end();     /* end body block */
    expect(TOK_WHILE);
    parse_condition();
    expect(TOK_SEMI);
    emit_br_if(0);  /* if cond, run the body again */
    emit_end();     /* end loop */
    emit_end();     /* end block */
}

static CW_NOINLINE void stmt_for(void) {
    next_token();
    expect(TOK_LPAREN);

    /* Scope for the init declaration */
    cur_scope++;

    if (tok == TOK_SEMI) {
        next_token();
    } else if (is_type_keyword(tok)) {
        parse_local_decl();     /* consumes the semicolon */
    } else {
        cw_discard(expr());
        expect(TOK_SEMI);
    }

    /* for loop structure:
     *   block {                   ;; break target
     *     loop {                  ;; loop-back target
     *       cond; br_if_not 1;
     *       block {               ;; continue target — break out → falls to incr
     *         body
     *       }
     *       incr;
     *       br 0;                 ;; back to loop
     *     }
     *   }
     */
    emit_block();
    emit_loop();

    if (tok != TOK_SEMI) {
        cw_emit_truthy(expr());
        emit_op(OP_I32_EQZ);
        emit_br_if(1);  /* break if !cond */
        cw_code_swapped();
    }
    expect(TOK_SEMI);

    /* The increment runs after the body: compile it into a buffer of its
     * own and append it there. */
    Buf incr_buf;
    buf_init(&incr_buf);
    FuncCtx *f = &func_bufs[cur_func];
    int incr_fixups_start = f->ncall_fixups;
    if (tok != TOK_RPAREN) {
        Buf save = f->code;
        cw_hold(save.data);         /* the function's code so far */
        f->code = incr_buf;
        cw_code_swapped();
        cw_discard(expr());
        incr_buf = f->code;
        f->code = save;
        cw_unhold(save.data);
        cw_code_swapped();
    }
    cw_hold(incr_buf.data);         /* while the body is compiled */
    int incr_fixups_end = f->ncall_fixups;
    expect(TOK_RPAREN);

    emit_block();   /* continue breaks out of this, to the increment */
    ctrl_push(CTRL_FOR, block_depth - 3, block_depth - 1);
    parse_stmt();
    ctrl_sp--;
    emit_end();

    f = &func_bufs[cur_func];
    if (incr_buf.len > 0) {
        int splice_off = f->code.len;
        buf_bytes(&f->code, incr_buf.data, incr_buf.len);
        /* only the increment's own call sites move */
        for (int fx = incr_fixups_start; fx < incr_fixups_end; fx++)
            f->call_fixups[fx] += splice_off;
    }
    cw_unhold(incr_buf.data);
    buf_free(&incr_buf);
    cw_code_swapped();

    emit_br(0);     /* back to loop */
    emit_end();     /* end loop */
    emit_end();     /* end outer block */

    cw_pop_scope(cur_scope - 1);
    cur_scope--;
}

/* switch.
 *
 *   matched = 0
 *   block {                         ;; break target
 *     loop {                        ;; second pass, for `default`
 *       if (matched | value == c1) { matched = 1; ...statements... }
 *       if (matched | pass2)       { matched = 1; pass2 = 0; ...default... }
 *       if (matched | value == c2) { matched = 1; ... }
 *       if (!matched) { pass2 = 1; br loop }      ;; only with a default
 *     }
 *   }
 *
 * Once a label matches, `matched` stays set and control falls through the
 * following labels until a break. `default` may be anywhere: it is entered
 * by falling into it, or on a second pass over the body that is made only
 * when no case label matched (so no case can match during it either).
 * Nothing is known in advance about the labels, so no pre-scan is needed
 * and a label can be any integer constant expression. */
static CW_NOINLINE void stmt_switch(void) {
    next_token();
    expect(TOK_LPAREN);
    CType ct = expr();
    expect(TOK_RPAREN);
    CType swt = ctype_is_i64(ct) ? ct : CT_INT;
    if (ctype_is_float(ct)) error_at("switch value must be an integer");
    cw_coerce(ct, swt);

    int sw_local = cw_tmp_get(ctype_to_wasm(swt));
    emit_local_set(sw_local);
    int matched = cw_tmp_get(WASM_I32);
    emit_i32_raw(0);
    emit_local_set(matched);
    cw_code_swapped();

    expect(TOK_LBRACE);
    cur_scope++;        /* the body is a block: its declarations end with it */
    emit_block();
    emit_loop();
    ctrl_push(CTRL_SWITCH, block_depth - 2, -1);

    int has_default = 0;
    int open = 0;       /* an `if` for the current label is open */
    int case_base = sw_cases.len;
    while (tok != TOK_RBRACE && tok != TOK_EOF) {
        if (tok == TOK_CASE) {
            int64_t v = 0;
            if (open) { emit_end(); open = 0; }
            next_token();
            if (cw_parse_const_int("case label", &v)) {
                /* as it is compared: in the type of the switch value */
                if (!ctype_is_i64(swt)) v = (int32_t)v;
                for (int i = case_base; i < sw_cases.len; i += (int)sizeof v) {
                    int64_t seen;
                    memcpy(&seen, sw_cases.data + i, sizeof seen);
                    if (seen != v) continue;
                    if (v >= INT32_MIN && v <= INT32_MAX) error_fmt("duplicate case value %d", (int)v);
                    else error_at("duplicate case value");
                    break;
                }
                buf_bytes(&sw_cases, &v, (int)sizeof v);
            }
            expect(TOK_COLON);
            emit_local_get(matched);
            emit_local_get(sw_local);
            if (ctype_is_i64(swt)) {
                buf_byte(CODE, OP_I64_CONST); buf_sleb64(CODE, v);
                emit_op(OP_I64_EQ);
            } else {
                emit_i32_raw((int32_t)v);
                emit_op(OP_I32_EQ);
            }
            emit_op(OP_I32_OR);
            emit_if_void();
            emit_i32_raw(1);
            emit_local_set(matched);
            open = 1;
        } else if (tok == TOK_DEFAULT) {
            FuncCtx *f = &func_bufs[cur_func];
            if (has_default) error_at("more than one default label in a switch");
            if (open) { emit_end(); open = 0; }
            next_token();
            expect(TOK_COLON);
            /* pass2 is zero except between the end-of-body test and here,
             * so one local serves every switch of the function */
            if (f->sw_pass_local < 0) f->sw_pass_local = alloc_local(WASM_I32);
            emit_local_get(matched);
            emit_local_get(f->sw_pass_local);
            emit_op(OP_I32_OR);
            emit_if_void();
            emit_i32_raw(1);
            emit_local_set(matched);
            emit_i32_raw(0);
            emit_local_set(f->sw_pass_local);
            has_default = 1;
            open = 1;
        } else {
            if (!open) {
                /* Before the first label: never executed, but its
                 * declarations are in scope for the whole body. */
                warn_fmt("statement before the first case/default in a switch is never executed");
                emit_i32_raw(0);
                emit_if_void();
                open = 1;
            }
            parse_stmt();
        }
    }
    if (open) emit_end();
    if (has_default) {
        /* nothing matched: go round once more and take the default */
        emit_local_get(matched);
        emit_op(OP_I32_EQZ);
        emit_if_void();
        emit_i32_raw(1);
        emit_local_set(func_bufs[cur_func].sw_pass_local);
        emit_br(1);
        emit_end();
    }
    expect(TOK_RBRACE);
    if (sw_cases.len > case_base) sw_cases.len = case_base;
    ctrl_sp--;
    emit_end();     /* end loop */
    emit_end();     /* end break block */
    cw_pop_scope(cur_scope - 1);
    cur_scope--;
    cw_tmp_put(sw_local);
    cw_tmp_put(matched);
}

static CW_NOINLINE void stmt_return(void) {
    next_token();
    CType ret = func_bufs[cur_func].return_type;
    if (tok != TOK_SEMI) {
        CType ct = expr();
        if (ret == CT_VOID) cw_discard(ct);
        else cw_coerce(ct, ret);
    } else if (ret != CT_VOID) {
        /* C11 6.8.6.4: `return;` with no expression in a value-returning
         * function is a constraint violation. Still push a default so the
         * wasm stack stays balanced for the remainder of the parse. */
        error_fmt("non-void function '%s' must return a value",
                  func_bufs[cur_func].name ? func_bufs[cur_func].name : "?");
        cw_emit_zero(ret);
    }
    expect(TOK_SEMI);
    emit_return();
    cw_code_swapped();
}

/* typedef, enum, union, goto: say so, and skip the construct. tok is the
 * keyword. */
static void skip_unsupported(void) {
    int depth = 0;
    error_fmt("'%s' is not supported", tok_sval);
    next_token();
    while (tok != TOK_EOF) {
        if (tok == TOK_LBRACE) {
            depth++;
        } else if (tok == TOK_RBRACE) {
            if (depth == 0) return;         /* the end of the enclosing block */
            if (--depth == 0) {
                /* `typedef struct { ... } name;` goes on to the ';', a
                 * function with a body ends here */
                next_token();
                if (tok != TOK_NAME && tok != TOK_STAR && tok != TOK_SEMI && tok != TOK_COMMA) return;
                continue;
            }
        } else if (tok == TOK_SEMI && depth == 0) {
            next_token();
            return;
        }
        next_token();
    }
}

static void stmt_dispatch(void) {
    if (tok == TOK_LBRACE) {
        parse_block();
        return;
    }
    if (tok == TOK_SEMI) {
        next_token();
        return;
    }
    if (tok != TOK_EOF) {
        emit_i32_raw(line_num);
        emit_global_set(GLOBAL_LINE);
    }

    switch (tok) {
    case TOK_IF:     stmt_if(); return;
    case TOK_WHILE:  stmt_while(); return;
    case TOK_DO:     stmt_do(); return;
    case TOK_FOR:    stmt_for(); return;
    case TOK_SWITCH: stmt_switch(); return;
    case TOK_RETURN: stmt_return(); return;
    case TOK_BREAK:
        next_token();
        expect(TOK_SEMI);
        /* Find enclosing breakable */
        for (int i = ctrl_sp - 1; i >= 0; i--) {
            if (ctrl_stk[i].break_depth >= 0) {
                emit_br(block_depth - ctrl_stk[i].break_depth - 1);
                return;
            }
        }
        error_at("break outside loop/switch");
        return;
    case TOK_CONTINUE:
        next_token();
        expect(TOK_SEMI);
        for (int i = ctrl_sp - 1; i >= 0; i--) {
            if (ctrl_stk[i].cont_depth >= 0) {
                emit_br(block_depth - ctrl_stk[i].cont_depth - 1);
                return;
            }
        }
        error_at("continue outside loop");
        return;
    case TOK_CASE:
    case TOK_DEFAULT:
        error_at("case/default label must be directly inside a switch body");
        next_token();
        synchronize(0, 1, 0);
        return;
    default:
        break;
    }

    /* Local variable declaration */
    if (is_type_keyword(tok)) {
        parse_local_decl();
        return;
    }
    if (tok == TOK_UNSUPPORTED) {
        skip_unsupported();
        return;
    }
    if (tok == TOK_NAME && cw_lex_peek_colon()) {
        error_fmt("labels and goto are not supported ('%s:')", tok_sval);
        next_token();
        next_token();
        return;
    }

    /* Expression statement */
    cw_discard(expr());
    if (had_error && tok != TOK_SEMI && tok != TOK_RBRACE && tok != TOK_EOF) {
        synchronize(1, 0, 0);  /* Try to recover to next statement */
        return;
    }
    expect(TOK_SEMI);
}

void parse_stmt(void) {
    if (++stmt_depth > CW_MAX_STMT_DEPTH)
        cw_fatal("%s:%d: error: statements nested too deeply (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_STMT_DEPTH);
    if (cw_stack_tight(CW_STACK_RESERVE)) cw_stack_fatal();
    stmt_dispatch();
    stmt_depth--;
}

void parse_block(void) {
    expect(TOK_LBRACE);
    cur_scope++;
    while (tok != TOK_RBRACE && tok != TOK_EOF)
        parse_stmt();
    cw_pop_scope(cur_scope - 1);
    cur_scope--;
    expect(TOK_RBRACE);
}

/* ================================================================
 *  Functions
 * ================================================================ */

/* Function declaration or definition: tok is the '(' after the name,
 * which is still in cw_prev_sval(). */
static CW_NOINLINE void parse_func_def(TypeInfo ret_type, Symbol *existing, int is_static) {
    const char *pname = cw_prev_sval();
    char *fname = (char *)cw_hold(cw_malloc(strlen(pname) + 1));
    strcpy(fname, pname);

    CType ret = type_value_ctype(ret_type);
    if (ret == CT_STRUCT) {
        error_at("functions cannot return struct by value (return a pointer instead)");
        ret_type = type_base(CT_INT);
        ret = CT_INT;
    }
    if (existing && existing->kind != SYM_FUNC) {
        error_fmt("'%s' redeclared as a different kind of symbol", fname);
        existing = NULL;
    }
    if (!existing && cw_builtin_called(fname))
        error_fmt("'%s' was called as the built-in function above: declare your own '%s' "
                  "before its first use, or give it another name", fname, fname);

    /* Parameter list. The parameters become symbols of the function's
     * scope whether this turns out to be a declaration or a definition. */
    expect(TOK_LPAREN);
    cur_scope++;
    int first_param_sym = nsym;
    CType ptypes[8];
    uint32_t sig = 2166136261u;     /* the full parameter types, hashed (FNV-1a) */
    int np = 0;

    if (tok != TOK_RPAREN) {
        do {
            if (!is_type_keyword(tok)) {
                error_fmt("expected a parameter type, got %s", tok_name(tok));
                synchronize(0, 0, 1);
                break;
            }
            CType pbase = parse_type_spec();
            TypeInfo pt = type_from_spec(pbase);
            int p_const = type_had_const;       /* `const int x`; not `const int *x` */
            int nptr = parse_ptr_stars(&p_const);
            for (int i = 0; i < nptr; i++) pt = type_pointer(pt);
            if (pbase == CT_VOID && nptr == 0 && np == 0 && tok == TOK_RPAREN) break;   /* f(void) */

            Symbol *ps = NULL;
            if (tok == TOK_NAME) {
                for (int i = first_param_sym; i < nsym; i++)
                    if (syms[i].kind == SYM_LOCAL && syms[i].scope == cur_scope &&
                        strcmp(syms[i].name, tok_sval) == 0)
                        error_fmt("duplicate parameter name '%s'", tok_sval);
                ps = add_sym(tok_sval, SYM_LOCAL, CT_INT);
                next_token();
            }
            if (tok == TOK_LBRACKET) {
                /* an array parameter is a pointer to its element */
                int incomplete;
                pt = type_decay(cw_parse_array_dims(pt, &incomplete));
                p_const = 0;        /* the elements are const, the pointer is not */
            }
            if (pt.depth == 0 && pt.base == CT_STRUCT) {
                error_at("struct parameters must be passed by pointer");
                pt = type_pointer(pt);
            } else if (pt.depth == 0 && pt.base == CT_VOID) {
                error_at("a parameter cannot have type void");
                pt = type_base(CT_INT);
            }
            CType pct = type_value_ctype(pt);
            if (np >= 8) {
                error_at("too many function parameters (the limit is 8)");
                break;
            }
            ptypes[np] = pct;
            sig = cw_type_hash(sig, pt);
            if (ps) {
                ps->type_info = pt;
                ps->ctype = pct;
                ps->storage = ST_LOCAL;
                ps->idx = np;
                ps->is_const = (uint8_t)p_const;
            }
            np++;
        } while (accept(TOK_COMMA));
    }
    expect(TOK_RPAREN);

    /* The firmware and the simulator call these two with no arguments: a
     * parameter would receive whatever the host's stack held. */
    if (np > 0 && (strcmp(fname, "setup") == 0 || strcmp(fname, "loop") == 0))
        error_fmt("%s() is called with no arguments: declare it as void %s(void)", fname, fname);

    /* Does it agree with an earlier declaration? */
    if (existing) {
        if (existing->param_count != np) {
            error_fmt("function '%s' definition has %d params, declaration had %d",
                      fname, np, existing->param_count);
        } else {
            int i;
            for (i = 0; i < np; i++) {
                if (existing->param_types[i] != ptypes[i]) {
                    error_fmt("function '%s' param %d type mismatch with declaration", fname, i + 1);
                    break;
                }
            }
            /* int * and char * are one CType: the hash tells them apart */
            if (i == np && func_bufs[existing->idx - IMP_COUNT].param_sig != sig)
                error_fmt("function '%s' parameter types differ from its declaration "
                          "(a pointer to a different type)", fname);
        }
        if (existing->ctype != ret || !type_compatible(existing->type_info, ret_type))
            error_fmt("function '%s' return type differs from its declaration", fname);
    }

    int is_definition = (tok != TOK_SEMI);
    if (is_definition && existing && existing->is_defined)
        error_fmt("function '%s' already defined", fname);

    Symbol *fs = existing;
    if (!fs) {
        if (nfuncs >= MAX_FUNCS)
            cw_fatal("%s:%d: error: too many functions (limit %d)\n",
                     src_file ? src_file : "<input>", line_num, MAX_FUNCS);
        fs = add_sym(fname, SYM_FUNC, ret);
        fs->scope = 0;
        fs->idx = IMP_COUNT + nfuncs;
        fs->is_static = (uint8_t)is_static;
        nfuncs++;
    }
    fs->ctype = ret;
    fs->type_info = ret_type;
    fs->param_count = np;
    for (int i = 0; i < np; i++) fs->param_types[i] = ptypes[i];

    int slot = fs->idx - IMP_COUNT;
    FuncCtx *fc = &func_bufs[slot];
    cw_free(fc->name);
    fc->name = fname;
    cw_unhold(fname);
    fc->return_type = ret;
    fc->nparams = np;
    fc->param_sig = sig;
    for (int i = 0; i < np; i++) {
        fc->param_ctypes[i] = ptypes[i];
        fc->param_wasm_types[i] = ctype_to_wasm(ptypes[i]);
    }

    if (!is_definition) {
        next_token();
        cw_pop_scope(cur_scope - 1);    /* moves fs: not used after this */
        cur_scope--;
        return;
    }
    fs->is_defined = 1;

    /* Track setup/loop */
    if (strcmp(fname, "setup") == 0) has_setup = 1;
    if (strcmp(fname, "loop") == 0) has_loop = 1;

    /* Switch to this function's code buffer */
    int save_func = cur_func;
    int save_block_depth = block_depth;
    int save_ctrl_sp = ctrl_sp;
    cur_func = slot;
    block_depth = 0;
    fc->code.len = 0;
    fc->nlocals = 0;
    fc->ncall_fixups = 0;
    fc->nret_sites = 0;
    fc->frame_size = 0;
    fc->fp_local = -1;
    fc->sw_pass_local = -1;
    cw_code_swapped();

    /* A parameter whose address is taken lives in the frame: copy it in. */
    for (int i = first_param_sym; i < nsym; i++) {
        Symbol *p = &syms[i];
        if (p->kind != SYM_LOCAL || p->scope != cur_scope || p->storage != ST_LOCAL) continue;
        if (!cw_addr_taken(p->name)) continue;
        int off = cw_frame_alloc(type_sizeof(p->type_info), type_alignof(p->type_info));
        emit_local_get(cw_fp_local());
        emit_local_get(p->idx);
        emit_store(p->ctype, off);
        p->storage = ST_FRAME;
        p->mem_off = off;
    }

    /* Parse body */
    expect(TOK_LBRACE);
    while (tok != TOK_RBRACE && tok != TOK_EOF)
        parse_stmt();
    expect(TOK_RBRACE);

    /* Implicit return — always emit; harmless dead code after explicit returns
     * (WASM polymorphic stack accepts anything after unconditional branch) */
    if (ret == CT_DOUBLE) { buf_byte(CODE, OP_F64_CONST); buf_f64(CODE, 0.0); }
    else if (ret == CT_FLOAT) { buf_byte(CODE, OP_F32_CONST); buf_f32(CODE, 0.0f); }
    else if (ctype_is_i64(ret)) { buf_byte(CODE, OP_I64_CONST); buf_sleb64(CODE, 0); }
    else if (ret != CT_VOID) emit_i32_raw(0);
    emit_return();
    buf_byte(CODE, OP_END);
    cw_code_swapped();

    cur_func = save_func;
    block_depth = save_block_depth;
    ctrl_sp = save_ctrl_sp;
    cw_pop_scope(cur_scope - 1);
    cur_scope--;
}

/* ================================================================
 *  Top level
 * ================================================================ */

void parse_top_level(void) {
    if (tok == TOK_EOF) return;

    /* Skip stray semicolons */
    if (tok == TOK_SEMI) { next_token(); return; }

    if (tok == TOK_UNSUPPORTED) {
        skip_unsupported();
        return;
    }

    /* a bare name is taken as `int name` (old-style declaration) */
    if (!is_type_keyword(tok) && tok != TOK_NAME) {
        error_fmt("expected type or declaration, got %s", tok_name(tok));
        next_token();
        synchronize(1, 1, 0);  /* Skip to semicolon */
        if (tok == TOK_RBRACE) next_token();
        return;
    }

    CType base = parse_type_spec();
    int is_static = cw_type_static;
    int base_const = type_had_const;
    TypeInfo base_type = type_from_spec(base);

    /* Stand-alone struct type declaration: `struct Foo { ... };` */
    if (base == CT_STRUCT && tok == TOK_SEMI) {
        next_token();
        return;
    }

    int first = 1;
    do {
        int obj_const = base_const;
        TypeInfo t = base_type;
        int nptr = parse_ptr_stars(&obj_const);
        for (int i = 0; i < nptr; i++) t = type_pointer(t);

        if (tok != TOK_NAME) {
            error_at("expected name after type");
            synchronize(1, 0, 0);  /* Skip to semicolon */
            return;
        }

        /* an earlier file-scope declaration of this name */
        Symbol *prev = NULL;
        for (int i = nsym - 1; i >= 0; i--) {
            if ((syms[i].kind == SYM_GLOBAL || syms[i].kind == SYM_FUNC) &&
                strcmp(syms[i].name, tok_sval) == 0) { prev = &syms[i]; break; }
        }
        next_token();

        if (tok == TOK_LPAREN) {
            if (!first) error_at("a function cannot be declared in a list of variables");
            parse_func_def(t, prev, is_static);
            return;
        }

        Symbol *s = prev;
        if (prev && prev->kind != SYM_GLOBAL) {
            error_fmt("'%s' redeclared as a different kind of symbol", cw_prev_sval());
            prev = NULL;
        }
        if (!prev) s = add_sym(cw_prev_sval(), SYM_GLOBAL, CT_INT);
        declare_variable(s, t, obj_const, VAR_GLOBAL, cw_addr_taken(s->name), prev != NULL);
        first = 0;
    } while (accept(TOK_COMMA));
    expect(TOK_SEMI);
}

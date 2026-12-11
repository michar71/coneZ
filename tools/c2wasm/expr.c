/*
 * expr.c — precedence-climbing expression parser for c2wasm
 *
 * Full C operator precedence with 15 levels.
 * Each parse function returns the CType of the value it left on the wasm
 * stack; the full type (pointer depth, array sizes, struct id) of the most
 * recent expression is in ex_type.
 *
 * Lvalues are "pending": parsing `x`, `a[i]`, `*p` or `s.f` does not load
 * anything. It records in `lv` where the object is (for a computed lvalue
 * its address is on the stack) and the caller then says what it wants:
 * rvalue() loads the value, an assignment stores to it, `&` takes the
 * address, ++/-- do both. Every kind of lvalue therefore goes through the
 * same load and store code with the same, complete, type.
 */
#include "c2wasm.h"

static CType unary_lv(void);
static CType unary_expr(void);
static CType prec_expr(int min_prec);
static CType prec_expr_tail(CType left, int min_prec);
static CType assignment_lv(void);
static CType expr_lv(void);

/* ---- Expression state ---- */

/* Full type of the most recent expression. Arrays are not decayed here, so
 * sizeof sees the whole object; users call type_decay() when they want the
 * pointer. */
static TypeInfo ex_type;

enum {
    LV_NONE,    /* not an lvalue: the value is on the stack */
    LV_LOCAL,   /* variable held in a wasm local (lv.sym) */
    LV_GLOBAL,  /* variable held in a wasm global (lv.sym) */
    LV_ABS,     /* variable at a fixed address (lv.sym->mem_off) */
    LV_FRAME,   /* variable in the function's frame (lv.sym->mem_off) */
    LV_ADDR,    /* object whose address is on the stack */
};

typedef struct {
    int kind;
    Symbol *sym;        /* the variable for LV_LOCAL / LV_ABS / LV_FRAME */
    TypeInfo type;
    int is_const;
} LValue;

static LValue lv;
static int expr_depth;

/* When an expression's value turns out not to be needed, the code that
 * kept it can be undone instead of adding a `drop`: see cw_discard(). */
static struct {
    Buf *buf;
    int end;            /* valid only while buf->len == end */
    int cut_pos, cut_len;   /* bytes to remove from the middle */
    int tail;           /* bytes to remove from the end */
    int patch_pos;      /* local.tee here becomes local.set (-1: none) */
} hint;

static void lv_clear(void) {
    lv.kind = LV_NONE;
    lv.sym = NULL;
    lv.is_const = 0;
}

/* Builtins that have been called (bit = id). A function of the program's
 * own with the name of a builtin replaces it, but only from its
 * declaration on: if the builtin was called before that, the program
 * would silently use both. */
static uint32_t builtins_called;

void cw_code_swapped(void) {
    fold_reset();
    hint.buf = NULL;
}

void expr_init(void) {
    ex_type = type_base(CT_INT);
    lv_clear();
    lv.type = ex_type;
    expr_depth = 0;
    builtins_called = 0;
    cw_code_swapped();
}

TypeInfo cw_expr_type(void) { return ex_type; }

static CType set_scalar(CType ct) {
    ex_type = type_base(ct);
    return ct;
}

static CW_NOINLINE void depth_fatal(void) {
    cw_fatal("%s:%d: error: expression nested too deeply (limit %d)\n",
             src_file ? src_file : "<input>", line_num, CW_MAX_EXPR_DEPTH);
}

void cw_emit_zero(CType t) {
    if (t == CT_DOUBLE) emit_f64_const(0.0);
    else if (t == CT_FLOAT) emit_f32_const(0.0f);
    else if (ctype_is_i64(t)) emit_i64_const(0);
    else emit_i32_const(0);
}

/* Promote two operands to a common type (C usual arithmetic conversions) */
static CType promote(CType a, CType b) {
    if (a == CT_DOUBLE || b == CT_DOUBLE) return CT_DOUBLE;
    if (a == CT_FLOAT  || b == CT_FLOAT)  return CT_FLOAT;
    if (a == CT_ULONG_LONG || b == CT_ULONG_LONG) return CT_ULONG_LONG;
    if (a == CT_LONG_LONG || b == CT_LONG_LONG) return CT_LONG_LONG;
    if (a == CT_UINT || b == CT_UINT) return CT_UINT;
    return CT_INT;
}

/* ================================================================
 *  Constants and constant folding
 * ================================================================ */

static int fold_kind(CType t) {
    if (t == CT_DOUBLE) return 4;
    if (t == CT_FLOAT) return 3;
    if (ctype_is_i64(t)) return 2;
    return 1;
}

/* Is the instruction at the very end of the code a constant? Then it is
 * the value on top of the stack, and fold_b describes it. */
static int tail_is_const(void) {
    return fold_b.valid && fold_b.buf == CODE && fold_b.buf_end == CODE->len;
}

static int fold_slots_adjacent(void) {
    return fold_a.valid && fold_b.valid &&
           fold_a.buf == CODE && fold_b.buf == CODE &&
           fold_a.buf_end == fold_b.buf_start &&
           fold_b.buf_end == CODE->len;
}

/* The value of a constant slot, read as a value of C type `t`. The slot
 * only knows its wasm type; the signedness comes from the C type. */
static ConstVal slot_value(const FoldSlot *s, CType t) {
    ConstVal v;
    v.ct = t;
    v.i = 0;
    v.f = 0.0;
    switch (s->valid) {
    case 1: v.i = ctype_is_unsigned(t) ? (int64_t)(uint32_t)s->ival32 : (int64_t)s->ival32; break;
    case 2: v.i = s->ival64; break;
    case 3: v.f = (double)s->fval32; break;
    case 4: v.f = s->fval64; break;
    }
    return v;
}

static void emit_const_val(const ConstVal *v) {
    if (v->ct == CT_DOUBLE) emit_f64_const(v->f);
    else if (v->ct == CT_FLOAT) emit_f32_const((float)v->f);
    else if (ctype_is_i64(v->ct)) emit_i64_const(v->i);
    else emit_i32_const((int32_t)v->i);
}

/* Convert a constant to another scalar type, with the same result the
 * wasm conversion instruction would give at run time. Returns 0 when the
 * conversion is not defined (float out of the integer's range, NaN): that
 * one is left to trap at run time. */
static int const_convert(ConstVal *v, CType to) {
    CType from = v->ct;
    int from_float = ctype_is_float(from);
    if (to == CT_CONST_STR) to = CT_INT;
    if (to == CT_FLOAT || to == CT_DOUBLE) {
        if (!from_float) {
            if (to == CT_FLOAT)
                v->f = (from == CT_ULONG_LONG) ? (double)(float)(uint64_t)v->i : (double)(float)v->i;
            else
                v->f = (from == CT_ULONG_LONG) ? (double)(uint64_t)v->i : (double)v->i;
        } else if (to == CT_FLOAT) {
            v->f = (double)(float)v->f;
        }
        v->i = 0;
        v->ct = to;
        return 1;
    }
    if (from_float) {
        double d = v->f;
        if (d != d) return 0;
        if (to == CT_UINT || to == CT_UCHAR || to == CT_USHORT) {
            if (!(d > -1.0 && d < 4294967296.0)) return 0;
            v->i = (int64_t)(uint32_t)d;
        } else if (to == CT_ULONG_LONG) {
            if (!(d > -1.0 && d < 18446744073709551616.0)) return 0;
            v->i = (int64_t)(uint64_t)d;
        } else if (to == CT_LONG_LONG) {
            if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0)) return 0;
            v->i = (int64_t)d;
        } else {
            if (!(d > -2147483649.0 && d < 2147483648.0)) return 0;
            v->i = (int64_t)(int32_t)d;
        }
    }
    switch (to) {
    case CT_CHAR:      v->i = (int64_t)(int8_t)(uint8_t)v->i; break;
    case CT_UCHAR:     v->i = (int64_t)(uint8_t)v->i; break;
    case CT_SHORT:     v->i = (int64_t)(int16_t)(uint16_t)v->i; break;
    case CT_USHORT:    v->i = (int64_t)(uint16_t)v->i; break;
    case CT_UINT:      v->i = (int64_t)(uint32_t)v->i; break;
    case CT_LONG_LONG:
    case CT_ULONG_LONG: break;
    default:           v->i = (int64_t)(int32_t)(uint32_t)v->i; break;
    }
    v->f = 0.0;
    v->ct = to;
    return 1;
}

/* Replace the constant at the end of the code with another one, keeping
 * the two older fold slots so an enclosing operator can still fold. */
static void replace_tail_const(const ConstVal *v) {
    FoldSlot p = fold_p, a = fold_a;
    CODE->len = fold_b.buf_start;
    fold_b.valid = 0;
    emit_const_val(v);
    fold_p = p;
    fold_a = a;
}

/* Convert the value on top of the stack from one type to another. */
void cw_coerce(CType from, CType to) {
    if (from == to) return;
    if (to == CT_VOID) return;
    if (from == CT_VOID) {
        error_at("a void expression has no value");
        cw_emit_zero(to);
        return;
    }
    if (from == CT_STRUCT || to == CT_STRUCT) {
        error_at("a struct cannot be used as, or converted to, a scalar value");
        return;
    }
    if (tail_is_const()) {
        ConstVal v = slot_value(&fold_b, from);
        if (const_convert(&v, to)) {
            replace_tail_const(&v);
            return;
        }
    }
    emit_coerce(from, to);
}

/* Operands `left` (below) and `right` (top) are on the stack: convert them
 * to lto and rto. */
static void coerce_pair(CType left, CType lto, CType right, CType rto) {
    int lconv = (left != lto) && (ctype_to_wasm(left) != ctype_to_wasm(lto) ||
                                  ctype_is_small(lto));
    if (!lconv) {
        cw_coerce(right, rto);
        return;
    }
    if (left == CT_VOID || left == CT_STRUCT || right == CT_VOID || right == CT_STRUCT) {
        cw_coerce(left, lto);       /* reports the error */
        return;
    }
    if (fold_slots_adjacent()) {
        /* two constants: convert both at compile time */
        ConstVal a = slot_value(&fold_a, left);
        ConstVal b = slot_value(&fold_b, right);
        if (const_convert(&a, lto) && const_convert(&b, rto)) {
            FoldSlot p = fold_p;
            CODE->len = fold_a.buf_start;
            fold_reset();
            fold_b = p;
            emit_const_val(&a);
            emit_const_val(&b);
            return;
        }
    }
    int tmp = cw_tmp_get(ctype_to_wasm(right));
    emit_local_set(tmp);
    cw_coerce(left, lto);
    emit_local_get(tmp);
    cw_tmp_put(tmp);
    cw_coerce(right, rto);
}

/* Fold `a op b` where both operands are constants of type `ty` (already
 * converted). Returns 1 and sets *out to the result type on success. */
static int try_fold_binop(int op, CType ty, CType *out) {
    if (!fold_slots_adjacent()) return 0;
    int kind = fold_kind(ty);
    if (fold_a.valid != kind || fold_b.valid != kind) return 0;

    int uns = ctype_is_unsigned(ty);
    int is_cmp = (op == TOK_EQ || op == TOK_NE || op == TOK_LT ||
                  op == TOK_GT || op == TOK_LE || op == TOK_GE);
    ConstVal r;
    r.ct = is_cmp ? CT_INT : ty;
    r.i = 0;
    r.f = 0.0;

    if (kind >= 3) {
        double a = (kind == 3) ? (double)fold_a.fval32 : fold_a.fval64;
        double b = (kind == 3) ? (double)fold_b.fval32 : fold_b.fval64;
        double d = 0.0;
        switch (op) {
        case TOK_PLUS:  d = a + b; break;
        case TOK_MINUS: d = a - b; break;
        case TOK_STAR:  d = a * b; break;
        case TOK_SLASH: if (b == 0.0) return 0; d = a / b; break;
        case TOK_EQ: r.i = (a == b); break;
        case TOK_NE: r.i = (a != b); break;
        case TOK_LT: r.i = (a <  b); break;
        case TOK_GT: r.i = (a >  b); break;
        case TOK_LE: r.i = (a <= b); break;
        case TOK_GE: r.i = (a >= b); break;
        default: return 0;      /* %, bitwise: not defined on floats */
        }
        /* + - * / in double and rounded once to float is the correctly
         * rounded float result */
        if (!is_cmp) r.f = (kind == 3) ? (double)(float)d : d;
    } else if (kind == 2) {
        int64_t va = fold_a.ival64, vb = fold_b.ival64;
        uint64_t ua = (uint64_t)va, ub = (uint64_t)vb;
        switch (op) {
        case TOK_PLUS:   r.i = (int64_t)(ua + ub); break;
        case TOK_MINUS:  r.i = (int64_t)(ua - ub); break;
        case TOK_STAR:   r.i = (int64_t)(ua * ub); break;
        case TOK_SLASH:
            if (vb == 0) return 0;
            if (uns) r.i = (int64_t)(ua / ub);
            else if (va == INT64_MIN && vb == -1) return 0;   /* overflow: traps at run time */
            else r.i = va / vb;
            break;
        case TOK_PERCENT:
            if (vb == 0) return 0;
            if (uns) r.i = (int64_t)(ua % ub);
            else if (vb == -1) r.i = 0;                       /* also INT64_MIN % -1 */
            else r.i = va % vb;
            break;
        case TOK_AMP:    r.i = va & vb; break;
        case TOK_PIPE:   r.i = va | vb; break;
        case TOK_CARET:  r.i = va ^ vb; break;
        case TOK_LSHIFT: r.i = (int64_t)(ua << (ub & 63)); break;
        case TOK_RSHIFT:
            if (uns) r.i = (int64_t)(ua >> (ub & 63));
            else r.i = (va < 0) ? ~((~va) >> (ub & 63)) : (va >> (ub & 63));
            break;
        case TOK_EQ: r.i = (va == vb); break;
        case TOK_NE: r.i = (va != vb); break;
        case TOK_LT: r.i = uns ? (ua <  ub) : (va <  vb); break;
        case TOK_GT: r.i = uns ? (ua >  ub) : (va >  vb); break;
        case TOK_LE: r.i = uns ? (ua <= ub) : (va <= vb); break;
        case TOK_GE: r.i = uns ? (ua >= ub) : (va >= vb); break;
        default: return 0;
        }
    } else {
        int32_t va = fold_a.ival32, vb = fold_b.ival32;
        uint32_t ua = (uint32_t)va, ub = (uint32_t)vb;
        int32_t v = 0;
        switch (op) {
        case TOK_PLUS:   v = (int32_t)(ua + ub); break;
        case TOK_MINUS:  v = (int32_t)(ua - ub); break;
        case TOK_STAR:   v = (int32_t)(ua * ub); break;
        case TOK_SLASH:
            if (vb == 0) return 0;
            if (uns) v = (int32_t)(ua / ub);
            else if (va == INT32_MIN && vb == -1) return 0;
            else v = va / vb;
            break;
        case TOK_PERCENT:
            if (vb == 0) return 0;
            if (uns) v = (int32_t)(ua % ub);
            else if (vb == -1) v = 0;
            else v = va % vb;
            break;
        case TOK_AMP:    v = va & vb; break;
        case TOK_PIPE:   v = va | vb; break;
        case TOK_CARET:  v = va ^ vb; break;
        case TOK_LSHIFT: v = (int32_t)(ua << (ub & 31)); break;
        case TOK_RSHIFT:
            if (uns) v = (int32_t)(ua >> (ub & 31));
            else v = (va < 0) ? ~((~va) >> (ub & 31)) : (va >> (ub & 31));
            break;
        case TOK_EQ: v = (va == vb); break;
        case TOK_NE: v = (va != vb); break;
        case TOK_LT: v = uns ? (ua <  ub) : (va <  vb); break;
        case TOK_GT: v = uns ? (ua >  ub) : (va >  vb); break;
        case TOK_LE: v = uns ? (ua <= ub) : (va <= vb); break;
        case TOK_GE: v = uns ? (ua >= ub) : (va >= vb); break;
        default: return 0;
        }
        r.i = uns && !is_cmp ? (int64_t)(uint32_t)v : (int64_t)v;
    }

    /* Commit: rewind, emit folded const, slide fold_p down into fold_a. */
    FoldSlot saved_p = fold_p;
    CODE->len = fold_a.buf_start;
    fold_reset();
    emit_const_val(&r);
    fold_a = saved_p;
    *out = r.ct;
    return 1;
}

int cw_last_expr_is_const_zero(void) {
    return tail_is_const() && (fold_b.valid == 1 || fold_b.valid == 2) &&
           slot_value(&fold_b, CT_LONG_LONG).i == 0;
}

/* Emit the instruction for `a op b` on operands of type ty. Returns the
 * result type. */
static CType emit_arith(int op, CType ty) {
    int f64 = (ty == CT_DOUBLE), f32 = (ty == CT_FLOAT), i64 = ctype_is_i64(ty);
    int uns = ctype_is_unsigned(ty);
    switch (op) {
    case TOK_PLUS:
        emit_op(f64 ? OP_F64_ADD : f32 ? OP_F32_ADD : i64 ? OP_I64_ADD : OP_I32_ADD);
        return ty;
    case TOK_MINUS:
        emit_op(f64 ? OP_F64_SUB : f32 ? OP_F32_SUB : i64 ? OP_I64_SUB : OP_I32_SUB);
        return ty;
    case TOK_STAR:
        emit_op(f64 ? OP_F64_MUL : f32 ? OP_F32_MUL : i64 ? OP_I64_MUL : OP_I32_MUL);
        return ty;
    case TOK_SLASH:
        emit_op(f64 ? OP_F64_DIV : f32 ? OP_F32_DIV :
                i64 ? (uns ? OP_I64_DIV_U : OP_I64_DIV_S) : (uns ? OP_I32_DIV_U : OP_I32_DIV_S));
        return ty;
    case TOK_PERCENT:
        if (f64 || f32) {
            /* C11 6.5.5: the operands of '%' shall have integer type. */
            error_at("invalid operands to binary '%' (floating-point; '%' requires integer operands)");
            emit_call(f64 ? IMP_FMOD : IMP_FMODF);
        } else {
            emit_op(i64 ? (uns ? OP_I64_REM_U : OP_I64_REM_S) : (uns ? OP_I32_REM_U : OP_I32_REM_S));
        }
        return ty;
    case TOK_EQ:
        emit_op(f64 ? OP_F64_EQ : f32 ? OP_F32_EQ : i64 ? OP_I64_EQ : OP_I32_EQ);
        return CT_INT;
    case TOK_NE:
        emit_op(f64 ? OP_F64_NE : f32 ? OP_F32_NE : i64 ? OP_I64_NE : OP_I32_NE);
        return CT_INT;
    case TOK_LT:
        emit_op(f64 ? OP_F64_LT : f32 ? OP_F32_LT :
                i64 ? (uns ? OP_I64_LT_U : OP_I64_LT_S) : (uns ? OP_I32_LT_U : OP_I32_LT_S));
        return CT_INT;
    case TOK_GT:
        emit_op(f64 ? OP_F64_GT : f32 ? OP_F32_GT :
                i64 ? (uns ? OP_I64_GT_U : OP_I64_GT_S) : (uns ? OP_I32_GT_U : OP_I32_GT_S));
        return CT_INT;
    case TOK_LE:
        emit_op(f64 ? OP_F64_LE : f32 ? OP_F32_LE :
                i64 ? (uns ? OP_I64_LE_U : OP_I64_LE_S) : (uns ? OP_I32_LE_U : OP_I32_LE_S));
        return CT_INT;
    case TOK_GE:
        emit_op(f64 ? OP_F64_GE : f32 ? OP_F32_GE :
                i64 ? (uns ? OP_I64_GE_U : OP_I64_GE_S) : (uns ? OP_I32_GE_U : OP_I32_GE_S));
        return CT_INT;
    case TOK_AMP:    emit_op(i64 ? OP_I64_AND : OP_I32_AND); return ty;
    case TOK_PIPE:   emit_op(i64 ? OP_I64_OR  : OP_I32_OR);  return ty;
    case TOK_CARET:  emit_op(i64 ? OP_I64_XOR : OP_I32_XOR); return ty;
    case TOK_LSHIFT: emit_op(i64 ? OP_I64_SHL : OP_I32_SHL); return ty;
    case TOK_RSHIFT:
        emit_op(i64 ? (uns ? OP_I64_SHR_U : OP_I64_SHR_S) : (uns ? OP_I32_SHR_U : OP_I32_SHR_S));
        return ty;
    }
    return ty;
}

/* `a op b` on two operands of type ty that are on the stack. */
static CType fold_or_emit(int op, CType ty) {
    CType res = ty;
    if (try_fold_binop(op, ty, &res)) return res;
    return emit_arith(op, ty);
}

/* Multiply the i32 on top of the stack by a constant (pointer scaling). */
static void emit_scale(int n) {
    if (n == 1) return;
    emit_i32_const(n);
    (void)fold_or_emit(TOK_STAR, CT_INT);
}

/* Add a constant to the i32 on top of the stack (field offsets). */
static void emit_add_const(int n) {
    if (n == 0) return;
    emit_i32_const(n);
    (void)fold_or_emit(TOK_PLUS, CT_INT);
}

/* Turn the value on the stack into an i32 that is non-zero exactly when
 * the value is: what `if`, loops, ?: and br_if test. Comparing with zero
 * (not converting to int) keeps 0.5 and 0x100000000 true. */
void cw_emit_truthy(CType t) {
    if (t == CT_VOID || t == CT_STRUCT) {
        cw_coerce(t, CT_INT);       /* reports the error */
        return;
    }
    if (ctype_to_wasm(t) == WASM_I32) return;
    cw_emit_zero(t);
    (void)fold_or_emit(TOK_NE, t);
}

/* Same, but exactly 0 or 1: the value of && and ||. */
static void emit_bool(CType t) {
    if (t == CT_VOID || t == CT_STRUCT) {
        cw_coerce(t, CT_INT);
        return;
    }
    if (ctype_to_wasm(t) == WASM_I32) t = CT_INT;
    cw_emit_zero(t);
    (void)fold_or_emit(TOK_NE, t);
}

/* Throw away the value of an expression. */
void cw_discard(CType t) {
    if (t != CT_VOID) {
        if (hint.buf == CODE && hint.end == CODE->len) {
            Buf *b = CODE;
            b->len -= hint.tail;
            if (hint.patch_pos >= 0) b->data[hint.patch_pos] = OP_LOCAL_SET;
            if (hint.cut_len > 0) {
                memmove(b->data + hint.cut_pos, b->data + hint.cut_pos + hint.cut_len,
                        (size_t)(b->len - hint.cut_pos - hint.cut_len));
                b->len -= hint.cut_len;
            }
        } else if (tail_is_const()) {
            CODE->len = fold_b.buf_start;
        } else {
            emit_drop();
        }
    }
    cw_code_swapped();
}

static void hint_set(int cut_pos, int cut_len, int tail, int patch_pos) {
    hint.buf = CODE;
    hint.end = CODE->len;
    hint.cut_pos = cut_pos;
    hint.cut_len = cut_len;
    hint.tail = tail;
    hint.patch_pos = patch_pos;
}

/* ================================================================
 *  Scratch compilation
 *
 *  A sizeof operand, the dead side of a constant && / || / ?:, and a
 *  constant expression are compiled into a spare function context and the
 *  code is thrown away. In discard mode nothing else may change either.
 * ================================================================ */

typedef struct {
    int cur_func, data_len;
    Buf code;
    int nlocals, ncall_fixups, nret_sites, fp_local, frame_size;
    FoldSlot p, a, b;
} ScratchSave;

static void scratch_enter(ScratchSave *s, int discard) {
    FuncCtx *f = &func_bufs[CW_SCRATCH_FUNC];
    s->cur_func = cur_func;
    s->data_len = data_len;
    s->code = f->code;
    cw_hold(s->code.data);      /* an enclosing scratch compile's code */
    s->nlocals = f->nlocals;
    s->ncall_fixups = f->ncall_fixups;
    s->nret_sites = f->nret_sites;
    s->fp_local = f->fp_local;
    s->frame_size = f->frame_size;
    s->p = fold_p; s->a = fold_a; s->b = fold_b;
    buf_init(&f->code);
    cur_func = CW_SCRATCH_FUNC;
    cw_code_swapped();
    if (discard) cw_no_side_effects++;
    expr_depth += 2;
    if (expr_depth > CW_MAX_EXPR_DEPTH) depth_fatal();
}

static void scratch_leave(ScratchSave *s, int discard) {
    FuncCtx *f = &func_bufs[CW_SCRATCH_FUNC];
    buf_free(&f->code);
    f->code = s->code;
    cw_unhold(s->code.data);
    f->nlocals = s->nlocals;
    f->ncall_fixups = s->ncall_fixups;
    f->nret_sites = s->nret_sites;
    f->fp_local = s->fp_local;
    f->frame_size = s->frame_size;
    cur_func = s->cur_func;
    if (discard) {
        cw_no_side_effects--;
        data_len = s->data_len;
    }
    expr_depth -= 2;
    cw_code_swapped();
    fold_p = s->p; fold_a = s->a; fold_b = s->b;
}

/* ================================================================
 *  Evaluating emitted code
 *
 *  The fold slots remember the last three constants, which folds almost
 *  every constant expression while it is parsed. One with more operands
 *  pending than that -- 1 + 2 * (3 + 4) -- ends up as a few instructions
 *  instead of one constant. Where the language needs a constant (an array
 *  size, a case label, a file-scope initializer) those instructions are
 *  run here: constants, arithmetic, comparisons, conversions, the
 *  temporaries coerce_pair uses, and the if / else / end of && || ?:.
 *  Anything else is not a constant.
 * ================================================================ */

typedef struct { uint8_t k; int64_t i; double f; } EvalVal;    /* k: as FoldSlot.valid */

/* i32 / i64 arithmetic and comparison; `n` is the opcode's place in its
 * group. The result is what the instruction gives at run time; 0 = it
 * would trap. */
static int eval_int_arith(int n, int is64, int64_t a, int64_t b, int64_t *r) {
    uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
    int bits = is64 ? 64 : 32;
    int sh = (int)(ub & (uint64_t)(bits - 1));
    if (!is64) { ua = (uint32_t)ua; ub = (uint32_t)ub; }
    switch (n) {
    case 0: *r = (int64_t)(ua + ub); break;
    case 1: *r = (int64_t)(ua - ub); break;
    case 2: *r = (int64_t)(ua * ub); break;
    case 3:
        if (b == 0 || (b == -1 && a == (is64 ? INT64_MIN : (int64_t)INT32_MIN))) return 0;
        *r = a / b;
        break;
    case 4: if (ub == 0) return 0; *r = (int64_t)(ua / ub); break;
    case 5: if (b == 0) return 0; *r = (b == -1) ? 0 : a % b; break;
    case 6: if (ub == 0) return 0; *r = (int64_t)(ua % ub); break;
    case 7: *r = (int64_t)(ua & ub); break;
    case 8: *r = (int64_t)(ua | ub); break;
    case 9: *r = (int64_t)(ua ^ ub); break;
    case 10: *r = (int64_t)(ua << sh); break;
    case 11: *r = (a < 0) ? ~(~a >> sh) : (a >> sh); break;
    case 12: *r = (int64_t)(ua >> sh); break;
    default: return 0;
    }
    if (!is64) *r = (int64_t)(int32_t)(uint32_t)*r;
    return 1;
}

static int eval_int_cmp(int n, int is64, int64_t a, int64_t b) {
    uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
    if (!is64) { ua = (uint32_t)ua; ub = (uint32_t)ub; }
    switch (n) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return a < b;
    case 3: return ua < ub;
    case 4: return a > b;
    case 5: return ua > ub;
    case 6: return a <= b;
    case 7: return ua <= ub;
    case 8: return a >= b;
    default: return ua >= ub;
    }
}

/* The conversion instructions, 0xA7..0xBB, through const_convert(). */
static int eval_convert(uint8_t op, EvalVal *v) {
    static const struct { uint8_t from_k, to_k, from, to; } conv[] = {
        {2, 1, CT_LONG_LONG, CT_INT},           /* i32.wrap_i64 */
        {3, 1, CT_FLOAT, CT_INT},  {3, 1, CT_FLOAT, CT_UINT},
        {4, 1, CT_DOUBLE, CT_INT}, {4, 1, CT_DOUBLE, CT_UINT},
        {1, 2, CT_INT, CT_LONG_LONG}, {1, 2, CT_UINT, CT_LONG_LONG},
        {3, 2, CT_FLOAT, CT_LONG_LONG},  {3, 2, CT_FLOAT, CT_ULONG_LONG},
        {4, 2, CT_DOUBLE, CT_LONG_LONG}, {4, 2, CT_DOUBLE, CT_ULONG_LONG},
        {1, 3, CT_INT, CT_FLOAT}, {1, 3, CT_UINT, CT_FLOAT},
        {2, 3, CT_LONG_LONG, CT_FLOAT}, {2, 3, CT_ULONG_LONG, CT_FLOAT},
        {4, 3, CT_DOUBLE, CT_FLOAT},
        {1, 4, CT_INT, CT_DOUBLE}, {1, 4, CT_UINT, CT_DOUBLE},
        {2, 4, CT_LONG_LONG, CT_DOUBLE}, {2, 4, CT_ULONG_LONG, CT_DOUBLE},
        {3, 4, CT_FLOAT, CT_DOUBLE},
    };
    int n = op - OP_I32_WRAP_I64;
    if (n < 0 || n >= (int)(sizeof(conv) / sizeof(conv[0])) || v->k != conv[n].from_k) return 0;
    ConstVal c;
    c.ct = (CType)conv[n].from;
    c.i = (conv[n].from == CT_UINT) ? (int64_t)(uint32_t)v->i : v->i;
    c.f = v->f;
    if (!const_convert(&c, (CType)conv[n].to)) return 0;
    v->k = conv[n].to_k;
    v->i = (v->k == 1) ? (int64_t)(int32_t)(uint32_t)c.i : c.i;
    v->f = c.f;
    return 1;
}

/* Is `op` an instruction without immediates that const_eval_tail() runs? */
static int eval_plain_op(uint8_t op) {
    return (op >= OP_I32_EQZ && op <= OP_F64_GE) ||
           (op >= OP_I32_ADD && op <= OP_I32_SHR_U) || (op >= OP_I64_ADD && op <= OP_I64_SHR_U) ||
           op == OP_F32_ABS || op == OP_F32_NEG || op == OP_F64_ABS || op == OP_F64_NEG ||
           (op >= OP_F32_ADD && op <= OP_F32_DIV) || (op >= OP_F64_ADD && op <= OP_F64_DIV) ||
           (op >= OP_I32_WRAP_I64 && op <= OP_F64_PROMOTE_F32);
}

/* Skip the arm of an `if` that is not taken: from `pos` to just past its
 * `else` (*at_else = 1) or its `end` (0). The arm has to be code that
 * could have been run here -- no call, whose call-site record would be
 * left behind. Returns -1 otherwise. */
static int eval_skip_arm(const uint8_t *c, int pos, int end, int *at_else) {
    int depth = 0;
    while (pos < end) {
        uint8_t op = c[pos++];
        if (op == OP_IF) {
            pos++;
            depth++;
        } else if (op == OP_ELSE) {
            if (depth == 0) { *at_else = 1; return pos; }
        } else if (op == OP_END) {
            if (depth == 0) { *at_else = 0; return pos; }
            depth--;
        } else if (op == OP_I32_CONST || op == OP_I64_CONST || op == OP_LOCAL_GET ||
                   op == OP_LOCAL_SET || op == OP_LOCAL_TEE) {
            while (pos < end && (c[pos] & 0x80)) pos++;
            pos++;
        } else if (op == OP_F32_CONST) {
            pos += 4;
        } else if (op == OP_F64_CONST) {
            pos += 8;
        } else if (!eval_plain_op(op)) {
            return -1;
        }
    }
    return -1;
}

/* Run the code from `start` to the end of the function so far. If it is
 * constant arithmetic that leaves one value, replace it with that
 * constant (the code then ends in a constant: tail_is_const) and return
 * 1; otherwise leave it alone and return 0. */
static CW_NOINLINE int const_eval_tail(int start) {
    int end = CODE->len, pos = start, sp = 0, nloc = 0, ok = 0, open_ifs = 0;
    if (end - start < 3 || end - start > 8192) return 0;
    const uint8_t *c = CODE->data;
    /* a value takes at least two bytes of code */
    EvalVal *st = (EvalVal *)cw_malloc(((size_t)(end - start) / 2 + 2) * sizeof(EvalVal));
    struct { uint32_t idx; EvalVal v; } loc[4];
    st[0].k = 0; st[0].i = 0; st[0].f = 0.0;

    while (pos < end) {
        uint8_t op = c[pos++];
        if (op == OP_I32_CONST || op == OP_I64_CONST || op == OP_LOCAL_GET ||
            op == OP_LOCAL_SET || op == OP_LOCAL_TEE) {
            uint64_t u = 0;
            int shift = 0, b;
            do {
                if (pos >= end || shift > 63) goto done;
                b = c[pos++];
                u |= (uint64_t)(b & 0x7F) << shift;
                shift += 7;
            } while (b & 0x80);
            if (op == OP_I32_CONST || op == OP_I64_CONST) {
                if (shift < 64 && (b & 0x40)) u |= ~(uint64_t)0 << shift;   /* sign-extend */
                st[sp].k = (op == OP_I32_CONST) ? 1 : 2;
                st[sp].i = (op == OP_I32_CONST) ? (int64_t)(int32_t)(uint32_t)u : (int64_t)u;
                st[sp].f = 0.0;
                sp++;
            } else if (op == OP_LOCAL_GET) {
                int j = 0;
                while (j < nloc && loc[j].idx != (uint32_t)u) j++;
                if (j == nloc) goto done;       /* a real variable */
                st[sp++] = loc[j].v;
            } else {
                int j = 0;
                if (sp < 1) goto done;
                while (j < nloc && loc[j].idx != (uint32_t)u) j++;
                if (j == 4) goto done;
                if (j == nloc) nloc++;
                loc[j].idx = (uint32_t)u;
                loc[j].v = st[sp - 1];
                if (op == OP_LOCAL_SET) sp--;
            }
        } else if (op == OP_F32_CONST) {
            float f;
            if (pos + 4 > end) goto done;
            memcpy(&f, c + pos, 4);
            pos += 4;
            st[sp].k = 3; st[sp].i = 0; st[sp].f = (double)f;
            sp++;
        } else if (op == OP_F64_CONST) {
            if (pos + 8 > end) goto done;
            st[sp].k = 4; st[sp].i = 0;
            memcpy(&st[sp].f, c + pos, 8);
            pos += 8;
            sp++;
        } else if (op == OP_IF) {
            /* the condition picks the arm that is run */
            if (sp < 1 || st[sp - 1].k != 1 || pos >= end) goto done;
            pos++;                      /* the block type */
            sp--;
            if (st[sp].i != 0) {
                open_ifs++;
            } else {
                int at_else = 0;
                pos = eval_skip_arm(c, pos, end, &at_else);
                if (pos < 0) goto done;
                if (at_else) open_ifs++;
            }
        } else if (op == OP_ELSE) {
            /* the end of the arm that was run: the other one is not */
            int at_else = 0;
            if (open_ifs < 1) goto done;
            pos = eval_skip_arm(c, pos, end, &at_else);
            if (pos < 0 || at_else) goto done;
            open_ifs--;
        } else if (op == OP_END) {
            if (open_ifs < 1) goto done;
            open_ifs--;
        } else if (op == OP_I32_EQZ || op == OP_I64_EQZ) {
            if (sp < 1 || st[sp - 1].k != (op == OP_I32_EQZ ? 1 : 2)) goto done;
            st[sp - 1].i = (st[sp - 1].i == 0);
            st[sp - 1].k = 1;
        } else if (op == OP_F32_NEG || op == OP_F64_NEG || op == OP_F32_ABS || op == OP_F64_ABS) {
            int k = (op == OP_F32_NEG || op == OP_F32_ABS) ? 3 : 4;
            if (sp < 1 || st[sp - 1].k != k) goto done;
            st[sp - 1].f = (op == OP_F32_NEG || op == OP_F64_NEG) ? -st[sp - 1].f : fabs(st[sp - 1].f);
        } else if (op >= OP_I32_WRAP_I64 && op <= OP_F64_PROMOTE_F32) {
            if (sp < 1 || !eval_convert(op, &st[sp - 1])) goto done;
        } else {
            /* the binary operators */
            EvalVal *a, *b;
            if (sp < 2) goto done;
            a = &st[sp - 2];
            b = &st[sp - 1];
            if (a->k != b->k) goto done;
            if ((op >= OP_I32_EQ && op <= OP_I32_GE_U) || (op >= OP_I64_EQ && op <= OP_I64_GE_U)) {
                int is64 = (op >= OP_I64_EQ);
                if (a->k != (is64 ? 2 : 1)) goto done;
                a->i = eval_int_cmp(op - (is64 ? OP_I64_EQ : OP_I32_EQ), is64, a->i, b->i);
                a->k = 1;
            } else if ((op >= OP_I32_ADD && op <= OP_I32_SHR_U) || (op >= OP_I64_ADD && op <= OP_I64_SHR_U)) {
                int is64 = (op >= OP_I64_ADD);
                if (a->k != (is64 ? 2 : 1)) goto done;
                if (!eval_int_arith(op - (is64 ? OP_I64_ADD : OP_I32_ADD), is64, a->i, b->i, &a->i)) goto done;
            } else if (op >= OP_F32_EQ && op <= OP_F64_GE) {
                int is64 = (op >= OP_F64_EQ);
                int n = op - (is64 ? OP_F64_EQ : OP_F32_EQ);
                double x = a->f, y = b->f;
                if (a->k != (is64 ? 4 : 3)) goto done;
                a->i = (n == 0) ? (x == y) : (n == 1) ? (x != y) : (n == 2) ? (x < y) :
                       (n == 3) ? (x > y) : (n == 4) ? (x <= y) : (x >= y);
                a->k = 1;
                a->f = 0.0;
            } else if ((op >= OP_F32_ADD && op <= OP_F32_DIV) || (op >= OP_F64_ADD && op <= OP_F64_DIV)) {
                int is64 = (op >= OP_F64_ADD);
                int n = op - (is64 ? OP_F64_ADD : OP_F32_ADD);
                double x = a->f, y = b->f;
                if (a->k != (is64 ? 4 : 3)) goto done;
                x = (n == 0) ? x + y : (n == 1) ? x - y : (n == 2) ? x * y : x / y;
                /* done in double and rounded once, a float result is the
                 * correctly rounded one (as in try_fold_binop) */
                a->f = is64 ? x : (double)(float)x;
            } else {
                goto done;      /* a call, a load, a branch: not a constant */
            }
            sp--;
        }
    }
    ok = (sp == 1 && open_ifs == 0);
done:
    {
        EvalVal r = st[0];
        cw_free(st);        /* before anything that can end the compile */
        if (ok) {
            CODE->len = start;
            fold_reset();
            if (r.k == 1) emit_i32_const((int32_t)r.i);
            else if (r.k == 2) emit_i64_const(r.i);
            else if (r.k == 3) emit_f32_const((float)r.f);
            else emit_f64_const(r.f);
        }
    }
    return ok;
}

/* Parse an operand of the given precedence without generating code.
 * prec 0: a full expression; -1: an assignment-expression; -2: a unary
 * expression. */
static CW_NOINLINE CType parse_discarded(int prec) {
    ScratchSave s;
    scratch_enter(&s, 1);
    CType t;
    if (prec == 0) t = expr();
    else if (prec == -1) t = assignment_expr();
    else if (prec == -2) t = unary_expr();
    else t = prec_expr(prec);
    scratch_leave(&s, 1);
    return t;
}

CW_NOINLINE int cw_parse_const(ConstVal *out, CType want) {
    ScratchSave s;
    scratch_enter(&s, 0);
    CType t = assignment_expr();
    int ok = 0;
    if (t != CT_VOID && t != CT_STRUCT &&
        ((tail_is_const() && fold_b.buf_start == 0) || const_eval_tail(0))) {
        ConstVal v = slot_value(&fold_b, t);
        if (ex_type.depth > 0) v.ct = CT_UINT;          /* an address */
        else if (ctype_is_small(t) || t == CT_CONST_STR) v.ct = CT_INT;
        ok = (want == CT_VOID) ? 1 : const_convert(&v, want);
        *out = v;
    }
    scratch_leave(&s, 0);
    return ok;
}

/* An integer constant expression: array sizes, case labels, designators. */
int cw_parse_const_int(const char *what, int64_t *out) {
    ConstVal v;
    *out = 0;
    if (!cw_parse_const(&v, CT_VOID)) {
        error_fmt("%s must be a constant expression", what);
        return 0;
    }
    if (ctype_is_float(v.ct)) {
        error_fmt("%s must be an integer constant", what);
        return 0;
    }
    *out = v.i;
    return 1;
}

/* ================================================================
 *  Lvalues
 * ================================================================ */

void cw_emit_sym_addr(Symbol *s) {
    if (s->storage == ST_ABS) {
        emit_i32_const(s->mem_off);
    } else {
        emit_local_get(cw_fp_local());
        emit_add_const(s->mem_off);
    }
}

static void lv_from_sym(Symbol *s) {
    lv.kind = (s->storage == ST_LOCAL) ? LV_LOCAL : (s->storage == ST_GLOBAL) ? LV_GLOBAL :
              (s->storage == ST_ABS) ? LV_ABS : LV_FRAME;
    lv.sym = s;
    lv.type = s->type_info;
    lv.is_const = s->is_const;
    ex_type = s->type_info;
}

/* The object at the address on top of the stack becomes the pending lvalue. */
static CType lv_from_addr(TypeInfo t, int is_const) {
    lv.kind = LV_ADDR;
    lv.sym = NULL;
    lv.type = t;
    lv.is_const = is_const;
    ex_type = t;
    return type_value_ctype(t);
}

/* Turn the pending lvalue into its value. An array's value is its address
 * (it decays), and so is a struct's: no load. */
static CType rvalue(CType t) {
    if (lv.kind == LV_NONE) return t;
    TypeInfo ty = lv.type;
    CType vt = type_value_ctype(ty);
    if (type_is_array(ty) || (ty.depth == 0 && ty.base == CT_STRUCT)) {
        if (lv.kind == LV_LOCAL || lv.kind == LV_GLOBAL) emit_i32_const(0);  /* not reachable: aggregates are in memory */
        else if (lv.kind != LV_ADDR) cw_emit_sym_addr(lv.sym);
    } else if (lv.sym && lv.sym->has_cval) {
        /* a const whose value is known: use the value */
        ConstVal v;
        v.ct = vt; v.i = lv.sym->cval_i; v.f = lv.sym->cval_f;
        emit_const_val(&v);
    } else {
        switch (lv.kind) {
        case LV_LOCAL:
            emit_local_get(lv.sym->idx);
            break;
        case LV_GLOBAL:
            emit_global_get(lv.sym->idx);
            break;
        case LV_ABS:
            emit_i32_raw(lv.sym->mem_off);
            emit_load(vt, 0);
            break;
        case LV_FRAME:
            emit_local_get(cw_fp_local());
            emit_load(vt, lv.sym->mem_off);
            break;
        default:
            emit_load(vt, 0);
            break;
        }
    }
    lv_clear();
    ex_type = ty;
    return vt;
}

/* Common checks before writing to an lvalue. Returns 0 if it cannot be
 * written at all. */
static int lv_writable(const LValue *l, const char *what) {
    if (l->kind == LV_NONE) {
        error_fmt("%s needs a variable, array element, field or *pointer", what);
        return 0;
    }
    if (type_is_array(l->type)) {
        if (l->sym) error_fmt("%s: '%s' is an array", what, l->sym->name);
        else error_fmt("%s: the object is an array", what);
        return 0;
    }
    if (l->type.depth == 0 && l->type.base == CT_STRUCT) {
        error_at("struct assignment not supported (use field-by-field copy)");
        return 0;
    }
    if (l->type.depth == 0 && l->type.base == CT_VOID) {
        error_fmt("%s: the object has type void", what);
        return 0;
    }
    if (l->is_const) {
        if (l->sym) error_fmt("assignment to const variable '%s'", l->sym->name);
        else error_at("assignment to part of a const array or struct");
    }
    return 1;
}

/* Store the value on top of the stack (already of the lvalue's type) to L
 * and leave it as the expression's value. For memory lvalues the address
 * is already under the value (lv_store_prepare / LV_ADDR). */
static void lv_store(const LValue *L, CType vt) {
    if (L->kind == LV_LOCAL) {
        int pos = CODE->len;
        emit_local_tee(L->sym->idx);
        hint_set(0, 0, 0, pos);
        return;
    }
    if (L->kind == LV_GLOBAL) {
        /* there is no global.tee: set, then read back (dropped again by
         * cw_discard when the value is not used) */
        emit_global_set(L->sym->idx);
        int pos = CODE->len;
        emit_global_get(L->sym->idx);
        hint_set(0, 0, CODE->len - pos, -1);
        return;
    }
    int tmp = cw_tmp_get(ctype_to_wasm(vt));
    int tee_pos = CODE->len;
    emit_local_tee(tmp);
    int tee_len = CODE->len - tee_pos;
    emit_store(vt, L->kind == LV_FRAME ? L->sym->mem_off : 0);
    int get_pos = CODE->len;
    emit_local_get(tmp);
    cw_tmp_put(tmp);
    hint_set(tee_pos, tee_len, CODE->len - get_pos, -1);
}

/* Push what a later lv_store needs below the value. */
static void lv_store_prepare(const LValue *L) {
    if (L->kind == LV_ABS) emit_i32_raw(L->sym->mem_off);
    else if (L->kind == LV_FRAME) emit_local_get(cw_fp_local());
}

/* Push [store address part] [current value] for a read-modify-write. */
static void lv_load_for_update(const LValue *L, CType vt) {
    switch (L->kind) {
    case LV_LOCAL:
        emit_local_get(L->sym->idx);
        break;
    case LV_GLOBAL:
        emit_global_get(L->sym->idx);
        break;
    case LV_ABS:
        emit_i32_raw(L->sym->mem_off);
        emit_i32_raw(L->sym->mem_off);
        emit_load(vt, 0);
        break;
    case LV_FRAME:
        emit_local_get(cw_fp_local());
        emit_local_get(cw_fp_local());
        emit_load(vt, L->sym->mem_off);
        break;
    default: {
        int tmp = cw_tmp_get(WASM_I32);
        emit_local_tee(tmp);
        emit_local_get(tmp);
        cw_tmp_put(tmp);
        emit_load(vt, 0);
        break;
    }
    }
}

/* ++ / -- on the pending lvalue. */
static CType incdec(int is_inc, int is_post) {
    LValue L = lv;
    lv_clear();
    if (!lv_writable(&L, is_inc ? "'++'" : "'--'")) {
        if (L.kind == LV_NONE) return type_value_ctype(ex_type);
        /* leave something of the right shape on the stack */
        lv = L;
        return rvalue(type_value_ctype(L.type));
    }
    CType vt = type_value_ctype(L.type);
    int step = type_is_pointer(L.type) ? type_element_size(L.type) : 1;
    int start = CODE->len;
    int cut_pos = -1, cut_len = 0, tmp = -1;

    int in_reg = (L.kind == LV_LOCAL || L.kind == LV_GLOBAL);    /* not in memory */
    if (in_reg && is_post) {
        /* the result: the old value */
        if (L.kind == LV_LOCAL) emit_local_get(L.sym->idx);
        else emit_global_get(L.sym->idx);
        cut_pos = start;
        cut_len = CODE->len - start;
    }
    lv_load_for_update(&L, vt);
    if (!in_reg && is_post) {
        tmp = cw_tmp_get(ctype_to_wasm(vt));    /* keep the old value */
        cut_pos = CODE->len;
        emit_local_tee(tmp);
        cut_len = CODE->len - cut_pos;
    }
    if (vt == CT_DOUBLE) {
        emit_f64_const(1.0);
        emit_op(is_inc ? OP_F64_ADD : OP_F64_SUB);
    } else if (vt == CT_FLOAT) {
        emit_f32_const(1.0f);
        emit_op(is_inc ? OP_F32_ADD : OP_F32_SUB);
    } else if (ctype_is_i64(vt)) {
        emit_i64_const(1);
        emit_op(is_inc ? OP_I64_ADD : OP_I64_SUB);
    } else {
        emit_i32_raw(step);
        emit_op(is_inc ? OP_I32_ADD : OP_I32_SUB);
        /* a char wraps at 8 bits, a short at 16 */
        if (vt == CT_UCHAR) emit_narrow_u8();
        else if (vt == CT_CHAR) emit_narrow_s8();
        else if (vt == CT_USHORT) emit_narrow_u16();
        else if (vt == CT_SHORT) emit_narrow_s16();
    }
    fold_reset();

    if (in_reg) {
        if (is_post) {
            if (L.kind == LV_LOCAL) emit_local_set(L.sym->idx);
            else emit_global_set(L.sym->idx);
            hint_set(cut_pos, cut_len, 0, -1);
        } else {
            lv_store(&L, vt);
        }
    } else if (is_post) {
        emit_store(vt, L.kind == LV_FRAME ? L.sym->mem_off : 0);
        int get_pos = CODE->len;
        emit_local_get(tmp);
        cw_tmp_put(tmp);
        hint_set(cut_pos, cut_len, CODE->len - get_pos, -1);
    } else {
        lv_store(&L, vt);
    }
    ex_type = L.type;
    return vt;
}

/* ================================================================
 *  Calls
 * ================================================================ */

/* Skip a call's argument list after an error. tok is '('. */
static void skip_call_args(void) {
    int depth = 0;
    while (tok != TOK_EOF) {
        if (tok == TOK_LPAREN) depth++;
        else if (tok == TOK_RPAREN && --depth == 0) { next_token(); return; }
        else if (tok == TOK_SEMI || tok == TOK_LBRACE || tok == TOK_RBRACE) return;
        next_token();
    }
}

/* ---- printf builtin ---- */
static CW_NOINLINE CType compile_printf_call(void) {
    expect(TOK_LPAREN);

    if (tok != TOK_STR_LIT) {
        error_at("printf requires a string literal as first argument");
        /* Skip to closing paren */
        int depth = 1;
        while (tok != TOK_EOF && depth > 0) {
            if (tok == TOK_LPAREN) depth++;
            if (tok == TOK_RPAREN) depth--;
            next_token();
        }
        return set_scalar(CT_INT);
    }

    int fmt_off = add_string(tok_sval, tok_slen);
    next_token();

    /* Evaluate every argument into a temporary first, then store them all:
     * an argument that itself prints must not clobber the ones before it. */
    int arg_locals[16];
    uint8_t arg_types[16];
    int nargs = 0;

    while (accept(TOK_COMMA)) {
        if (nargs >= 16) { error_at("too many printf arguments (limit 16)"); break; }
        CType at = assignment_expr();

        /* Promote float to double per C rules */
        if (at == CT_FLOAT) {
            cw_coerce(CT_FLOAT, CT_DOUBLE);
            at = CT_DOUBLE;
        } else if (at == CT_VOID || at == CT_STRUCT) {
            cw_coerce(at, CT_INT);
            at = CT_INT;
        }

        uint8_t wt = ctype_to_wasm(at);
        int loc = cw_tmp_get(wt);
        emit_local_set(loc);
        arg_locals[nargs] = loc;
        arg_types[nargs] = wt;
        nargs++;
    }
    expect(TOK_RPAREN);
    fold_reset();

    /* Now store args sequentially at FMT_BUF_ADDR */
    int arg_offset = 0;
    for (int i = 0; i < nargs; i++) {
        arg_offset = (arg_offset + 3) & ~3;
        if (arg_types[i] == WASM_F64 || arg_types[i] == WASM_I64) {
            arg_offset = (arg_offset + 7) & ~7;
            emit_i32_raw(FMT_BUF_ADDR + arg_offset);
            emit_local_get(arg_locals[i]);
            emit_store(arg_types[i] == WASM_F64 ? CT_DOUBLE : CT_LONG_LONG, 0);
            arg_offset += 8;
        } else {
            emit_i32_raw(FMT_BUF_ADDR + arg_offset);
            emit_local_get(arg_locals[i]);
            emit_i32_store(0);
            arg_offset += 4;
        }
        cw_tmp_put(arg_locals[i]);
    }

    /* Call host_printf(fmt_ptr, args_ptr) */
    emit_i32_raw(fmt_off);
    emit_i32_raw(FMT_BUF_ADDR);
    emit_call(IMP_HOST_PRINTF);

    return set_scalar(CT_INT);
}

/* print("string") builtin — calls print_str(ptr, len) */
static CW_NOINLINE CType compile_print_call(void) {
    expect(TOK_LPAREN);

    if (tok == TOK_STR_LIT) {
        int off = add_string(tok_sval, tok_slen);
        int len = tok_slen;
        next_token();
        expect(TOK_RPAREN);
        emit_i32_raw(off);
        emit_i32_raw(len);
        emit_call(IMP_PRINT_STR);
        return set_scalar(CT_VOID);
    }

    /* For now, only support string literals in print() */
    cw_discard(assignment_expr());
    expect(TOK_RPAREN);
    error_at("print() only supports string literal arguments in c2wasm");
    return set_scalar(CT_VOID);
}

/* sscanf(str, fmt, &a, &b, ...) builtin: the pointers go into the argument
 * block and the host does the conversion, host_sscanf(str, fmt, args). */
static CW_NOINLINE CType compile_sscanf_call(void) {
    expect(TOK_LPAREN);
    int str = cw_tmp_get(WASM_I32), fmt = cw_tmp_get(WASM_I32);
    cw_coerce(assignment_expr(), CT_INT);
    emit_local_set(str);
    expect(TOK_COMMA);
    cw_coerce(assignment_expr(), CT_INT);
    emit_local_set(fmt);
    fold_reset();

    /* every argument is evaluated before any is stored: one of them may
     * itself use the argument block (a printf or sscanf call) */
    int arg_locals[16];
    int nargs = 0;
    while (accept(TOK_COMMA)) {
        if (nargs >= 16) { error_at("too many sscanf arguments (limit 16)"); break; }
        CType at = assignment_expr();
        if (ctype_to_wasm(at) != WASM_I32 || cw_expr_type().depth == 0)
            error_at("sscanf arguments must be pointers (use &variable)");
        cw_coerce(at, CT_INT);
        arg_locals[nargs] = cw_tmp_get(WASM_I32);
        emit_local_set(arg_locals[nargs]);
        nargs++;
    }
    expect(TOK_RPAREN);
    fold_reset();
    for (int i = 0; i < nargs; i++) {
        emit_i32_raw(FMT_BUF_ADDR + 4 * i);
        emit_local_get(arg_locals[i]);
        emit_i32_store(0);
        cw_tmp_put(arg_locals[i]);
    }
    emit_local_get(str);
    emit_local_get(fmt);
    emit_i32_raw(FMT_BUF_ADDR);
    emit_call(IMP_HOST_SSCANF);
    cw_tmp_put(str);
    cw_tmp_put(fmt);
    return set_scalar(CT_INT);
}

/* Builtins: printf, print, sscanf, and the math functions that are one
 * wasm instruction. Returns 0 if the name is not one. */
enum { BI_PRINTF = 1, BI_PRINT, BI_SSCANF, BI_MATH };


static const struct { const char *name; uint8_t opcode; uint8_t is_f64; uint8_t nargs; } math_builtins[] = {
    {"sqrtf",  OP_F32_SQRT,  0, 1}, {"fabsf",  OP_F32_ABS,   0, 1},
    {"floorf", OP_F32_FLOOR, 0, 1}, {"ceilf",  OP_F32_CEIL,  0, 1},
    {"truncf", OP_F32_TRUNC, 0, 1}, {"fminf",  OP_F32_MIN,   0, 2},
    {"fmaxf",  OP_F32_MAX,   0, 2}, {"sqrt",   OP_F64_SQRT,  1, 1},
    {"fabs",   OP_F64_ABS,   1, 1}, {"floor",  OP_F64_FLOOR, 1, 1},
    {"ceil",   OP_F64_CEIL,  1, 1}, {"trunc",  OP_F64_TRUNC, 1, 1},
    {"fmin",   OP_F64_MIN,   1, 2}, {"fmax",   OP_F64_MAX,   1, 2},
};
#define N_MATH_BUILTINS ((int)(sizeof(math_builtins) / sizeof(math_builtins[0])))

static int builtin_id(const char *name) {
    if (strcmp(name, "printf") == 0) return BI_PRINTF;
    if (strcmp(name, "print") == 0) return BI_PRINT;
    if (strcmp(name, "sscanf") == 0) return BI_SSCANF;
    for (int i = 0; i < N_MATH_BUILTINS; i++)
        if (strcmp(name, math_builtins[i].name) == 0) return BI_MATH + i;
    return 0;
}

/* Has `name` already been called as a builtin? */
int cw_builtin_called(const char *name) {
    int bi = builtin_id(name);
    return bi && (builtins_called & (1u << bi)) != 0;
}

/* A call: tok is '(' and the name before it resolved to fn / builtin bi. */
static CW_NOINLINE CType call_expr(Symbol *fn, int bi) {
    lv_clear();
    if (fn && fn->kind == SYM_FUNC) bi = 0;     /* the program's own function wins */
    if (bi && !cw_no_side_effects) builtins_called |= 1u << bi;
    if (bi == BI_PRINTF) return compile_printf_call();
    if (bi == BI_PRINT) return compile_print_call();
    if (bi == BI_SSCANF) return compile_sscanf_call();
    if (bi >= BI_MATH) {
        /* WASM-native math builtins (single opcode, no import needed) */
        int opcode = math_builtins[bi - BI_MATH].opcode;
        CType btype = math_builtins[bi - BI_MATH].is_f64 ? CT_DOUBLE : CT_FLOAT;
        int nargs = math_builtins[bi - BI_MATH].nargs;
        next_token(); /* skip '(' */
        cw_coerce(assignment_expr(), btype);
        if (nargs == 2) {
            expect(TOK_COMMA);
            cw_coerce(assignment_expr(), btype);
        }
        expect(TOK_RPAREN);
        emit_op(opcode);
        fold_reset();
        return set_scalar(btype);
    }

    if (!fn) {
        error_fmt("undefined function '%s'", cw_prev_sval());
        skip_call_args();
        emit_i32_const(0);
        return set_scalar(CT_INT);
    }
    if (fn->kind != SYM_IMPORT && fn->kind != SYM_FUNC) {
        error_fmt("'%s' is not a function", fn->name);
        skip_call_args();
        emit_i32_const(0);
        return set_scalar(CT_INT);
    }

    next_token(); /* skip '(' */
    int nargs = 0;
    while (tok != TOK_RPAREN && tok != TOK_EOF) {
        if (nargs > 0) expect(TOK_COMMA);
        CType at = assignment_expr();
        if (nargs < fn->param_count)
            cw_coerce(at, fn->param_types[nargs]);
        nargs++;
        if (tok != TOK_COMMA && tok != TOK_RPAREN) break;
    }
    expect(TOK_RPAREN);

    if (nargs != fn->param_count)
        error_fmt("function '%s' expects %d args, got %d", fn->name, fn->param_count, nargs);

    emit_call(fn->kind == SYM_IMPORT ? fn->imp_id : fn->idx);
    fold_reset();

    ex_type = fn->type_info;        /* the return type, pointers included */
    return fn->ctype;
}

/* ================================================================
 *  Primary and postfix expressions
 * ================================================================ */

/* sizeof(type) or sizeof expression. tok is after 'sizeof'. */
static CW_NOINLINE CType sizeof_expr(void) {
    int size;
    if (tok == TOK_LPAREN) {
        next_token();
        if (is_type_keyword(tok)) {
            TypeInfo ty = parse_type_name();
            if (ty.depth > 0) size = type_sizeof(ty);
            else if (ty.base == CT_STRUCT) {
                if (ty.struct_id >= 0 && struct_types[ty.struct_id].complete)
                    size = struct_types[ty.struct_id].size;
                else { error_at("sizeof incomplete struct"); size = 0; }
            }
            else size = ctype_sizeof(ty.base);
            expect(TOK_RPAREN);
            emit_i32_const(size);
            return set_scalar(CT_UINT);
        }
        /* sizeof(expr): the operand is not evaluated, only typed */
        CType ct = parse_discarded(0);
        expect(TOK_RPAREN);
        size = (ex_type.depth > 0 || ex_type.base == CT_STRUCT) ? type_sizeof(ex_type)
                                                               : ctype_sizeof(ct);
    } else {
        CType ct = parse_discarded(-2);
        size = (ex_type.depth > 0 || ex_type.base == CT_STRUCT) ? type_sizeof(ex_type)
                                                               : ctype_sizeof(ct);
    }
    lv_clear();
    emit_i32_const(size);
    return set_scalar(CT_UINT);
}

/* (type)expr. tok is the first token of the type name. */
static CW_NOINLINE CType cast_expr(void) {
    TypeInfo to = parse_type_name();
    expect(TOK_RPAREN);
    CType from = unary_expr();
    if (to.depth == 0 && to.base == CT_VOID) {
        /* (void)expr — drop the value */
        cw_discard(from);
        return set_scalar(CT_VOID);
    }
    if (to.depth > 0) {
        /* A pointer is an i32; what changes is the type it points to. */
        cw_coerce(from, CT_INT);
        ex_type = to;
        return CT_INT;
    }
    if (to.base == CT_STRUCT) {
        error_at("cannot cast to a struct type (cast to a pointer to it instead)");
        return set_scalar(CT_INT);
    }
    cw_coerce(from, to.base);
    return set_scalar(to.base);
}

static CType primary_lv(void) {
    lv_clear();
    if (tok == TOK_INT_LIT) {
        CType t;
        if (tok_int_is_64) {
            emit_i64_const(tok_i64);
            t = tok_int_unsigned ? CT_ULONG_LONG : CT_LONG_LONG;
        } else {
            emit_i32_const((int32_t)tok_ival);
            t = tok_int_unsigned ? CT_UINT : CT_INT;
        }
        next_token();
        return set_scalar(t);
    }
    if (tok == TOK_FLOAT_LIT) {
        emit_f32_const(tok_fval);
        next_token();
        return set_scalar(CT_FLOAT);
    }
    if (tok == TOK_DOUBLE_LIT) {
        emit_f64_const(tok_dval);
        next_token();
        return set_scalar(CT_DOUBLE);
    }
    if (tok == TOK_CHAR_LIT) {
        emit_i32_const(tok_ival);
        next_token();
        return set_scalar(CT_INT);
    }
    if (tok == TOK_STR_LIT) {
        int off = add_string(tok_sval, tok_slen);
        emit_i32_const(off);
        /* a char array: sizeof counts the terminator, and it decays to char * */
        ex_type = type_array(type_base(CT_CHAR), tok_slen + 1);
        next_token();
        return CT_CONST_STR;
    }
    if (tok == TOK_LPAREN) {
        next_token();
        if (is_type_keyword(tok)) return cast_expr();
        /* a parenthesized lvalue is still an lvalue: (x)++, (*p).f, &(x) */
        CType t = expr_lv();
        expect(TOK_RPAREN);
        return t;
    }
    if (tok == TOK_SIZEOF) {
        next_token();
        return sizeof_expr();
    }
    if (tok == TOK_NAME) {
        int bi = builtin_id(tok_sval);
        Symbol *sym = find_sym(tok_sval);
        next_token();
        if (tok == TOK_LPAREN) return call_expr(sym, bi);

        if (!sym) {
            error_fmt("undefined variable '%s'", cw_prev_sval());
            emit_i32_const(0);
            return set_scalar(CT_INT);
        }
        if (sym->kind == SYM_LOCAL || sym->kind == SYM_GLOBAL) {
            lv_from_sym(sym);
            return type_value_ctype(sym->type_info);
        }
        /* a function or import used as a value */
        error_fmt("'%s' is a function, not a variable (function pointers are not supported)",
                  sym->name);
        emit_i32_const(0);
        return set_scalar(CT_INT);
    }

    error_fmt("unexpected token %s in expression", tok_name(tok));
    next_token();
    emit_i32_const(0);
    return set_scalar(CT_INT);
}

/* .field / ->field: the struct's address is on the stack. */
static CType member_access(TypeInfo st, int base_const) {
    if (tok != TOK_NAME) {
        error_at("expected field name after '.' or '->'");
        return set_scalar(CT_INT);
    }
    int sid = st.struct_id;
    if (sid < 0 || !struct_types[sid].complete) {
        error_at("member access on incomplete struct");
        next_token();
        return set_scalar(CT_INT);
    }
    int fidx = struct_find_field(sid, tok_sval);
    if (fidx < 0) {
        error_fmt("struct %s has no field '%s'", struct_types[sid].tag, tok_sval);
        next_token();
        return set_scalar(CT_INT);
    }
    next_token();
    StructField *f = &struct_types[sid].fields[fidx];
    emit_add_const(f->offset);
    return lv_from_addr(f->type, base_const);
}

/* ---- Postfix expressions: a++, a--, subscript, .field, ->field ---- */
static CType postfix_lv(void) {
    CType t = primary_lv();

    for (;;) {
        if (tok == TOK_DOT) {
            next_token();
            int base_const = lv.is_const;
            t = rvalue(t);          /* a struct's value is its address */
            if (!type_is_struct(ex_type)) {
                error_at("'.' requires a struct operand");
                if (tok == TOK_NAME) next_token();
                t = set_scalar(CT_INT);
                continue;
            }
            t = member_access(ex_type, base_const);
        } else if (tok == TOK_ARROW) {
            next_token();
            t = rvalue(t);
            TypeInfo pt = type_decay(ex_type);
            if (!type_is_struct_ptr(pt) || pt.depth != 1) {
                error_at("'->' requires a pointer-to-struct operand");
                if (tok == TOK_NAME) next_token();
                t = set_scalar(CT_INT);
                continue;
            }
            t = member_access(type_deref(pt), 0);
        } else if (tok == TOK_LBRACKET) {
            /* Array subscript: ptr[index] or arr[index] */
            next_token();
            int base_const = lv.is_const && type_is_array(lv.type);
            t = rvalue(t);
            TypeInfo container = type_decay(ex_type);
            CType idx = expr();
            expect(TOK_RBRACKET);
            if (!type_is_pointer(container)) {
                error_at("subscript requires pointer/array expression");
                t = set_scalar(CT_INT);
                continue;
            }
            TypeInfo elem = type_deref(container);
            if (elem.depth == 0 && elem.base == CT_VOID) {
                error_at("cannot subscript a void pointer");
                t = set_scalar(CT_INT);
                continue;
            }
            /* element address: base + index * sizeof(element) */
            cw_coerce(idx, CT_INT);
            emit_scale(type_sizeof(elem));
            (void)fold_or_emit(TOK_PLUS, CT_INT);
            t = lv_from_addr(elem, base_const);
        } else if (tok == TOK_INC || tok == TOK_DEC) {
            int is_inc = (tok == TOK_INC);
            next_token();
            t = incdec(is_inc, 1);
        } else {
            break;
        }
    }
    return t;
}

/* ---- Unary expressions ---- */

static CType unary_ops(void) {
    if (tok == TOK_MINUS) {
        next_token();
        CType t = unary_expr();
        if (t == CT_VOID || t == CT_STRUCT) { cw_coerce(t, CT_INT); return set_scalar(CT_INT); }
        if (ctype_is_small(t) || t == CT_CONST_STR) t = CT_INT;
        if (tail_is_const()) {
            ConstVal v = slot_value(&fold_b, t);
            if (ctype_is_float(t)) v.f = -v.f;
            else v.i = (int64_t)(0 - (uint64_t)v.i);
            (void)const_convert(&v, t);
            replace_tail_const(&v);
        } else if (t == CT_FLOAT) {
            emit_op(OP_F32_NEG);
        } else if (t == CT_DOUBLE) {
            emit_op(OP_F64_NEG);
        } else if (ctype_is_i64(t)) {
            emit_i64_const(-1);
            emit_op(OP_I64_MUL);
        } else {
            emit_i32_const(-1);
            emit_op(OP_I32_MUL);
        }
        return set_scalar(t);
    }
    if (tok == TOK_BANG) {
        next_token();
        CType t = unary_expr();
        if (t == CT_VOID || t == CT_STRUCT) { cw_coerce(t, CT_INT); return set_scalar(CT_INT); }
        if (ctype_to_wasm(t) == WASM_I32) t = CT_INT;
        if (tail_is_const() || ctype_is_float(t)) {
            /* !x is x == 0: comparing keeps 0.5 false and NaN false */
            cw_emit_zero(t);
            (void)fold_or_emit(TOK_EQ, t);
        } else {
            emit_op(ctype_is_i64(t) ? OP_I64_EQZ : OP_I32_EQZ);
        }
        return set_scalar(CT_INT);
    }
    if (tok == TOK_TILDE) {
        next_token();
        CType t = unary_expr();
        if (!ctype_is_i64(t)) {
            CType to = (t == CT_UINT) ? CT_UINT : CT_INT;
            cw_coerce(t, to);
            t = to;
        }
        if (tail_is_const()) {
            ConstVal v = slot_value(&fold_b, t);
            v.i = ~v.i;
            (void)const_convert(&v, t);
            replace_tail_const(&v);
        } else if (ctype_is_i64(t)) {
            emit_i64_const(-1);
            emit_op(OP_I64_XOR);
        } else {
            emit_i32_const(-1);
            emit_op(OP_I32_XOR);
        }
        return set_scalar(t);
    }
    if (tok == TOK_AMP) {
        /* Address-of: whatever the operand is, it has to be an lvalue, and
         * its address is what the pending lvalue already describes. */
        next_token();
        CType t = unary_lv();
        TypeInfo ty = lv.type;
        if (lv.kind == LV_NONE) {
            error_at("'&' needs a variable, array element, field or *pointer");
            cw_discard(t);
            emit_i32_const(0);
            return set_scalar(CT_INT);
        }
        if (lv.kind == LV_LOCAL || lv.kind == LV_GLOBAL) {
            /* Variables whose address is taken are given memory when they
             * are declared (cw_addr_taken); this one was not found then:
             * the '&' is hidden in a macro, or is in a file included after
             * the declaration. */
            if (!cw_no_side_effects)
                error_fmt("cannot take the address of '%s' here: write '&%s' directly (not "
                          "through a macro), in the file that declares it or one included before",
                          lv.sym->name, lv.sym->name);
            emit_i32_const(0);
        } else if (lv.kind != LV_ADDR) {
            cw_emit_sym_addr(lv.sym);
        }
        lv_clear();
        /* &array has the array's address; when the type would nest too
         * deep, a pointer to its first element is the same address */
        ex_type = (ty.depth >= MAX_TYPE_DEPTH - 1) ? type_decay(ty) : type_pointer(ty);
        return CT_INT;
    }
    if (tok == TOK_STAR) {
        /* Dereference: the pointer's value becomes the address of a
         * pending lvalue of the pointed-to type. */
        next_token();
        CType t = unary_expr();
        TypeInfo pt = type_decay(ex_type);
        if (!type_is_pointer(pt)) {
            /* A plain integer used as an address is read as int *. */
            if (t == CT_INT || t == CT_UINT) {
                pt = type_pointer(type_base(CT_INT));
            } else {
                error_at("cannot dereference non-pointer expression");
                cw_discard(t);
                emit_i32_const(0);
                return set_scalar(CT_INT);
            }
        }
        TypeInfo elem = type_deref(pt);
        if (elem.depth == 0 && elem.base == CT_VOID) {
            error_at("cannot dereference a void pointer (cast it first)");
            elem = type_base(CT_INT);
        }
        return lv_from_addr(elem, 0);
    }
    if (tok == TOK_INC || tok == TOK_DEC) {
        int is_inc = (tok == TOK_INC);
        next_token();
        (void)unary_lv();
        return incdec(is_inc, 0);
    }
    if (tok == TOK_PLUS) {
        next_token();
        CType t = unary_expr();
        if (ctype_is_small(t)) t = CT_INT;
        return t;
    }
    return postfix_lv();
}

static CType unary_lv(void) {
    if (++expr_depth > CW_MAX_EXPR_DEPTH) depth_fatal();
    if (cw_stack_tight(CW_STACK_RESERVE)) cw_stack_fatal();
    CType t = unary_ops();
    expr_depth--;
    return t;
}

static CType unary_expr(void) {
    return rvalue(unary_lv());
}

/* ================================================================
 *  Binary operators
 * ================================================================ */

/* Precedence levels (higher = tighter binding):
 * 1: ||
 * 2: &&
 * 3: |
 * 4: ^
 * 5: &
 * 6: == !=
 * 7: < > <= >=
 * 8: << >>
 * 9: + -
 * 10: * / %
 */

static int get_prec(int t) {
    switch (t) {
    case TOK_OR_OR:    return 1;
    case TOK_AND_AND:  return 2;
    case TOK_PIPE:     return 3;
    case TOK_CARET:    return 4;
    case TOK_AMP:      return 5;
    case TOK_EQ: case TOK_NE: return 6;
    case TOK_LT: case TOK_GT: case TOK_LE: case TOK_GE: return 7;
    case TOK_LSHIFT: case TOK_RSHIFT: return 8;
    case TOK_PLUS: case TOK_MINUS: return 9;
    case TOK_STAR: case TOK_SLASH: case TOK_PERCENT: return 10;
    default: return -1;
    }
}

/* `left op right`, both on the stack, with their full types. This is the
 * only place a binary operator is compiled: the binary expression and the
 * compound assignment both come here. */
static CType binop(int op, CType left, TypeInfo lt, CType right, TypeInfo rt) {
    if (left == CT_VOID || right == CT_VOID) {
        error_at("void expression used as operand");
        return set_scalar(CT_INT);
    }
    if (left == CT_STRUCT || right == CT_STRUCT) {
        error_at("a struct cannot be an operand (use its fields)");
        return set_scalar(CT_INT);
    }
    lt = type_decay(lt);
    rt = type_decay(rt);
    int lptr = lt.depth > 0, rptr = rt.depth > 0;

    /* Pointer arithmetic: ptr +/- int, int + ptr, ptr - ptr. */
    if ((op == TOK_PLUS || op == TOK_MINUS) && (lptr || rptr)) {
        if (lptr && !rptr) {
            cw_coerce(right, CT_INT);
            emit_scale(type_element_size(lt));
            (void)fold_or_emit(op, CT_INT);
            ex_type = lt;
            return CT_INT;
        }
        if (rptr && !lptr && op == TOK_PLUS) {
            int es = type_element_size(rt);
            if (es != 1 || ctype_to_wasm(left) != WASM_I32) {
                int tmp = cw_tmp_get(WASM_I32);
                emit_local_set(tmp);
                cw_coerce(left, CT_INT);
                emit_scale(es);
                emit_local_get(tmp);
                cw_tmp_put(tmp);
            }
            emit_op(OP_I32_ADD);
            fold_reset();
            ex_type = rt;
            return CT_INT;
        }
        if (lptr && rptr && op == TOK_MINUS) {
            int es = type_element_size(lt);
            emit_op(OP_I32_SUB);
            fold_reset();
            if (es > 1) {
                emit_i32_raw(es);
                emit_op(OP_I32_DIV_S);
            }
            return set_scalar(CT_INT);
        }
        error_at("unsupported pointer arithmetic expression");
        return set_scalar(CT_INT);
    }

    CType ty, rto;
    if (op == TOK_LSHIFT || op == TOK_RSHIFT) {
        /* C11 6.5.7: the result has the type of the promoted left operand;
         * the count does not take part. */
        ty = promote(ctype_is_float(left) ? CT_INT : left, CT_INT);
        rto = ctype_is_i64(ty) ? CT_LONG_LONG : CT_INT;
    } else if (op == TOK_AMP || op == TOK_PIPE || op == TOK_CARET) {
        ty = promote(left, right);
        if (ctype_is_float(ty))
            ty = (ctype_is_unsigned(left) || ctype_is_unsigned(right)) ? CT_UINT : CT_INT;
        rto = ty;
    } else {
        ty = promote(left, right);
        rto = ty;
    }
    coerce_pair(left, ty, right, rto);
    return set_scalar(fold_or_emit(op, ty));
}

/* && and ||: tok is after the operator; the left value is on the stack. */
static CType logical(int op, CType left, int prec) {
    int is_and = (op == TOK_AND_AND);
    if (left == CT_VOID || left == CT_STRUCT) {
        cw_coerce(left, CT_INT);
        left = CT_INT;
    }
    if (tail_is_const()) {
        /* The left side is known: one of the two sides is never needed. */
        ConstVal v = slot_value(&fold_b, left);
        int truth = ctype_is_float(left) ? (v.f != 0.0) : (v.i != 0);
        CODE->len = fold_b.buf_start;
        fold_reset();
        if (truth == is_and) {
            emit_bool(prec_expr(prec + 1));
        } else {
            (void)parse_discarded(prec + 1);
            emit_i32_const(is_and ? 0 : 1);
        }
        return set_scalar(CT_INT);
    }
    cw_emit_truthy(left);
    emit_if_i32();
    if (is_and) {
        emit_bool(prec_expr(prec + 1));
        emit_else();
        emit_i32_raw(0);
    } else {
        emit_i32_raw(1);
        emit_else();
        emit_bool(prec_expr(prec + 1));
    }
    emit_end();
    fold_reset();
    return set_scalar(CT_INT);
}

static CType prec_expr_tail(CType left, int min_prec) {
    while (get_prec(tok) >= min_prec) {
        int op = tok;
        int prec = get_prec(op);
        next_token();

        /* Short-circuit for && and || */
        if (op == TOK_AND_AND || op == TOK_OR_OR) {
            left = logical(op, left, prec);
            continue;
        }

        TypeInfo left_type = ex_type;
        CType right = prec_expr(prec + 1);
        left = binop(op, left, left_type, right, ex_type);
    }
    return left;
}

static CType prec_expr(int min_prec) {
    CType left = unary_expr();
    return prec_expr_tail(left, min_prec);
}

/* ================================================================
 *  Ternary and assignment
 * ================================================================ */

/* Insert bytes into the current function's code. fx_mark is the number of
 * call sites that had been recorded when the code at `pos` was reached:
 * the ones recorded since are the ones that move. (Going by index, not by
 * offset: a for-loop's increment is compiled in a buffer of its own, with
 * offsets that mean nothing here until it is appended.) */
static void code_insert(int pos, const uint8_t *bytes, int n, int fx_mark) {
    FuncCtx *f = &func_bufs[cur_func];
    buf_grow(&f->code, n);
    memmove(f->code.data + pos + n, f->code.data + pos, (size_t)(f->code.len - pos));
    memcpy(f->code.data + pos, bytes, (size_t)n);
    f->code.len += n;
    for (int i = fx_mark; i < f->ncall_fixups; i++) f->call_fixups[i] += n;
    cw_code_swapped();
}

/* Remove n bytes of code at pos; see code_insert for fx_mark. */
void cw_code_delete(int pos, int n, int fx_mark) {
    FuncCtx *f = &func_bufs[cur_func];
    memmove(f->code.data + pos, f->code.data + pos + n, (size_t)(f->code.len - pos - n));
    f->code.len -= n;
    for (int i = fx_mark; i < f->ncall_fixups; i++) f->call_fixups[i] -= n;
    cw_code_swapped();
}

/* Is everything emitted since `start` a single constant? Then *out is its
 * value as a `t`. */
int cw_tail_const(int start, CType t, ConstVal *out) {
    if (!(tail_is_const() && fold_b.buf_start == start) && !const_eval_tail(start)) return 0;
    *out = slot_value(&fold_b, t);
    return 1;
}

static uint8_t wasm_block_type(CType t) {
    if (t == CT_VOID) return WASM_VOID;
    return ctype_to_wasm(t);
}

/* cond ? a : b — tok is '?', the condition's value is on the stack. */
static CW_NOINLINE CType ternary(CType cond) {
    next_token();
    if (cond == CT_VOID || cond == CT_STRUCT) {
        cw_coerce(cond, CT_INT);
        cond = CT_INT;
    }

    if (tail_is_const()) {
        /* Known condition: compile only the side that is used, with the
         * type both sides would have had. */
        ConstVal v = slot_value(&fold_b, cond);
        int truth = ctype_is_float(cond) ? (v.f != 0.0) : (v.i != 0);
        CODE->len = fold_b.buf_start;
        fold_reset();
        CType then_t, else_t;
        TypeInfo live_type;
        if (truth) {
            then_t = expr();
            live_type = ex_type;
            expect(TOK_COLON);
            else_t = parse_discarded(-1);
        } else {
            then_t = parse_discarded(0);
            expect(TOK_COLON);
            else_t = assignment_expr();
            live_type = ex_type;
        }
        if (then_t == CT_VOID || else_t == CT_VOID) {
            if (then_t != else_t) error_at("ternary: one branch is void, the other is not");
            return set_scalar(CT_VOID);
        }
        if (live_type.depth > 0 || then_t == CT_STRUCT || else_t == CT_STRUCT) {
            ex_type = live_type;
            return truth ? then_t : else_t;
        }
        CType result = promote(then_t, else_t);
        cw_coerce(truth ? then_t : else_t, result);
        return set_scalar(result);
    }

    cw_emit_truthy(cond);
    /* The block's result type is not known until both sides are compiled:
     * emit a placeholder and patch it. */
    emit_op(OP_IF);
    int bt_pos = CODE->len;
    emit_op(WASM_VOID);
    block_depth++;
    fold_reset();

    CType then_t = expr();
    TypeInfo then_type = ex_type;
    int then_end = CODE->len;
    int then_fx = func_bufs[cur_func].ncall_fixups;
    expect(TOK_COLON);
    emit_else();
    fold_reset();
    CType else_t = assignment_expr();

    CType result;
    int keep_type = 0;
    if (then_t == CT_VOID && else_t == CT_VOID) {
        result = CT_VOID;
    } else if (then_t == CT_VOID || else_t == CT_VOID) {
        error_at("ternary: one branch is void, the other is not");
        result = CT_VOID;
    } else if (then_t == CT_STRUCT || else_t == CT_STRUCT) {
        if (then_t != else_t) error_at("ternary: one branch is a struct, the other is not");
        result = CT_STRUCT;
        keep_type = 1;
    } else if (then_type.depth > 0 || ex_type.depth > 0) {
        /* pointers: an i32 either way */
        cw_coerce(else_t, CT_INT);
        if (ctype_to_wasm(then_t) != WASM_I32) error_at("ternary: pointer and non-integer branches");
        if (then_type.depth == 0) then_type = ex_type;
        result = CT_INT;
        keep_type = 1;
    } else {
        result = promote(then_t, else_t);
        cw_coerce(else_t, result);
        if (ctype_to_wasm(then_t) != ctype_to_wasm(result)) {
            /* the then-side needs converting too: generate the conversion
             * and move it in front of the `else` */
            uint8_t conv[16];
            int at = CODE->len;
            emit_coerce(then_t, result);
            int n = CODE->len - at;
            if (n > 0 && n <= (int)sizeof(conv)) {
                memcpy(conv, CODE->data + at, (size_t)n);
                CODE->len = at;
                code_insert(then_end, conv, n, then_fx);
            }
        }
    }
    CODE->data[bt_pos] = wasm_block_type(result);
    emit_end();
    fold_reset();
    if (keep_type) { ex_type = then_type; return result; }
    return set_scalar(result);
}

/* lvalue = expr */
static CW_NOINLINE CType assign_simple(CType lhs_t) {
    LValue L = lv;          /* the right side has lvalues of its own */
    lv_clear();
    next_token();           /* skip '=' */
    if (!lv_writable(&L, "assignment")) {
        if (L.kind == LV_NONE) cw_discard(lhs_t);
        else if (L.kind == LV_ADDR) emit_drop();
        CType rhs = assignment_expr();
        return rvalue(rhs);
    }
    CType vt = type_value_ctype(L.type);
    lv_store_prepare(&L);
    CType rhs = assignment_expr();
    /* C11 6.5.16.1: assigning an integer to a pointer requires an explicit
     * cast; the sole exception is a null pointer constant (integer
     * constant 0). */
    if (L.sym && type_is_pointer(L.type) && ex_type.depth == 0 &&
        (rhs == CT_INT || rhs == CT_UINT || ctype_is_small(rhs) ||
         rhs == CT_LONG_LONG || rhs == CT_ULONG_LONG) &&
        !cw_last_expr_is_const_zero()) {
        error_fmt("incompatible integer to pointer conversion assigning to '%s' (use an explicit cast)",
                  L.sym->name);
    }
    cw_coerce(rhs, vt);
    fold_reset();
    lv_store(&L, vt);
    ex_type = L.type;
    return vt;
}

/* lvalue OP= expr */
static CW_NOINLINE CType assign_compound(CType lhs_t) {
    static const uint8_t ops[] = {
        /* in the order of the TOK_xxx_EQ tokens */
        TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT,
        TOK_AMP, TOK_PIPE, TOK_CARET, TOK_LSHIFT, TOK_RSHIFT,
    };
    LValue L = lv;
    lv_clear();
    int op = ops[tok - TOK_PLUS_EQ];
    next_token();
    if (!lv_writable(&L, "compound assignment")) {
        if (L.kind == LV_NONE) cw_discard(lhs_t);
        else if (L.kind == LV_ADDR) emit_drop();
        CType rhs = assignment_expr();
        return rvalue(rhs);
    }
    CType vt = type_value_ctype(L.type);
    lv_load_for_update(&L, vt);
    fold_reset();
    CType rhs = assignment_expr();
    CType res = binop(op, vt, L.type, rhs, ex_type);
    cw_coerce(res, vt);
    fold_reset();
    lv_store(&L, vt);
    ex_type = L.type;
    return vt;
}

/* An assignment-expression that is left pending if it is just an lvalue. */
static CType assignment_lv(void) {
    if (++expr_depth > CW_MAX_EXPR_DEPTH) depth_fatal();
    CType t = unary_lv();
    if (tok == TOK_ASSIGN) {
        t = assign_simple(t);
    } else if (tok >= TOK_PLUS_EQ && tok <= TOK_RSHIFT_EQ) {
        t = assign_compound(t);
    } else if (get_prec(tok) >= 1 || tok == TOK_QUESTION) {
        t = rvalue(t);
        t = prec_expr_tail(t, 1);
        if (tok == TOK_QUESTION) t = ternary(t);
    }
    expr_depth--;
    return t;
}

CType assignment_expr(void) {
    return rvalue(assignment_lv());
}

/* Expression with comma operator support, left pending if it is an lvalue. */
static CType expr_lv(void) {
    CType t = assignment_lv();
    while (tok == TOK_COMMA) {
        t = rvalue(t);
        cw_discard(t);
        next_token();
        t = assignment_expr();      /* `(a, b) = 1` is not C: the result is a value */
    }
    return t;
}

/* Top-level expression */
CType expr(void) {
    return rvalue(expr_lv());
}

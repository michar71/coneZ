/*
 * type.c — C type parsing and promotion rules
 */
#include "c2wasm.h"

int is_type_keyword(int t) {
    return t == TOK_INT || t == TOK_FLOAT || t == TOK_DOUBLE ||
           t == TOK_VOID || t == TOK_CHAR || t == TOK_STATIC ||
           t == TOK_CONST || t == TOK_UNSIGNED || t == TOK_LONG ||
           t == TOK_SHORT || t == TOK_SIGNED || t == TOK_BOOL ||
           t == TOK_INT8 || t == TOK_INT16 || t == TOK_INT32 ||
           t == TOK_INT64 || t == TOK_SIZE_T ||
           t == TOK_UINT8 || t == TOK_UINT16 || t == TOK_UINT32 ||
           t == TOK_UINT64 || t == TOK_STRUCT;
}

/* Forward decl for struct-decl body parsing (used inside parse_type_spec) */
static int parse_struct_body(int sid);

/* Copy the current identifier token as a struct tag / field name. Those
 * are stored in 32-byte fields; a longer name is an error, not a silently
 * shortened (and then possibly colliding) one. */
static void copy_struct_name(char *dst, const char *what) {
    int n = (int)strlen(tok_sval);
    if (n > 31) {
        error_fmt("%s name too long (%d characters, the limit is 31): %s", what, n, tok_sval);
        n = 31;
    }
    memcpy(dst, tok_sval, n);
    dst[n] = 0;
}

/* Parse a "struct Tag" or "struct Tag { body }" type reference.
 * Sets type_last_struct_id. Returns CT_STRUCT. */
static CType parse_struct_spec(void) {
    next_token();  /* consume 'struct' */

    char tag[32] = {0};
    if (tok == TOK_NAME) {
        copy_struct_name(tag, "struct tag");
        next_token();
    }

    int sid;
    if (tok == TOK_LBRACE) {
        /* Declaration: struct [tag] { fields } */
        if (!tag[0]) {
            error_at("anonymous structs are not supported");
            /* create a placeholder to consume the body cleanly */
            snprintf(tag, sizeof(tag), "__anon_%d", n_struct_types);
        }
        sid = struct_register(tag);
        if (sid >= 0 && struct_types[sid].complete) {
            error_fmt("redefinition of struct %s", tag);
        }
        parse_struct_body(sid);
    } else {
        /* Reference: struct tag — must exist or forward-declare */
        if (!tag[0]) {
            error_at("expected struct tag or body after 'struct'");
            type_last_struct_id = -1;
            return CT_STRUCT;
        }
        sid = struct_find(tag);
        if (sid < 0) sid = struct_register(tag);  /* incomplete forward ref */
    }

    type_last_struct_id = sid;
    return CT_STRUCT;
}

/* Parse the body of a struct: { type name; type *name, name[N]; ... } */
static int struct_depth;    /* struct definitions being parsed, one inside another */

void type_init(void) {
    struct_depth = 0;
}

static int parse_struct_body(int sid) {
    /* a struct defined inside a struct recurses through parse_type_spec */
    if (++struct_depth > CW_MAX_STRUCT_NEST)
        cw_fatal("%s:%d: error: struct definitions nested too deeply (limit %d)\n",
                 src_file ? src_file : "<input>", line_num, CW_MAX_STRUCT_NEST);
    if (cw_stack_tight(CW_STACK_RESERVE)) cw_stack_fatal();
    expect(TOK_LBRACE);
    while (tok != TOK_RBRACE && tok != TOK_EOF) {
        /* Each member declaration: type-spec declarator {, declarator} ; */
        int saved_static = cw_type_static;
        CType field_base = parse_type_spec();
        TypeInfo base = type_from_spec(field_base);
        cw_type_static = saved_static;
        if (field_base == CT_STRUCT && type_last_struct_id < 0) {
            synchronize(1, 1, 0);
            continue;
        }

        do {
            /* The '*'s belong to one declarator: in `int *a, b;` only a is
             * a pointer. */
            int nptr = parse_ptr_stars(NULL);

            if (tok != TOK_NAME) { error_at("expected field name"); synchronize(1, 1, 0); goto next_member; }
            char fname[32];
            copy_struct_name(fname, "struct field");
            next_token();

            int is_array = 0;
            int64_t array_size = 0;
            if (tok == TOK_LBRACKET) {
                next_token();
                if (!cw_parse_const_int("array size", &array_size)) array_size = 1;
                if (array_size <= 0 || array_size > CW_MAX_OBJECT) {
                    error_at("array size must be positive and not too large");
                    array_size = 1;
                }
                expect(TOK_RBRACKET);
                is_array = 1;
                if (tok == TOK_LBRACKET)
                    error_at("multi-dimensional array fields are not supported");
            }

            TypeInfo ft = base;
            for (int pi = 0; pi < nptr; pi++) ft = type_pointer(ft);
            if (is_array) ft = type_array(ft, (int)array_size);
            if (ft.depth == 0 && ft.base == CT_VOID)
                error_fmt("field '%s' has type void", fname);
            if (sid >= 0) {
                if (struct_find_field(sid, fname) >= 0)
                    error_fmt("duplicate field '%s'", fname);
                struct_add_field(sid, fname, ft);
            }
        } while (accept(TOK_COMMA));
        expect(TOK_SEMI);
        continue;
    next_member:
        if (tok == TOK_SEMI) next_token();
    }
    expect(TOK_RBRACE);
    if (sid >= 0) {
        StructType *st = &struct_types[sid];
        /* Round total size up to 4 for natural alignment */
        st->size = (st->size + 3) & ~3;
        st->complete = 1;
    }
    struct_depth--;
    return sid;
}

/* Parse declaration specifiers: storage class, qualifiers and the base
 * type. Pointer '*'s are NOT consumed: they belong to each declarator
 * (parse_ptr_stars). Reports through type_had_const, type_had_unsigned,
 * cw_type_static and type_last_struct_id. */
CType parse_type_spec(void) {
    int is_static = 0;
    int is_const = 0;
    int is_unsigned = 0;
    int long_count = 0;
    CType base = CT_INT;
    int has_base = 0;

    type_last_struct_id = -1;

    /* Consume qualifiers and type keywords */
    for (;;) {
        if (tok == TOK_STATIC) { is_static = 1; next_token(); continue; }
        if (tok == TOK_CONST)  { is_const = 1; next_token(); continue; }
        if (tok == TOK_UNSIGNED) { is_unsigned = 1; next_token(); continue; }
        if (tok == TOK_LONG) { long_count++; next_token(); continue; }
        if (tok == TOK_SHORT) {
            warn_fmt("'short' treated as int");
            next_token(); continue;
        }
        if (tok == TOK_SIGNED) { next_token(); continue; }
        if (tok == TOK_BOOL)   { base = CT_INT; has_base = 1; next_token(); break; }
        if (tok == TOK_INT)    { base = CT_INT; has_base = 1; next_token(); break; }
        if (tok == TOK_FLOAT)  { base = CT_FLOAT; has_base = 1; next_token(); break; }
        if (tok == TOK_DOUBLE) { base = CT_DOUBLE; has_base = 1; next_token(); break; }
        if (tok == TOK_VOID)   { base = CT_VOID; has_base = 1; next_token(); break; }
        if (tok == TOK_CHAR)   { base = CT_CHAR; has_base = 1; next_token(); break; }
        if (tok == TOK_STRUCT) { base = parse_struct_spec(); has_base = 1; break; }
        if (tok == TOK_INT8 || tok == TOK_INT16 || tok == TOK_INT32)
                               { base = CT_INT; has_base = 1; next_token(); break; }
        if (tok == TOK_INT64)  { base = CT_LONG_LONG; has_base = 1; next_token(); break; }
        if (tok == TOK_UINT8 || tok == TOK_UINT16 || tok == TOK_UINT32 || tok == TOK_SIZE_T)
                               { is_unsigned = 1; base = CT_INT; has_base = 1; next_token(); break; }
        if (tok == TOK_UINT64) { is_unsigned = 1; base = CT_LONG_LONG; has_base = 1; next_token(); break; }
        break;
    }

    /* Consume trailing qualifiers after base type (e.g. "int const") */
    for (;;) {
        if (tok == TOK_CONST)  { is_const = 1; next_token(); continue; }
        if (tok == TOK_STATIC) { is_static = 1; next_token(); continue; }
        if (tok == TOK_LONG)   { long_count++; next_token(); continue; }
        break;
    }

    /* 'long long' / 'long long int' → CT_LONG_LONG (i64) */
    if (long_count >= 2 && (base == CT_INT || !has_base)) {
        base = CT_LONG_LONG;
    } else if (long_count == 1 && !has_base) {
        warn_fmt("'long' treated as int (32-bit on WASM)");
        base = CT_INT;
    } else if (!has_base && is_unsigned) {
        base = CT_INT;
    }

    /* Apply unsigned: CT_INT→CT_UINT, CT_CHAR→CT_UCHAR, CT_LONG_LONG→CT_ULONG_LONG */
    if (is_unsigned) {
        if (base == CT_CHAR) base = CT_UCHAR;
        else if (base == CT_INT) base = CT_UINT;
        else if (base == CT_LONG_LONG) base = CT_ULONG_LONG;
    }

    /* Store for callers' benefit */
    type_had_const = is_const;
    type_had_unsigned = is_unsigned;
    cw_type_static = is_static;

    return base;
}

/* The TypeInfo of the base type parse_type_spec() just returned. */
TypeInfo type_from_spec(CType base) {
    if (base == CT_STRUCT) {
        if (type_last_struct_id < 0) return type_base(CT_INT);   /* error already reported */
        return type_base_struct(type_last_struct_id);
    }
    return type_base(base);
}

/* Consume the '*'s of a declarator, with the qualifiers that may follow
 * each one (`char * const p`). Returns how many. *last_const (if not NULL)
 * is set to 1 when the outermost pointer itself is const -- only then is
 * the declared variable const -- and is left alone if there is no '*'. */
int parse_ptr_stars(int *last_const) {
    int n = 0;
    while (tok == TOK_CONST) next_token();     /* `int const *p` handled by the spec; tolerate strays */
    while (tok == TOK_STAR) {
        next_token();
        n++;
        int c = 0;
        while (tok == TOK_CONST) { c = 1; next_token(); }
        if (last_const) *last_const = c;
    }
    return n;
}

/* A type name as it appears in a cast or sizeof: specifiers plus '*'s. */
TypeInfo parse_type_name(void) {
    int saved_static = cw_type_static;
    CType base = parse_type_spec();
    TypeInfo t = type_from_spec(base);
    cw_type_static = saved_static;
    int n = parse_ptr_stars(NULL);
    for (int i = 0; i < n; i++) t = type_pointer(t);
    return t;
}

#define _POSIX_C_SOURCE 200809L
#include "lang.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FILE *out;
static int temp_id = 0;

static const char *current_class = NULL;
static bool has_async_import = false;
static bool has_gui_import = false;
static bool uses_exceptions = false;

static void codegen_error(int line, const char *fmt, ...) {
    fprintf(stderr, "langc: error at line %d: ", line);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

#define MAX_FUNCS 128
static Node *fn_table[MAX_FUNCS];
static int fn_count = 0;

static void register_func(Node *fn) {
    for (int i = 0; i < fn_count; i++) {
        if (strcmp(fn_table[i]->name, fn->name) == 0 &&
            ((!fn_table[i]->mod_name && !fn->mod_name) ||
             (fn_table[i]->mod_name && fn->mod_name && strcmp(fn_table[i]->mod_name, fn->mod_name) == 0))) {
            return;
        }
    }
    if (fn_count < MAX_FUNCS) {
        fn_table[fn_count++] = fn;
    }
}

static Node *find_func_in_mod(const char *mod_name, const char *name) {
    if (mod_name) {
        for (int i = 0; i < fn_count; i++) {
            if (fn_table[i]->mod_name &&
                strcmp(fn_table[i]->mod_name, mod_name) == 0 &&
                strcmp(fn_table[i]->name, name) == 0) {
                return fn_table[i];
            }
        }
    }
    for (int i = 0; i < fn_count; i++) {
        if (strcmp(fn_table[i]->name, name) == 0) return fn_table[i];
    }
    return NULL;
}

static Node *find_func(const char *name) {
    return find_func_in_mod(NULL, name);
}

static void emit_c_func_symbol(Node *fn) {
    if (fn && fn->mod_name) {
        fprintf(out, "_lc_%s_%s", fn->mod_name, fn->name);
    } else if (fn) {
        fputs(fn->name, out);
    }
}

#define MAX_VARS 256
typedef struct {
    const char *var_name;
    const char *class_name;
    bool is_ptr_struct;
    TypeKind type_kind;
} VarMetaEntry;

static VarMetaEntry var_table[MAX_VARS];
static int var_count = 0;

static void register_var_full(const char *var_name, const char *class_name, bool is_ptr_struct, TypeKind tk) {
    if (!var_name) return;
    for (int i = 0; i < var_count; i++) {
        if (strcmp(var_table[i].var_name, var_name) == 0) {
            if (class_name) var_table[i].class_name = class_name;
            var_table[i].is_ptr_struct = is_ptr_struct;
            var_table[i].type_kind = tk;
            return;
        }
    }
    if (var_count < MAX_VARS) {
        var_table[var_count++] = (VarMetaEntry){var_name, class_name, is_ptr_struct, tk};
    }
}

static bool is_declared_var(const char *var_name) {
    if (!var_name) return false;
    for (int i = 0; i < var_count; i++) {
        if (strcmp(var_table[i].var_name, var_name) == 0) return true;
    }
    return false;
}

static TypeKind lookup_var_type_kind(const char *var_name) {
    if (!var_name) return TY_OBJ;
    for (int i = 0; i < var_count; i++) {
        if (strcmp(var_table[i].var_name, var_name) == 0) {
            return var_table[i].type_kind;
        }
    }
    return TY_OBJ;
}

static const char *lookup_var_class(const char *var_name) {
    if (!var_name) return NULL;
    for (int i = 0; i < var_count; i++) {
        if (strcmp(var_table[i].var_name, var_name) == 0) {
            return var_table[i].class_name;
        }
    }
    return NULL;
}

static bool is_ptr_struct_var(const char *var_name) {
    if (!var_name) return false;
    for (int i = 0; i < var_count; i++) {
        if (strcmp(var_table[i].var_name, var_name) == 0) {
            return var_table[i].is_ptr_struct;
        }
    }
    return false;
}

static Node *unwrap_waiting(Node *n) {
    while (n && n->kind == ND_WAITING) {
        n = n->lhs;
    }
    return n;
}

static bool is_sleep_member(Node *n) {
    n = unwrap_waiting(n);
    return n && n->kind == ND_MEMBER && n->member && strcmp(n->member, "sleep") == 0;
}

#define MAX_GATHERS 64
typedef struct {
    Node *gather_node;
    int gather_id;
} GatherEntry;

static GatherEntry gather_table[MAX_GATHERS];
static int gather_count = 0;

static int register_gather(Node *g) {
    for (int i = 0; i < gather_count; i++) {
        if (gather_table[i].gather_node == g) return gather_table[i].gather_id;
    }
    int id = gather_count;
    if (gather_count < MAX_GATHERS) {
        gather_table[gather_count++] = (GatherEntry){g, id};
    }
    return id;
}

static const char *imported_modules[64];
static int imported_module_count = 0;

static void collect_imports(Node *n) {
    imported_module_count = 0;
    for (Node *cur = n; cur; cur = cur->next) {
        if (cur->kind == ND_IMPORTS && cur->name) {
            if (strcmp(cur->name, "async") == 0) {
                has_async_import = true;
            } else {
                if (strcmp(cur->name, "gui") == 0) {
                    has_gui_import = true;
                }
                if (imported_module_count < 64) {
                    imported_modules[imported_module_count++] = cur->name;
                }
            }
        }
    }
}

static bool is_imported_module_ident(const char *name) {
    if (!name) return false;
    for (int i = 0; i < imported_module_count; i++) {
        if (strcmp(imported_modules[i], name) == 0) return true;
    }
    return false;
}

static void emit_c_escaped(const char *s) {
    fputc('"', out);
    for (const char *p = s; *p; p++) {
        switch (*p) {
            case '\n': fputs("\\n", out); break;
            case '\t': fputs("\\t", out); break;
            case '\\': fputs("\\\\", out); break;
            case '"':  fputs("\\\"", out); break;
            default:   fputc(*p, out); break;
        }
    }
    fputc('"', out);
}

static const char *c_type_str(Type *ty) {
    if (!ty) return "void";
    switch (ty->kind) {
        case TY_INT:   return "int64_t";
        case TY_FLOAT: return "double";
        case TY_STR:   return "const char *";
        case TY_BOOL:  return "bool";
        case TY_LIST:  return "RtList *";
        case TY_DIC:   return "RtDic *";
        case TY_CLASS: return ty->name;
        case TY_OBJ:   return "int64_t";
        case TY_UNION: return c_type_str(ty->elem_type);
        case TY_NONE:  return "void";
    }
    return "void";
}

static void emit_runtime_preamble(void) {
    fputs(
        "/* Generated by langc C17 backend */\n"
        "#define _POSIX_C_SOURCE 200809L\n",
        out
    );
    if (has_gui_import) {
        fputs("#include <gtk/gtk.h>\n", out);
    }
    if (has_async_import) {
        fputs("#include <pthread.h>\n", out);
    }
    if (uses_exceptions) {
        fputs("#include <setjmp.h>\n", out);
    }
    fputs(
        "#include <math.h>\n"
        "#include <stdbool.h>\n"
        "#include <stdint.h>\n"
        "#include <stdio.h>\n"
        "#include <stdlib.h>\n"
        "#include <string.h>\n",
        out
    );
    if (has_async_import) {
        fputs("#include <time.h>\n", out);
    }
    fputs("\n", out);

    if (uses_exceptions) {
        fputs(
            "#define RT_MAX_TRY_DEPTH 64\n"
            "static jmp_buf _rt_exc_stack[RT_MAX_TRY_DEPTH];\n"
            "static int _rt_exc_top = -1;\n"
            "static const char *_rt_exc_name = NULL;\n"
            "static const char *_rt_exc_msg = \"\";\n\n"
            "static inline void _rt_throw_msg(const char *name, const char *msg) {\n"
            "    _rt_exc_name = name;\n"
            "    _rt_exc_msg = msg ? msg : \"\";\n"
            "    if (_rt_exc_top >= 0) {\n"
            "        longjmp(_rt_exc_stack[_rt_exc_top], 1);\n"
            "    }\n"
            "    if (_rt_exc_msg[0]) {\n"
            "        fprintf(stderr, \"Unhandled exception: %s: %s\\n\", name ? name : \"Exception\", _rt_exc_msg);\n"
            "    } else {\n"
            "        fprintf(stderr, \"Unhandled exception: %s\\n\", name ? name : \"Exception\");\n"
            "    }\n"
            "    exit(1);\n"
            "}\n"
            "static inline void _rt_throw(const char *name) {\n"
            "    _rt_throw_msg(name, \"\");\n"
            "}\n\n"
            "static inline int64_t _rt_div_i64(int64_t a, int64_t b) {\n"
            "    if (b == 0) _rt_throw_msg(\"ZeroDivisionError\", \"division by zero\");\n"
            "    return a / b;\n"
            "}\n"
            "static inline double _rt_div_f64(double a, double b) {\n"
            "    if (b == 0.0) _rt_throw_msg(\"ZeroDivisionError\", \"division by zero\");\n"
            "    return a / b;\n"
            "}\n"
            "#define rt_div(a, b) _Generic((a) + (b), double: _rt_div_f64, default: _rt_div_i64)((a), (b))\n\n"
            "static inline int64_t rt_mod(int64_t a, int64_t b) {\n"
            "    if (b == 0) _rt_throw_msg(\"ZeroDivisionError\", \"modulo by zero\");\n"
            "    return a % b;\n"
            "}\n\n",
            out
        );
    }

    fputs(
        "typedef struct { int64_t *data; size_t len, cap; } RtList;\n"
        "static inline RtList *rt_list_new(void) { return calloc(1, sizeof(RtList)); }\n"
        "static inline void rt_list_append(RtList *l, int64_t v) {\n"
        "    if (l->len == l->cap) {\n"
        "        l->cap = l->cap ? l->cap * 2 : 8;\n"
        "        l->data = realloc(l->data, l->cap * sizeof(int64_t));\n"
        "    }\n"
        "    l->data[l->len++] = v;\n"
        "}\n"
        "static inline int64_t rt_list_get(RtList *l, int64_t idx) {\n"
        "    if (!l || idx < 0 || (size_t)idx >= l->len) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"IndexError\", \"list index out of range\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"IndexError: list index out of range\\n\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    return l->data[idx];\n"
        "}\n"
        "static inline int64_t rt_list_get_or(RtList *l, int64_t idx, int64_t def) {\n"
        "    if (!l || idx < 0 || (size_t)idx >= l->len) return def;\n"
        "    return l->data[idx];\n"
        "}\n"
        "static inline void rt_list_set(RtList *l, int64_t idx, int64_t val) {\n"
        "    if (!l || idx < 0 || (size_t)idx >= l->len) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"IndexError\", \"list assignment index out of range\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"IndexError: list assignment index out of range\\n\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    l->data[idx] = val;\n"
        "}\n\n"
        "typedef struct { const char *k; int64_t v; } RtEntry;\n"
        "typedef struct { RtEntry *entries; size_t len, cap; } RtDic;\n"
        "static inline RtDic *rt_dic_new(void) { return calloc(1, sizeof(RtDic)); }\n"
        "static inline void rt_dic_set(RtDic *d, const char *k, int64_t v) {\n"
        "    if (d->len == d->cap) {\n"
        "        d->cap = d->cap ? d->cap * 2 : 8;\n"
        "        d->entries = realloc(d->entries, d->cap * sizeof(RtEntry));\n"
        "    }\n"
        "    d->entries[d->len++] = (RtEntry){k, v};\n"
        "}\n"
        "static inline bool rt_dic_has(RtDic *d, const char *k) {\n"
        "    for (size_t i = 0; i < d->len; i++)\n"
        "        if (strcmp(d->entries[i].k, k) == 0) return true;\n"
        "    return false;\n"
        "}\n"
        "static inline int64_t rt_dic_get(RtDic *d, const char *k, int64_t def) {\n"
        "    for (size_t i = 0; i < d->len; i++)\n"
        "        if (strcmp(d->entries[i].k, k) == 0) return d->entries[i].v;\n"
        "    return def;\n"
        "}\n\n",
        out
    );

    /* String primitives */
    fputs(
        "static inline char *rt_str_upper(const char *s) {\n"
        "    if (!s) s = \"\";\n"
        "    size_t n = strlen(s);\n"
        "    char *r = malloc(n + 1);\n"
        "    for (size_t i = 0; i < n; i++) {\n"
        "        unsigned char c = (unsigned char)s[i];\n"
        "        r[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;\n"
        "    }\n"
        "    r[n] = '\\0';\n"
        "    return r;\n"
        "}\n"
        "static inline char *rt_str_lower(const char *s) {\n"
        "    if (!s) s = \"\";\n"
        "    size_t n = strlen(s);\n"
        "    char *r = malloc(n + 1);\n"
        "    for (size_t i = 0; i < n; i++) {\n"
        "        unsigned char c = (unsigned char)s[i];\n"
        "        r[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;\n"
        "    }\n"
        "    r[n] = '\\0';\n"
        "    return r;\n"
        "}\n"
        "static inline char *rt_str_trim(const char *s) {\n"
        "    if (!s) return strdup(\"\");\n"
        "    while (*s == ' ' || *s == '\\t' || *s == '\\n' || *s == '\\r') s++;\n"
        "    size_t n = strlen(s);\n"
        "    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\\t' || s[n - 1] == '\\n' || s[n - 1] == '\\r')) n--;\n"
        "    char *r = malloc(n + 1);\n"
        "    memcpy(r, s, n);\n"
        "    r[n] = '\\0';\n"
        "    return r;\n"
        "}\n"
        "static inline bool rt_str_contains(const char *s, const char *sub) {\n"
        "    if (!s || !sub) return false;\n"
        "    return strstr(s, sub) != NULL;\n"
        "}\n"
        "static inline bool rt_str_starts_with(const char *s, const char *prefix) {\n"
        "    if (!s || !prefix) return false;\n"
        "    size_t pn = strlen(prefix);\n"
        "    return strncmp(s, prefix, pn) == 0;\n"
        "}\n"
        "static inline bool rt_str_ends_with(const char *s, const char *suffix) {\n"
        "    if (!s || !suffix) return false;\n"
        "    size_t sn = strlen(s), xn = strlen(suffix);\n"
        "    if (xn > sn) return false;\n"
        "    return strcmp(s + (sn - xn), suffix) == 0;\n"
        "}\n"
        "static inline char *rt_str_replace(const char *s, const char *old_s, const char *new_s) {\n"
        "    if (!s) return strdup(\"\");\n"
        "    if (!old_s || !old_s[0]) return strdup(s);\n"
        "    if (!new_s) new_s = \"\";\n"
        "    size_t old_len = strlen(old_s), new_len = strlen(new_s);\n"
        "    size_t count = 0;\n"
        "    const char *p = s;\n"
        "    while ((p = strstr(p, old_s)) != NULL) { count++; p += old_len; }\n"
        "    size_t out_len = strlen(s) + count * (new_len - old_len);\n"
        "    char *out_buf = malloc(out_len + 1);\n"
        "    char *dst = out_buf;\n"
        "    p = s;\n"
        "    const char *hit;\n"
        "    while ((hit = strstr(p, old_s)) != NULL) {\n"
        "        size_t chunk = (size_t)(hit - p);\n"
        "        memcpy(dst, p, chunk);\n"
        "        dst += chunk;\n"
        "        memcpy(dst, new_s, new_len);\n"
        "        dst += new_len;\n"
        "        p = hit + old_len;\n"
        "    }\n"
        "    strcpy(dst, p);\n"
        "    return out_buf;\n"
        "}\n"
        "static inline RtList *rt_str_split(const char *s, const char *delim) {\n"
        "    RtList *l = rt_list_new();\n"
        "    if (!s) return l;\n"
        "    if (!delim || !delim[0]) { rt_list_append(l, (int64_t)strdup(s)); return l; }\n"
        "    size_t dlen = strlen(delim);\n"
        "    const char *p = s;\n"
        "    const char *hit;\n"
        "    while ((hit = strstr(p, delim)) != NULL) {\n"
        "        size_t len = (size_t)(hit - p);\n"
        "        char *part = malloc(len + 1);\n"
        "        memcpy(part, p, len);\n"
        "        part[len] = '\\0';\n"
        "        rt_list_append(l, (int64_t)part);\n"
        "        p = hit + dlen;\n"
        "    }\n"
        "    rt_list_append(l, (int64_t)strdup(p));\n"
        "    return l;\n"
        "}\n"
        "static inline char *rt_str_join(RtList *l, const char *sep) {\n"
        "    if (!l || l->len == 0) return strdup(\"\");\n"
        "    if (!sep) sep = \"\";\n"
        "    size_t sep_len = strlen(sep);\n"
        "    size_t total = 1;\n"
        "    for (size_t i = 0; i < l->len; i++) {\n"
        "        const char *item = (const char *)l->data[i];\n"
        "        total += (item ? strlen(item) : 0) + (i + 1 < l->len ? sep_len : 0);\n"
        "    }\n"
        "    char *buf = malloc(total);\n"
        "    buf[0] = '\\0';\n"
        "    for (size_t i = 0; i < l->len; i++) {\n"
        "        if (i > 0) strcat(buf, sep);\n"
        "        const char *item = (const char *)l->data[i];\n"
        "        if (item) strcat(buf, item);\n"
        "    }\n"
        "    return buf;\n"
        "}\n\n",
        out
    );

    /* File I/O primitives */
    fputs(
        "static inline bool rt_file_exists(const char *path) {\n"
        "    if (!path) return false;\n"
        "    FILE *fp = fopen(path, \"rb\");\n"
        "    if (!fp) return false;\n"
        "    fclose(fp);\n"
        "    return true;\n"
        "}\n"
        "static inline char *rt_file_read(const char *path) {\n"
        "    FILE *fp = path ? fopen(path, \"rb\") : NULL;\n"
        "    if (!fp) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"IOError\", path ? path : \"cannot open file\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"IOError: cannot read file '%s'\\n\", path ? path : \"\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    fseek(fp, 0, SEEK_END);\n"
        "    long sz = ftell(fp);\n"
        "    rewind(fp);\n"
        "    char *buf = malloc((size_t)sz + 1);\n"
        "    size_t rd = fread(buf, 1, (size_t)sz, fp);\n"
        "    buf[rd] = '\\0';\n"
        "    fclose(fp);\n"
        "    return buf;\n"
        "}\n"
        "static inline bool rt_file_write(const char *path, const char *content) {\n"
        "    FILE *fp = path ? fopen(path, \"wb\") : NULL;\n"
        "    if (!fp) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"IOError\", path ? path : \"cannot write file\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"IOError: cannot write file '%s'\\n\", path ? path : \"\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    if (content) fwrite(content, 1, strlen(content), fp);\n"
        "    fclose(fp);\n"
        "    return true;\n"
        "}\n"
        "static inline bool rt_file_append(const char *path, const char *content) {\n"
        "    FILE *fp = path ? fopen(path, \"ab\") : NULL;\n"
        "    if (!fp) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"IOError\", path ? path : \"cannot append file\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"IOError: cannot append file '%s'\\n\", path ? path : \"\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    if (content) fwrite(content, 1, strlen(content), fp);\n"
        "    fclose(fp);\n"
        "    return true;\n"
        "}\n"
        "static inline RtList *rt_file_lines(const char *path) {\n"
        "    char *text = rt_file_read(path);\n"
        "    char *clean = rt_str_replace(text, \"\\r\\n\", \"\\n\");\n"
        "    free(text);\n"
        "    RtList *lines = rt_str_split(clean, \"\\n\");\n"
        "    free(clean);\n"
        "    if (lines->len > 0) {\n"
        "        const char *last = (const char *)lines->data[lines->len - 1];\n"
        "        if (last && last[0] == '\\0') lines->len--;\n"
        "    }\n"
        "    return lines;\n"
        "}\n\n",
        out
    );

    /* Math primitives */
    fputs(
        "static inline double rt_math_pi(void) { return 3.14159265358979323846; }\n"
        "static inline double rt_math_e(void)  { return 2.71828182845904523536; }\n"
        "static inline int64_t rt_math_abs_int(int64_t x) { return x < 0 ? -x : x; }\n"
        "static inline double rt_math_abs_float(double x) { return fabs(x); }\n"
        "static inline int64_t rt_math_min_int(int64_t a, int64_t b) { return a < b ? a : b; }\n"
        "static inline int64_t rt_math_max_int(int64_t a, int64_t b) { return a > b ? a : b; }\n"
        "static inline int64_t rt_math_clamp_int(int64_t v, int64_t lo, int64_t hi) {\n"
        "    return v < lo ? lo : (v > hi ? hi : v);\n"
        "}\n"
        "static inline double rt_math_min_float(double a, double b) { return a < b ? a : b; }\n"
        "static inline double rt_math_max_float(double a, double b) { return a > b ? a : b; }\n"
        "static inline double rt_math_clamp_float(double v, double lo, double hi) {\n"
        "    return v < lo ? lo : (v > hi ? hi : v);\n"
        "}\n"
        "static inline double rt_math_sqrt(double x) {\n"
        "    if (x < 0.0) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"ValueError\", \"sqrt domain error: negative input\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"ValueError: sqrt domain error: negative input\\n\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    return sqrt(x);\n"
        "}\n"
        "static inline double rt_math_pow(double b, double e) { return pow(b, e); }\n"
        "static inline double rt_math_floor(double x) { return floor(x); }\n"
        "static inline double rt_math_ceil(double x)  { return ceil(x); }\n"
        "static inline double rt_math_round(double x) { return round(x); }\n"
        "static inline double rt_math_sin(double x)   { return sin(x); }\n"
        "static inline double rt_math_cos(double x)   { return cos(x); }\n"
        "static inline double rt_math_tan(double x)   { return tan(x); }\n"
        "static inline double rt_math_log(double x) {\n"
        "    if (x <= 0.0) {\n",
        out
    );
    if (uses_exceptions) {
        fputs("        _rt_throw_msg(\"ValueError\", \"log domain error: input must be > 0\");\n", out);
    } else {
        fputs("        fprintf(stderr, \"ValueError: log domain error: input must be > 0\\n\"); exit(1);\n", out);
    }
    fputs(
        "    }\n"
        "    return log(x);\n"
        "}\n"
        "static inline double rt_math_exp(double x) { return exp(x); }\n\n",
        out
    );

    /* GTK3 GUI primitives (emitted only when `imports, gui;` is present) */
    if (has_gui_import) {
        fputs(
            "#define RT_MAX_WIDGETS 256\n"
            "static GtkWidget *_rt_widgets[RT_MAX_WIDGETS];\n"
            "static int _rt_widget_count = 0;\n"
            "static bool _rt_gtk_ready = false;\n\n"
            "static inline void _rt_gui_ensure_init(void) {\n"
            "    if (!_rt_gtk_ready) {\n"
            "        int argc = 0;\n"
            "        char **argv = NULL;\n"
            "        gtk_init(&argc, &argv);\n"
            "        _rt_gtk_ready = true;\n"
            "    }\n"
            "}\n"
            "static inline int64_t _rt_gui_reg(GtkWidget *w) {\n"
            "    if (_rt_widget_count >= RT_MAX_WIDGETS) {\n"
            "        fprintf(stderr, \"GUIError: maximum widget count exceeded\\n\");\n"
            "        exit(1);\n"
            "    }\n"
            "    int64_t id = _rt_widget_count++;\n"
            "    _rt_widgets[id] = w;\n"
            "    return id;\n"
            "}\n"
            "static inline GtkWidget *_rt_gui_get(int64_t id) {\n"
            "    if (id < 0 || id >= _rt_widget_count || !_rt_widgets[id]) {\n"
            "        fprintf(stderr, \"GUIError: invalid widget handle %lld\\n\", (long long)id);\n"
            "        exit(1);\n"
            "    }\n"
            "    return _rt_widgets[id];\n"
            "}\n"
            "static inline int64_t rt_gui_window(const char *title, int64_t w, int64_t h) {\n"
            "    _rt_gui_ensure_init();\n"
            "    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);\n"
            "    gtk_window_set_title(GTK_WINDOW(win), title ? title : \"\");\n"
            "    gtk_window_set_default_size(GTK_WINDOW(win), (gint)w, (gint)h);\n"
            "    gtk_container_set_border_width(GTK_CONTAINER(win), 10);\n"
            "    g_signal_connect(win, \"destroy\", G_CALLBACK(gtk_main_quit), NULL);\n"
            "    return _rt_gui_reg(win);\n"
            "}\n"
            "static inline int64_t rt_gui_vbox(int64_t spacing) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_box_new(GTK_ORIENTATION_VERTICAL, (gint)spacing));\n"
            "}\n"
            "static inline int64_t rt_gui_hbox(int64_t spacing) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, (gint)spacing));\n"
            "}\n"
            "static inline int64_t rt_gui_label(const char *text) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_label_new(text ? text : \"\"));\n"
            "}\n"
            "static inline int64_t rt_gui_button(const char *text) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_button_new_with_label(text ? text : \"\"));\n"
            "}\n"
            "static inline int64_t rt_gui_entry(void) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_entry_new());\n"
            "}\n"
            "static inline int64_t rt_gui_checkbox(const char *text) {\n"
            "    _rt_gui_ensure_init();\n"
            "    return _rt_gui_reg(gtk_check_button_new_with_label(text ? text : \"\"));\n"
            "}\n"
            "static inline bool rt_gui_get_checked(int64_t widget_id) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    if (GTK_IS_TOGGLE_BUTTON(w)) {\n"
            "        return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? true : false;\n"
            "    }\n"
            "    return false;\n"
            "}\n"
            "static inline void rt_gui_set_checked(int64_t widget_id, bool checked) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    if (GTK_IS_TOGGLE_BUTTON(w)) {\n"
            "        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), checked ? TRUE : FALSE);\n"
            "    }\n"
            "}\n",
            out
        );

        fputs(
            "static inline int64_t rt_gui_text_view(int64_t width, int64_t height) {\n"
            "    _rt_gui_ensure_init();\n"
            "    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);\n"
            "    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);\n"
            "    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);\n"
            "    if (width > 0 || height > 0) {\n"
            "        gtk_widget_set_size_request(sw, (gint)width, (gint)height);\n"
            "    }\n"
            "    GtkWidget *tv = gtk_text_view_new();\n"
            "    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);\n"
            "    gtk_container_add(GTK_CONTAINER(sw), tv);\n"
            "    return _rt_gui_reg(sw);\n"
            "}\n"
            "static inline GtkWidget *_rt_gui_unwrap_text_view(GtkWidget *w) {\n"
            "    if (GTK_IS_TEXT_VIEW(w)) return w;\n"
            "    if (GTK_IS_BIN(w)) {\n"
            "        GtkWidget *child = gtk_bin_get_child(GTK_BIN(w));\n"
            "        if (child && GTK_IS_TEXT_VIEW(child)) return child;\n"
            "    }\n"
            "    return NULL;\n"
            "}\n"
            "static inline void rt_gui_message(int64_t parent_id, const char *title, const char *text) {\n"
            "    _rt_gui_ensure_init();\n"
            "    GtkWindow *parent = (parent_id >= 0 && parent_id < _rt_widget_count && GTK_IS_WINDOW(_rt_widgets[parent_id]))\n"
            "                            ? GTK_WINDOW(_rt_widgets[parent_id])\n"
            "                            : NULL;\n"
            "    GtkWidget *dlg = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,\n"
            "                                            GTK_MESSAGE_INFO, GTK_BUTTONS_OK, \"%s\", text ? text : \"\");\n"
            "    if (title && title[0]) gtk_window_set_title(GTK_WINDOW(dlg), title);\n"
            "    gtk_dialog_run(GTK_DIALOG(dlg));\n"
            "    gtk_widget_destroy(dlg);\n"
            "}\n"
            "static inline bool rt_gui_confirm(int64_t parent_id, const char *title, const char *text) {\n"
            "    _rt_gui_ensure_init();\n"
            "    GtkWindow *parent = (parent_id >= 0 && parent_id < _rt_widget_count && GTK_IS_WINDOW(_rt_widgets[parent_id]))\n"
            "                            ? GTK_WINDOW(_rt_widgets[parent_id])\n"
            "                            : NULL;\n"
            "    GtkWidget *dlg = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,\n"
            "                                            GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO, \"%s\", text ? text : \"\");\n"
            "    if (title && title[0]) gtk_window_set_title(GTK_WINDOW(dlg), title);\n"
            "    gint resp = gtk_dialog_run(GTK_DIALOG(dlg));\n"
            "    gtk_widget_destroy(dlg);\n"
            "    return resp == GTK_RESPONSE_YES;\n"
            "}\n",
            out
        );

        fputs(
            "static inline void rt_gui_add(int64_t container_id, int64_t child_id) {\n"
            "    GtkWidget *c = _rt_gui_get(container_id);\n"
            "    GtkWidget *ch = _rt_gui_get(child_id);\n"
            "    if (GTK_IS_BOX(c)) {\n"
            "        bool expand = GTK_IS_SCROLLED_WINDOW(ch) || GTK_IS_TEXT_VIEW(ch);\n"
            "        gtk_box_pack_start(GTK_BOX(c), ch, expand ? TRUE : FALSE, expand ? TRUE : FALSE, 0);\n"
            "    } else {\n"
            "        gtk_container_add(GTK_CONTAINER(c), ch);\n"
            "    }\n"
            "}\n"
            "static inline char *rt_gui_get_text(int64_t widget_id) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    GtkWidget *tv = _rt_gui_unwrap_text_view(w);\n"
            "    if (tv) {\n"
            "        GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));\n"
            "        GtkTextIter start, end;\n"
            "        gtk_text_buffer_get_bounds(buf, &start, &end);\n"
            "        gchar *txt = gtk_text_buffer_get_text(buf, &start, &end, FALSE);\n"
            "        char *res = strdup(txt ? txt : \"\");\n"
            "        g_free(txt);\n"
            "        return res;\n"
            "    }\n"
            "    if (GTK_IS_ENTRY(w)) return strdup(gtk_entry_get_text(GTK_ENTRY(w)));\n"
            "    if (GTK_IS_LABEL(w)) return strdup(gtk_label_get_text(GTK_LABEL(w)));\n"
            "    if (GTK_IS_BUTTON(w)) {\n"
            "        const char *lbl = gtk_button_get_label(GTK_BUTTON(w));\n"
            "        return strdup(lbl ? lbl : \"\");\n"
            "    }\n"
            "    return strdup(\"\");\n"
            "}\n"
            "static inline void rt_gui_set_text(int64_t widget_id, const char *text) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    const char *t = text ? text : \"\";\n"
            "    GtkWidget *tv = _rt_gui_unwrap_text_view(w);\n"
            "    if (tv) {\n"
            "        GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));\n"
            "        gtk_text_buffer_set_text(buf, t, -1);\n"
            "    } else if (GTK_IS_ENTRY(w)) {\n"
            "        gtk_entry_set_text(GTK_ENTRY(w), t);\n"
            "    } else if (GTK_IS_LABEL(w)) {\n"
            "        gtk_label_set_text(GTK_LABEL(w), t);\n"
            "    } else if (GTK_IS_BUTTON(w)) {\n"
            "        gtk_button_set_label(GTK_BUTTON(w), t);\n"
            "    }\n"
            "}\n"
            "typedef void (*RtGuiCallback)(void);\n"
            "static void _rt_gui_signal_trampoline(GtkWidget *w, gpointer data) {\n"
            "    (void)w;\n"
            "    RtGuiCallback cb = (RtGuiCallback)(uintptr_t)data;\n"
            "    if (cb) cb();\n"
            "}\n"
            "static inline void rt_gui_on_click(int64_t widget_id, int64_t cb_addr) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    g_signal_connect(w, \"clicked\", G_CALLBACK(_rt_gui_signal_trampoline), (gpointer)(uintptr_t)cb_addr);\n"
            "}\n"
            "static inline void rt_gui_on_toggle(int64_t widget_id, int64_t cb_addr) {\n"
            "    GtkWidget *w = _rt_gui_get(widget_id);\n"
            "    g_signal_connect(w, \"toggled\", G_CALLBACK(_rt_gui_signal_trampoline), (gpointer)(uintptr_t)cb_addr);\n"
            "}\n"
            "static inline void rt_gui_run(int64_t win_id) {\n"
            "    GtkWidget *win = _rt_gui_get(win_id);\n"
            "    gtk_widget_show_all(win);\n"
            "    gtk_main();\n"
            "}\n\n",
            out
        );
    }

    if (has_async_import) {
        fputs(
            "static inline void rt_sleep(double sec) {\n"
            "    struct timespec ts = { (time_t)sec, (long)((sec - (time_t)sec) * 1e9) };\n"
            "    nanosleep(&ts, NULL);\n"
            "}\n",
            out
        );
    }
    fputs(
        "static inline char *rt_input_str(const char *prompt) {\n"
        "    if (prompt && prompt[0]) { fputs(prompt, stdout); fflush(stdout); }\n"
        "    char *buf = malloc(4096);\n"
        "    if (!buf) { perror(\"malloc\"); exit(1); }\n"
        "    if (!fgets(buf, 4096, stdin)) { buf[0] = '\\0'; return buf; }\n"
        "    size_t n = strlen(buf);\n"
        "    while (n > 0 && (buf[n - 1] == '\\n' || buf[n - 1] == '\\r')) buf[--n] = '\\0';\n"
        "    return buf;\n"
        "}\n"
        "static inline int64_t rt_input_i64(const char *prompt) {\n"
        "    char *s = rt_input_str(prompt);\n"
        "    int64_t v = strtoll(s, NULL, 10);\n"
        "    free(s);\n"
        "    return v;\n"
        "}\n"
        "static inline double rt_input_f64(const char *prompt) {\n"
        "    char *s = rt_input_str(prompt);\n"
        "    double v = strtod(s, NULL);\n"
        "    free(s);\n"
        "    return v;\n"
        "}\n"
        "static inline bool rt_input_bool(const char *prompt) {\n"
        "    char *s = rt_input_str(prompt);\n"
        "    bool v = (strcmp(s, \"True\") == 0 || strcmp(s, \"true\") == 0 || strcmp(s, \"1\") == 0 || strcmp(s, \"yes\") == 0);\n"
        "    free(s);\n"
        "    return v;\n"
        "}\n"
        "static inline void rt_append_str(char *b, const char *s) { strcat(b, s ? s : \"\"); }\n"
        "static inline void rt_append_f64(char *b, double v) { snprintf(b + strlen(b), 64, \"%g\", v); }\n"
        "static inline void rt_append_i64(char *b, int64_t v) { snprintf(b + strlen(b), 64, \"%lld\", (long long)v); }\n"
        "#define rt_append(b, x) _Generic((x), const char *: rt_append_str, char *: rt_append_str, double: rt_append_f64, default: rt_append_i64)((b), (x))\n"
        "static inline void rt_print_str(const char *s) { printf(\"%s\\n\", s ? s : \"\"); }\n"
        "static inline void rt_print_f64(double v) { printf(\"%g\\n\", v); }\n"
        "static inline void rt_print_i64(int64_t v) { printf(\"%lld\\n\", (long long)v); }\n"
        "#define rt_print(x) _Generic((x), const char *: rt_print_str, char *: rt_print_str, double: rt_print_f64, default: rt_print_i64)(x)\n\n",
        out
    );
}

static void gen_expr(Node *n);
static void gen_stmt(Node *n, int indent, bool is_global);

static void print_indent(int indent) {
    for (int i = 0; i < indent * 4; i++) fputc(' ', out);
}

static void prescan_ast(Node *n) {
    if (!n) return;

    if (n->kind == ND_FUNC_DECL) {
        if (n->is_async && !has_async_import) {
            codegen_error(n->line, "'async function %s' requires 'imports, async;' at the top of the file", n->name);
        }
        register_func(n);
    } else if (n->kind == ND_WAITING) {
        if (!has_async_import) {
            codegen_error(n->line, "'waiting' expression requires 'imports, async;' at the top of the file");
        }
    } else if (n->kind == ND_GATHER) {
        if (!has_async_import) {
            codegen_error(n->line, "'async.gather' requires 'imports, async;' at the top of the file");
        }
        register_gather(n);
    } else if (is_sleep_member(n)) {
        if (!has_async_import) {
            codegen_error(n->line, "'async.sleep' requires 'imports, async;' at the top of the file");
        }
    } else if (n->kind == ND_TRY || n->kind == ND_RAISE ||
               (n->kind == ND_BINARY && (n->int_val == TOK_BSLASH || n->int_val == TOK_MOD))) {
        uses_exceptions = true;
    }

    prescan_ast(n->lhs);
    prescan_ast(n->rhs);
    prescan_ast(n->cond);
    prescan_ast(n->step);
    prescan_ast(n->body);
    prescan_ast(n->els);
    prescan_ast(n->params);
    prescan_ast(n->args);
    prescan_ast(n->cases);
    prescan_ast(n->parts);
    prescan_ast(n->next);
}

static void emit_gather_workers(void) {
    if (!has_async_import) return;

    for (int g_idx = 0; g_idx < gather_count; g_idx++) {
        Node *g = gather_table[g_idx].gather_node;
        int gid = gather_table[g_idx].gather_id;
        int task_idx = 0;

        for (Node *call = g->args; call; call = call->next, task_idx++) {
            const char *fn_name = (call->kind == ND_CALL && call->lhs->kind == ND_IDENT)
                                      ? call->lhs->name
                                      : "unknown_fn";
            Node *decl = find_func(fn_name);
            Type *ret_ty = decl ? decl->ty : NULL;

            fprintf(out, "typedef struct {\n");
            int arg_idx = 0;
            Node *param = decl ? decl->params : NULL;
            for (Node *a = (call->kind == ND_CALL ? call->args : NULL); a; a = a->next, arg_idx++) {
                const char *aty = param ? c_type_str(param->ty) : "int64_t";
                fprintf(out, "    %s arg%d;\n", aty, arg_idx);
                if (param) param = param->next;
            }
            fprintf(out, "    int64_t result;\n");
            fprintf(out, "} _GatherCtx_%d_%d;\n\n", gid, task_idx);

            fprintf(out, "static void *_gather_worker_%d_%d(void *raw_ctx) {\n", gid, task_idx);
            fprintf(out, "    _GatherCtx_%d_%d *ctx = (_GatherCtx_%d_%d *)raw_ctx;\n",
                    gid, task_idx, gid, task_idx);

            if (ret_ty && ret_ty->kind != TY_NONE) {
                fprintf(out, "    ctx->result = (int64_t)");
                if (decl) emit_c_func_symbol(decl);
                else fputs(fn_name, out);
                fputc('(', out);
            } else {
                fputs("    ", out);
                if (decl) emit_c_func_symbol(decl);
                else fputs(fn_name, out);
                fputc('(', out);
            }

            arg_idx = 0;
            for (Node *a = (call->kind == ND_CALL ? call->args : NULL); a; a = a->next, arg_idx++) {
                if (arg_idx > 0) fputs(", ", out);
                fprintf(out, "ctx->arg%d", arg_idx);
            }
            fputs(");\n", out);
            fputs("    return NULL;\n}\n\n", out);
        }
    }
}

static void gen_gather_expr(Node *g) {
    int gid = register_gather(g);
    int n_tasks = 0;
    for (Node *c = g->args; c; c = c->next) n_tasks++;

    fprintf(out, "({ RtList *_gl%d = rt_list_new(); pthread_t _gt%d[%d]; ",
            gid, gid, n_tasks > 0 ? n_tasks : 1);

    int t = 0;
    for (Node *call = g->args; call; call = call->next, t++) {
        fprintf(out, "_GatherCtx_%d_%d _gc%d_%d = { ", gid, t, gid, t);
        int a_idx = 0;
        for (Node *a = (call->kind == ND_CALL ? call->args : NULL); a; a = a->next, a_idx++) {
            fprintf(out, ".arg%d = ", a_idx);
            gen_expr(a);
            fputs(", ", out);
        }
        fprintf(out, ".result = 0 }; ");
        fprintf(out, "pthread_create(&_gt%d[%d], NULL, _gather_worker_%d_%d, &_gc%d_%d); ",
                gid, t, gid, t, gid, t);
    }

    for (int i = 0; i < n_tasks; i++) {
        fprintf(out, "pthread_join(_gt%d[%d], NULL); ", gid, i);
        fprintf(out, "rt_list_append(_gl%d, _gc%d_%d.result); ", gid, gid, i);
    }

    fprintf(out, "_gl%d; })", gid);
}

static void gen_interp(Node *n) {
    int id = temp_id++;
    fprintf(out, "({ char *_b%d = malloc(1024); _b%d[0] = '\\0'; ", id, id);
    for (Node *p = n->parts; p; p = p->next) {
        if (p->kind == ND_LITERAL && p->ty && p->ty->kind == TY_STR) {
            fprintf(out, "rt_append_str(_b%d, ", id);
            emit_c_escaped(p->str_val);
            fprintf(out, "); ");
        } else {
            fprintf(out, "rt_append(_b%d, ", id);
            gen_expr(p);
            fprintf(out, "); ");
        }
    }
    fprintf(out, "_b%d; })", id);
}

static bool try_emit_instance_method(Node *member_node, Node *args) {
    if (!member_node || member_node->kind != ND_MEMBER) return false;
    if (member_node->lhs->kind != ND_IDENT) return false;

    const char *obj_name = member_node->lhs->name;
    if (current_class && strcmp(obj_name, "self") == 0) {
        fprintf(out, "%s_%s(self", current_class, member_node->member);
        for (Node *a = args; a; a = a->next) {
            fputs(", ", out);
            gen_expr(a);
        }
        fputc(')', out);
        return true;
    }

    const char *cls_name = lookup_var_class(obj_name);
    if (!cls_name) return false;

    fprintf(out, "%s_%s(&%s", cls_name, member_node->member, obj_name);
    for (Node *a = args; a; a = a->next) {
        fputs(", ", out);
        gen_expr(a);
    }
    fputc(')', out);
    return true;
}

static void gen_expr(Node *n) {
    if (!n) return;
    switch (n->kind) {
        case ND_LITERAL:
            if (!n->ty || n->ty->kind == TY_NONE) fputs("0", out);
            else if (n->ty->kind == TY_INT) fprintf(out, "%lldLL", (long long)n->int_val);
            else if (n->ty->kind == TY_FLOAT) fprintf(out, "%g", n->float_val);
            else if (n->ty->kind == TY_BOOL) fputs(n->bool_val ? "true" : "false", out);
            else if (n->ty->kind == TY_STR) emit_c_escaped(n->str_val);
            break;

        case ND_INTERP:
            gen_interp(n);
            break;

        case ND_INPUT: {
            TypeKind tk = n->ty ? n->ty->kind : TY_STR;
            if (tk == TY_INT) fputs("rt_input_i64(", out);
            else if (tk == TY_FLOAT) fputs("rt_input_f64(", out);
            else if (tk == TY_BOOL) fputs("rt_input_bool(", out);
            else fputs("rt_input_str(", out);

            if (n->lhs) gen_expr(n->lhs);
            else fputs("NULL", out);
            fputc(')', out);
            break;
        }

        case ND_IDENT: {
            Node *fn_ref = !is_declared_var(n->name) ? find_func(n->name) : NULL;
            if (fn_ref) {
                fputs("(int64_t)(uintptr_t)", out);
                emit_c_func_symbol(fn_ref);
            } else {
                fputs(n->name, out);
            }
            break;
        }

        case ND_INDEX: {
            const char *cty = c_type_str(n->ty);
            if (!cty || strcmp(cty, "void") == 0) cty = "int64_t";
            fprintf(out, "((%s)rt_list_get(", cty);
            gen_expr(n->lhs);
            fputs(", ", out);
            gen_expr(n->rhs);
            fputs("))", out);
            break;
        }

        case ND_MEMBER:
            if (is_sleep_member(n)) {
                fputs("rt_sleep", out);
                break;
            }
            if (current_class && n->lhs->kind == ND_IDENT &&
                strcmp(n->lhs->name, "self") == 0) {
                fprintf(out, "self->%s", n->member);
                break;
            }
            if (n->lhs->kind == ND_IDENT && is_imported_module_ident(n->lhs->name)) {
                Node *mfn = find_func_in_mod(n->lhs->name, n->member);
                if (mfn) emit_c_func_symbol(mfn);
                else fputs(n->member, out);
                break;
            }
            if (has_gui_import && n->lhs->kind == ND_IDENT &&
                !lookup_var_class(n->lhs->name) && !is_ptr_struct_var(n->lhs->name) &&
                lookup_var_type_kind(n->lhs->name) == TY_INT) {
                if (strcmp(n->member, "text") == 0) {
                    fprintf(out, "rt_gui_get_text(%s)", n->lhs->name);
                    break;
                }
                if (strcmp(n->member, "checked") == 0) {
                    fprintf(out, "rt_gui_get_checked(%s)", n->lhs->name);
                    break;
                }
            }
            if (try_emit_instance_method(n, NULL)) {
                break;
            }
            if (strcmp(n->member, "len") == 0 && n->lhs->kind == ND_IDENT &&
                lookup_var_type_kind(n->lhs->name) == TY_STR) {
                fprintf(out, "((int64_t)strlen(%s))", n->lhs->name);
                break;
            }
            if (strcmp(n->member, "len") == 0 && n->lhs->kind == ND_IDENT &&
                is_ptr_struct_var(n->lhs->name)) {
                fprintf(out, "((int64_t)%s->len)", n->lhs->name);
                break;
            }
            gen_expr(n->lhs);
            if (n->lhs->kind == ND_IDENT && is_ptr_struct_var(n->lhs->name)) {
                fprintf(out, "->%s", n->member);
            } else {
                fprintf(out, ".%s", n->member);
            }
            break;

        case ND_DIC_GET:
            if (n->lhs->kind == ND_INDEX) {
                const char *cty = c_type_str(n->lhs->ty);
                if (!cty || strcmp(cty, "void") == 0) cty = "int64_t";
                fprintf(out, "((%s)rt_list_get_or(", cty);
                gen_expr(n->lhs->lhs);
                fputs(", ", out);
                gen_expr(n->lhs->rhs);
                fputs(", (int64_t)(", out);
                gen_expr(n->rhs);
                fputs(")))", out);
            } else if (n->lhs->kind == ND_MEMBER) {
                fputs("rt_dic_get(", out);
                gen_expr(n->lhs->lhs);
                fprintf(out, ", \"%s\", ", n->lhs->member);
                gen_expr(n->rhs);
                fputc(')', out);
            }
            break;

        case ND_GATHER:
            gen_gather_expr(n);
            break;

        case ND_WAITING:
            gen_expr(n->lhs);
            break;

        case ND_CALL: {
            if (is_sleep_member(n->lhs)) {
                fputs("rt_sleep(", out);
                gen_expr(n->args);
                fputc(')', out);
                break;
            }

            if (n->lhs->kind == ND_MEMBER && try_emit_instance_method(n->lhs, n->args)) {
                break;
            }

            const char *mod_prefix = NULL;
            const char *callee_name = NULL;
            if (n->lhs->kind == ND_IDENT) {
                callee_name = n->lhs->name;
            } else if (n->lhs->kind == ND_MEMBER && n->lhs->lhs->kind == ND_IDENT &&
                       is_imported_module_ident(n->lhs->lhs->name)) {
                mod_prefix = n->lhs->lhs->name;
                callee_name = n->lhs->member;
            }

            Node *decl = callee_name ? find_func_in_mod(mod_prefix, callee_name) : NULL;

            if (callee_name && callee_name[0] >= 'A' && callee_name[0] <= 'Z') {
                fprintf(out, "%s_new(", callee_name);
            } else if (decl) {
                emit_c_func_symbol(decl);
                fputc('(', out);
            } else if (callee_name) {
                fprintf(out, "%s(", callee_name);
            } else {
                gen_expr(n->lhs);
                fputc('(', out);
            }

            Node *param = decl ? decl->params : NULL;
            Node *arg = n->args;
            bool first = true;

            while (arg || param) {
                if (!first) fputs(", ", out);
                first = false;

                if (arg) {
                    gen_expr(arg);
                    arg = arg->next;
                    if (param) param = param->next;
                } else if (param && param->rhs) {
                    gen_expr(param->rhs);
                    param = param->next;
                } else {
                    fputs("0", out);
                    if (param) param = param->next;
                }
            }
            fputc(')', out);
            break;
        }

        case ND_UNARY:
            fputc('(', out);
            if (n->int_val == TOK_NOT) fputs("!", out);
            else if (n->int_val == TOK_MINUS) fputs("-", out);
            gen_expr(n->lhs);
            fputc(')', out);
            break;

        case ND_BINARY: {
            if (n->int_val == TOK_IN && n->rhs && n->rhs->kind == ND_LIST_LIT) {
                fputc('(', out);
                for (Node *item = n->rhs->args; item; item = item->next) {
                    fputs("strcmp(", out);
                    gen_expr(n->lhs);
                    fputs(", ", out);
                    gen_expr(item);
                    fputs(") == 0", out);
                    if (item->next) fputs(" || ", out);
                }
                fputc(')', out);
                break;
            }

            if (n->int_val == TOK_BSLASH) {
                fputs("rt_div(", out);
                gen_expr(n->lhs);
                fputs(", ", out);
                gen_expr(n->rhs);
                fputc(')', out);
                break;
            }

            if (n->int_val == TOK_MOD) {
                fputs("rt_mod(", out);
                gen_expr(n->lhs);
                fputs(", ", out);
                gen_expr(n->rhs);
                fputc(')', out);
                break;
            }

            fputc('(', out);
            gen_expr(n->lhs);
            const char *op = "+";
            switch (n->int_val) {
                case TOK_PLUS:  op = " + "; break;
                case TOK_MINUS: op = " - "; break;
                case TOK_STAR:  op = " * "; break;
                case TOK_EQ:    op = " == "; break;
                case TOK_NEQ:   op = " != "; break;
                case TOK_LT:    op = " < "; break;
                case TOK_GT:    op = " > "; break;
                case TOK_LTE:   op = " <= "; break;
                case TOK_GTE:   op = " >= "; break;
                case TOK_AND:   op = " && "; break;
                case TOK_OR:    op = " || "; break;
                default: break;
            }
            fputs(op, out);
            gen_expr(n->rhs);
            fputc(')', out);
            break;
        }
        default:
            break;
    }
}

static void gen_if(Node *n, int indent, bool is_elif) {
    if (!is_elif) {
        print_indent(indent);
        fputs("if (", out);
    } else {
        fputs(" else if (", out);
    }
    gen_expr(n->cond);
    fputs(") {\n", out);

    for (Node *s = n->body; s; s = s->next) {
        gen_stmt(s, indent + 1, false);
    }

    print_indent(indent);
    fputc('}', out);

    if (n->els) {
        if (n->els->kind == ND_IF) {
            gen_if(n->els, indent, true);
        } else {
            fputs(" else {\n", out);
            for (Node *s = n->els; s; s = s->next) {
                gen_stmt(s, indent + 1, false);
            }
            print_indent(indent);
            fputc('}', out);
        }
    }

    if (!is_elif) {
        fputc('\n', out);
    }
}

static void gen_loop(Node *n, int indent) {
    print_indent(indent);
    switch (n->loop_kind) {
        case LOOP_FOREVER:
            fputs("while (1) {\n", out);
            for (Node *s = n->body; s; s = s->next) gen_stmt(s, indent + 1, false);
            print_indent(indent);
            fputs("}\n", out);
            break;

        case LOOP_WHILE:
            fputs("while (", out);
            gen_expr(n->cond);
            fputs(") {\n", out);
            for (Node *s = n->body; s; s = s->next) gen_stmt(s, indent + 1, false);
            print_indent(indent);
            fputs("}\n", out);
            break;

        case LOOP_RANGE: {
            int id = temp_id++;
            register_var_full(n->name, NULL, false, TY_INT);
            fprintf(out, "{\n");
            print_indent(indent + 1);
            fprintf(out, "int64_t _end%d = ", id);
            gen_expr(n->rhs);
            fprintf(out, ";\n");
            print_indent(indent + 1);
            fprintf(out, "int64_t _step%d = ", id);
            if (n->step) gen_expr(n->step);
            else fputs("1", out);
            fprintf(out, ";\n");
            print_indent(indent + 1);
            fprintf(out, "for (int64_t %s = ", n->name);
            gen_expr(n->lhs);
            fprintf(out, "; (_step%d >= 0 ? %s < _end%d : %s > _end%d); %s += _step%d) {\n",
                    id, n->name, id, n->name, id, n->name, id);
            for (Node *s = n->body; s; s = s->next) gen_stmt(s, indent + 2, false);
            print_indent(indent + 1);
            fputs("}\n", out);
            print_indent(indent);
            fputs("}\n", out);
            break;
        }

        case LOOP_LIST:
        default: {
            int id = temp_id++;
            TypeKind ek = n->ty ? n->ty->kind : TY_INT;
            const char *elem_cty = c_type_str(n->ty);
            if (!elem_cty || strcmp(elem_cty, "void") == 0) elem_cty = "int64_t";
            register_var_full(n->name, NULL, false, ek);

            fprintf(out, "for (size_t _i%d = 0; _i%d < ", id, id);
            gen_expr(n->cond);
            fprintf(out, "->len; _i%d++) {\n", id);
            print_indent(indent + 1);
            fprintf(out, "%s %s = (%s)", elem_cty, n->name, elem_cty);
            gen_expr(n->cond);
            fprintf(out, "->data[_i%d];\n", id);
            for (Node *s = n->body; s; s = s->next) gen_stmt(s, indent + 1, false);
            print_indent(indent);
            fputs("}\n", out);
            break;
        }
    }
}

static void gen_select(Node *sel, int indent) {
    int id = temp_id++;
    print_indent(indent);
    fprintf(out, "{\n");
    print_indent(indent + 1);
    fprintf(out, "__auto_type _sel%d = ", id);
    gen_expr(sel->cond);
    fprintf(out, ";\n");

    bool first_branch = true;
    for (Node *opt = sel->cases; opt; opt = opt->next) {
        print_indent(indent + 1);
        if (opt->is_default) {
            fputs("else {\n", out);
            for (Node *s = opt->body; s; s = s->next) gen_stmt(s, indent + 2, false);
            print_indent(indent + 1);
            fputs("}\n", out);
            continue;
        }

        bool is_dic_match = false;
        int pat_count = 0;
        for (Node *p = opt->params; p; p = p->next) {
            if (p->rhs) is_dic_match = true;
            pat_count++;
        }

        fprintf(out, "%s (", first_branch ? "if" : "else if");
        first_branch = false;

        if (is_dic_match) {
            bool first_cond = true;
            for (Node *p = opt->params; p; p = p->next) {
                if (!first_cond) fputs(" && ", out);
                first_cond = false;
                fprintf(out, "rt_dic_has(_sel%d, \"%s\")", id, p->name);
                if (p->rhs && p->rhs->kind == ND_INTERP) {
                    fprintf(out, " && strcmp((const char *)rt_dic_get(_sel%d, \"%s\", 0), ", id, p->name);
                    gen_expr(p->rhs);
                    fputs(") == 0", out);
                }
            }
            fputs(") {\n", out);

            for (Node *p = opt->params; p; p = p->next) {
                if (p->rhs && p->rhs->kind == ND_IDENT) {
                    print_indent(indent + 2);
                    const char *cty = c_type_str(p->rhs->ty);
                    fprintf(out, "%s %s = (%s)rt_dic_get(_sel%d, \"%s\", 0);\n",
                            cty, p->rhs->name, cty, id, p->name);
                }
            }
        } else {
            fprintf(out, "_sel%d->len == %d", id, pat_count);
            int idx = 0;
            for (Node *p = opt->params; p; p = p->next, idx++) {
                if (idx == 0 && strcmp(p->name, "_") != 0) {
                    fprintf(out, " && strcmp((const char *)_sel%d->data[%d], \"%s\") == 0",
                            id, idx, p->name);
                }
            }
            fputs(") {\n", out);

            idx = 0;
            for (Node *p = opt->params; p; p = p->next, idx++) {
                if (idx > 0 && strcmp(p->name, "_") != 0) {
                    print_indent(indent + 2);
                    fprintf(out, "const char *%s = (const char *)_sel%d->data[%d];\n",
                            p->name, id, idx);
                }
            }
        }

        if (opt->cond) {
            print_indent(indent + 2);
            fputs("if (", out);
            gen_expr(opt->cond);
            fputs(") {\n", out);
            for (Node *s = opt->body; s; s = s->next) gen_stmt(s, indent + 3, false);
            print_indent(indent + 2);
            fputs("}\n", out);
        } else {
            for (Node *s = opt->body; s; s = s->next) gen_stmt(s, indent + 2, false);
        }

        print_indent(indent + 1);
        fputs("}\n", out);
    }

    print_indent(indent);
    fprintf(out, "}\n");
}

static void gen_try(Node *n, int indent) {
    register_var_full("error_message", NULL, false, TY_STR);

    print_indent(indent);
    fputs("{\n", out);
    print_indent(indent + 1);
    fputs("if (++_rt_exc_top >= RT_MAX_TRY_DEPTH) { fprintf(stderr, \"Try stack overflow\\n\"); exit(1); }\n", out);
    print_indent(indent + 1);
    fputs("if (setjmp(_rt_exc_stack[_rt_exc_top]) == 0) {\n", out);

    for (Node *s = n->body; s; s = s->next) {
        gen_stmt(s, indent + 2, false);
    }

    print_indent(indent + 2);
    fputs("_rt_exc_top--;\n", out);
    print_indent(indent + 1);
    fputs("} else {\n", out);
    print_indent(indent + 2);
    fputs("_rt_exc_top--;\n", out);
    print_indent(indent + 2);
    fprintf(out, "if (_rt_exc_name && strcmp(_rt_exc_name, \"%s\") == 0) {\n",
            n->name ? n->name : "Exception");
    print_indent(indent + 3);
    fputs("const char *error_message = _rt_exc_msg;\n", out);
    print_indent(indent + 3);
    fputs("(void)error_message;\n", out);

    for (Node *s = n->els; s; s = s->next) {
        gen_stmt(s, indent + 3, false);
    }

    print_indent(indent + 2);
    fputs("} else {\n", out);
    print_indent(indent + 3);
    fputs("_rt_throw_msg(_rt_exc_name, _rt_exc_msg);\n", out);
    print_indent(indent + 2);
    fputs("}\n", out);
    print_indent(indent + 1);
    fputs("}\n", out);
    print_indent(indent);
    fputs("}\n", out);
}

static void gen_func(Node *fn, int indent) {
    register_func(fn);
    print_indent(indent);

    if (current_class) {
        if (strcmp(fn->name, "init") == 0) {
            fprintf(out, "static %s %s_new(", current_class, current_class);
        } else {
            fprintf(out, "static %s %s_%s(%s *self",
                    c_type_str(fn->ty), current_class, fn->name, current_class);
            if (fn->params) fputs(", ", out);
        }
    } else {
        if (fn->mod_name) fputs("static __attribute__((unused)) ", out);
        fprintf(out, "%s ", c_type_str(fn->ty));
        emit_c_func_symbol(fn);
        fputc('(', out);
    }

    if (!fn->params && !current_class) {
        fputs("void", out);
    } else {
        for (Node *p = fn->params; p; p = p->next) {
            TypeKind ptk = p->ty ? p->ty->kind : TY_OBJ;
            if (ptk == TY_CLASS) {
                register_var_full(p->name, p->ty->name, false, ptk);
            } else if (ptk == TY_LIST || ptk == TY_DIC) {
                register_var_full(p->name, NULL, true, ptk);
            } else {
                register_var_full(p->name, NULL, false, ptk);
            }
            fprintf(out, "%s %s", c_type_str(p->ty), p->name);
            if (p->next) fputs(", ", out);
        }
    }
    fputs(") {\n", out);

    if (current_class && strcmp(fn->name, "init") == 0) {
        print_indent(indent + 1);
        fprintf(out, "%s _obj = {0};\n", current_class);
        print_indent(indent + 1);
        fprintf(out, "%s *self = &_obj;\n", current_class);
    }

    for (Node *s = fn->body; s; s = s->next) {
        gen_stmt(s, indent + 1, false);
    }

    if (current_class && strcmp(fn->name, "init") == 0) {
        print_indent(indent + 1);
        fputs("return _obj;\n", out);
    } else if (fn->ty && fn->ty->kind != TY_NONE) {
        print_indent(indent + 1);
        if (fn->ty->kind == TY_STR) fputs("return \"\";\n", out);
        else if (fn->ty->kind == TY_BOOL) fputs("return false;\n", out);
        else if (fn->ty->kind == TY_CLASS) fprintf(out, "return (%s){0};\n", fn->ty->name);
        else fputs("return 0;\n", out);
    }

    print_indent(indent);
    fputs("}\n\n", out);
}

static void gen_class(Node *cls) {
    current_class = cls->name;
    fprintf(out, "typedef struct %s {\n", cls->name);

    bool has_fields = false;
    for (Node *m = cls->body; m; m = m->next) {
        if (m->kind == ND_FUNC_DECL && strcmp(m->name, "init") == 0) {
            for (Node *s = m->body; s; s = s->next) {
                if (s->kind == ND_ASSIGN && s->lhs->kind == ND_MEMBER &&
                    s->lhs->lhs->kind == ND_IDENT &&
                    strcmp(s->lhs->lhs->name, "self") == 0) {
                    const char *fty = "int64_t";
                    for (Node *p = m->params; p; p = p->next) {
                        if (s->rhs->kind == ND_IDENT && strcmp(p->name, s->rhs->name) == 0) {
                            fty = c_type_str(p->ty);
                            break;
                        }
                    }
                    fprintf(out, "    %s %s;\n", fty, s->lhs->member);
                    has_fields = true;
                }
            }
        }
    }
    if (!has_fields) {
        fputs("    int _dummy;\n", out);
    }
    fprintf(out, "} %s;\n\n", cls->name);

    for (Node *m = cls->body; m; m = m->next) {
        if (m->kind == ND_FUNC_DECL) {
            gen_func(m, 0);
        }
    }
    current_class = NULL;
}

static void emit_var_init_body(Node *n, int indent, bool is_global) {
    print_indent(indent);
    TypeKind vtk = n->ty ? n->ty->kind : TY_OBJ;
    if (vtk == TY_CLASS) {
        register_var_full(n->name, n->ty->name, false, vtk);
    } else if (vtk == TY_LIST || vtk == TY_DIC) {
        register_var_full(n->name, NULL, true, vtk);
    } else {
        register_var_full(n->name, NULL, false, vtk);
    }

    if (vtk == TY_LIST) {
        if (n->rhs && n->rhs->kind != ND_LIST_LIT) {
            if (is_global) fprintf(out, "%s = ", n->name);
            else fprintf(out, "RtList *%s = ", n->name);
            gen_expr(n->rhs);
            fputs(";\n", out);
        } else {
            if (is_global) fprintf(out, "%s = rt_list_new();\n", n->name);
            else fprintf(out, "RtList *%s = rt_list_new();\n", n->name);
            if (n->rhs && !n->rhs->is_empty) {
                for (Node *item = n->rhs->args; item; item = item->next) {
                    print_indent(indent);
                    fprintf(out, "rt_list_append(%s, (int64_t)(", n->name);
                    gen_expr(item);
                    fputs("));\n", out);
                }
            }
        }
    } else if (vtk == TY_DIC) {
        if (is_global) fprintf(out, "%s = rt_dic_new();\n", n->name);
        else fprintf(out, "RtDic *%s = rt_dic_new();\n", n->name);
        if (n->rhs) {
            for (Node *e = n->rhs->args; e; e = e->next) {
                print_indent(indent);
                fprintf(out, "rt_dic_set(%s, \"%s\", (int64_t)(", n->name, e->name);
                gen_expr(e->rhs);
                fputs("));\n", out);
            }
        }
    } else {
        if (is_global) fprintf(out, "%s = ", n->name);
        else fprintf(out, "%s %s = ", c_type_str(n->ty), n->name);
        gen_expr(n->rhs);
        fputs(";\n", out);
    }
}

static void gen_stmt(Node *n, int indent, bool is_global) {
    if (!n) return;
    switch (n->kind) {
        case ND_VAR_DECL:
            emit_var_init_body(n, indent, is_global);
            break;

        case ND_ASSIGN: {
            if (is_sleep_member(n->lhs)) {
                print_indent(indent);
                fputs("rt_sleep(", out);
                gen_expr(n->rhs);
                fputs(");\n", out);
                break;
            }
            print_indent(indent);
            if (n->lhs->kind == ND_INDEX) {
                fputs("rt_list_set(", out);
                gen_expr(n->lhs->lhs);
                fputs(", ", out);
                gen_expr(n->lhs->rhs);
                fputs(", (int64_t)(", out);
                gen_expr(n->rhs);
                fputs("));\n", out);
                break;
            }
            if (n->lhs->kind == ND_IDENT) {
                if (is_declared_var(n->lhs->name)) {
                    fprintf(out, "%s = ", n->lhs->name);
                } else {
                    const char *cls = NULL;
                    TypeKind inferred_tk = TY_OBJ;
                    if (n->rhs && n->rhs->kind == ND_CALL) {
                        const char *cname = NULL;
                        if (n->rhs->lhs->kind == ND_IDENT) cname = n->rhs->lhs->name;
                        else if (n->rhs->lhs->kind == ND_MEMBER &&
                                 n->rhs->lhs->lhs->kind == ND_IDENT &&
                                 is_imported_module_ident(n->rhs->lhs->lhs->name)) {
                            cname = n->rhs->lhs->member;
                        }
                        if (cname && cname[0] >= 'A' && cname[0] <= 'Z') {
                            cls = cname;
                            inferred_tk = TY_CLASS;
                        }
                    } else if (n->rhs && n->rhs->ty) {
                        inferred_tk = n->rhs->ty->kind;
                    }
                    register_var_full(n->lhs->name, cls, false, inferred_tk);
                    fprintf(out, "__auto_type %s = ", n->lhs->name);
                }
            } else {
                gen_expr(n->lhs);
                fputs(" = ", out);
            }
            gen_expr(n->rhs);
            fputs(";\n", out);
            break;
        }

        case ND_APPEND:
            print_indent(indent);
            fprintf(out, "rt_list_append(%s, (int64_t)(", n->name);
            gen_expr(n->lhs);
            fputs("));\n", out);
            break;

        case ND_IF:
            gen_if(n, indent, false);
            break;

        case ND_LOOP:
            gen_loop(n, indent);
            break;

        case ND_BREAK:
            print_indent(indent);
            fputs("break;\n", out);
            break;

        case ND_CONTINUE:
            print_indent(indent);
            fputs("continue;\n", out);
            break;

        case ND_SELECT:
            gen_select(n, indent);
            break;

        case ND_TRY:
            gen_try(n, indent);
            break;

        case ND_RAISE:
            print_indent(indent);
            if (!n->name) {
                fputs("_rt_throw_msg(_rt_exc_name ? _rt_exc_name : \"Exception\", _rt_exc_msg);\n", out);
            } else if (n->lhs) {
                fprintf(out, "_rt_throw_msg(\"%s\", ", n->name);
                gen_expr(n->lhs);
                fputs(");\n", out);
            } else {
                fprintf(out, "_rt_throw(\"%s\");\n", n->name);
            }
            break;

        case ND_RETURN:
            print_indent(indent);
            if (!n->lhs) {
                fputs("return;\n", out);
            } else {
                fputs("return ", out);
                gen_expr(n->lhs);
                fputs(";\n", out);
            }
            break;

        case ND_PRINT:
            print_indent(indent);
            fputs("rt_print(", out);
            gen_expr(n->lhs);
            fputs(");\n", out);
            break;

        case ND_FUNC_DECL:
            gen_func(n, indent);
            break;

        default:
            print_indent(indent);
            gen_expr(n);
            fputs(";\n", out);
            break;
    }
}

void codegen(Node *prog, const char *out_path) {
    has_async_import = false;
    has_gui_import = false;
    uses_exceptions = false;
    fn_count = 0;
    var_count = 0;
    gather_count = 0;

    collect_imports(prog->body);
    prescan_ast(prog->body);

    out = fopen(out_path, "w");
    if (!out) {
        perror("fopen");
        exit(1);
    }

    emit_runtime_preamble();

    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind == ND_CLASS_DECL) {
            gen_class(s);
        }
    }

    /* Hoist top-level variables to file scope so top-level functions & callbacks can access them */
    bool has_explicit_win_var = false;
    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind == ND_VAR_DECL) {
            if (strcmp(s->name, "win") == 0) has_explicit_win_var = true;
            TypeKind vtk = s->ty ? s->ty->kind : TY_OBJ;
            if (vtk == TY_CLASS) register_var_full(s->name, s->ty->name, false, vtk);
            else if (vtk == TY_LIST || vtk == TY_DIC) register_var_full(s->name, NULL, true, vtk);
            else register_var_full(s->name, NULL, false, vtk);
            fprintf(out, "static %s %s = {0};\n", c_type_str(s->ty), s->name);
        }
    }
    if (has_gui_import && !has_explicit_win_var) {
        register_var_full("win", NULL, false, TY_INT);
        fputs("static int64_t win = 0;\n", out);
    }
    fputs("\n", out);

    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind == ND_FUNC_DECL) {
            gen_func(s, 0);
        }
    }

    emit_gather_workers();

    fputs("int main(void) {\n", out);
    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind != ND_FUNC_DECL && s->kind != ND_CLASS_DECL && s->kind != ND_IMPORTS) {
            gen_stmt(s, 1, s->kind == ND_VAR_DECL);
        }
    }
    fputs("    return 0;\n}\n", out);
    fclose(out);
}
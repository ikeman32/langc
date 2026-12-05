#define _POSIX_C_SOURCE 200809L
#include "lang.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SCOPES      64
#define MAX_SYMBOLS     512
#define MAX_TC_FUNCS    256
#define MAX_TC_CLASSES  64
#define MAX_TC_MODULES  64

typedef struct {
    const char *name;
    Type *ty;
    int scope_depth;
} VarSymbol;

typedef struct {
    const char *name;
    Node *params;
    Type *ret_ty;
    bool is_async;
    bool is_builtin;
} FuncSymbol;

typedef struct {
    const char *name;
    Node *decl;
} ClassSymbol;

static VarSymbol sym_table[MAX_SYMBOLS];
static int sym_count = 0;
static int current_depth = 0;

static FuncSymbol func_table[MAX_TC_FUNCS];
static int func_count = 0;

static ClassSymbol class_table[MAX_TC_CLASSES];
static int class_count = 0;

static const char *mod_table[MAX_TC_MODULES];
static int mod_count = 0;

static Type *current_ret_ty = NULL;
static const char *current_fn_name = NULL;
static Node *current_class_node = NULL;
static int loop_depth = 0;

static Type *mk_type(TypeKind kind) {
    Type *t = calloc(1, sizeof(Type));
    if (!t) {
        perror("calloc");
        exit(1);
    }
    t->kind = kind;
    return t;
}

static Type *mk_list_type(TypeKind elem_kind) {
    Type *t = mk_type(TY_LIST);
    t->elem_type = mk_type(elem_kind);
    return t;
}

static const char *type_name(Type *t) {
    if (!t) return "none";
    switch (t->kind) {
        case TY_INT:   return "integer";
        case TY_FLOAT: return "float";
        case TY_STR:   return "string";
        case TY_BOOL:  return "bool";
        case TY_OBJ:   return "object";
        case TY_NONE:  return "none";
        case TY_LIST:  return "list";
        case TY_DIC:   return "dictionary";
        case TY_UNION: return "union";
        case TY_CLASS: return t->name ? t->name : "class";
    }
    return "unknown";
}

static void tc_error(Node *n, const char *fmt, ...) {
    const char *file = (n && n->filename) ? n->filename : "<input>";
    int line = n ? n->line : 0;
    fprintf(stderr, "%s:%d: type error: ", file, line);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

static void enter_scope(void) {
    if (current_depth + 1 >= MAX_SCOPES) {
        fprintf(stderr, "type error: maximum scope nesting exceeded\n");
        exit(1);
    }
    current_depth++;
}

static void leave_scope(void) {
    while (sym_count > 0 && sym_table[sym_count - 1].scope_depth == current_depth) {
        sym_count--;
    }
    if (current_depth > 0) current_depth--;
}

static void define_var(Node *site, const char *name, Type *ty, bool allow_shadow_outer) {
    if (!name) return;
    for (int i = sym_count - 1; i >= 0; i--) {
        if (sym_table[i].scope_depth == current_depth && strcmp(sym_table[i].name, name) == 0) {
            if (!allow_shadow_outer) {
                tc_error(site, "redeclaration of variable '%s' in the same scope", name);
            }
            sym_table[i].ty = ty;
            return;
        }
        if (sym_table[i].scope_depth < current_depth) break;
    }
    if (sym_count >= MAX_SYMBOLS) {
        tc_error(site, "symbol table overflow");
    }
    sym_table[sym_count++] = (VarSymbol){name, ty, current_depth};
}

static Type *lookup_var(const char *name) {
    if (!name) return NULL;
    for (int i = sym_count - 1; i >= 0; i--) {
        if (strcmp(sym_table[i].name, name) == 0) {
            return sym_table[i].ty;
        }
    }
    return NULL;
}

static void register_tc_func(const char *name, Node *params, Type *ret_ty, bool is_async, bool is_builtin) {
    if (!name) return;
    for (int i = 0; i < func_count; i++) {
        if (strcmp(func_table[i].name, name) == 0) {
            func_table[i].params = params;
            func_table[i].ret_ty = ret_ty;
            func_table[i].is_async = is_async;
            func_table[i].is_builtin = is_builtin;
            return;
        }
    }
    if (func_count < MAX_TC_FUNCS) {
        func_table[func_count++] = (FuncSymbol){name, params, ret_ty, is_async, is_builtin};
    }
}

static FuncSymbol *lookup_tc_func(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < func_count; i++) {
        if (strcmp(func_table[i].name, name) == 0) {
            return &func_table[i];
        }
    }
    return NULL;
}

static void register_tc_class(Node *cls) {
    if (!cls || !cls->name) return;
    for (int i = 0; i < class_count; i++) {
        if (strcmp(class_table[i].name, cls->name) == 0) {
            class_table[i].decl = cls;
            return;
        }
    }
    if (class_count < MAX_TC_CLASSES) {
        class_table[class_count++] = (ClassSymbol){cls->name, cls};
    }
}

static Node *lookup_tc_class(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < class_count; i++) {
        if (strcmp(class_table[i].name, name) == 0) {
            return class_table[i].decl;
        }
    }
    return NULL;
}

static bool is_module_name(const char *name) {
    if (!name) return false;
    for (int i = 0; i < mod_count; i++) {
        if (strcmp(mod_table[i], name) == 0) return true;
    }
    return false;
}

static bool is_numeric(Type *t) {
    return t && (t->kind == TY_INT || t->kind == TY_FLOAT);
}

static bool types_compatible(Type *expected, Type *actual) {
    if (!expected || !actual) return true;
    if (expected->kind == TY_OBJ || actual->kind == TY_OBJ) return true;

    if (expected->kind == TY_UNION) {
        return types_compatible(expected->elem_type, actual) ||
               types_compatible(expected->union_alt, actual);
    }
    if (actual->kind == TY_UNION) {
        return types_compatible(expected, actual->elem_type) &&
               types_compatible(expected, actual->union_alt);
    }

    if (expected->kind == TY_FLOAT && actual->kind == TY_INT) {
        return true;
    }

    if (expected->kind == TY_LIST && actual->kind == TY_LIST) {
        if (!expected->elem_type || !actual->elem_type) return true;
        return types_compatible(expected->elem_type, actual->elem_type);
    }

    if (expected->kind == TY_CLASS && actual->kind == TY_CLASS) {
        if (expected->name && actual->name) {
            return strcmp(expected->name, actual->name) == 0;
        }
        return true;
    }

    return expected->kind == actual->kind;
}

static Node *make_tc_param(const char *name, Type *ty) {
    Node *p = calloc(1, sizeof(Node));
    p->name = name;
    p->ty = ty;
    return p;
}

static void register_builtin_signatures(void) {
    Node *p1, *p2, *p3;

    /* strings */
    register_tc_func("rt_str_upper", make_tc_param("s", mk_type(TY_STR)), mk_type(TY_STR), false, true);
    register_tc_func("rt_str_lower", make_tc_param("s", mk_type(TY_STR)), mk_type(TY_STR), false, true);
    register_tc_func("rt_str_trim",  make_tc_param("s", mk_type(TY_STR)), mk_type(TY_STR), false, true);

    p1 = make_tc_param("s", mk_type(TY_STR));
    p1->next = make_tc_param("sub", mk_type(TY_STR));
    register_tc_func("rt_str_contains", p1, mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("s", mk_type(TY_STR));
    p1->next = make_tc_param("prefix", mk_type(TY_STR));
    register_tc_func("rt_str_starts_with", p1, mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("s", mk_type(TY_STR));
    p1->next = make_tc_param("suffix", mk_type(TY_STR));
    register_tc_func("rt_str_ends_with", p1, mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("s", mk_type(TY_STR));
    p2 = make_tc_param("old_s", mk_type(TY_STR));
    p3 = make_tc_param("new_s", mk_type(TY_STR));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_str_replace", p1, mk_type(TY_STR), false, true);

    p1 = make_tc_param("s", mk_type(TY_STR));
    p1->next = make_tc_param("delim", mk_type(TY_STR));
    register_tc_func("rt_str_split", p1, mk_list_type(TY_STR), false, true);

    p1 = make_tc_param("items", mk_list_type(TY_STR));
    p1->next = make_tc_param("sep", mk_type(TY_STR));
    register_tc_func("rt_str_join", p1, mk_type(TY_STR), false, true);

    /* io */
    register_tc_func("rt_file_read",   make_tc_param("path", mk_type(TY_STR)), mk_type(TY_STR), false, true);
    register_tc_func("rt_file_exists", make_tc_param("path", mk_type(TY_STR)), mk_type(TY_BOOL), false, true);
    register_tc_func("rt_file_lines",  make_tc_param("path", mk_type(TY_STR)), mk_list_type(TY_STR), false, true);

    p1 = make_tc_param("path", mk_type(TY_STR));
    p1->next = make_tc_param("content", mk_type(TY_STR));
    register_tc_func("rt_file_write", p1, mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("path", mk_type(TY_STR));
    p1->next = make_tc_param("content", mk_type(TY_STR));
    register_tc_func("rt_file_append", p1, mk_type(TY_BOOL), false, true);

    /* math */
    register_tc_func("rt_math_pi", NULL, mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_e",  NULL, mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_abs_int",   make_tc_param("x", mk_type(TY_INT)),   mk_type(TY_INT),   false, true);
    register_tc_func("rt_math_abs_float", make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);

    p1 = make_tc_param("a", mk_type(TY_INT)); p1->next = make_tc_param("b", mk_type(TY_INT));
    register_tc_func("rt_math_min_int", p1, mk_type(TY_INT), false, true);

    p1 = make_tc_param("a", mk_type(TY_INT)); p1->next = make_tc_param("b", mk_type(TY_INT));
    register_tc_func("rt_math_max_int", p1, mk_type(TY_INT), false, true);

    p1 = make_tc_param("val", mk_type(TY_INT));
    p2 = make_tc_param("lo", mk_type(TY_INT));
    p3 = make_tc_param("hi", mk_type(TY_INT));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_math_clamp_int", p1, mk_type(TY_INT), false, true);

    p1 = make_tc_param("a", mk_type(TY_FLOAT)); p1->next = make_tc_param("b", mk_type(TY_FLOAT));
    register_tc_func("rt_math_min_float", p1, mk_type(TY_FLOAT), false, true);

    p1 = make_tc_param("a", mk_type(TY_FLOAT)); p1->next = make_tc_param("b", mk_type(TY_FLOAT));
    register_tc_func("rt_math_max_float", p1, mk_type(TY_FLOAT), false, true);

    p1 = make_tc_param("val", mk_type(TY_FLOAT));
    p2 = make_tc_param("lo", mk_type(TY_FLOAT));
    p3 = make_tc_param("hi", mk_type(TY_FLOAT));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_math_clamp_float", p1, mk_type(TY_FLOAT), false, true);

    register_tc_func("rt_math_sqrt",  make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    p1 = make_tc_param("base", mk_type(TY_FLOAT)); p1->next = make_tc_param("exp_val", mk_type(TY_FLOAT));
    register_tc_func("rt_math_pow",   p1, mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_floor", make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_ceil",  make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_round", make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_sin",   make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_cos",   make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_tan",   make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_log",   make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);
    register_tc_func("rt_math_exp",   make_tc_param("x", mk_type(TY_FLOAT)), mk_type(TY_FLOAT), false, true);

    /* gui */
    p1 = make_tc_param("title", mk_type(TY_STR));
    p2 = make_tc_param("width", mk_type(TY_INT));
    p3 = make_tc_param("height", mk_type(TY_INT));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_gui_window", p1, mk_type(TY_INT), false, true);

    register_tc_func("rt_gui_vbox",     make_tc_param("spacing", mk_type(TY_INT)), mk_type(TY_INT), false, true);
    register_tc_func("rt_gui_hbox",     make_tc_param("spacing", mk_type(TY_INT)), mk_type(TY_INT), false, true);
    register_tc_func("rt_gui_label",    make_tc_param("text", mk_type(TY_STR)),    mk_type(TY_INT), false, true);
    register_tc_func("rt_gui_button",   make_tc_param("text", mk_type(TY_STR)),    mk_type(TY_INT), false, true);
    register_tc_func("rt_gui_entry",    NULL,                                      mk_type(TY_INT), false, true);
    register_tc_func("rt_gui_checkbox", make_tc_param("text", mk_type(TY_STR)),    mk_type(TY_INT), false, true);

    register_tc_func("rt_gui_get_checked", make_tc_param("widget", mk_type(TY_INT)), mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("widget", mk_type(TY_INT));
    p1->next = make_tc_param("checked", mk_type(TY_BOOL));
    register_tc_func("rt_gui_set_checked", p1, mk_type(TY_NONE), false, true);

    p1 = make_tc_param("width", mk_type(TY_INT));
    p1->next = make_tc_param("height", mk_type(TY_INT));
    register_tc_func("rt_gui_text_view", p1, mk_type(TY_INT), false, true);

    p1 = make_tc_param("parent", mk_type(TY_INT));
    p2 = make_tc_param("title", mk_type(TY_STR));
    p3 = make_tc_param("text", mk_type(TY_STR));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_gui_message", p1, mk_type(TY_NONE), false, true);

    p1 = make_tc_param("parent", mk_type(TY_INT));
    p2 = make_tc_param("title", mk_type(TY_STR));
    p3 = make_tc_param("text", mk_type(TY_STR));
    p1->next = p2; p2->next = p3;
    register_tc_func("rt_gui_confirm", p1, mk_type(TY_BOOL), false, true);

    p1 = make_tc_param("container", mk_type(TY_INT));
    p1->next = make_tc_param("child", mk_type(TY_INT));
    register_tc_func("rt_gui_add", p1, mk_type(TY_NONE), false, true);

    register_tc_func("rt_gui_get_text", make_tc_param("widget", mk_type(TY_INT)), mk_type(TY_STR), false, true);

    p1 = make_tc_param("widget", mk_type(TY_INT));
    p1->next = make_tc_param("text", mk_type(TY_STR));
    register_tc_func("rt_gui_set_text", p1, mk_type(TY_NONE), false, true);

    p1 = make_tc_param("widget", mk_type(TY_INT));
    p1->next = make_tc_param("callback", mk_type(TY_OBJ));
    register_tc_func("rt_gui_on_click", p1, mk_type(TY_NONE), false, true);

    p1 = make_tc_param("widget", mk_type(TY_INT));
    p1->next = make_tc_param("callback", mk_type(TY_OBJ));
    register_tc_func("rt_gui_on_toggle", p1, mk_type(TY_NONE), false, true);

    register_tc_func("rt_gui_run", make_tc_param("win", mk_type(TY_INT)), mk_type(TY_NONE), false, true);
}

static Type *lookup_class_field_type(Node *cls, const char *field) {
    if (!cls || !field) return NULL;
    for (Node *m = cls->body; m; m = m->next) {
        if (m->kind == ND_FUNC_DECL && strcmp(m->name, "init") == 0) {
            for (Node *s = m->body; s; s = s->next) {
                if (s->kind == ND_ASSIGN && s->lhs && s->lhs->kind == ND_MEMBER &&
                    s->lhs->lhs && s->lhs->lhs->kind == ND_IDENT &&
                    strcmp(s->lhs->lhs->name, "self") == 0 &&
                    strcmp(s->lhs->member, field) == 0) {
                    if (s->rhs && s->rhs->kind == ND_IDENT) {
                        for (Node *p = m->params; p; p = p->next) {
                            if (strcmp(p->name, s->rhs->name) == 0 && p->ty) {
                                return p->ty;
                            }
                        }
                    }
                    if (s->rhs && s->rhs->ty) return s->rhs->ty;
                    return mk_type(TY_INT);
                }
            }
        }
    }
    return NULL;
}

static Node *lookup_class_method(Node *cls, const char *method_name) {
    if (!cls || !method_name) return NULL;
    for (Node *m = cls->body; m; m = m->next) {
        if (m->kind == ND_FUNC_DECL && strcmp(m->name, method_name) == 0) {
            return m;
        }
    }
    return NULL;
}

/* Forward declarations */
static Type *check_expr(Node *n);
static void check_stmt(Node *n);

static void check_call_args(Node *call_node, const char *callee, Node *params, Node *args) {
    int idx = 1;
    Node *p = params;
    Node *a = args;

    while (p && a) {
        Type *arg_ty = NULL;
        if (p->ty && p->ty->kind == TY_OBJ && a->kind == ND_IDENT && lookup_tc_func(a->name)) {
            FuncSymbol *cb = lookup_tc_func(a->name);
            if (cb->params) {
                tc_error(a, "callback function '%s' must take 0 parameters", a->name);
            }
            arg_ty = mk_type(TY_OBJ);
            a->ty = arg_ty;
        } else {
            arg_ty = check_expr(a);
        }

        if (p->ty && !types_compatible(p->ty, arg_ty)) {
            tc_error(a, "argument %d of '%s' expects '%s', got '%s'",
                     idx, callee, type_name(p->ty), type_name(arg_ty));
        }
        p = p->next;
        a = a->next;
        idx++;
    }

    if (a) {
        tc_error(a, "too many arguments passed to '%s'", callee);
    }

    while (p) {
        if (!p->rhs) {
            tc_error(call_node, "missing required argument '%s' in call to '%s'", p->name, callee);
        }
        p = p->next;
    }
}

static Type *check_expr(Node *n) {
    if (!n) return mk_type(TY_NONE);

    switch (n->kind) {
        case ND_LITERAL:
            if (!n->ty) n->ty = mk_type(TY_NONE);
            return n->ty;

        case ND_INTERP: {
            for (Node *p = n->parts; p; p = p->next) {
                Type *pt = check_expr(p);
                if (pt && pt->kind == TY_NONE) {
                    tc_error(p, "cannot interpolate 'none' value into string");
                }
            }
            n->ty = mk_type(TY_STR);
            return n->ty;
        }

        case ND_INPUT: {
            if (n->lhs) {
                Type *pt = check_expr(n->lhs);
                if (pt && pt->kind != TY_STR) {
                    tc_error(n->lhs, "input prompt must be a string, got '%s'", type_name(pt));
                }
            }
            if (!n->ty) n->ty = mk_type(TY_STR);
            return n->ty;
        }

        case ND_IDENT: {
            if (strcmp(n->name, "self") == 0) {
                if (!current_class_node) {
                    tc_error(n, "'self' used outside of a class");
                }
                Type *ct = mk_type(TY_CLASS);
                ct->name = current_class_node->name;
                n->ty = ct;
                return ct;
            }
            if (is_module_name(n->name) || strcmp(n->name, "async") == 0) {
                n->ty = mk_type(TY_OBJ);
                return n->ty;
            }
            Type *vt = lookup_var(n->name);
            if (!vt) {
                tc_error(n, "undefined variable '%s'", n->name);
            }
            n->ty = vt;
            return vt;
        }

        case ND_INDEX: {
            Type *target_ty = check_expr(n->lhs);
            Type *idx_ty = check_expr(n->rhs);
            if (target_ty->kind != TY_LIST && target_ty->kind != TY_OBJ) {
                tc_error(n, "cannot index into non-list type '%s'", type_name(target_ty));
            }
            if (idx_ty->kind != TY_INT && idx_ty->kind != TY_OBJ) {
                tc_error(n->rhs, "list index must be 'integer', got '%s'", type_name(idx_ty));
            }
            Type *elem = (target_ty->kind == TY_LIST && target_ty->elem_type)
                             ? target_ty->elem_type
                             : (n->ty ? n->ty : mk_type(TY_OBJ));
            n->ty = elem;
            return elem;
        }

        case ND_MEMBER: {
            if (n->lhs && n->lhs->kind == ND_IDENT) {
                if (strcmp(n->lhs->name, "self") == 0) {
                    if (!current_class_node) {
                        tc_error(n, "'self' used outside of a class");
                    }
                    Type *ft = lookup_class_field_type(current_class_node, n->member);
                    if (ft) {
                        n->ty = ft;
                        return ft;
                    }
                    Node *meth = lookup_class_method(current_class_node, n->member);
                    if (meth) {
                        n->ty = meth->ty ? meth->ty : mk_type(TY_NONE);
                        return n->ty;
                    }
                    tc_error(n, "class '%s' has no field or method '%s'",
                             current_class_node->name, n->member);
                }

                if (strcmp(n->lhs->name, "async") == 0 && strcmp(n->member, "sleep") == 0) {
                    n->ty = mk_type(TY_OBJ);
                    return n->ty;
                }

                if (is_module_name(n->lhs->name)) {
                    FuncSymbol *fn = lookup_tc_func(n->member);
                    if (fn) {
                        n->ty = fn->ret_ty ? fn->ret_ty : mk_type(TY_NONE);
                        return n->ty;
                    }
                    Type *vt = lookup_var(n->member);
                    if (vt) {
                        n->ty = vt;
                        return vt;
                    }
                    tc_error(n, "module '%s' has no member '%s'", n->lhs->name, n->member);
                }
            }

            Type *obj_ty = check_expr(n->lhs);
            if (strcmp(n->member, "len") == 0 &&
                (obj_ty->kind == TY_LIST || obj_ty->kind == TY_STR || obj_ty->kind == TY_DIC)) {
                n->ty = mk_type(TY_INT);
                return n->ty;
            }

            if (is_module_name("gui") && obj_ty->kind == TY_INT) {
                if (strcmp(n->member, "text") == 0) {
                    n->ty = mk_type(TY_STR);
                    return n->ty;
                }
                if (strcmp(n->member, "checked") == 0) {
                    n->ty = mk_type(TY_BOOL);
                    return n->ty;
                }
            }

            if (obj_ty->kind == TY_CLASS && obj_ty->name) {
                Node *cls = lookup_tc_class(obj_ty->name);
                if (!cls) {
                    tc_error(n, "unknown class '%s'", obj_ty->name);
                }
                Type *ft = lookup_class_field_type(cls, n->member);
                if (ft) {
                    n->ty = ft;
                    return ft;
                }
                Node *meth = lookup_class_method(cls, n->member);
                if (meth) {
                    n->ty = meth->ty ? meth->ty : mk_type(TY_NONE);
                    return n->ty;
                }
                tc_error(n, "class '%s' has no member '%s'", obj_ty->name, n->member);
            }

            if (obj_ty->kind == TY_OBJ) {
                n->ty = mk_type(TY_OBJ);
                return n->ty;
            }

            tc_error(n, "cannot access member '%s' on type '%s'", n->member, type_name(obj_ty));
            return mk_type(TY_OBJ);
        }

        case ND_DIC_GET: {
            Type *def_ty = check_expr(n->rhs);
            if (n->lhs && n->lhs->kind == ND_INDEX) {
                Type *elem_ty = check_expr(n->lhs);
                if (!types_compatible(elem_ty, def_ty)) {
                    tc_error(n->rhs, "default value type '%s' does not match list element type '%s'",
                             type_name(def_ty), type_name(elem_ty));
                }
                n->ty = elem_ty;
                return elem_ty;
            }
            if (n->lhs && n->lhs->kind == ND_MEMBER) {
                Type *dic_ty = check_expr(n->lhs->lhs);
                if (dic_ty->kind != TY_DIC && dic_ty->kind != TY_OBJ) {
                    tc_error(n->lhs, "'get as' requires a dictionary or list index, got '%s'",
                             type_name(dic_ty));
                }
                n->ty = def_ty;
                return def_ty;
            }
            tc_error(n, "invalid target in 'get as' expression");
            return mk_type(TY_OBJ);
        }

        case ND_GATHER: {
            for (Node *c = n->args; c; c = c->next) {
                if (c->kind != ND_CALL) {
                    tc_error(c, "async.gather entries must be function calls");
                }
                check_expr(c);
            }
            n->ty = mk_list_type(TY_OBJ);
            return n->ty;
        }

        case ND_WAITING: {
            if (n->lhs && n->lhs->kind == ND_CALL && n->lhs->lhs && n->lhs->lhs->kind == ND_IDENT) {
                FuncSymbol *fn = lookup_tc_func(n->lhs->lhs->name);
                if (fn && !fn->is_async) {
                    tc_error(n, "'waiting' used on non-async function '%s'", fn->name);
                }
            }
            n->ty = check_expr(n->lhs);
            return n->ty;
        }

        case ND_CALL: {
            if (n->lhs && n->lhs->kind == ND_MEMBER &&
                n->lhs->lhs && n->lhs->lhs->kind == ND_IDENT &&
                strcmp(n->lhs->lhs->name, "async") == 0 &&
                strcmp(n->lhs->member, "sleep") == 0) {
                if (!n->args || n->args->next) {
                    tc_error(n, "async.sleep expects 1 numeric argument");
                }
                Type *st = check_expr(n->args);
                if (!is_numeric(st)) {
                    tc_error(n->args, "async.sleep expects 'integer' or 'float', got '%s'", type_name(st));
                }
                n->ty = mk_type(TY_NONE);
                return n->ty;
            }

            if (n->lhs && n->lhs->kind == ND_MEMBER && n->lhs->lhs) {
                if (n->lhs->lhs->kind == ND_IDENT && is_module_name(n->lhs->lhs->name)) {
                    const char *fn_name = n->lhs->member;
                    Node *cls = lookup_tc_class(fn_name);
                    if (cls) {
                        Node *init_fn = lookup_class_method(cls, "init");
                        check_call_args(n, fn_name, init_fn ? init_fn->params : NULL, n->args);
                        Type *ct = mk_type(TY_CLASS);
                        ct->name = cls->name;
                        n->ty = ct;
                        return ct;
                    }
                    FuncSymbol *fn = lookup_tc_func(fn_name);
                    if (!fn) {
                        tc_error(n, "module '%s' has no function '%s'", n->lhs->lhs->name, fn_name);
                    }
                    check_call_args(n, fn_name, fn->params, n->args);
                    n->ty = fn->ret_ty ? fn->ret_ty : mk_type(TY_NONE);
                    return n->ty;
                }

                Type *recv_ty = check_expr(n->lhs->lhs);
                if (recv_ty->kind == TY_CLASS && recv_ty->name) {
                    Node *cls = lookup_tc_class(recv_ty->name);
                    Node *meth = cls ? lookup_class_method(cls, n->lhs->member) : NULL;
                    if (!meth) {
                        tc_error(n, "class '%s' has no method '%s'", recv_ty->name, n->lhs->member);
                    }
                    check_call_args(n, meth->name, meth->params, n->args);
                    n->ty = meth->ty ? meth->ty : mk_type(TY_NONE);
                    return n->ty;
                }
            }

            if (n->lhs && n->lhs->kind == ND_IDENT) {
                const char *cname = n->lhs->name;
                Node *cls = lookup_tc_class(cname);
                if (cls) {
                    Node *init_fn = lookup_class_method(cls, "init");
                    check_call_args(n, cname, init_fn ? init_fn->params : NULL, n->args);
                    Type *ct = mk_type(TY_CLASS);
                    ct->name = cls->name;
                    n->ty = ct;
                    return ct;
                }

                FuncSymbol *fn = lookup_tc_func(cname);
                if (!fn) {
                    tc_error(n, "call to undefined function '%s'", cname);
                }
                check_call_args(n, cname, fn->params, n->args);
                n->ty = fn->ret_ty ? fn->ret_ty : mk_type(TY_NONE);
                return n->ty;
            }

            for (Node *a = n->args; a; a = a->next) {
                check_expr(a);
            }
            n->ty = mk_type(TY_OBJ);
            return n->ty;
        }

        case ND_UNARY: {
            Type *lt = check_expr(n->lhs);
            if (n->int_val == TOK_NOT) {
                if (lt->kind != TY_BOOL && lt->kind != TY_OBJ) {
                    tc_error(n, "'not' requires 'bool' operand, got '%s'", type_name(lt));
                }
                n->ty = mk_type(TY_BOOL);
                return n->ty;
            }
            if (n->int_val == TOK_MINUS) {
                if (!is_numeric(lt) && lt->kind != TY_OBJ) {
                    tc_error(n, "unary '-' requires numeric operand, got '%s'", type_name(lt));
                }
                n->ty = lt;
                return lt;
            }
            return lt;
        }

        case ND_BINARY: {
            Type *lt = check_expr(n->lhs);
            if (n->int_val == TOK_IN && n->rhs && n->rhs->kind == ND_LIST_LIT) {
                for (Node *item = n->rhs->args; item; item = item->next) {
                    Type *it = check_expr(item);
                    if (!types_compatible(lt, it)) {
                        tc_error(item, "incompatible 'in' comparison between '%s' and '%s'",
                                 type_name(lt), type_name(it));
                    }
                }
                n->ty = mk_type(TY_BOOL);
                return n->ty;
            }

            Type *rt = check_expr(n->rhs);
            switch (n->int_val) {
                case TOK_PLUS:
                case TOK_MINUS:
                case TOK_STAR:
                case TOK_BSLASH:
                    if ((!is_numeric(lt) && lt->kind != TY_OBJ) ||
                        (!is_numeric(rt) && rt->kind != TY_OBJ)) {
                        tc_error(n, "arithmetic operator requires numeric operands, got '%s' and '%s'",
                                 type_name(lt), type_name(rt));
                    }
                    n->ty = (lt->kind == TY_FLOAT || rt->kind == TY_FLOAT)
                                ? mk_type(TY_FLOAT)
                                : mk_type(TY_INT);
                    return n->ty;

                case TOK_MOD:
                    if ((lt->kind != TY_INT && lt->kind != TY_OBJ) ||
                        (rt->kind != TY_INT && rt->kind != TY_OBJ)) {
                        tc_error(n, "'%%' requires 'integer' operands, got '%s' and '%s'",
                                 type_name(lt), type_name(rt));
                    }
                    n->ty = mk_type(TY_INT);
                    return n->ty;

                case TOK_EQ:
                case TOK_NEQ:
                    if (!types_compatible(lt, rt) && !types_compatible(rt, lt)) {
                        tc_error(n, "cannot compare incompatible types '%s' and '%s'",
                                 type_name(lt), type_name(rt));
                    }
                    n->ty = mk_type(TY_BOOL);
                    return n->ty;

                case TOK_LT:
                case TOK_GT:
                case TOK_LTE:
                case TOK_GTE:
                    if ((!is_numeric(lt) && lt->kind != TY_OBJ) ||
                        (!is_numeric(rt) && rt->kind != TY_OBJ)) {
                        tc_error(n, "ordering comparison requires numeric operands, got '%s' and '%s'",
                                 type_name(lt), type_name(rt));
                    }
                    n->ty = mk_type(TY_BOOL);
                    return n->ty;

                case TOK_AND:
                case TOK_OR:
                    if ((lt->kind != TY_BOOL && lt->kind != TY_OBJ) ||
                        (rt->kind != TY_BOOL && rt->kind != TY_OBJ)) {
                        tc_error(n, "logical operator requires 'bool' operands, got '%s' and '%s'",
                                 type_name(lt), type_name(rt));
                    }
                    n->ty = mk_type(TY_BOOL);
                    return n->ty;

                default:
                    n->ty = mk_type(TY_OBJ);
                    return n->ty;
            }
        }

        default:
            return mk_type(TY_NONE);
    }
}

static void check_block(Node *stmts) {
    enter_scope();
    for (Node *s = stmts; s; s = s->next) {
        check_stmt(s);
    }
    leave_scope();
}

static void check_func_decl(Node *fn) {
    Type *prev_ret = current_ret_ty;
    const char *prev_fn = current_fn_name;
    int prev_loop = loop_depth;

    current_ret_ty = fn->ty ? fn->ty : mk_type(TY_NONE);
    current_fn_name = fn->name;
    loop_depth = 0;

    enter_scope();
    for (Node *p = fn->params; p; p = p->next) {
        if (p->rhs) {
            Type *def_ty = check_expr(p->rhs);
            if (p->ty && !types_compatible(p->ty, def_ty)) {
                tc_error(p, "default value for parameter '%s' expects '%s', got '%s'",
                         p->name, type_name(p->ty), type_name(def_ty));
            }
        }
        define_var(p, p->name, p->ty ? p->ty : mk_type(TY_OBJ), false);
    }

    for (Node *s = fn->body; s; s = s->next) {
        check_stmt(s);
    }
    leave_scope();

    current_ret_ty = prev_ret;
    current_fn_name = prev_fn;
    loop_depth = prev_loop;
}

static void check_class_decl(Node *cls) {
    Node *prev_cls = current_class_node;
    current_class_node = cls;

    for (Node *m = cls->body; m; m = m->next) {
        if (m->kind == ND_FUNC_DECL) {
            check_func_decl(m);
        }
    }

    current_class_node = prev_cls;
}

static void check_stmt(Node *n) {
    if (!n) return;

    switch (n->kind) {
        case ND_IMPORTS:
        case ND_CLASS_DECL:
        case ND_FUNC_DECL:
            break;

        case ND_VAR_DECL: {
            Type *decl_ty = n->ty ? n->ty : mk_type(TY_OBJ);
            if (decl_ty->kind == TY_CLASS && decl_ty->name && !lookup_tc_class(decl_ty->name)) {
                tc_error(n, "unknown class type '%s'", decl_ty->name);
            }

            if (decl_ty->kind == TY_LIST) {
                if (n->rhs && n->rhs->kind == ND_LIST_LIT) {
                    if (!n->rhs->is_empty) {
                        Type *elem_expected = decl_ty->elem_type ? decl_ty->elem_type : mk_type(TY_OBJ);
                        for (Node *item = n->rhs->args; item; item = item->next) {
                            Type *item_ty = check_expr(item);
                            if (!types_compatible(elem_expected, item_ty)) {
                                tc_error(item, "list element expects '%s', got '%s'",
                                         type_name(elem_expected), type_name(item_ty));
                            }
                        }
                    }
                } else if (n->rhs) {
                    Type *rhs_ty = check_expr(n->rhs);
                    if (!types_compatible(decl_ty, rhs_ty)) {
                        tc_error(n, "cannot initialize '%s' of type '%s' with '%s'",
                                 n->name, type_name(decl_ty), type_name(rhs_ty));
                    }
                }
            } else if (decl_ty->kind == TY_DIC) {
                if (n->rhs && n->rhs->kind == ND_DIC_LIT) {
                    for (Node *e = n->rhs->args; e; e = e->next) {
                        Type *vt = check_expr(e->rhs);
                        if (e->ty && !types_compatible(e->ty, vt)) {
                            tc_error(e, "dictionary key '%s' declared as '%s', got '%s'",
                                     e->name, type_name(e->ty), type_name(vt));
                        }
                    }
                }
            } else if (n->rhs) {
                Type *rhs_ty = check_expr(n->rhs);
                if (!types_compatible(decl_ty, rhs_ty)) {
                    tc_error(n, "cannot initialize '%s' of type '%s' with '%s'",
                             n->name, type_name(decl_ty), type_name(rhs_ty));
                }
            }

            define_var(n, n->name, decl_ty, current_depth == 0);
            break;
        }

        case ND_ASSIGN: {
            if (n->lhs && n->lhs->kind == ND_MEMBER && n->lhs->lhs &&
                n->lhs->lhs->kind == ND_IDENT &&
                strcmp(n->lhs->lhs->name, "async") == 0 &&
                strcmp(n->lhs->member, "sleep") == 0) {
                Type *st = check_expr(n->rhs);
                if (!is_numeric(st)) {
                    tc_error(n->rhs, "async.sleep expects 'integer' or 'float', got '%s'", type_name(st));
                }
                break;
            }
            Type *rhs_ty = check_expr(n->rhs);
            if (n->lhs && n->lhs->kind == ND_IDENT) {
                Type *existing = lookup_var(n->lhs->name);
                if (existing) {
                    if (!types_compatible(existing, rhs_ty)) {
                        tc_error(n, "cannot assign '%s' to '%s' of type '%s'",
                                 type_name(rhs_ty), n->lhs->name, type_name(existing));
                    }
                } else {
                    define_var(n, n->lhs->name, rhs_ty, false);
                }
            } else if (n->lhs) {
                Type *lhs_ty = check_expr(n->lhs);
                if (!types_compatible(lhs_ty, rhs_ty)) {
                    tc_error(n, "cannot assign '%s' to target of type '%s'",
                             type_name(rhs_ty), type_name(lhs_ty));
                }
            }
            break;
        }

        case ND_APPEND: {
            Type *list_ty = lookup_var(n->name);
            if (!list_ty) {
                tc_error(n, "append target '%s' is not defined", n->name);
            }
            if (list_ty->kind != TY_LIST && list_ty->kind != TY_OBJ) {
                tc_error(n, "cannot append to non-list '%s' of type '%s'",
                         n->name, type_name(list_ty));
            }
            Type *val_ty = check_expr(n->lhs);
            if (list_ty->kind == TY_LIST && list_ty->elem_type &&
                !types_compatible(list_ty->elem_type, val_ty)) {
                tc_error(n, "cannot append '%s' to list of '%s'",
                         type_name(val_ty), type_name(list_ty->elem_type));
            }
            break;
        }

        case ND_IF: {
            Type *ct = check_expr(n->cond);
            if (ct->kind != TY_BOOL && ct->kind != TY_OBJ) {
                tc_error(n->cond, "'if' condition must be 'bool', got '%s'", type_name(ct));
            }
            check_block(n->body);
            if (n->els) {
                if (n->els->kind == ND_IF) {
                    check_stmt(n->els);
                } else {
                    check_block(n->els);
                }
            }
            break;
        }

        case ND_LOOP: {
            loop_depth++;
            enter_scope();
            switch (n->loop_kind) {
                case LOOP_FOREVER:
                    break;
                case LOOP_WHILE: {
                    Type *ct = check_expr(n->cond);
                    if (ct->kind != TY_BOOL && ct->kind != TY_OBJ) {
                        tc_error(n->cond, "'loop while' condition must be 'bool', got '%s'", type_name(ct));
                    }
                    break;
                }
                case LOOP_RANGE: {
                    Type *st = check_expr(n->lhs);
                    Type *et = check_expr(n->rhs);
                    if ((st->kind != TY_INT && st->kind != TY_OBJ) ||
                        (et->kind != TY_INT && et->kind != TY_OBJ)) {
                        tc_error(n, "range loop bounds must be 'integer'");
                    }
                    if (n->step) {
                        Type *spt = check_expr(n->step);
                        if (spt->kind != TY_INT && spt->kind != TY_OBJ) {
                            tc_error(n->step, "range loop step must be 'integer', got '%s'", type_name(spt));
                        }
                    }
                    define_var(n, n->name, mk_type(TY_INT), true);
                    break;
                }
                case LOOP_LIST:
                default: {
                    Type *lt = check_expr(n->cond);
                    if (lt->kind != TY_LIST && lt->kind != TY_OBJ) {
                        tc_error(n->cond, "cannot iterate over non-list type '%s'", type_name(lt));
                    }
                    Type *elem = (lt->kind == TY_LIST && lt->elem_type)
                                     ? lt->elem_type
                                     : (n->ty ? n->ty : mk_type(TY_OBJ));
                    define_var(n, n->name, elem, true);
                    break;
                }
            }
            for (Node *s = n->body; s; s = s->next) {
                check_stmt(s);
            }
            leave_scope();
            loop_depth--;
            break;
        }

        case ND_BREAK:
            if (loop_depth <= 0) {
                tc_error(n, "'break' outside of loop");
            }
            break;

        case ND_CONTINUE:
            if (loop_depth <= 0) {
                tc_error(n, "'continue' outside of loop");
            }
            break;

        case ND_SELECT: {
            Type *target_ty = check_expr(n->cond);
            if (target_ty->kind != TY_LIST && target_ty->kind != TY_DIC && target_ty->kind != TY_OBJ) {
                tc_error(n->cond, "'select' target must be a list or dictionary, got '%s'",
                         type_name(target_ty));
            }
            for (Node *opt = n->cases; opt; opt = opt->next) {
                enter_scope();
                if (!opt->is_default) {
                    bool is_dic_pat = false;
                    for (Node *p = opt->params; p; p = p->next) {
                        if (p->rhs) is_dic_pat = true;
                    }
                    if (is_dic_pat) {
                        for (Node *p = opt->params; p; p = p->next) {
                            if (p->rhs && p->rhs->kind == ND_IDENT) {
                                define_var(p->rhs, p->rhs->name,
                                           p->rhs->ty ? p->rhs->ty : mk_type(TY_OBJ), true);
                            } else if (p->rhs) {
                                check_expr(p->rhs);
                            }
                        }
                    } else {
                        int idx = 0;
                        for (Node *p = opt->params; p; p = p->next, idx++) {
                            if (idx > 0 && strcmp(p->name, "_") != 0) {
                                define_var(p, p->name, mk_type(TY_STR), true);
                            }
                        }
                    }
                    if (opt->cond) {
                        Type *gt = check_expr(opt->cond);
                        if (gt->kind != TY_BOOL && gt->kind != TY_OBJ) {
                            tc_error(opt->cond, "'opt' guard must be 'bool', got '%s'", type_name(gt));
                        }
                    }
                }
                for (Node *s = opt->body; s; s = s->next) {
                    check_stmt(s);
                }
                leave_scope();
            }
            break;
        }

        case ND_TRY: {
            check_block(n->body);
            enter_scope();
            define_var(n, "error_message", mk_type(TY_STR), true);
            for (Node *s = n->els; s; s = s->next) {
                check_stmt(s);
            }
            leave_scope();
            break;
        }

        case ND_RAISE:
            if (n->lhs) {
                Type *mt = check_expr(n->lhs);
                if (mt->kind != TY_STR && mt->kind != TY_OBJ) {
                    tc_error(n->lhs, "'raise' message must be 'string', got '%s'", type_name(mt));
                }
            }
            break;

        case ND_RETURN: {
            if (!current_fn_name) {
                tc_error(n, "'return' outside of function");
            }
            if (!n->lhs) {
                if (current_ret_ty && current_ret_ty->kind != TY_NONE) {
                    tc_error(n, "function '%s' must return '%s', got empty return",
                             current_fn_name, type_name(current_ret_ty));
                }
            } else {
                Type *rt = check_expr(n->lhs);
                if (!current_ret_ty || current_ret_ty->kind == TY_NONE) {
                    tc_error(n, "function '%s' has return type 'none' but returns '%s'",
                             current_fn_name, type_name(rt));
                }
                if (!types_compatible(current_ret_ty, rt)) {
                    tc_error(n, "function '%s' expects return type '%s', got '%s'",
                             current_fn_name, type_name(current_ret_ty), type_name(rt));
                }
            }
            break;
        }

        case ND_PRINT:
            if (n->lhs) {
                Type *pt = check_expr(n->lhs);
                if (pt->kind == TY_NONE) {
                    tc_error(n->lhs, "cannot print 'none' value");
                }
            }
            break;

        default:
            check_expr(n);
            break;
    }
}

void typecheck(Node *prog) {
    sym_count = 0;
    current_depth = 0;
    func_count = 0;
    class_count = 0;
    mod_count = 0;
    current_ret_ty = NULL;
    current_fn_name = NULL;
    current_class_node = NULL;
    loop_depth = 0;

    register_builtin_signatures();

    /* Pass 1: Collect imports, classes, functions, and top-level variable declarations */
    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind == ND_IMPORTS && s->name) {
            if (mod_count < MAX_TC_MODULES) {
                mod_table[mod_count++] = s->name;
            }
        } else if (s->kind == ND_CLASS_DECL) {
            register_tc_class(s);
        } else if (s->kind == ND_FUNC_DECL) {
            register_tc_func(s->name, s->params, s->ty ? s->ty : mk_type(TY_NONE), s->is_async, false);
        } else if (s->kind == ND_VAR_DECL) {
            define_var(s, s->name, s->ty ? s->ty : mk_type(TY_OBJ), false);
        }
    }

    if (is_module_name("gui")) {
        define_var(prog, "win", mk_type(TY_INT), true);
    }

    /* Pass 2: Type-check all class methods and function bodies */
    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind == ND_CLASS_DECL) {
            check_class_decl(s);
        } else if (s->kind == ND_FUNC_DECL) {
            check_func_decl(s);
        }
    }

    /* Pass 3: Type-check top-level statements inside start ... end */
    for (Node *s = prog->body; s; s = s->next) {
        if (s->kind != ND_IMPORTS && s->kind != ND_CLASS_DECL && s->kind != ND_FUNC_DECL) {
            check_stmt(s);
        }
    }
}
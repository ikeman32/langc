#define _POSIX_C_SOURCE 200809L
#include "lang.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Token *tok;
static bool parsing_call_args = false;
static const char *current_parse_file = NULL;
static int gui_synth_id = 0;

#define MAX_PARSER_FUNCS 128
#define MAX_PARSER_VARS  256

typedef struct {
    const char *name;
    TypeKind kind;
    TypeKind elem_kind;
} ParserVarEntry;

typedef struct {
    const char *name;
    Node *params;
} ParserFuncSig;

static ParserFuncSig p_funcs[MAX_PARSER_FUNCS];
static int p_func_count = 0;

static ParserVarEntry p_vars[MAX_PARSER_VARS];
static int p_var_count = 0;

static void register_parser_func(const char *name, Node *params) {
    if (!name) return;
    for (int i = 0; i < p_func_count; i++) {
        if (strcmp(p_funcs[i].name, name) == 0) {
            p_funcs[i].params = params;
            return;
        }
    }
    if (p_func_count < MAX_PARSER_FUNCS) {
        p_funcs[p_func_count++] = (ParserFuncSig){name, params};
    }
}

static Node *lookup_parser_func_params(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < p_func_count; i++) {
        if (strcmp(p_funcs[i].name, name) == 0) {
            return p_funcs[i].params;
        }
    }
    return NULL;
}

static bool has_parser_func(const char *name) {
    if (!name) return false;
    for (int i = 0; i < p_func_count; i++) {
        if (strcmp(p_funcs[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

static void register_parser_var_full(const char *name, TypeKind kind, TypeKind elem_kind) {
    if (!name) return;
    for (int i = 0; i < p_var_count; i++) {
        if (strcmp(p_vars[i].name, name) == 0) {
            p_vars[i].kind = kind;
            p_vars[i].elem_kind = elem_kind;
            return;
        }
    }
    if (p_var_count < MAX_PARSER_VARS) {
        p_vars[p_var_count++] = (ParserVarEntry){name, kind, elem_kind};
    }
}

static void register_parser_var(const char *name, TypeKind kind) {
    register_parser_var_full(name, kind, TY_INT);
}

static bool is_declared_list_var(const char *name) {
    if (!name) return false;
    for (int i = 0; i < p_var_count; i++) {
        if (strcmp(p_vars[i].name, name) == 0) {
            return p_vars[i].kind == TY_LIST;
        }
    }
    return false;
}

static TypeKind lookup_parser_list_elem(const char *name) {
    if (!name) return TY_INT;
    for (int i = 0; i < p_var_count; i++) {
        if (strcmp(p_vars[i].name, name) == 0 && p_vars[i].kind == TY_LIST) {
            return p_vars[i].elem_kind;
        }
    }
    return TY_INT;
}

static bool is_declared_string_var(const char *name) {
    if (!name) return false;
    for (int i = 0; i < p_var_count; i++) {
        if (strcmp(p_vars[i].name, name) == 0) {
            return p_vars[i].kind == TY_STR;
        }
    }
    return false;
}

static bool is_declared_var(const char *name) {
    if (!name) return false;
    for (int i = 0; i < p_var_count; i++) {
        if (strcmp(p_vars[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

static void register_preloaded_ast(Node *nodes) {
    for (Node *n = nodes; n; n = n->next) {
        if (n->kind == ND_FUNC_DECL) {
            register_parser_func(n->name, n->params);
        } else if (n->kind == ND_CLASS_DECL) {
            for (Node *m = n->body; m; m = m->next) {
                if (m->kind == ND_FUNC_DECL) {
                    register_parser_func(m->name, m->params);
                }
            }
        } else if (n->kind == ND_VAR_DECL && n->ty) {
            register_parser_var_full(
                n->name,
                n->ty->kind,
                n->ty->elem_type ? n->ty->elem_type->kind : TY_INT
            );
        }
    }
}

static void parse_error(Token *t, const char *fmt, ...) {
    fprintf(stderr, "%s:%d: parse error: ",
            current_parse_file ? current_parse_file : "<input>",
            t ? t->line : 0);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    exit(1);
}

static bool check(TokenKind kind) {
    return tok->kind == kind;
}

static bool match(TokenKind kind) {
    if (tok->kind == kind) {
        tok = tok->next;
        return true;
    }
    return false;
}

static Token *expect(TokenKind kind, const char *msg) {
    if (tok->kind != kind) {
        parse_error(tok, "expected %s", msg);
    }
    Token *t = tok;
    tok = tok->next;
    return t;
}

static Token *expect_module_name(void) {
    if (check(TOK_IDENT) || check(TOK_ASYNC)) {
        Token *t = tok;
        tok = tok->next;
        return t;
    }
    parse_error(tok, "expected module name");
    return NULL;
}

static void skip_newlines(void) {
    while (match(TOK_NEWLINE)) {}
}

static void expect_stmt_end(void) {
    match(TOK_SEMI);
    if (!check(TOK_EOF) && !check(TOK_DEDENT) && !check(TOK_END)) {
        expect(TOK_NEWLINE, "newline at end of statement");
    }
    skip_newlines();
}

static char *tok_ident_str(Token *t) {
    return strndup(t->loc, (size_t)t->len);
}

static bool tok_is_word(Token *t, const char *word) {
    if (!t || t->kind != TOK_IDENT) return false;
    size_t wlen = strlen(word);
    return (size_t)t->len == wlen && strncmp(t->loc, word, wlen) == 0;
}

static Node *new_node(NodeKind kind, int line) {
    Node *n = calloc(1, sizeof(Node));
    n->kind = kind;
    n->line = line;
    n->filename = current_parse_file;
    return n;
}

static Type *new_type(TypeKind kind) {
    Type *ty = calloc(1, sizeof(Type));
    ty->kind = kind;
    return ty;
}

static Node *make_builtin_param(const char *name, TypeKind tk) {
    Node *p = new_node(ND_VAR_DECL, 0);
    p->name = name;
    p->ty = new_type(tk);
    return p;
}

static char *make_synth_gui_name(const char *prefix) {
    char buf[64];
    snprintf(buf, sizeof(buf), "_gui_%s_%d", prefix, gui_synth_id++);
    return strdup(buf);
}

static void register_stdlib_builtins(void) {
    Node *p1, *p2, *p3;

    /* strings */
    register_parser_func("rt_str_upper", make_builtin_param("s", TY_STR));
    register_parser_func("rt_str_lower", make_builtin_param("s", TY_STR));
    register_parser_func("rt_str_trim",  make_builtin_param("s", TY_STR));

    p1 = make_builtin_param("s", TY_STR); p1->next = make_builtin_param("sub", TY_STR);
    register_parser_func("rt_str_contains", p1);

    p1 = make_builtin_param("s", TY_STR); p1->next = make_builtin_param("prefix", TY_STR);
    register_parser_func("rt_str_starts_with", p1);

    p1 = make_builtin_param("s", TY_STR); p1->next = make_builtin_param("suffix", TY_STR);
    register_parser_func("rt_str_ends_with", p1);

    p1 = make_builtin_param("s", TY_STR);
    p2 = make_builtin_param("old_s", TY_STR);
    p3 = make_builtin_param("new_s", TY_STR);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_str_replace", p1);

    p1 = make_builtin_param("s", TY_STR); p1->next = make_builtin_param("delim", TY_STR);
    register_parser_func("rt_str_split", p1);

    p1 = make_builtin_param("items", TY_LIST); p1->next = make_builtin_param("sep", TY_STR);
    register_parser_func("rt_str_join", p1);

    /* io */
    register_parser_func("rt_file_read",   make_builtin_param("path", TY_STR));
    register_parser_func("rt_file_exists", make_builtin_param("path", TY_STR));
    register_parser_func("rt_file_lines",  make_builtin_param("path", TY_STR));

    p1 = make_builtin_param("path", TY_STR); p1->next = make_builtin_param("content", TY_STR);
    register_parser_func("rt_file_write", p1);

    p1 = make_builtin_param("path", TY_STR); p1->next = make_builtin_param("content", TY_STR);
    register_parser_func("rt_file_append", p1);

    /* math */
    register_parser_func("rt_math_pi", NULL);
    register_parser_func("rt_math_e",  NULL);
    register_parser_func("rt_math_abs_int",   make_builtin_param("x", TY_INT));
    register_parser_func("rt_math_abs_float", make_builtin_param("x", TY_FLOAT));

    p1 = make_builtin_param("a", TY_INT); p1->next = make_builtin_param("b", TY_INT);
    register_parser_func("rt_math_min_int", p1);

    p1 = make_builtin_param("a", TY_INT); p1->next = make_builtin_param("b", TY_INT);
    register_parser_func("rt_math_max_int", p1);

    p1 = make_builtin_param("val", TY_INT);
    p2 = make_builtin_param("lo", TY_INT);
    p3 = make_builtin_param("hi", TY_INT);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_math_clamp_int", p1);

    p1 = make_builtin_param("a", TY_FLOAT); p1->next = make_builtin_param("b", TY_FLOAT);
    register_parser_func("rt_math_min_float", p1);

    p1 = make_builtin_param("a", TY_FLOAT); p1->next = make_builtin_param("b", TY_FLOAT);
    register_parser_func("rt_math_max_float", p1);

    p1 = make_builtin_param("val", TY_FLOAT);
    p2 = make_builtin_param("lo", TY_FLOAT);
    p3 = make_builtin_param("hi", TY_FLOAT);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_math_clamp_float", p1);

    register_parser_func("rt_math_sqrt",  make_builtin_param("x", TY_FLOAT));
    p1 = make_builtin_param("base", TY_FLOAT); p1->next = make_builtin_param("exp_val", TY_FLOAT);
    register_parser_func("rt_math_pow",   p1);
    register_parser_func("rt_math_floor", make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_ceil",  make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_round", make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_sin",   make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_cos",   make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_tan",   make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_log",   make_builtin_param("x", TY_FLOAT));
    register_parser_func("rt_math_exp",   make_builtin_param("x", TY_FLOAT));

    /* gui (GTK3) */
    p1 = make_builtin_param("title", TY_STR);
    p2 = make_builtin_param("width", TY_INT);
    p3 = make_builtin_param("height", TY_INT);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_gui_window", p1);

    register_parser_func("rt_gui_vbox",     make_builtin_param("spacing", TY_INT));
    register_parser_func("rt_gui_hbox",     make_builtin_param("spacing", TY_INT));
    register_parser_func("rt_gui_label",    make_builtin_param("text", TY_STR));
    register_parser_func("rt_gui_button",   make_builtin_param("text", TY_STR));
    register_parser_func("rt_gui_entry",    NULL);
    register_parser_func("rt_gui_checkbox", make_builtin_param("text", TY_STR));

    register_parser_func("rt_gui_get_checked", make_builtin_param("widget", TY_INT));

    p1 = make_builtin_param("widget", TY_INT);
    p1->next = make_builtin_param("checked", TY_BOOL);
    register_parser_func("rt_gui_set_checked", p1);

    p1 = make_builtin_param("width", TY_INT);
    p1->next = make_builtin_param("height", TY_INT);
    register_parser_func("rt_gui_text_view", p1);

    p1 = make_builtin_param("parent", TY_INT);
    p2 = make_builtin_param("title", TY_STR);
    p3 = make_builtin_param("text", TY_STR);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_gui_message", p1);

    p1 = make_builtin_param("parent", TY_INT);
    p2 = make_builtin_param("title", TY_STR);
    p3 = make_builtin_param("text", TY_STR);
    p1->next = p2; p2->next = p3;
    register_parser_func("rt_gui_confirm", p1);

    p1 = make_builtin_param("container", TY_INT);
    p1->next = make_builtin_param("child", TY_INT);
    register_parser_func("rt_gui_add", p1);

    register_parser_func("rt_gui_get_text", make_builtin_param("widget", TY_INT));

    p1 = make_builtin_param("widget", TY_INT);
    p1->next = make_builtin_param("text", TY_STR);
    register_parser_func("rt_gui_set_text", p1);

    p1 = make_builtin_param("widget", TY_INT);
    p1->next = make_builtin_param("callback", TY_OBJ);
    register_parser_func("rt_gui_on_click", p1);

    p1 = make_builtin_param("widget", TY_INT);
    p1->next = make_builtin_param("callback", TY_OBJ);
    register_parser_func("rt_gui_on_toggle", p1);

    register_parser_func("rt_gui_run", make_builtin_param("win", TY_INT));
}

/* Forward declarations */
static Node *parse_stmt(void);
static Node *parse_block_suite(void);
static Node *parse_expr(void);
static Type *parse_type(void);
static Node *parse_call_arg(Node *param);
static Node *make_rt_call_node(const char *rt_name, Node *args, int line);
static Node *make_gui_add_node(const char *container_var, const char *child_var, int line);

static Node *parse_unquoted_string(const char *raw_start, int line, bool stop_at_comma) {
    tok = lex_raw_string(raw_start, line, stop_at_comma, tok);

    Node *node = new_node(ND_INTERP, line);
    node->ty = new_type(TY_STR);
    Node head = {0};
    Node *cur = &head;

    while (check(TOK_STR_CHUNK) || check(TOK_INTERP_OPEN)) {
        if (check(TOK_STR_CHUNK)) {
            Token *t = tok;
            tok = tok->next;
            Node *lit = new_node(ND_LITERAL, t->line);
            lit->ty = new_type(TY_STR);
            lit->str_val = t->str_val ? t->str_val : strdup("");
            cur = cur->next = lit;
        } else if (match(TOK_INTERP_OPEN)) {
            Node *expr = parse_expr();
            expect(TOK_INTERP_CLOSE, "'}' after interpolated expression");
            cur = cur->next = expr;
        }
    }

    if (!head.next) {
        Node *empty = new_node(ND_LITERAL, line);
        empty->ty = new_type(TY_STR);
        empty->str_val = strdup("");
        head.next = empty;
    }
    node->parts = head.next;
    return node;
}

static Type *parse_base_type(void) {
    if (match(TOK_TYPE_INT)) return new_type(TY_INT);
    if (match(TOK_TYPE_FLOAT)) return new_type(TY_FLOAT);
    if (match(TOK_TYPE_STR)) return new_type(TY_STR);
    if (match(TOK_TYPE_BOOL)) return new_type(TY_BOOL);
    if (match(TOK_TYPE_OBJ)) return new_type(TY_OBJ);
    if (match(TOK_NONE)) return new_type(TY_NONE);
    if (check(TOK_IDENT)) {
        Token *id = tok;
        tok = tok->next;
        Type *ty = new_type(TY_CLASS);
        ty->name = tok_ident_str(id);
        return ty;
    }
    parse_error(tok, "expected type name");
    return NULL;
}

static Type *parse_type(void) {
    Type *ty = NULL;
    if (match(TOK_LIST)) {
        ty = new_type(TY_LIST);
        if (match(TOK_OF) || match(TOK_AS)) {
            ty->elem_type = parse_type();
        } else {
            ty->elem_type = new_type(TY_OBJ);
        }
    } else if (match(TOK_DIC)) {
        ty = new_type(TY_DIC);
        if (match(TOK_OF) || match(TOK_AS)) {
            ty->key_type = parse_base_type();
            expect(TOK_COMMA, "',' in dictionary type");
            match(TOK_AS);
            ty->elem_type = parse_type();
        } else {
            ty->key_type = new_type(TY_STR);
            ty->elem_type = new_type(TY_OBJ);
        }
    } else {
        ty = parse_base_type();
    }

    if (match(TOK_OR)) {
        Type *u = new_type(TY_UNION);
        u->elem_type = ty;
        u->union_alt = parse_type();
        return u;
    }
    return ty;
}

static Node *parse_call_arg(Node *param) {
    bool expects_str = (param && param->ty && param->ty->kind == TY_STR);
    if (expects_str && !check(TOK_SEMI) && !check(TOK_COMMA) && !check(TOK_NEWLINE)) {
        bool is_existing_var = false;
        if (check(TOK_IDENT) &&
            (tok->next->kind == TOK_COMMA || tok->next->kind == TOK_SEMI ||
             tok->next->kind == TOK_NEWLINE || tok->next->kind == TOK_DOT)) {
            char *cand = tok_ident_str(tok);
            is_existing_var = is_declared_string_var(cand);
            free(cand);
        }
        if (!is_existing_var) {
            return parse_unquoted_string(tok->loc, tok->line, true);
        }
    }
    bool prev_in_args = parsing_call_args;
    parsing_call_args = true;
    Node *arg = parse_expr();
    parsing_call_args = prev_in_args;
    return arg;
}

static Node *parse_arg_list_for_rt(const char *rt_name) {
    Node *param = lookup_parser_func_params(rt_name);
    Node head = {0};
    Node *cur = &head;
    if (!check(TOK_SEMI) && !check(TOK_NEWLINE) && !check(TOK_EOF) && !check(TOK_DEDENT)) {
        do {
            cur = cur->next = parse_call_arg(param);
            if (param) param = param->next;
        } while (match(TOK_COMMA));
    }
    return head.next;
}

static Node *make_rt_call_node(const char *rt_name, Node *args, int line) {
    Node *ident = new_node(ND_IDENT, line);
    ident->name = strdup(rt_name);
    Node *call = new_node(ND_CALL, line);
    call->lhs = ident;
    call->args = args;
    return call;
}

static Node *make_gui_add_node(const char *container_var, const char *child_var, int line) {
    Node *c_arg = new_node(ND_IDENT, line);
    c_arg->name = strdup(container_var);
    Node *ch_arg = new_node(ND_IDENT, line);
    ch_arg->name = strdup(child_var);
    c_arg->next = ch_arg;
    return make_rt_call_node("rt_gui_add", c_arg, line);
}

static Node *make_gui_widget_arg(const char *widget_var, int line) {
    Node *w = new_node(ND_IDENT, line);
    w->name = strdup(widget_var);
    return w;
}

static const char *map_gui_widget_to_rt(const char *wname) {
    if (!wname) return NULL;
    if (strcmp(wname, "window") == 0)    return "rt_gui_window";
    if (strcmp(wname, "vbox") == 0)      return "rt_gui_vbox";
    if (strcmp(wname, "hbox") == 0)      return "rt_gui_hbox";
    if (strcmp(wname, "label") == 0)     return "rt_gui_label";
    if (strcmp(wname, "button") == 0)    return "rt_gui_button";
    if (strcmp(wname, "entry") == 0)     return "rt_gui_entry";
    if (strcmp(wname, "checkbox") == 0)  return "rt_gui_checkbox";
    if (strcmp(wname, "text_view") == 0) return "rt_gui_text_view";
    return NULL;
}

static bool is_gui_container_widget(const char *wname) {
    return wname && (strcmp(wname, "window") == 0 ||
                     strcmp(wname, "vbox") == 0 ||
                     strcmp(wname, "hbox") == 0);
}

static Node *parse_gui_control_clauses(const char *ctrl_var) {
    Node head = {0};
    Node *cur = &head;

    if (!check(TOK_INDENT)) return NULL;
    expect(TOK_INDENT, "indented control clauses");
    while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
        skip_newlines();
        if (check(TOK_DEDENT) || check(TOK_EOF)) break;
        int cline = tok->line;

        if (tok_is_word(tok, "on_click") || tok_is_word(tok, "on_toggle")) {
            bool is_toggle = tok_is_word(tok, "on_toggle");
            tok = tok->next;
            match(TOK_COMMA);
            Token *cb = expect(TOK_IDENT, "callback function name");
            expect_stmt_end();

            Node *w_arg = make_gui_widget_arg(ctrl_var, cline);
            Node *cb_arg = new_node(ND_IDENT, cline);
            cb_arg->name = tok_ident_str(cb);
            w_arg->next = cb_arg;

            cur = cur->next = make_rt_call_node(
                is_toggle ? "rt_gui_on_toggle" : "rt_gui_on_click",
                w_arg, cline
            );
        } else if (tok_is_word(tok, "text") && tok->next && tok->next->kind == TOK_IS) {
            tok = tok->next->next;
            Node *val = parse_unquoted_string(tok->loc, tok->line, false);
            expect_stmt_end();

            Node *w_arg = make_gui_widget_arg(ctrl_var, cline);
            w_arg->next = val;
            cur = cur->next = make_rt_call_node("rt_gui_set_text", w_arg, cline);
        } else if (tok_is_word(tok, "checked") && tok->next && tok->next->kind == TOK_IS) {
            tok = tok->next->next;
            Node *val = parse_expr();
            expect_stmt_end();

            Node *w_arg = make_gui_widget_arg(ctrl_var, cline);
            w_arg->next = val;
            cur = cur->next = make_rt_call_node("rt_gui_set_checked", w_arg, cline);
        } else {
            parse_error(tok, "unexpected clause inside control block");
        }
    }
    expect(TOK_DEDENT, "dedent after control clauses");
    return head.next;
}

static Node *parse_gui_container_block(const char *container_var, const char *wtype) {
    bool is_window = (strcmp(wtype, "window") == 0);
    Node head = {0};
    Node *cur = &head;
    Node *deferred_run = NULL;

    if (!check(TOK_INDENT)) return NULL;
    expect(TOK_INDENT, "indented GUI container children");
    while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
        skip_newlines();
        if (check(TOK_DEDENT) || check(TOK_EOF)) break;
        int child_line = tok->line;

        if (tok_is_word(tok, "gui") && tok->next && tok->next->kind == TOK_DOT &&
            tok->next->next && tok_is_word(tok->next->next, "run")) {
            tok = tok->next->next->next;
            expect_stmt_end();
            deferred_run = make_rt_call_node("rt_gui_run", make_gui_widget_arg(container_var, child_line), child_line);
            continue;
        }

        if (tok_is_word(tok, "gui") && tok->next && tok->next->kind == TOK_DOT &&
            tok->next->next && tok->next->next->kind == TOK_IDENT) {
            char *sub_w = tok_ident_str(tok->next->next);
            const char *sub_rt = map_gui_widget_to_rt(sub_w);
            if (sub_rt && is_gui_container_widget(sub_w)) {
                tok = tok->next->next->next;
                match(TOK_COMMA);
                Node *sub_args = parse_arg_list_for_rt(sub_rt);
                expect_stmt_end();

                char *sub_var = make_synth_gui_name(sub_w);
                register_parser_var(sub_var, TY_INT);

                Node *decl = new_node(ND_VAR_DECL, child_line);
                decl->name = sub_var;
                decl->ty = new_type(TY_INT);
                decl->rhs = make_rt_call_node(sub_rt, sub_args, child_line);
                cur = cur->next = decl;

                Node *nested = parse_gui_container_block(sub_var, sub_w);
                for (Node *nn = nested; nn; ) {
                    Node *nxt = nn->next;
                    nn->next = NULL;
                    cur = cur->next = nn;
                    nn = nxt;
                }

                cur = cur->next = make_gui_add_node(container_var, sub_var, child_line);
                free(sub_w);
                continue;
            }
            free(sub_w);
        }

        if (check(TOK_IDENT) && tok->next && tok->next->kind == TOK_AS &&
            tok->next->next && tok_is_word(tok->next->next, "gui") &&
            tok->next->next->next && tok->next->next->next->kind == TOK_DOT &&
            tok->next->next->next->next && tok->next->next->next->next->kind == TOK_IDENT) {
            char *ctrl_name = tok_ident_str(tok);
            char *w_kind = tok_ident_str(tok->next->next->next->next);
            const char *w_rt = map_gui_widget_to_rt(w_kind);
            if (w_rt) {
                tok = tok->next->next->next->next->next;
                match(TOK_COMMA);
                Node *w_args = parse_arg_list_for_rt(w_rt);
                expect_stmt_end();

                register_parser_var(ctrl_name, TY_INT);
                Node *decl = new_node(ND_VAR_DECL, child_line);
                decl->name = ctrl_name;
                decl->ty = new_type(TY_INT);
                decl->rhs = make_rt_call_node(w_rt, w_args, child_line);
                cur = cur->next = decl;

                Node *clauses = parse_gui_control_clauses(ctrl_name);
                for (Node *cl = clauses; cl; ) {
                    Node *nxt = cl->next;
                    cl->next = NULL;
                    cur = cur->next = cl;
                    cl = nxt;
                }

                cur = cur->next = make_gui_add_node(container_var, ctrl_name, child_line);
                free(w_kind);
                continue;
            }
            free(ctrl_name);
            free(w_kind);
        }

        Node *st = parse_stmt();
        for (Node *sn = st; sn; ) {
            Node *nxt = sn->next;
            sn->next = NULL;
            cur = cur->next = sn;
            sn = nxt;
        }
    }
    expect(TOK_DEDENT, "dedent after GUI container");

    if (is_window && deferred_run) {
        cur = cur->next = deferred_run;
    }
    return head.next;
}

static Node *parse_primary(void) {
    int line = tok->line;

    if (match(TOK_LPAREN)) {
        bool prev_in_args = parsing_call_args;
        parsing_call_args = false;
        Node *e = parse_expr();
        parsing_call_args = prev_in_args;
        expect(TOK_RPAREN, "')'");
        return e;
    }
    if (check(TOK_INT)) {
        Node *n = new_node(ND_LITERAL, line);
        n->ty = new_type(TY_INT);
        n->int_val = tok->int_val;
        tok = tok->next;
        return n;
    }
    if (check(TOK_FLOAT)) {
        Node *n = new_node(ND_LITERAL, line);
        n->ty = new_type(TY_FLOAT);
        n->float_val = tok->float_val;
        tok = tok->next;
        return n;
    }
    if (check(TOK_BOOL)) {
        Node *n = new_node(ND_LITERAL, line);
        n->ty = new_type(TY_BOOL);
        n->bool_val = tok->bool_val;
        tok = tok->next;
        return n;
    }
    if (check(TOK_STR_CHUNK)) {
        Node *n = new_node(ND_LITERAL, line);
        n->ty = new_type(TY_STR);
        n->str_val = tok->str_val ? tok->str_val : strdup("");
        tok = tok->next;
        return n;
    }
    if (match(TOK_NONE)) {
        Node *n = new_node(ND_LITERAL, line);
        n->ty = new_type(TY_NONE);
        return n;
    }
    if (match(TOK_INPUT)) {
        Node *n = new_node(ND_INPUT, line);
        if (match(TOK_AS)) {
            n->ty = parse_type();
        } else {
            n->ty = new_type(TY_STR);
        }
        if (!check(TOK_SEMI) && !check(TOK_NEWLINE) && !check(TOK_EOF)) {
            n->lhs = parse_unquoted_string(tok->loc, tok->line, false);
        }
        return n;
    }
    if (match(TOK_GET)) {
        expect(TOK_AS, "'as' after get");
        bool prev_in_args = parsing_call_args;
        parsing_call_args = true;
        Node *target = parse_primary();
        parsing_call_args = prev_in_args;
        expect(TOK_COMMA, "',' in get expression");
        Node *def_val = parse_expr();
        Node *n = new_node(ND_DIC_GET, line);
        n->lhs = target;
        n->rhs = def_val;
        return n;
    }
    if (match(TOK_WAITING)) {
        Node *n = new_node(ND_WAITING, line);
        if (check(TOK_ASYNC) && tok->next->kind == TOK_DOT &&
            tok->next->next->kind == TOK_IDENT &&
            tok->next->next->len == 6 && strncmp(tok->next->next->loc, "gather", 6) == 0) {
            tok = tok->next->next->next;
            skip_newlines();
            expect(TOK_INDENT, "indented calls for async.gather");
            Node *g = new_node(ND_GATHER, line);
            Node head = {0};
            Node *cur = &head;
            while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
                cur = cur->next = parse_expr();
                match(TOK_SEMI);
                match(TOK_COMMA);
                skip_newlines();
            }
            expect(TOK_DEDENT, "dedent after async.gather");
            g->args = head.next;
            n->lhs = g;
            return n;
        }
        n->lhs = parse_expr();
        return n;
    }

    if (check(TOK_IDENT) || check(TOK_ASYNC)) {
        Token *id = tok;
        tok = tok->next;
        Node *n = new_node(ND_IDENT, line);
        n->name = tok_ident_str(id);

        while (match(TOK_DOT)) {
            if (check(TOK_INT)) {
                Token *idx_tok = tok;
                tok = tok->next;
                Node *lit_idx = new_node(ND_LITERAL, idx_tok->line);
                lit_idx->ty = new_type(TY_INT);
                lit_idx->int_val = idx_tok->int_val;

                Node *ix = new_node(ND_INDEX, idx_tok->line);
                ix->lhs = n;
                ix->rhs = lit_idx;
                TypeKind ek = (n->kind == ND_IDENT) ? lookup_parser_list_elem(n->name) : TY_INT;
                ix->ty = new_type(ek);
                n = ix;
            } else {
                Token *mem = expect(TOK_IDENT, "member or index identifier after '.'");
                char *mem_name = tok_ident_str(mem);
                bool is_len_prop = (strcmp(mem_name, "len") == 0);

                if (!is_len_prop && n->kind == ND_IDENT && is_declared_list_var(n->name)) {
                    Node *var_idx = new_node(ND_IDENT, mem->line);
                    var_idx->name = mem_name;
                    var_idx->ty = new_type(TY_INT);

                    Node *ix = new_node(ND_INDEX, mem->line);
                    ix->lhs = n;
                    ix->rhs = var_idx;
                    ix->ty = new_type(lookup_parser_list_elem(n->name));
                    n = ix;
                } else {
                    Node *m = new_node(ND_MEMBER, mem->line);
                    m->lhs = n;
                    m->member = mem_name;
                    n = m;
                }
            }
        }

        if (match(TOK_AS)) {
            n->ty = parse_type();
            if (match(TOK_IS)) {
                Node *call = new_node(ND_CALL, line);
                call->lhs = n;
                call->args = parse_expr();
                return call;
            }
        }

        if (!parsing_call_args && match(TOK_COMMA)) {
            Node *call = new_node(ND_CALL, line);
            call->lhs = n;
            const char *callee = (n->kind == ND_IDENT) ? n->name : n->member;
            Node *param = lookup_parser_func_params(callee);

            Node head = {0};
            Node *cur = &head;
            do {
                cur = cur->next = parse_call_arg(param);
                if (param) param = param->next;
            } while (match(TOK_COMMA));
            call->args = head.next;
            return call;
        }

        if (!parsing_call_args && !check(TOK_IS) && !check(TOK_AS) &&
            (check(TOK_SEMI) || check(TOK_NEWLINE) || check(TOK_EOF) ||
             check(TOK_COMMA) || check(TOK_RPAREN) || check(TOK_INTERP_CLOSE))) {
            const char *bare_callee = (n->kind == ND_IDENT) ? n->name :
                                      (n->kind == ND_MEMBER ? n->member : NULL);
            if (bare_callee && has_parser_func(bare_callee) &&
                lookup_parser_func_params(bare_callee) == NULL &&
                (n->kind == ND_MEMBER || !is_declared_var(bare_callee))) {
                Node *call = new_node(ND_CALL, line);
                call->lhs = n;
                return call;
            }
        }
        return n;
    }

    parse_error(tok, "unexpected token in expression");
    return NULL;
}

static Node *parse_unary(void) {
    if (check(TOK_NOT) || check(TOK_MINUS)) {
        TokenKind op = tok->kind;
        int line = tok->line;
        tok = tok->next;
        Node *un = new_node(ND_UNARY, line);
        un->int_val = op;
        un->lhs = parse_unary();
        return un;
    }
    return parse_primary();
}

static Node *parse_mul(void) {
    Node *n = parse_unary();
    while (check(TOK_STAR) || check(TOK_BSLASH) || check(TOK_MOD)) {
        TokenKind op = tok->kind;
        int line = tok->line;
        tok = tok->next;
        Node *bin = new_node(ND_BINARY, line);
        bin->int_val = op;
        bin->lhs = n;
        bin->rhs = parse_unary();
        n = bin;
    }
    return n;
}

static Node *parse_add(void) {
    Node *n = parse_mul();
    while (check(TOK_PLUS) || check(TOK_MINUS)) {
        TokenKind op = tok->kind;
        int line = tok->line;
        tok = tok->next;
        Node *bin = new_node(ND_BINARY, line);
        bin->int_val = op;
        bin->lhs = n;
        bin->rhs = parse_mul();
        n = bin;
    }
    return n;
}

static Node *parse_rel(void) {
    Node *n = parse_add();
    while (check(TOK_EQ) || check(TOK_NEQ) || check(TOK_LT) ||
           check(TOK_GT) || check(TOK_LTE) || check(TOK_GTE) || check(TOK_IN)) {
        TokenKind op = tok->kind;
        int line = tok->line;
        tok = tok->next;
        Node *bin = new_node(ND_BINARY, line);
        bin->int_val = op;
        bin->lhs = n;
        if (op == TOK_IN) {
            Node head = {0};
            Node *cur = &head;
            do {
                if (check(TOK_IDENT)) {
                    const char *loc = tok->loc;
                    int l = tok->line;
                    cur = cur->next = parse_unquoted_string(loc, l, true);
                } else {
                    cur = cur->next = parse_add();
                }
            } while (match(TOK_COMMA));
            Node *list = new_node(ND_LIST_LIT, line);
            list->args = head.next;
            bin->rhs = list;
        } else {
            bin->rhs = parse_add();
        }
        n = bin;
    }
    return n;
}

static Node *parse_logical_and(void) {
    Node *n = parse_rel();
    while (check(TOK_AND)) {
        int line = tok->line;
        tok = tok->next;
        Node *bin = new_node(ND_BINARY, line);
        bin->int_val = TOK_AND;
        bin->lhs = n;
        bin->rhs = parse_rel();
        n = bin;
    }
    return n;
}

static Node *parse_logical_or(void) {
    Node *n = parse_logical_and();
    while (check(TOK_OR)) {
        int line = tok->line;
        tok = tok->next;
        Node *bin = new_node(ND_BINARY, line);
        bin->int_val = TOK_OR;
        bin->lhs = n;
        bin->rhs = parse_logical_and();
        n = bin;
    }
    return n;
}

static Node *parse_expr(void) {
    return parse_logical_or();
}

static Node *parse_body_section(void) {
    expect(TOK_BODY, "'body'");
    skip_newlines();
    return parse_block_suite();
}

static Node *parse_optional_body_suite(void) {
    expect(TOK_INDENT, "indented block");
    if (check(TOK_BODY)) {
        Node *b = parse_body_section();
        expect(TOK_DEDENT, "dedent after body");
        return b;
    }
    Node head = {0};
    Node *cur = &head;
    while (!check(TOK_DEDENT) && !check(TOK_EOF) && !check(TOK_END)) {
        skip_newlines();
        if (check(TOK_DEDENT) || check(TOK_EOF) || check(TOK_END)) break;
        cur = cur->next = parse_stmt();
    }
    expect(TOK_DEDENT, "dedent after block");
    return head.next;
}

static Node *parse_block_suite(void) {
    expect(TOK_INDENT, "indented block");
    Node head = {0};
    Node *cur = &head;
    while (!check(TOK_DEDENT) && !check(TOK_EOF) && !check(TOK_END)) {
        skip_newlines();
        if (check(TOK_DEDENT) || check(TOK_EOF) || check(TOK_END)) break;
        cur = cur->next = parse_stmt();
    }
    expect(TOK_DEDENT, "dedent at end of block");
    return head.next;
}

static Node *parse_func_decl(bool is_async) {
    int line = tok->line;
    expect(TOK_FUNCTION, "'function'");
    Token *name_tok = expect(TOK_IDENT, "function name");
    expect_stmt_end();

    Node *fn = new_node(ND_FUNC_DECL, line);
    fn->name = tok_ident_str(name_tok);
    fn->is_async = is_async;

    expect(TOK_INDENT, "indented function sections");
    if (match(TOK_PARAMS)) {
        if (match(TOK_COMMA)) {
            expect(TOK_RETURNS, "'returns'");
            fn->ty = parse_type();
            expect_stmt_end();
        } else {
            skip_newlines();
            expect(TOK_INDENT, "indented params list");
            Node head = {0};
            Node *cur = &head;
            while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
                if (match(TOK_RETURNS)) {
                    fn->ty = parse_type();
                    match(TOK_SEMI);
                    skip_newlines();
                    break;
                }
                Token *p_id = expect(TOK_IDENT, "parameter name");
                expect(TOK_AS, "'as' in parameter declaration");
                Type *p_ty = parse_type();
                Node *param = new_node(ND_VAR_DECL, p_id->line);
                param->name = tok_ident_str(p_id);
                param->ty = p_ty;
                register_parser_var_full(param->name, p_ty->kind,
                    p_ty->elem_type ? p_ty->elem_type->kind : TY_INT);

                if (match(TOK_IS)) {
                    param->rhs = (p_ty->kind == TY_STR && !check(TOK_INPUT))
                        ? parse_unquoted_string(tok->loc, tok->line, true)
                        : parse_expr();
                }
                cur = cur->next = param;
                match(TOK_COMMA);
                match(TOK_SEMI);
                skip_newlines();
            }
            expect(TOK_DEDENT, "dedent after params");
            fn->params = head.next;
        }
    }

    if (!fn->ty) fn->ty = new_type(TY_NONE);
    register_parser_func(fn->name, fn->params);

    fn->body = parse_body_section();
    expect(TOK_DEDENT, "dedent after function");
    return fn;
}

static bool starts_with_declared_var_expr(void) {
    if (!check(TOK_IDENT)) return false;
    if (tok->next->kind == TOK_SEMI || tok->next->kind == TOK_NEWLINE || tok->next->kind == TOK_DOT) {
        char *cand = tok_ident_str(tok);
        bool ok = is_declared_var(cand);
        free(cand);
        return ok;
    }
    return false;
}

static bool is_declared_func_call(void) {
    if (!check(TOK_IDENT)) return false;
    Token *t = tok;
    if (t->next->kind == TOK_COMMA || t->next->kind == TOK_SEMI || t->next->kind == TOK_NEWLINE) {
        char *fn = tok_ident_str(t);
        bool ok = has_parser_func(fn);
        free(fn);
        return ok;
    }
    if (t->next->kind == TOK_DOT && t->next->next->kind == TOK_IDENT &&
        (t->next->next->next->kind == TOK_COMMA ||
         t->next->next->next->kind == TOK_SEMI ||
         t->next->next->next->kind == TOK_NEWLINE)) {
        char *fn = tok_ident_str(t->next->next);
        bool ok = has_parser_func(fn);
        free(fn);
        return ok;
    }
    return false;
}

static Node *parse_stmt(void) {
    int line = tok->line;

    if (match(TOK_ASYNC)) {
        return parse_func_decl(true);
    }
    if (check(TOK_FUNCTION)) {
        return parse_func_decl(false);
    }

    if (match(TOK_BREAK)) {
        expect_stmt_end();
        return new_node(ND_BREAK, line);
    }

    if (match(TOK_CONTINUE)) {
        expect_stmt_end();
        return new_node(ND_CONTINUE, line);
    }

    if (match(TOK_RAISE)) {
        Node *n = new_node(ND_RAISE, line);
        if (!check(TOK_SEMI) && !check(TOK_NEWLINE) && !check(TOK_EOF)) {
            Token *exc = expect(TOK_IDENT, "exception name after 'raise'");
            n->name = tok_ident_str(exc);
            if (match(TOK_COMMA)) {
                n->lhs = parse_unquoted_string(tok->loc, tok->line, false);
            }
        }
        expect_stmt_end();
        return n;
    }

    if (match(TOK_IF)) {
        Node *root = new_node(ND_IF, line);
        root->cond = parse_expr();
        expect_stmt_end();
        root->body = parse_optional_body_suite();

        Node *tail = root;
        while (check(TOK_OR) && tok->next->kind == TOK_IF) {
            int elif_line = tok->line;
            tok = tok->next->next;
            Node *elif_node = new_node(ND_IF, elif_line);
            elif_node->cond = parse_expr();
            expect_stmt_end();
            elif_node->body = parse_optional_body_suite();
            tail->els = elif_node;
            tail = elif_node;
        }

        if (match(TOK_ELSE)) {
            expect_stmt_end();
            tail->els = parse_optional_body_suite();
        }
        return root;
    }

    if (match(TOK_LOOP)) {
        Node *n = new_node(ND_LOOP, line);
        if (check(TOK_SEMI) || check(TOK_NEWLINE)) {
            n->loop_kind = LOOP_FOREVER;
            expect_stmt_end();
            n->body = parse_optional_body_suite();
            return n;
        }

        if (match(TOK_WHILE)) {
            n->loop_kind = LOOP_WHILE;
            n->cond = parse_expr();
            expect_stmt_end();
            n->body = parse_optional_body_suite();
            return n;
        }

        Token *var = expect(TOK_IDENT, "loop variable");
        expect(TOK_IN, "'in'");
        n->name = tok_ident_str(var);
        Node *first = parse_expr();

        if (match(TOK_TO)) {
            n->loop_kind = LOOP_RANGE;
            n->lhs = first;
            n->rhs = parse_expr();
            if (match(TOK_COMMA)) {
                expect(TOK_STEP, "'step' after ',' in range loop");
                n->step = parse_expr();
            }
            n->ty = new_type(TY_INT);
            register_parser_var(n->name, TY_INT);
        } else {
            n->loop_kind = LOOP_LIST;
            n->cond = first;
            TypeKind elem_k = TY_INT;
            if (first->kind == ND_IDENT) {
                elem_k = lookup_parser_list_elem(first->name);
            }
            n->ty = new_type(elem_k);
            register_parser_var(n->name, elem_k);
        }

        expect_stmt_end();
        n->body = parse_optional_body_suite();
        return n;
    }

    if (match(TOK_SELECT)) {
        expect(TOK_COMMA, "',' after select");
        Node *target = parse_expr();
        expect_stmt_end();
        Node *sel = new_node(ND_SELECT, line);
        sel->cond = target;

        expect(TOK_INDENT, "indented opt branches");
        Node head = {0};
        Node *cur = &head;
        while (match(TOK_OPT)) {
            Node *opt = new_node(ND_OPT, tok->line);
            if (match(TOK_DEFAULT)) {
                opt->is_default = true;
            } else {
                Node phead = {0};
                Node *pcur = &phead;
                while (!check(TOK_COLON) && !check(TOK_SEMI) && !check(TOK_NEWLINE)) {
                    Node *pat = new_node(ND_IDENT, tok->line);
                    if (match(TOK_NULL)) {
                        pat->name = strdup("_");
                    } else {
                        Token *k = expect(TOK_IDENT, "pattern identifier");
                        pat->name = tok_ident_str(k);
                        if (match(TOK_IS)) {
                            if (check(TOK_IDENT) && tok->next->kind == TOK_AS) {
                                Token *bind = tok;
                                tok = tok->next->next;
                                pat->rhs = new_node(ND_IDENT, bind->line);
                                pat->rhs->name = tok_ident_str(bind);
                                pat->rhs->ty = parse_type();
                                register_parser_var(pat->rhs->name, pat->rhs->ty->kind);
                            } else if (check(TOK_IDENT) &&
                                       (tok->next->kind == TOK_COMMA || tok->next->kind == TOK_SEMI)) {
                                pat->rhs = parse_unquoted_string(tok->loc, tok->line, true);
                            } else {
                                pat->rhs = parse_primary();
                            }
                        }
                    }
                    pcur = pcur->next = pat;
                    if (!match(TOK_COMMA)) break;
                }
                opt->params = phead.next;
                if (match(TOK_COLON)) {
                    expect(TOK_IF, "'if' guard after ':'");
                    opt->cond = parse_expr();
                }
            }
            expect_stmt_end();
            opt->body = parse_block_suite();
            cur = cur->next = opt;
        }
        expect(TOK_DEDENT, "dedent after select");
        sel->cases = head.next;
        return sel;
    }

    if (match(TOK_TRY)) {
        expect_stmt_end();
        Node *n = new_node(ND_TRY, line);
        n->body = parse_block_suite();
        expect(TOK_EXCEPTION, "'exception'");
        Token *exc = expect(TOK_IDENT, "exception type");
        n->name = tok_ident_str(exc);
        register_parser_var("error_message", TY_STR);
        expect_stmt_end();
        n->els = parse_block_suite();
        return n;
    }

    if (match(TOK_APPEND)) {
        Node *val = parse_expr();
        expect(TOK_TO, "'to'");
        Token *list_id = expect(TOK_IDENT, "list identifier");
        expect_stmt_end();
        Node *n = new_node(ND_APPEND, line);
        n->lhs = val;
        n->name = tok_ident_str(list_id);
        return n;
    }

    if (match(TOK_RETURN)) {
        Node *n = new_node(ND_RETURN, line);
        if (match(TOK_AS)) {
            n->ty = parse_type();
            match(TOK_IS);
            if (n->ty->kind == TY_STR) {
                n->lhs = parse_unquoted_string(tok->loc, tok->line, false);
                expect_stmt_end();
                return n;
            }
        }
        if (!check(TOK_SEMI) && !check(TOK_NEWLINE)) {
            n->lhs = parse_expr();
        }
        expect_stmt_end();
        return n;
    }

    if (match(TOK_PRINT)) {
        Node *n = new_node(ND_PRINT, line);
        if (match(TOK_NEWLINE)) {
            expect(TOK_INDENT, "indented print expression");
            if (starts_with_declared_var_expr()) {
                n->lhs = parse_expr();
            } else {
                n->lhs = parse_unquoted_string(tok->loc, tok->line, false);
            }
            expect_stmt_end();
            expect(TOK_DEDENT, "dedent after print");
            return n;
        }
        match(TOK_COMMA);
        if (starts_with_declared_var_expr()) {
            n->lhs = parse_expr();
        } else {
            n->lhs = parse_unquoted_string(tok->loc, tok->line, false);
        }
        expect_stmt_end();
        return n;
    }

    /* Standalone indented GUI container: gui.window, ...; / gui.vbox, ...; / gui.hbox, ...; */
    if (tok_is_word(tok, "gui") && tok->next && tok->next->kind == TOK_DOT &&
        tok->next->next && tok->next->next->kind == TOK_IDENT) {
        char *w_kind = tok_ident_str(tok->next->next);
        const char *w_rt = map_gui_widget_to_rt(w_kind);
        if (w_rt && is_gui_container_widget(w_kind) && check(TOK_IDENT)) {
            Token *save_tok = tok;
            tok = tok->next->next->next;
            match(TOK_COMMA);
            Node *w_args = parse_arg_list_for_rt(w_rt);
            if (check(TOK_SEMI) && tok->next && tok->next->kind == TOK_NEWLINE &&
                tok->next->next && tok->next->next->kind == TOK_INDENT) {
                expect_stmt_end();
                char *cvar = make_synth_gui_name(w_kind);
                register_parser_var(cvar, TY_INT);

                Node *decl = new_node(ND_VAR_DECL, line);
                decl->name = cvar;
                decl->ty = new_type(TY_INT);
                decl->rhs = make_rt_call_node(w_rt, w_args, line);

                Node *children = parse_gui_container_block(cvar, w_kind);
                decl->next = children;
                free(w_kind);
                return decl;
            }
            tok = save_tok;
        }
        free(w_kind);
    }

    if (check(TOK_IDENT)) {
        Token *id = tok;
        if (id->next->kind == TOK_AS) {
            /* Named GUI control: name as gui.<widget>, ...; */
            if (id->next->next && tok_is_word(id->next->next, "gui") &&
                id->next->next->next && id->next->next->next->kind == TOK_DOT &&
                id->next->next->next->next && id->next->next->next->next->kind == TOK_IDENT) {
                char *w_kind = tok_ident_str(id->next->next->next->next);
                const char *w_rt = map_gui_widget_to_rt(w_kind);
                if (w_rt) {
                    char *ctrl_name = tok_ident_str(id);
                    tok = id->next->next->next->next->next;
                    match(TOK_COMMA);
                    Node *w_args = parse_arg_list_for_rt(w_rt);
                    expect_stmt_end();

                    register_parser_var(ctrl_name, TY_INT);
                    Node *decl = new_node(ND_VAR_DECL, line);
                    decl->name = ctrl_name;
                    decl->ty = new_type(TY_INT);
                    decl->rhs = make_rt_call_node(w_rt, w_args, line);

                    Node *clauses = parse_gui_control_clauses(ctrl_name);
                    decl->next = clauses;
                    free(w_kind);
                    return decl;
                }
                free(w_kind);
            }

            tok = id->next->next;

            if (match(TOK_CLASS)) {
                expect_stmt_end();
                Node *cls = new_node(ND_CLASS_DECL, line);
                cls->name = tok_ident_str(id);
                expect(TOK_INDENT, "indented class body");
                cls->body = parse_body_section();
                expect(TOK_DEDENT, "dedent after class");
                return cls;
            }

            if (match(TOK_LIST)) {
                Type *lty = new_type(TY_LIST);
                if (match(TOK_OF) || match(TOK_AS)) {
                    lty->elem_type = parse_type();
                }

                expect(TOK_IS, "'is' in list declaration");
                Node *decl = new_node(ND_VAR_DECL, line);
                decl->name = tok_ident_str(id);
                Node *lit = new_node(ND_LIST_LIT, line);

                if (match(TOK_EMPTY)) {
                    expect(TOK_AS, "'as' after empty");
                    lty->elem_type = parse_base_type();
                    lit->is_empty = true;
                    expect_stmt_end();
                } else if (check(TOK_WAITING) || is_declared_func_call()) {
                    bool had_block = check(TOK_WAITING);
                    decl->ty = lty;
                    decl->rhs = parse_expr();
                    register_parser_var_full(decl->name, TY_LIST,
                        lty->elem_type ? lty->elem_type->kind : TY_INT);
                    if (!had_block || check(TOK_SEMI) || check(TOK_NEWLINE)) {
                        expect_stmt_end();
                    }
                    return decl;
                } else {
                    Token *scan = tok;
                    while (scan && scan->kind != TOK_AS && scan->kind != TOK_NEWLINE && scan->kind != TOK_SEMI) {
                        scan = scan->next;
                    }
                    bool is_str_list = (scan && scan->kind == TOK_AS && scan->next->kind == TOK_TYPE_STR) ||
                                       (lty->elem_type && lty->elem_type->kind == TY_STR);

                    Node head = {0};
                    Node *cur = &head;
                    do {
                        if (is_str_list && check(TOK_IDENT)) {
                            cur = cur->next = parse_unquoted_string(tok->loc, tok->line, true);
                        } else {
                            cur = cur->next = parse_expr();
                        }
                    } while (match(TOK_COMMA));
                    if (match(TOK_AS)) {
                        lty->elem_type = parse_base_type();
                    } else if (!lty->elem_type) {
                        lty->elem_type = new_type(TY_OBJ);
                    }
                    lit->args = head.next;
                    expect_stmt_end();
                }
                lit->ty = lty;
                decl->ty = lty;
                decl->rhs = lit;
                register_parser_var_full(decl->name, TY_LIST,
                    lty->elem_type ? lty->elem_type->kind : TY_INT);
                return decl;
            }

            if (match(TOK_DIC)) {
                expect_stmt_end();
                Node *decl = new_node(ND_VAR_DECL, line);
                decl->name = tok_ident_str(id);
                Type *dty = new_type(TY_DIC);
                dty->key_type = new_type(TY_STR);
                dty->elem_type = new_type(TY_OBJ);
                decl->ty = dty;
                register_parser_var(decl->name, TY_DIC);

                Node *dlit = new_node(ND_DIC_LIT, line);
                dlit->ty = dty;
                expect(TOK_INDENT, "indented dictionary entries");
                Node head = {0};
                Node *cur = &head;
                while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
                    Token *k = expect(TOK_IDENT, "dictionary key");
                    expect(TOK_IS, "'is' after dictionary key");
                    Node *entry = new_node(ND_VAR_DECL, k->line);
                    entry->name = tok_ident_str(k);
                    const char *val_loc = tok->loc;
                    int val_line = tok->line;
                    Token *scan = tok;
                    while (scan && scan->kind != TOK_AS && scan->kind != TOK_NEWLINE) {
                        scan = scan->next;
                    }
                    if (scan && scan->kind == TOK_AS && scan->next->kind == TOK_TYPE_STR) {
                        char *raw = strndup(val_loc, (size_t)(scan->loc - val_loc));
                        entry->rhs = parse_unquoted_string(raw, val_line, true);
                        while (tok && tok->kind != TOK_AS) tok = tok->next;
                    } else {
                        entry->rhs = parse_expr();
                    }
                    expect(TOK_AS, "'as' type on dictionary entry");
                    entry->ty = parse_base_type();
                    cur = cur->next = entry;
                    match(TOK_COMMA);
                    match(TOK_SEMI);
                    skip_newlines();
                }
                expect(TOK_DEDENT, "dedent after dictionary");
                dlit->args = head.next;
                decl->rhs = dlit;
                return decl;
            }

            Type *vty = parse_type();
            expect(TOK_IS, "'is' in variable declaration");
            Node *decl = new_node(ND_VAR_DECL, line);
            decl->name = tok_ident_str(id);
            decl->ty = vty;
            register_parser_var(decl->name, vty->kind);

            if (check(TOK_INPUT)) {
                decl->rhs = parse_primary();
                decl->rhs->ty = vty;
            } else if (vty->kind == TY_STR && !is_declared_func_call() && !starts_with_declared_var_expr()) {
                decl->rhs = parse_unquoted_string(tok->loc, tok->line, false);
            } else {
                decl->rhs = parse_expr();
            }
            expect_stmt_end();
            return decl;
        }
    }

    Node *lhs = parse_expr();
    if (match(TOK_IS)) {
        if (lhs && lhs->kind == ND_MEMBER && lhs->lhs && lhs->lhs->kind == ND_IDENT) {
            if (strcmp(lhs->member, "text") == 0) {
                Node *rhs = parse_unquoted_string(tok->loc, tok->line, false);
                expect_stmt_end();
                Node *w_arg = make_gui_widget_arg(lhs->lhs->name, line);
                w_arg->next = rhs;
                return make_rt_call_node("rt_gui_set_text", w_arg, line);
            }
            if (strcmp(lhs->member, "checked") == 0) {
                Node *rhs = parse_expr();
                expect_stmt_end();
                Node *w_arg = make_gui_widget_arg(lhs->lhs->name, line);
                w_arg->next = rhs;
                return make_rt_call_node("rt_gui_set_checked", w_arg, line);
            }
        }
        Node *asg = new_node(ND_ASSIGN, line);
        asg->lhs = lhs;
        asg->rhs = parse_expr();
        expect_stmt_end();
        return asg;
    }

    expect_stmt_end();
    return lhs;
}

Node *parse_with_path(Token *tokens, Node *preloaded_decls, const char *filename) {
    current_parse_file = filename;
    p_func_count = 0;
    p_var_count = 0;
    gui_synth_id = 0;
    parsing_call_args = false;
    register_stdlib_builtins();
    tok = tokens;
    skip_newlines();

    Node *prog = new_node(ND_PROGRAM, 1);
    Node head = {0};
    Node *cur = &head;

    if (match(TOK_IMPORTS)) {
        if (match(TOK_SEMI)) {
            skip_newlines();
            expect(TOK_INDENT, "indented imports");
            while (!check(TOK_DEDENT) && !check(TOK_EOF)) {
                Token *m = expect_module_name();
                Node *imp = new_node(ND_IMPORTS, m->line);
                imp->name = tok_ident_str(m);
                cur = cur->next = imp;
                match(TOK_SEMI);
                match(TOK_COMMA);
                skip_newlines();
            }
            expect(TOK_DEDENT, "dedent after imports");
        } else if (match(TOK_COMMA)) {
            Token *m = expect_module_name();
            Node *imp = new_node(ND_IMPORTS, m->line);
            imp->name = tok_ident_str(m);
            cur = cur->next = imp;
            expect_stmt_end();
        }
    }

    if (preloaded_decls) {
        register_preloaded_ast(preloaded_decls);
        cur->next = preloaded_decls;
        while (cur->next) cur = cur->next;
    }

    expect(TOK_START, "'start' block");
    expect_stmt_end();
    expect(TOK_INDENT, "indented program body");

    while (!check(TOK_DEDENT) && !check(TOK_EOF) && !check(TOK_END)) {
        skip_newlines();
        if (check(TOK_DEDENT) || check(TOK_EOF) || check(TOK_END)) break;
        Node *st = parse_stmt();
        while (st) {
            Node *nxt = st->next;
            st->next = NULL;
            cur = cur->next = st;
            st = nxt;
        }
    }

    match(TOK_DEDENT);
    expect(TOK_END, "'end' keyword");
    prog->body = head.next;
    return prog;
}

Node *parse_with_preloaded(Token *tokens, Node *preloaded_decls) {
    return parse_with_path(tokens, preloaded_decls, NULL);
}

Node *parse(Token *tokens) {
    return parse_with_path(tokens, NULL, NULL);
}
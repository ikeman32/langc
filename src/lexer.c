#define _POSIX_C_SOURCE 200809L
#include "lang.h"
#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INDENT_DEPTH 128

static Token *new_tok(TokenKind kind, const char *loc, int len, int line) {
    Token *t = calloc(1, sizeof(Token));
    if (!t) {
        perror("calloc");
        exit(1);
    }
    t->kind = kind;
    t->loc = loc;
    t->len = len;
    t->line = line;
    return t;
}

static void lex_err(const char *file, int line, const char *fmt, const char *arg) {
    const char *f = file ? file : "<input>";
    if (arg) {
        fprintf(stderr, "%s:%d: lex error: ", f, line);
        fprintf(stderr, fmt, arg);
        fprintf(stderr, "\n");
    } else {
        fprintf(stderr, "%s:%d: lex error: %s\n", f, line, fmt);
    }
    exit(1);
}

static void skip_to_eol(const char **p) {
    while (**p && **p != '\n') {
        (*p)++;
    }
}

static void skip_single_line_comment(const char **p) {
    /* Advance past opening " */
    (*p)++;
    while (**p && **p != '"' && **p != '\n') {
        (*p)++;
    }
    if (**p == '"') {
        (*p)++;
    }
}

static void skip_multi_line_comment(const char **p, int *line) {
    /* Advance past opening "" */
    *p += 2;
    while (**p) {
        if ((*p)[0] == '"' && (*p)[1] == '"') {
            *p += 2;
            return;
        }
        if (**p == '\n') {
            (*line)++;
        }
        (*p)++;
    }
}

static void skip_any_leading_comment(const char **p, int *line) {
    while (1) {
        if (**p == '#') {
            skip_to_eol(p);
        } else if ((*p)[0] == '"' && (*p)[1] == '"') {
            skip_multi_line_comment(p, line);
        } else if (**p == '"') {
            skip_single_line_comment(p);
        } else {
            break;
        }
        while (**p == ' ' || **p == '\t') {
            (*p)++;
        }
    }
}

static bool match_kw(const char *p, size_t len, const char *kw) {
    return strlen(kw) == len && strncmp(p, kw, len) == 0;
}

static TokenKind classify_ident(const char *p, size_t len, bool *out_bool, bool *out_bool_val) {
    if (match_kw(p, len, "imports"))     return TOK_IMPORTS;
    if (match_kw(p, len, "start"))       return TOK_START;
    if (match_kw(p, len, "end"))         return TOK_END;
    if (match_kw(p, len, "function"))    return TOK_FUNCTION;
    if (match_kw(p, len, "async"))       return TOK_ASYNC;
    if (match_kw(p, len, "params"))      return TOK_PARAMS;
    if (match_kw(p, len, "returns"))     return TOK_RETURNS;
    if (match_kw(p, len, "body"))        return TOK_BODY;
    if (match_kw(p, len, "as"))          return TOK_AS;
    if (match_kw(p, len, "is"))          return TOK_IS;
    if (match_kw(p, len, "class"))       return TOK_CLASS;
    if (match_kw(p, len, "list"))        return TOK_LIST;
    if (match_kw(p, len, "dic"))         return TOK_DIC;
    if (match_kw(p, len, "of"))          return TOK_OF;
    if (match_kw(p, len, "empty"))       return TOK_EMPTY;
    if (match_kw(p, len, "input"))       return TOK_INPUT;
    if (match_kw(p, len, "get"))         return TOK_GET;
    if (match_kw(p, len, "waiting"))     return TOK_WAITING;
    if (match_kw(p, len, "if"))          return TOK_IF;
    if (match_kw(p, len, "else"))        return TOK_ELSE;
    if (match_kw(p, len, "or"))          return TOK_OR;
    if (match_kw(p, len, "and"))         return TOK_AND;
    if (match_kw(p, len, "not"))         return TOK_NOT;
    if (match_kw(p, len, "in"))          return TOK_IN;
    if (match_kw(p, len, "loop"))        return TOK_LOOP;
    if (match_kw(p, len, "while"))       return TOK_WHILE;
    if (match_kw(p, len, "to"))          return TOK_TO;
    if (match_kw(p, len, "step"))        return TOK_STEP;
    if (match_kw(p, len, "break"))       return TOK_BREAK;
    if (match_kw(p, len, "continue"))    return TOK_CONTINUE;
    if (match_kw(p, len, "select"))      return TOK_SELECT;
    if (match_kw(p, len, "opt"))         return TOK_OPT;
    if (match_kw(p, len, "default"))     return TOK_DEFAULT;
    if (match_kw(p, len, "null"))        return TOK_NULL;
    if (match_kw(p, len, "try"))         return TOK_TRY;
    if (match_kw(p, len, "exception"))   return TOK_EXCEPTION;
    if (match_kw(p, len, "raise"))       return TOK_RAISE;
    if (match_kw(p, len, "append"))      return TOK_APPEND;
    if (match_kw(p, len, "return"))      return TOK_RETURN;
    if (match_kw(p, len, "print"))       return TOK_PRINT;
    if (match_kw(p, len, "integer"))     return TOK_TYPE_INT;
    if (match_kw(p, len, "float"))       return TOK_TYPE_FLOAT;
    if (match_kw(p, len, "string"))      return TOK_TYPE_STR;
    if (match_kw(p, len, "bool"))        return TOK_TYPE_BOOL;
    if (match_kw(p, len, "object"))      return TOK_TYPE_OBJ;
    if (match_kw(p, len, "none"))        return TOK_NONE;

    if (match_kw(p, len, "true") || match_kw(p, len, "True")) {
        *out_bool = true;
        *out_bool_val = true;
        return TOK_BOOL;
    }
    if (match_kw(p, len, "false") || match_kw(p, len, "False")) {
        *out_bool = true;
        *out_bool_val = false;
        return TOK_BOOL;
    }

    return TOK_IDENT;
}

static void buf_push(char **buf, size_t *len, size_t *cap, char ch) {
    if (*len + 2 >= *cap) {
        *cap = (*cap == 0) ? 64 : (*cap * 2);
        *buf = realloc(*buf, *cap);
        if (!*buf) {
            perror("realloc");
            exit(1);
        }
    }
    (*buf)[(*len)++] = ch;
    (*buf)[*len] = '\0';
}

static char decode_escape(char c) {
    switch (c) {
        case 'n':  return '\n';
        case 't':  return '\t';
        case 'r':  return '\r';
        case '\\': return '\\';
        case '\'': return '\'';
        default:   return c;
    }
}

Token *lex_raw_string(const char *raw_start, int line, bool stop_at_comma, Token *resume_after) {
    Token head = {0};
    Token *cur = &head;
    const char *p = raw_start ? raw_start : "";
    const char *seg_loc = p;

    char *acc = NULL;
    size_t acc_len = 0;
    size_t acc_cap = 0;

    while (*p && *p != '\n' && *p != ';') {
        if (stop_at_comma && *p == ',') {
            break;
        }
        if (p[0] == '\'' && p[1] == '\'' && p[2] == '\'') {
            p += 3;
            continue;
        }
        if (p[0] == '\'' && p[1] == '\'') {
            char after = p[2];
            if (after == '\0' || after == '\n' || after == ';' || (stop_at_comma && after == ',')) {
                p += 2;
                break;
            }
            buf_push(&acc, &acc_len, &acc_cap, '\'');
            p += 2;
            continue;
        }
        if (*p == '\'') {
            p++;
            bool closed = false;
            while (*p && *p != '\n') {
                if (*p == '\'' && p[1] == '\'') {
                    buf_push(&acc, &acc_len, &acc_cap, '\'');
                    p += 2;
                    continue;
                }
                if (*p == '\\' && p[1] != '\0' && p[1] != '\n') {
                    buf_push(&acc, &acc_len, &acc_cap, decode_escape(p[1]));
                    p += 2;
                    continue;
                }
                if (*p == '\'') {
                    p++;
                    closed = true;
                    break;
                }
                buf_push(&acc, &acc_len, &acc_cap, *p++);
            }
            if (!closed) {
                free(acc);
                lex_err(NULL, line, "unterminated single-quoted literal", NULL);
            }
            continue;
        }
        if (*p == '{') {
            if (acc_len > 0) {
                Token *t = new_tok(TOK_STR_CHUNK, seg_loc, (int)(p - seg_loc), line);
                t->str_val = acc;
                cur = cur->next = t;
                acc = NULL;
                acc_len = 0;
                acc_cap = 0;
            }
            cur = cur->next = new_tok(TOK_INTERP_OPEN, p, 1, line);
            p++;

            int depth = 1;
            const char *expr_start = p;
            while (*p && depth > 0 && *p != '\n') {
                if (*p == '{') depth++;
                else if (*p == '}') {
                    depth--;
                    if (depth == 0) break;
                }
                p++;
            }
            if (depth != 0 || *p != '}') {
                lex_err(NULL, line, "unterminated '{' in string interpolation", NULL);
            }

            Token sub_head = {0};
            Token *sub_cur = &sub_head;
            const char *ep = expr_start;
            while (ep < p) {
                while (ep < p && (*ep == ' ' || *ep == '\t')) ep++;
                if (ep >= p) break;

                if (*ep == '.') {
                    sub_cur = sub_cur->next = new_tok(TOK_DOT, ep, 1, line);
                    ep++;
                } else if (*ep == ',') {
                    sub_cur = sub_cur->next = new_tok(TOK_COMMA, ep, 1, line);
                    ep++;
                } else if (*ep == '+') {
                    sub_cur = sub_cur->next = new_tok(TOK_PLUS, ep, 1, line);
                    ep++;
                } else if (*ep == '-') {
                    sub_cur = sub_cur->next = new_tok(TOK_MINUS, ep, 1, line);
                    ep++;
                } else if (*ep == '*') {
                    sub_cur = sub_cur->next = new_tok(TOK_STAR, ep, 1, line);
                    ep++;
                } else if (*ep == '\\') {
                    sub_cur = sub_cur->next = new_tok(TOK_BSLASH, ep, 1, line);
                    ep++;
                } else if (*ep == '%') {
                    sub_cur = sub_cur->next = new_tok(TOK_MOD, ep, 1, line);
                    ep++;
                } else if (*ep == '(') {
                    sub_cur = sub_cur->next = new_tok(TOK_LPAREN, ep, 1, line);
                    ep++;
                } else if (*ep == ')') {
                    sub_cur = sub_cur->next = new_tok(TOK_RPAREN, ep, 1, line);
                    ep++;
                } else if (isdigit((unsigned char)*ep)) {
                    const char *ns = ep;
                    while (ep < p && isdigit((unsigned char)*ep)) ep++;
                    Token *nt = new_tok(TOK_INT, ns, (int)(ep - ns), line);
                    nt->int_val = strtoll(ns, NULL, 10);
                    sub_cur = sub_cur->next = nt;
                } else if (isalpha((unsigned char)*ep) || *ep == '_') {
                    const char *is = ep;
                    while (ep < p && (isalnum((unsigned char)*ep) || *ep == '_')) ep++;
                    size_t ilen = (size_t)(ep - is);
                    bool is_b = false, bv = false;
                    TokenKind ik = classify_ident(is, ilen, &is_b, &bv);
                    Token *it = new_tok(ik, is, (int)ilen, line);
                    it->bool_val = bv;
                    sub_cur = sub_cur->next = it;
                } else {
                    ep++;
                }
            }

            if (sub_head.next) {
                cur->next = sub_head.next;
                while (cur->next) cur = cur->next;
            }

            cur = cur->next = new_tok(TOK_INTERP_CLOSE, p, 1, line);
            p++;
            seg_loc = p;
            continue;
        }
        buf_push(&acc, &acc_len, &acc_cap, *p++);
    }

    if (acc_len > 0 || head.next == NULL) {
        Token *t = new_tok(TOK_STR_CHUNK, seg_loc, (int)(p - seg_loc), line);
        t->str_val = acc ? acc : strdup("");
        cur = cur->next = t;
    } else {
        free(acc);
    }

    Token *tail = resume_after;
    while (tail && tail->loc < p && tail->kind != TOK_EOF) {
        tail = tail->next;
    }
    cur->next = tail;
    return head.next;
}

Token *tokenize(const char *filename, const char *src) {
    Token head = {0};
    Token *cur = &head;

    const char *p = src ? src : "";
    int line = 1;
    int indent_stack[MAX_INDENT_DEPTH] = {0};
    int indent_sp = 0;
    bool at_line_start = true;

    while (*p) {
        if (at_line_start) {
            int cols = 0;
            while (*p == ' ' || *p == '\t') {
                cols += (*p == '\t') ? 4 : 1;
                p++;
            }

            skip_any_leading_comment(&p, &line);

            if (*p == '\n') {
                cur = cur->next = new_tok(TOK_NEWLINE, p, 1, line);
                p++;
                line++;
                continue;
            }
            if (*p == '\0') {
                break;
            }

            at_line_start = false;
            if (cols > indent_stack[indent_sp]) {
                if (indent_sp + 1 >= MAX_INDENT_DEPTH) {
                    lex_err(filename, line, "maximum indentation depth exceeded", NULL);
                }
                indent_stack[++indent_sp] = cols;
                cur = cur->next = new_tok(TOK_INDENT, p, 0, line);
            } else {
                while (indent_sp > 0 && cols < indent_stack[indent_sp]) {
                    indent_sp--;
                    cur = cur->next = new_tok(TOK_DEDENT, p, 0, line);
                }
                if (cols != indent_stack[indent_sp]) {
                    lex_err(filename, line, "inconsistent indentation", NULL);
                }
            }
        }

        while (*p == ' ' || *p == '\t' || *p == '\r') {
            p++;
        }
        if (*p == '\0') break;

        if (*p == '#') {
            skip_to_eol(&p);
            continue;
        }
        if (*p == '"' && p[1] == '"') {
            skip_multi_line_comment(&p, &line);
            continue;
        }
        if (*p == '"') {
            skip_single_line_comment(&p);
            continue;
        }

        if (*p == '\n') {
            cur = cur->next = new_tok(TOK_NEWLINE, p, 1, line);
            p++;
            line++;
            at_line_start = true;
            continue;
        }

        if (*p == '\'') {
            const char *qstart = p;
            int qline = line;
            p++;
            size_t cap = 32, len = 0;
            char *buf = malloc(cap);
            bool closed = false;
            while (*p && *p != '\n') {
                if (*p == '\'' && p[1] == '\'') {
                    if (len + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
                    buf[len++] = '\'';
                    p += 2;
                    continue;
                }
                if (*p == '\\' && p[1] != '\0' && p[1] != '\n') {
                    if (len + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
                    buf[len++] = decode_escape(p[1]);
                    p += 2;
                    continue;
                }
                if (*p == '\'') {
                    p++;
                    closed = true;
                    break;
                }
                if (len + 1 >= cap) { cap *= 2; buf = realloc(buf, cap); }
                buf[len++] = *p++;
            }
            if (!closed) {
                free(buf);
                lex_err(filename, qline, "unterminated single-quoted literal", NULL);
            }
            buf[len] = '\0';
            Token *st = new_tok(TOK_STR_CHUNK, qstart, (int)(p - qstart), qline);
            st->str_val = buf;
            cur = cur->next = st;
            continue;
        }

        if (isdigit((unsigned char)*p)) {
            const char *start = p;
            bool is_float = false;
            while (isdigit((unsigned char)*p)) p++;
            if (*p == '.' && isdigit((unsigned char)p[1])) {
                is_float = true;
                p++;
                while (isdigit((unsigned char)*p)) p++;
            }
            Token *nt = new_tok(is_float ? TOK_FLOAT : TOK_INT, start, (int)(p - start), line);
            if (is_float) nt->float_val = strtod(start, NULL);
            else nt->int_val = strtoll(start, NULL, 10);
            cur = cur->next = nt;
            continue;
        }

        if (isalpha((unsigned char)*p) || *p == '_') {
            const char *start = p;
            while (isalnum((unsigned char)*p) || *p == '_') p++;
            size_t len = (size_t)(p - start);
            bool is_b = false, bv = false;
            TokenKind tk = classify_ident(start, len, &is_b, &bv);
            Token *it = new_tok(tk, start, (int)len, line);
            it->bool_val = bv;
            cur = cur->next = it;
            continue;
        }

        if (p[0] == '=' && p[1] == '=') {
            cur = cur->next = new_tok(TOK_EQ, p, 2, line); p += 2; continue;
        }
        if (p[0] == '!' && p[1] == '=') {
            cur = cur->next = new_tok(TOK_NEQ, p, 2, line); p += 2; continue;
        }
        if (p[0] == '<' && p[1] == '=') {
            cur = cur->next = new_tok(TOK_LTE, p, 2, line); p += 2; continue;
        }
        if (p[0] == '>' && p[1] == '=') {
            cur = cur->next = new_tok(TOK_GTE, p, 2, line); p += 2; continue;
        }

        switch (*p) {
            case '{':  cur = cur->next = new_tok(TOK_INTERP_OPEN, p, 1, line); p++; break;
            case '}':  cur = cur->next = new_tok(TOK_INTERP_CLOSE, p, 1, line); p++; break;
            case ';':  cur = cur->next = new_tok(TOK_SEMI, p, 1, line); p++; break;
            case ',':  cur = cur->next = new_tok(TOK_COMMA, p, 1, line); p++; break;
            case '.':  cur = cur->next = new_tok(TOK_DOT, p, 1, line); p++; break;
            case ':':  cur = cur->next = new_tok(TOK_COLON, p, 1, line); p++; break;
            case '(':  cur = cur->next = new_tok(TOK_LPAREN, p, 1, line); p++; break;
            case ')':  cur = cur->next = new_tok(TOK_RPAREN, p, 1, line); p++; break;
            case '+':  cur = cur->next = new_tok(TOK_PLUS, p, 1, line); p++; break;
            case '-':  cur = cur->next = new_tok(TOK_MINUS, p, 1, line); p++; break;
            case '*':  cur = cur->next = new_tok(TOK_STAR, p, 1, line); p++; break;
            case '\\': cur = cur->next = new_tok(TOK_BSLASH, p, 1, line); p++; break;
            case '%':  cur = cur->next = new_tok(TOK_MOD, p, 1, line); p++; break;
            case '<':  cur = cur->next = new_tok(TOK_LT, p, 1, line); p++; break;
            case '>':  cur = cur->next = new_tok(TOK_GT, p, 1, line); p++; break;
            default: {
                char ch_buf[2] = {*p, '\0'};
                lex_err(filename, line, "unexpected character '%s'", ch_buf);
            }
        }
    }

    while (indent_sp > 0) {
        indent_sp--;
        cur = cur->next = new_tok(TOK_DEDENT, p, 0, line);
    }
    cur->next = new_tok(TOK_EOF, p, 0, line);
    return head.next;
}
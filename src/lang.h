#ifndef LANG_H
#define LANG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TOK_EOF = 0,
    TOK_NEWLINE,
    TOK_INDENT,
    TOK_DEDENT,

    /* Keywords */
    TOK_START,
    TOK_END,
    TOK_IMPORTS,
    TOK_AS,
    TOK_IS,
    TOK_FUNCTION,
    TOK_ASYNC,
    TOK_WAITING,
    TOK_PARAMS,
    TOK_RETURNS,
    TOK_BODY,
    TOK_IF,
    TOK_ELSE,
    TOK_LOOP,
    TOK_WHILE,
    TOK_STEP,
    TOK_BREAK,
    TOK_CONTINUE,
    TOK_IN,
    TOK_SELECT,
    TOK_OPT,
    TOK_DEFAULT,
    TOK_CLASS,
    TOK_TRY,
    TOK_EXCEPTION,
    TOK_RAISE,
    TOK_RETURN,
    TOK_PRINT,
    TOK_INPUT,
    TOK_LIST,
    TOK_OF,
    TOK_EMPTY,
    TOK_APPEND,
    TOK_TO,
    TOK_DIC,
    TOK_GET,
    TOK_AND,
    TOK_OR,
    TOK_NOT,
    TOK_NULL,

    /* Types & Literals */
    TOK_TYPE_INT,
    TOK_TYPE_FLOAT,
    TOK_TYPE_STR,
    TOK_TYPE_BOOL,
    TOK_TYPE_OBJ,
    TOK_NONE,
    TOK_BOOL,
    TOK_INT,
    TOK_FLOAT,
    TOK_IDENT,
    TOK_STR_CHUNK,
    TOK_INTERP_OPEN,
    TOK_INTERP_CLOSE,

    /* Punctuation & Operators */
    TOK_SEMI,
    TOK_COMMA,
    TOK_COLON,
    TOK_DOT,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_BSLASH,
    TOK_MOD,
    TOK_EQ,
    TOK_NEQ,
    TOK_LT,
    TOK_GT,
    TOK_LTE,
    TOK_GTE,
} TokenKind;

typedef struct Token Token;
struct Token {
    TokenKind kind;
    Token *next;
    const char *loc;
    int len;
    int line;
    int64_t int_val;
    double float_val;
    bool bool_val;
    char *str_val;
};

typedef enum {
    TY_INT,
    TY_FLOAT,
    TY_STR,
    TY_BOOL,
    TY_OBJ,
    TY_NONE,
    TY_LIST,
    TY_DIC,
    TY_UNION,
    TY_CLASS,
} TypeKind;

typedef struct Type Type;
struct Type {
    TypeKind kind;
    Type *elem_type;
    Type *key_type;
    Type *union_alt;
    const char *name;
};

typedef enum {
    ND_PROGRAM,
    ND_IMPORTS,
    ND_VAR_DECL,
    ND_ASSIGN,
    ND_LIST_LIT,
    ND_DIC_LIT,
    ND_DIC_GET,
    ND_INDEX,
    ND_APPEND,
    ND_FUNC_DECL,
    ND_CLASS_DECL,
    ND_CALL,
    ND_MEMBER,
    ND_IF,
    ND_LOOP,
    ND_BREAK,
    ND_CONTINUE,
    ND_SELECT,
    ND_OPT,
    ND_TRY,
    ND_RAISE,
    ND_RETURN,
    ND_PRINT,
    ND_INPUT,
    ND_UNARY,
    ND_BINARY,
    ND_LITERAL,
    ND_INTERP,
    ND_IDENT,
    ND_WAITING,
    ND_GATHER,
} NodeKind;

typedef enum {
    LOOP_LIST = 0,
    LOOP_RANGE,
    LOOP_WHILE,
    LOOP_FOREVER,
} LoopKind;

typedef struct Node Node;
struct Node {
    NodeKind kind;
    Node *next;
    Type *ty;
    const char *filename;
    const char *mod_name;
    int line;

    Node *lhs;
    Node *rhs;
    Node *cond;
    Node *step;
    Node *body;
    Node *els;

    LoopKind loop_kind;
    const char *name;
    const char *member;
    Node *params;
    Node *args;
    Node *cases;
    Node *parts;
    bool is_async;
    bool is_default;
    bool is_empty;

    int64_t int_val;
    double float_val;
    bool bool_val;
    char *str_val;
};

/* lexer.c */
Token *tokenize(const char *filename, const char *src);
Token *lex_raw_string(const char *start_loc, int line, bool stop_at_comma, Token *resume_after);

/* parser.c */
Node *parse(Token *tok);
Node *parse_with_preloaded(Token *tok, Node *preloaded_decls);
Node *parse_with_path(Token *tok, Node *preloaded_decls, const char *filename);

/* typecheck.c */
void typecheck(Node *prog);

/* codegen.c */
void codegen(Node *prog, const char *out_path);

#endif /* LANG_H */
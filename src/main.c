#define _POSIX_C_SOURCE 200809L
#include "lang.h"
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *read_file(const char *path) {
    FILE *fp = fopen(path, "rb");
    if (!fp) {
        perror(path);
        exit(1);
    }
    fseek(fp, 0, SEEK_END);
    long size = ftell(fp);
    rewind(fp);

    char *buf = malloc((size_t)size + 1);
    if (!buf) {
        perror("malloc");
        exit(1);
    }
    if (fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        perror("fread");
        exit(1);
    }
    buf[size] = '\0';
    fclose(fp);
    return buf;
}

static char *derive_default_output(const char *src_path) {
    const char *slash = strrchr(src_path, '/');
    const char *base = slash ? slash + 1 : src_path;
    const char *dot = strrchr(base, '.');

    size_t len = (dot && dot != base) ? (size_t)(dot - base) : strlen(base);
    char *stem = malloc(len + 1);
    if (!stem) {
        perror("malloc");
        exit(1);
    }
    memcpy(stem, base, len);
    stem[len] = '\0';
    return stem;
}

static bool has_lc_extension(const char *path) {
    const char *dot = strrchr(path, '.');
    return dot && strcmp(dot, ".lc") == 0;
}

#define MAX_LOADED_MODULES 128
static char *loaded_modules[MAX_LOADED_MODULES];
static int loaded_module_count = 0;

static bool is_builtin_module(const char *name) {
    return strcmp(name, "async") == 0;
}

static bool mark_module_loaded(const char *path) {
    char resolved[PATH_MAX];
    const char *key = realpath(path, resolved) ? resolved : path;
    for (int i = 0; i < loaded_module_count; i++) {
        if (strcmp(loaded_modules[i], key) == 0) return false;
    }
    if (loaded_module_count < MAX_LOADED_MODULES) {
        loaded_modules[loaded_module_count++] = strdup(key);
    }
    return true;
}

static bool resolve_module_path(const char *importer_path, const char *mod_name, char *out_path, size_t out_sz) {
    /* 1. Relative to the importing .lc file */
    const char *slash = strrchr(importer_path, '/');
    if (slash) {
        size_t dir_len = (size_t)(slash - importer_path);
        snprintf(out_path, out_sz, "%.*s/%s.lc", (int)dir_len, importer_path, mod_name);
        if (access(out_path, R_OK) == 0) return true;
    }

    /* 2. Explicit LANGC_PATH override */
    const char *env_path = getenv("LANGC_PATH");
    if (env_path && env_path[0]) {
        snprintf(out_path, out_sz, "%s/%s.lc", env_path, mod_name);
        if (access(out_path, R_OK) == 0) return true;
    }

    /* 3. Relative to the langc compiler binary (/proc/self/exe) */
    char exe_buf[PATH_MAX];
    ssize_t exe_len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (exe_len > 0) {
        exe_buf[exe_len] = '\0';
        char *bin_dir = dirname(exe_buf);

        snprintf(out_path, out_sz, "%s/stdlib/%s.lc", bin_dir, mod_name);
        if (access(out_path, R_OK) == 0) return true;

        snprintf(out_path, out_sz, "%s/../stdlib/%s.lc", bin_dir, mod_name);
        if (access(out_path, R_OK) == 0) return true;

        snprintf(out_path, out_sz, "%s/../lib/langc/stdlib/%s.lc", bin_dir, mod_name);
        if (access(out_path, R_OK) == 0) return true;
    }

    /* 4. System install directory & current working directory fallbacks */
    snprintf(out_path, out_sz, "/usr/local/lib/langc/stdlib/%s.lc", mod_name);
    if (access(out_path, R_OK) == 0) return true;

    snprintf(out_path, out_sz, "stdlib/%s.lc", mod_name);
    if (access(out_path, R_OK) == 0) return true;

    snprintf(out_path, out_sz, "%s.lc", mod_name);
    if (access(out_path, R_OK) == 0) return true;

    return false;
}

static Node *load_file_ast(const char *file_path, bool is_root) {
    (void)is_root;
    char *src = read_file(file_path);
    const char *saved_path = strdup(file_path);
    Token *tok = tokenize(saved_path, src);

    Node *preloaded = NULL;
    Node *pre_tail = NULL;

    Token *scan = tok;
    while (scan && scan->kind == TOK_NEWLINE) scan = scan->next;
    if (scan && scan->kind == TOK_IMPORTS) {
        scan = scan->next;
        char *mod_names[64];
        int mod_count = 0;

        if (scan && scan->kind == TOK_SEMI) {
            scan = scan->next;
            while (scan && scan->kind == TOK_NEWLINE) scan = scan->next;
            if (scan && scan->kind == TOK_INDENT) {
                scan = scan->next;
                while (scan && scan->kind != TOK_DEDENT && scan->kind != TOK_EOF) {
                    if (scan->kind == TOK_IDENT || scan->kind == TOK_ASYNC) {
                        if (mod_count < 64) {
                            mod_names[mod_count++] = strndup(scan->loc, (size_t)scan->len);
                        }
                    }
                    scan = scan->next;
                }
            }
        } else if (scan && scan->kind == TOK_COMMA) {
            scan = scan->next;
            if (scan && (scan->kind == TOK_IDENT || scan->kind == TOK_ASYNC)) {
                mod_names[mod_count++] = strndup(scan->loc, (size_t)scan->len);
            }
        }

        for (int i = 0; i < mod_count; i++) {
            const char *mname = mod_names[i];
            if (!is_builtin_module(mname)) {
                char mod_path[PATH_MAX];
                if (!resolve_module_path(file_path, mname, mod_path, sizeof(mod_path))) {
                    fprintf(stderr, "%s: error: cannot find module '%s.lc'\n", file_path, mname);
                    exit(1);
                }
                if (mark_module_loaded(mod_path)) {
                    const char *saved_mod = strdup(mname);
                    Node *mod_prog = load_file_ast(mod_path, false);
                    for (Node *n = mod_prog->body; n; ) {
                        Node *next = n->next;
                        n->next = NULL;
                        if (n->kind == ND_CLASS_DECL || n->kind == ND_FUNC_DECL ||
                            n->kind == ND_VAR_DECL || n->kind == ND_IMPORTS) {
                            if (!n->mod_name && n->kind != ND_IMPORTS) {
                                n->mod_name = saved_mod;
                            }
                            if (!preloaded) preloaded = pre_tail = n;
                            else pre_tail = pre_tail->next = n;
                        }
                        n = next;
                    }
                }
            }
            free(mod_names[i]);
        }
    }

    Node *prog = parse_with_path(tok, preloaded, saved_path);
    free(src);
    return prog;
}

static bool program_imports_module(Node *prog, const char *mod_name) {
    for (Node *s = prog ? prog->body : NULL; s; s = s->next) {
        if (s->kind == ND_IMPORTS && s->name && strcmp(s->name, mod_name) == 0) {
            return true;
        }
    }
    return false;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <source.lc> [-o <output_binary>]\n", argv[0]);
        return 1;
    }

    const char *src_path = argv[1];
    if (!has_lc_extension(src_path)) {
        fprintf(stderr, "langc: warning: expected a '.lc' source file (got '%s')\n", src_path);
    }

    char *default_out = NULL;
    const char *out_bin = NULL;

    if (argc >= 4 && strcmp(argv[2], "-o") == 0) {
        out_bin = argv[3];
    } else {
        default_out = derive_default_output(src_path);
        out_bin = default_out;
    }

    const char *tmp_c = "/tmp/langc_out.c";

    loaded_module_count = 0;
    mark_module_loaded(src_path);
    Node *prog = load_file_ast(src_path, true);
    typecheck(prog);
    codegen(prog, tmp_c);

    bool needs_gtk = program_imports_module(prog, "gui");
    char cmd[2048];
    if (needs_gtk) {
        snprintf(cmd, sizeof(cmd),
                 "cc -std=gnu17 -O2 -Wall -Wextra %s $(pkg-config --cflags --libs gtk+-3.0) -o %s -lpthread -lm",
                 tmp_c, out_bin);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "cc -std=gnu17 -O2 -Wall -Wextra %s -o %s -lpthread -lm",
                 tmp_c, out_bin);
    }
    int rc = system(cmd);

    free(default_out);

    if (rc != 0) {
        fprintf(stderr, "langc: C backend compilation failed (exit %d)\n", rc);
        return 1;
    }
    return 0;
}
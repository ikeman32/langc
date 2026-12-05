# langc Compiler Architecture & Build Reference

`langc` is an ahead-of-time compiler written in C17 (`-std=c17 -D_POSIX_C_SOURCE=200809L`) that compiles `.lc` source files into standalone native executables by transpiling to C17 and invoking the host C compiler (`cc`).

---

## 1. Repository Layout

```text
langc/
├── Makefile              # Builds build/langc and runs tests
├── src/
│   ├── lang.h            # Shared AST nodes, Token types, Symbol tables, API prototypes
│   ├── main.c            # CLI driver, module import loader, C compiler invocation
│   ├── lexer.c           # Indentation-tracking tokenizer, comment skipper, raw-string lexer
│   ├── parser.c          # Recursive-descent parser building the AST
│   ├── typecheck.c       # Static type checker, symbol resolution, control-flow validation
│   └── codegen.c         # C17 source emitter, runtime helpers, exception & GTK3 codegen
├── examples/             # Sample .lc programs and reusable modules
├── tests/
│   └── run_tests.sh      # End-to-end compiler, runtime, and diagnostic test runner
└── docs/                 # Language, stdlib, GUI, and compiler documentation
```

---

## 2. Compilation Pipeline

When invoked on a `.lc` file, `build/langc` executes five sequential stages:

```text
  .lc source
      │
      ▼
┌───────────┐
│  lexer.c  │  Tokenizes keywords, operators, single-quoted strings,
└─────┬─────┘  skips "..." / ""..."" / # comments, emits INDENT/DEDENT
      │
      ▼
┌───────────┐
│ parser.c  │  Builds AST; calls lex_raw_string() on unquoted string contexts
└─────┬─────┘  and resolves {expr} interpolations
      │
      ▼
┌───────────┐
│  main.c   │  Loads local .lc modules listed in imports; and merges ASTs
└─────┬─────┘
      │
      ▼
┌──────────────┐
│ typecheck.c  │  Verifies variable/function types, stdlib signatures,
└─────┬────────┘  return types, and loop-only break/continue rules
      │
      ▼
┌────────────┐
│ codegen.c  │  Emits C17 source (/tmp/langc_out.c) with runtime library,
└─────┬──────┘  setjmp/longjmp exceptions, pthreads async, and GTK3 bindings
      │
      ▼
┌────────────┐
│  cc (GCC)  │  Compiles generated C to native binary (linking -lm, -lpthread,
└────────────┘  and gtk+-3.0 when gui is imported)
```

---

## 3. Stage-by-Stage Internals

### Lexical Analysis (`src/lexer.c`)
* **Significant Indentation:** Maintains an explicit `indent_stack` (1 tab = 4 columns). Increasing indentation emits `TOK_INDENT`; decreasing indentation emits one or more `TOK_DEDENT` tokens; misaligned columns trigger a `lex error: inconsistent indentation`.
* **Comment Skipping:** Strips single-line `"..."` comments, multi-line `"" ... ""` blocks, and legacy `#` end-of-line comments before emitting indentation or statement tokens so comments never disturb block depth.
* **Context-Sensitive Raw Strings (`lex_raw_string`):** Because `langc` allows unquoted strings after `as string is`, `print`, and string arguments, the parser calls `lex_raw_string()` to rescan raw source text up to `;` or `,`, stripping `'''` delimiters, decoding `'...'` escapes (`'\n'`, `'\t'`, `'\r'`, `'\\'`, `''`), and splitting `{expr}` interpolations into `TOK_STR_CHUNK` and expression tokens.

### Parsing (`src/parser.c`)
* **Recursive Descent:** Parses top-level `imports;` and `start ... end` blocks into a linked AST (`Stmt`, `Expr`, `FuncDecl`, `ClassDecl`, `GuiNode`).
* **Module Imports:** Distinguishes built-in modules (`math`, `strings`, `io`, `gui`) from local `.lc` files resolved relative to the entry source directory.

### Semantic & Type Checking (`src/typecheck.c`)
* **Scoped Symbol Tables:** Tracks variable bindings (`integer`, `float`, `string`, `bool`, `object`, `list of <T>`, `dic of <K>, <V>`) across nested blocks, function parameters, class fields/methods, and GUI widget declarations.
* **Static Validation:** Enforces initializer compatibility, stdlib argument arity and types, function return type matching across all paths, and `break` / `continue` containment inside `loop` or `while`.

### C17 Code Generation (`src/codegen.c`)
* **Runtime Preamble:** Emits self-contained C helpers for dynamic strings (`lc_str_concat`, `lc_int_to_str`, `lc_float_to_str`), typed dynamic arrays, dictionaries, and bounds/division checks.
* **Exception Handling:** Compiles `try; ... exception <Type>;` and `raise` using a `jmp_buf` exception stack (`setjmp` / `longjmp`) paired with a global `lc_error_message` buffer.
* **Concurrency (`async` / `waiting`):** Compiles `async function` declarations into POSIX thread (`pthread_create`) task handles that return typed results when awaited with `waiting`.
* **GTK3 GUI Backend:** When `gui` is imported, emits `GtkWidget*` globals, signal callbacks (`g_signal_connect`), and layout packing (`gtk_box_pack_start`) inside `main()`.

---

## 4. Building & CLI Usage

### Build Targets
```bash
make          # Compiles src/*.c into build/langc
make test     # Runs tests/run_tests.sh against build/langc
make clean    # Removes the build/ directory
```

### Compiler Flags & Invocation
```bash
./build/langc <input.lc> [-o <output_binary>] [--emit-c]
```
* Without `-o`, compiles to a default executable (`a.out` or temporary test binary).
* Pass `--emit-c` (or inspect `/tmp/langc_out.c`) to view the generated C17 code directly.

---

## 5. Test Suite (`tests/run_tests.sh`)

`make test` runs `bash tests/run_tests.sh "build/langc"`, which executes two verification suites:

1. **Example Compilation & Execution (`examples/*.lc`):**
   * Compiles every `.lc` file in `examples/`.
   * Skips execution for interactive GTK3 GUI programs (`gui_demo.lc`, `gui_new_syntax.lc`) after verifying clean compilation.
   * Runs all CLI examples and asserts exit status `0` plus expected stdout substrings (`math_demo`, `stdlib_demo`, `fizzbuzz`, `safe_divide`, `oop_async`, etc.).
2. **Compile-Time & Runtime Diagnostics:**
   * Synthesizes temporary `.lc` test cases in `/tmp` to verify exact error reporting for:
     * Lex errors (`unterminated single-quoted literal`)
     * Parse errors (`missing start`)
     * Type errors (`initialization mismatch`, `wrong argument type`, `undefined variable`, `break outside of loop`, `return type mismatch`)
     * Runtime exceptions (`ZeroDivisionError`)
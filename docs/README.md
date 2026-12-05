# langc Documentation

`langc` is a statically typed, indentation-scoped compiled programming language that transpiles `.lc` source files to C17 and compiles them into native executables.

---

## Documentation Index

| Guide | Description |
|---|---|
| **[SYNTAX.md](SYNTAX.md)** | Program layout (`imports;`, `start ... end`), indentation rules, `"..."` and `""...""` comments, types, variables, string escapes/interpolation, functions, control flow, and exception handling. |
| **[STDLIB.md](STDLIB.md)** | Built-in modules (`math`, `strings`, `io`), list operations, and standard runtime exceptions (`ValueError`, `ZeroDivisionError`, `IOError`, `IndexError`, `RuntimeError`). |
| **[GUI.md](GUI.md)** | Declarative GTK3 window and box containers (`gui.window`, `gui.vbox`, `gui.hbox`), interactive widgets, event callbacks (`on_click`, `on_toggle`, `on_change`), and modal dialogs. |
| **[COMPILER.md](COMPILER.md)** | Compiler architecture (`lexer.c`, `parser.c`, `typecheck.c`, `codegen.c`), CLI flags, C17 runtime internals, and the `tests/run_tests.sh` test suite. |

---

## Quick Start

### 1. Build the Compiler and Run Tests
```bash
make
make test
```

### 2. Write a Program (`hello.lc`)
```text
"Single-line comment"
start
    name as string is World;
    print Hello, {name}!;
end
```

### 3. Compile and Run
```bash
./build/langc hello.lc -o hello
./hello
```
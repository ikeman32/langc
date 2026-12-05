# langc

`langc` is a statically typed, indentation-scoped compiled programming language that transpiles `.lc` source files to C17 and compiles them into standalone native executables.

---

## Features

* **Clean Indentation-Scoped Syntax:** Significant indentation for blocks paired with explicit `;` statement terminators and `"..."` / `""...""` comments.
* **Static Type System:** Compile-time type checking for `integer`, `float`, `string`, `bool`, `object`, typed `list of <T>`, and `dic of <K>, <V>`.
* **Native C17 Backend:** Compiles directly through your host C17 compiler (`cc`) with zero runtime interpreter overhead.
* **Built-in Standard Library:** Includes `math`, `strings`, and `io` modules alongside dynamic lists and structured `try` / `exception` / `raise` error handling.
* **Native GTK3 GUI Support:** Declarative, indentation-driven window, container, widget, event callback, and modal dialog syntax backed by GTK3.
* **Concurrency & Modules:** Supports `async` / `waiting` tasks over POSIX threads (`pthreads`) and multi-file module imports.

---

## Quick Start

### 1. Build the Compiler & Run the Test Suite
Requires a C17-compatible compiler (`gcc` or `clang`), `make`, and `libgtk-3-dev` (for GUI examples):

```bash
make
make test
```

### 2. Write a Program (`hello.lc`)
```text
"Greeting example"
imports;
    strings;

start
    name as string is strings.to_upper, world;
    print Hello, {name}!;
end
```

### 3. Compile and Run
```bash
./build/langc hello.lc -o hello
./hello
```

---

## Documentation

Full documentation lives in the [`docs/`](docs/) directory:

* **[docs/README.md](docs/README.md)** — Documentation overview and quick start
* **[docs/SYNTAX.md](docs/SYNTAX.md)** — Grammar, indentation rules, comments, types, variables, strings, control flow, and exceptions
* **[docs/STDLIB.md](docs/STDLIB.md)** — Standard library modules (`math`, `strings`, `io`), list operations, and runtime exceptions
* **[docs/GUI.md](docs/GUI.md)** — Declarative GTK3 layouts, widgets, event handlers, and modal dialogs
* **[docs/COMPILER.md](docs/COMPILER.md)** — Compiler pipeline internals (`lexer.c`, `parser.c`, `typecheck.c`, `codegen.c`), CLI flags, and test runner

---

## Project Structure

```text
langc/
├── Makefile          # Build targets (make, make test, make clean)
├── LICENSE           # MIT License
├── README.md         # Repository overview
├── build/            # Compiled compiler binary (build/langc) and object files
├── src/              # C17 compiler source (lexer, parser, typechecker, codegen)
├── examples/         # Sample .lc CLI and GTK3 GUI programs
├── tests/            # End-to-end compilation, runtime, and diagnostic tests
└── docs/             # Language, stdlib, GUI, and compiler documentation
```

---

## License

This project is licensed under the **MIT License** — see the [LICENSE](LICENSE) file for details.
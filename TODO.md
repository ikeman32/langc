# TODO — langc Roadmap & Engineering Checklist

## Completed Milestones

### Core Compiler Pipeline
- [x] **Lexer & Indentation Engine (`src/lexer.c`):** Indentation stack (`TOK_INDENT`/`TOK_DEDENT`), numeric/boolean/none literals, single-quoted escape literals, and `lex_raw_string()` for unquoted string interpolation (`{expr}`).
- [x] **Recursive-Descent Parser (`src/parser.c`):** Full grammar support for `imports`, `start`/`end`, `as`/`is` declarations, `if`/`or if`/`else`, `loop` (`range`, `list`, `while`, infinite), `select`/`opt` pattern matching, `class`/`init`/`self`, and `try`/`exception`/`raise`.
- [x] **Semantic Type-Checking Pass (`src/typecheck.c`):**
  - [x] Nested lexical scopes for globals, functions, class `self` fields/methods, loop variables, `select`/`opt` bindings, and `try`/`exception` (`error_message`).
  - [x] Type compatibility validation with `integer` → `float` widening, `object` (`TY_OBJ`), and union types (`TY_UNION`).
  - [x] Function/method parameter count & type validation, `return` type verification, and loop guard checks (`break`/`continue` outside loops).
  - [x] Accurate `<file>:<line>: type error:` diagnostics across imported modules.
- [x] **C17 Code Generation Backend (`src/codegen.c`):**
  - [x] Module symbol namespacing (`_lc_<mod>_<name>`) to prevent C standard library collisions (e.g., `<math.h>` `sin`/`pow`/`sqrt`).
  - [x] Top-level variable hoisting for cross-function and GUI callback state sharing.
  - [x] Zero-overlength-string preamble compliant with ISO C99/C17 (`-Wpedantic`).
  - [x] POSIX `pthread` concurrency (`async function`, `waiting`, `async.sleep`, `async.gather`).
  - [x] `setjmp`/`longjmp` structured exception handling (`ZeroDivisionError`, `IndexError`, `IOError`, `ValueError`, and custom exceptions).

### Standard Library & Tooling
- [x] **`stdlib/strings.lc`:** `to_upper`, `to_lower`, `trim`, `contains`, `starts_with`, `ends_with`, `replace`, `split`, `join`.
- [x] **`stdlib/io.lc`:** `read_text`, `write_text`, `append_text`, `exists`, `read_lines` with `IOError` integration.
- [x] **`stdlib/math.lc`:** `pi`, `e`, `abs_int`, `abs_float`, `min_int`, `max_int`, `clamp_int`, `min_float`, `max_float`, `clamp_float`, `sqrt`, `pow`, `floor`, `ceil`, `round`, `sin`, `cos`, `tan`, `log`, `exp` with `ValueError` domain checks.
- [x] **`stdlib/gui.lc` (GTK3 Wrapper):** `window`, `vbox`, `hbox`, `label`, `button`, `entry`, `checkbox`, `get_checked`, `set_checked`, `text_view`, `message`, `confirm`, `add`, `get_text`, `set_text`, `on_click`, `on_toggle`, `run`, plus conditional `pkg-config --cflags --libs gtk+-3.0` linking in `src/main.c`.
- [x] **Build System & Automated Test Suite:** `Makefile` (`all`, `test`, `install`, `uninstall`, `clean`) and `tests/run_tests.sh` covering all `examples/*.lc` programs plus lexer, parser, type-checker, and runtime exception diagnostics.

---

## Next Milestones & Planned Features

### 1. Standard Library Expansion
- [ ] **`stdlib/collections.lc` (List & Dictionary Utilities):**
  - [ ] List helpers: `reverse_int`, `reverse_str`, `slice_int`, `slice_str`, `contains_int`, `contains_str`, `index_of_int`, `index_of_str`, `sort_int`, `sort_str`.
  - [ ] Dictionary helpers: `keys`, `values`, `has_key`, `remove_key`, `merge`.
- [ ] **GTK3 GUI Enhancements (`stdlib/gui.lc`):**
  - [ ] Native file chooser dialogs: `open_file` and `save_file` (`GtkFileChooserDialog`).
  - [ ] Dropdown combo boxes: `combo`, `combo_add`, `combo_selected`, `on_change`.
  - [ ] Window lifecycle helpers: `close` (`gtk_widget_destroy`) and timer callbacks (`gui.every, ms, callback`).
- [ ] **Networking & Serialization (`stdlib/json.lc` & `stdlib/net.lc`):**
  - [ ] `stdlib/json.lc`: Lightweight recursive-descent JSON parser/serializer mapping JSON objects to `dictionary` and arrays to `list`.
  - [ ] `stdlib/net.lc`: POSIX socket primitives (`tcp_connect`, `tcp_listen`, `tcp_accept`, `tcp_send`, `tcp_recv`, `tcp_close`) and basic HTTP client helpers.

### 2. Compiler Diagnostics & CLI Ergonomics
- [ ] **CLI Flags in `src/main.c`:**
  - [ ] `--emit-c <path>`: Keep or write the generated C17 source file instead of deleting/overwriting `/tmp/langc_out.c`.
  - [ ] `--check`: Run lexer, parser, and semantic type-checker without invoking `cc` (fast syntax/type validation).
  - [ ] `--version` & `--help`: Standardized CLI version and usage output.
- [ ] **Richer Diagnostics:**
  - [ ] Source-line caret previews (`^~~~`) on lexer, parser, and type errors.
  - [ ] Unused local variable and unreachable code warnings (non-fatal).

### 3. Language & Runtime Improvements
- [ ] **Automatic Memory Management / Arena Allocator:**
  - [ ] Replace raw `malloc`/`strdup` calls in string interpolation, `rt_str_*`, and `RtList` growth with a lightweight per-frame or reference-counted arena allocator to eliminate heap leaks in long-running GUI/server loops.
- [ ] **Closures / Stateful Callbacks:**
  - [ ] Support passing instance methods (`obj.method`) or capturing locals in `gui.on_click` / `async.gather` via `void *user_data` context structs.
- [ ] **Bootstrapping / Self-Hosting Exploration:**
  - [ ] Implement a reference lexer and AST pretty-printer in `langc` itself (`tools/fmt.lc`) to validate language ergonomics on real compiler workloads.

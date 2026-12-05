# langc Standard Library & Exceptions Reference

Standard library modules are imported inside the `imports;` header block and invoked using dot notation (`module.function, arg1, arg2;`).

    imports;
        math;
        strings;
        io;
        gui;

---

## 1. `math` Module

Provides floating-point mathematical constants, functions, and range clamping.

### Constants
| Member | Type | Value | Description |
|---|---|---|---|
| `math.pi` | `float` | `3.141592653589793` | Ratio of a circle's circumference to its diameter |
| `math.e` | `float` | `2.718281828459045` | Euler's number |

### Functions
| Signature | Returns | Description & Errors |
|---|---|---|
| `math.sqrt, x` (`float`) | `float` | Square root of `x`. Raises `ValueError` if `x < 0`. |
| `math.pow, base, exp` (`float`, `float`) | `float` | Raises `base` to the power of `exp`. |
| `math.abs, x` (`float`) | `float` | Absolute value of `x`. |
| `math.floor, x` (`float`) | `float` | Largest integral value not greater than `x`. |
| `math.ceil, x` (`float`) | `float` | Smallest integral value not less than `x`. |
| `math.round, x` (`float`) | `float` | Nearest integral value to `x`. |
| `math.sin, rad` (`float`) | `float` | Sine of `rad` (in radians). |
| `math.cos, rad` (`float`) | `float` | Cosine of `rad` (in radians). |
| `math.tan, rad` (`float`) | `float` | Tangent of `rad` (in radians). |
| `math.hypot, x, y` (`float`, `float`) | `float` | Euclidean norm $\sqrt{x^2 + y^2}$. |
| `math.clamp, val, min_v, max_v` (`float`, `float`, `float`) | `float` | Clamps `val` to the inclusive range `[min_v, max_v]`. |

### Example

    imports;
        math;

    start
        h as float is math.hypot, 3.0, 4.0;
        c as float is math.clamp, 150.0, 0.0, 100.0;
        print hypot':' {h} | clamped':' {c};
    end

---

## 2. `strings` Module

Provides string trimming, case conversion, searching, replacement, splitting, and joining.

### Functions
| Signature | Returns | Description |
|---|---|---|
| `strings.trim, s` (`string`) | `string` | Removes leading and trailing whitespace (`' '`, `\t`, `\r`, `\n`). |
| `strings.to_upper, s` (`string`) | `string` | Converts ASCII characters in `s` to uppercase. |
| `strings.to_lower, s` (`string`) | `string` | Converts ASCII characters in `s` to lowercase. |
| `strings.contains, s, sub` (`string`, `string`) | `bool` | Returns `true` if `sub` occurs anywhere inside `s`. |
| `strings.starts_with, s, prefix` (`string`, `string`) | `bool` | Returns `true` if `s` begins with `prefix`. |
| `strings.ends_with, s, suffix` (`string`, `string`) | `bool` | Returns `true` if `s` ends with `suffix`. |
| `strings.replace, s, old, new` (`string`, `string`, `string`) | `string` | Replaces all occurrences of `old` in `s` with `new`. |
| `strings.split, s, delim` (`string`, `string`) | `list of string` | Splits `s` on `delim` into a list of substrings. |
| `strings.join, parts, sep` (`list of string`, `string`) | `string` | Concatenates `parts` separated by `sep`. |

### Built-in String Properties
* `s.len` (`integer`): Returns the byte length of `s`.

### Example

    imports;
        strings;

    start
        raw as string is '   alpha,beta,gamma   ';
        cleaned as string is strings.trim, raw;
        upper as string is strings.to_upper, cleaned;
        parts as list of string is strings.split, cleaned, ',';
        rejoined as string is strings.join, parts, ' -  ';
        print {upper} -> {rejoined};
    end

---

## 3. `io` Module

Provides file system existence checks and text file reading, writing, and appending.

### Functions
| Signature | Returns | Description & Errors |
|---|---|---|
| `io.file_exists, path` (`string`) | `bool` | Returns `true` if `path` exists and is accessible. |
| `io.read_text, path` (`string`) | `string` | Reads the full contents of `path`. Raises `IOError` on failure. |
| `io.write_text, path, content` (`string`, `string`) | `none` | Creates or overwrites `path` with `content`. Raises `IOError` on failure. |
| `io.append_text, path, content` (`string`, `string`) | `none` | Appends `content` to `path` (creating it if needed). Raises `IOError` on failure. |
| `io.read_lines, path` (`string`) | `list of string` | Reads `path` into a list of lines (stripping trailing `\n` / `\r\n`). Raises `IOError` on failure. |

### Example

    imports;
        io;

    start
        path as string is '/'tmp'/'example.txt;
        io.write_text, path, Line one'\n'Line two'\n';
        io.append_text, path, Line three'\n';

        if io.file_exists, path;
            lines as list of string is io.read_lines, path;
            print Read {lines.len} lines.;
    end

---

## 4. `gui` Module (GTK3 Backend)

Provides declarative indented window layouts, input widgets, event callbacks, and modal dialogs compiled against GTK3 (`pkg-config --cflags --libs gtk+-3.0`).

### Containers & Lifecycle
| Construct | Description |
|---|---|
| `gui.window, title, width, height;` | Creates the top-level window (`win`) and opens an indented child layout block. |
| `gui.vbox, spacing;` | Vertical box container; indents child widgets packed top-to-bottom. |
| `gui.hbox, spacing;` | Horizontal box container; indents child widgets packed left-to-right. |
| `gui.run;` | Enters the GTK3 main event loop and blocks until the window is closed. |

### Widgets & Properties
Widgets are instantiated with `<name> as gui.<widget>[, args];`:

| Widget | Properties | Supported Event Bindings |
|---|---|---|
| `gui.label, text;` | `.text` (`string`) | — |
| `gui.entry;` | `.text` (`string`) | `on_change, <func>;` |
| `gui.text_view, width, height;` | `.text` (`string`) | — |
| `gui.button, label;` | `.text` (`string`) | `on_click, <func>;` |
| `gui.checkbox, label;` | `.checked` (`bool`), `.text` (`string`) | `on_toggle, <func>;` |

### Modal Dialogs
| Signature | Returns | Description |
|---|---|---|
| `gui.message, parent, title, body;` | `none` | Displays an informational modal dialog over `parent` (e.g. `win`). |
| `gui.confirm, parent, title, question;` | `bool` | Displays a Yes/No confirmation modal dialog and returns `true` if confirmed. |

---

## 5. Built-in List Operations

Dynamic lists (`list of <T>`) support built-in operations without requiring a module import:

| Operation | Description & Errors |
|---|---|
| `xs as list of <T> is empty;` | Initializes an empty typed list. |
| `append, xs, value;` | Appends `value` (of type `<T>`) to the end of `xs`. |
| `xs.len` | Evaluates to the current element count (`integer`). |
| `xs[index]` | Zero-based element access. Raises `IndexError` if out of bounds. |

---

## 6. Standard Exceptions

Exceptions can be raised manually with `raise <ExceptionName>, <message>;` and caught in `try; ... exception <ExceptionName>;` blocks. Inside the `exception` block, `{error_message}` contains the active error string.

| Exception Type | Common Triggers |
|---|---|
| `ValueError` | Domain errors such as `math.sqrt` on a negative number, or custom validation failures. |
| `ZeroDivisionError` | Division or modulo by zero (`/` or `\` or `%`), or explicit `raise ZeroDivisionError, ...;`. |
| `IOError` | Missing files, permission failures, or read/write errors in `io.*`. |
| `IndexError` | Out-of-range indexing on a `list`. |
| `RuntimeError` | General runtime assertion or state failures. |

### Catching Multiple Exception Types

    try;
        val as float is math.sqrt, -1.0;
    exception ValueError;
        print Invalid value':' {error_message};
    exception RuntimeError;
        print Runtime failure':' {error_message};
# langc Language Syntax Reference

`langc` is a statically typed, indentation-scoped compiled language that transpiles to C17. Statements end with a semicolon (`;`), and compound blocks are delimited by indentation rather than curly braces.

---

## 1. Program Structure

A `langc` source file consists of an optional `imports;` header followed by a `start ... end` block:

    imports;
        math;
        strings;
        io;

    start
        print Hello, world!;
    end

* **`imports;`**: Introduces an indented list of standard library or local module names, one per line, each terminated by `;`.
* **`start ... end`**: Marks the main program block. Top-level functions, classes, and entry statements live inside `start ... end`.

---

## 2. Indentation & Blocks

`langc` uses significant indentation to define nested scopes:

* **Indenting:** Any header statement ending with `;` that opens a suite (such as `imports;`, `if ...;`, `else;`, `loop ...;`, `while ...;`, `select ...;`, `try;`, `exception ...;`, `params`, `returns`, `body`, or GUI containers) expects an indented block on the following line.
* **Width rules:** Spaces or tabs may be used (1 tab equals 4 columns). Every line within the same block must align to the exact same column width; dedenting closes one or more open blocks.
* **Blank & comment-only lines:** Lines containing only whitespace or comments do not affect indentation depth.

---

## 3. Comments

`langc` supports single-line and multi-line comments using double quotes:

    "This is a single-line comment."

    ""
    This is a multi-line comment.
    It can span multiple lines anywhere in a file,
    including inside indented blocks.
    ""

* **Single-line (`"..."`):** Begins at a single `"` and skips to the closing `"` or the end of the line.
* **Multi-line (`"" ... ""`):** Begins at `""` and skips across lines until the matching closing `""`.
* **Legacy `#` comments:** `#` to end-of-line is also ignored by the lexer.

---

## 4. Types & Variables

### Primitive & Container Types
| Keyword | Description | Example Literal / Initializer |
|---|---|---|
| `integer` | 64-bit signed integer | `42`, `-7` |
| `float` | 64-bit floating-point number | `3.14159`, `0.5` |
| `string` | UTF-8 text string | `Hello`, `'   padded   '` |
| `bool` | Boolean value | `true`, `false` (`True`, `False`) |
| `object` | Class or widget instance | `gui.entry` |
| `list of <type>` | Typed dynamic list | `empty`, `list of integer` |
| `dic of <k>, <v>` | Typed key-value dictionary | `empty` |
| `none` | Empty / void return type | `none` |

### Declaration & Assignment
Variables are declared with `<name> as <type> is <value>;` and reassigned with `<name> is <value>;`:

    count as integer is 10;
    ratio as float is 2.5;
    active as bool is true;
    names as list of string is empty;

    count is count + 1;
    append, names, Alice;

---

## 5. Strings, Escapes & Interpolation

In string contexts (such as `as string is ...;`, `print ...;`, and string arguments), `langc` treats text as raw unquoted characters up to `;` or `,`, while recognizing single-quote escapes and `{...}` interpolation:

    user as string is Alice;
    greeting as string is Hello, {user}! Count is {count + 1}.;
    print {greeting};

### Escaping & Single-Quoted Literals
* **Leading/trailing whitespace:** Wrap strings in single quotes (`'...'`) to preserve leading or trailing spaces:

      padded as string is '   alpha,beta,gamma   ';

* **Empty string:** Written as `''`:

      empty_text as string is '';

* **Escaped characters & delimiters:** Use `'...'` or `''` inside raw strings to escape `;`, `,`, `:`, `=`, `?`, `'`, or control escapes (`'\n'`, `'\t'`, `'\r'`, `'\\'`):

      print Status':' OK';' Ready;

* **Interpolation (`{expr}`):** Expressions inside `{...}` are evaluated and converted to strings inline.

---

## 6. Operators

* **Arithmetic:** `+`, `-`, `*`, `/` (float division), `\` (integer floor division), `%` (modulo)
* **Comparison:** `==`, `!=`, `<`, `<=`, `>`, `>=`
* **Logical:** `and`, `or`, `not`
* **Membership:** `in`
* **Call / Argument Separator:** Comma-separated arguments following a callable (`func_name, arg1, arg2;`)

---

## 7. Functions & `async`

Functions are declared with `function` (or `async function`), optional `params` and `returns` sections, and an indented `body`:

    function add_numbers;
        params
            a as integer;
            b as integer;
        returns
            integer;
        body
            return a + b;

* Functions without parameters omit `params`.
* Functions that do not return a value omit `returns` (or specify `none;`).
* Asynchronous functions use `async function <name>;` and are awaited with `waiting`.

---

## 8. Control Flow

### Conditionals (`if` / `else`)

    if count > 10;
        print Large;
    else;
        print Small;

### Loops (`loop` / `while`)

    "Range loop with optional step"
    loop i from 0 to 10 step 2;
        if i == 6;
            continue;
        if i == 8;
            break;
        print {i};

    "Collection iteration"
    loop item in names;
        print {item};

    "Condition loop"
    while count > 0;
        count is count - 1;

### Pattern Selection (`select` / `opt` / `default`)

    select code;
        opt 200;
            print OK;
        opt 404;
            print Not Found;
        default;
            print Unknown;

---

## 9. Error Handling (`try` / `exception` / `raise`)

Exceptions are caught by type name inside `try; ... exception <Type>;` blocks and thrown with `raise`:

    try;
        if divisor == 0;
            raise ZeroDivisionError, division by zero;
        result as float is 10.0 / divisor;
    exception ZeroDivisionError;
        print Caught error':' {error_message};

Inside an `exception` handler block, `{error_message}` holds the runtime message passed to `raise` or emitted by the standard library.
# langc GUI Library Reference (`gui` Module)

The `gui` module provides a declarative, indentation-driven syntax for building native desktop applications backed by GTK3. When a `langc` program imports `gui`, the compiler automatically emits GTK3 C bindings and links against `gtk+-3.0`.

---

## 1. Setup & Compilation

### Importing `gui`
Add `gui;` inside the `imports;` block at the top of your `.lc` file:

    imports;
        gui;

### System Requirements & Build Command
Compiling a `gui` program requires GTK3 development headers (`libgtk-3-dev` on Debian/Ubuntu/Mint, `gtk3` on Arch):

    ./build/langc examples/gui_new_syntax.lc -o build/gui_app
    ./build/gui_app

Under the hood, `langc` invokes `pkg-config --cflags --libs gtk+-3.0` when linking any program that imports `gui`.

---

## 2. Window & Layout Hierarchy

GUI layouts mirror the visual containment hierarchy using indentation:

* **`gui.window`** creates the top-level window (implicitly bound to `win` for modal dialogs) and opens an indented child block.
* **`gui.vbox`** and **`gui.hbox`** are box containers that pack indented child widgets vertically or horizontally.
* **`gui.run;`** starts the blocking GTK3 main event loop and displays the window.

### Layout Containers
| Construct | Parameters | Description |
|---|---|---|
| `gui.window, title, width, height;` | `title` (`string`), `width` (`integer`), `height` (`integer`) | Creates the main window (`win`) with pixel dimensions `width` x `height`. |
| `gui.vbox, spacing;` | `spacing` (`integer`) | Vertical layout container; stacks indented children top-to-bottom with `spacing` px between items. |
| `gui.hbox, spacing;` | `spacing` (`integer`) | Horizontal layout container; arranges indented children left-to-right with `spacing` px between items. |
| `gui.run;` | None | Enters the GTK3 event loop until the user closes the window. |

---

## 3. Widgets & Properties

Widgets are instantiated inside layout containers with `<var_name> as gui.<widget>[, args];`. Indented statements directly beneath a widget configure its initial properties or bind event callbacks.

### Widget Catalog
| Widget Syntax | Creation Arguments | Readable / Writable Properties | Description |
|---|---|---|---|
| `name as gui.label, text;` | `text` (`string`) | `.text` (`string`) | Static or dynamically updatable text label. |
| `name as gui.entry;` | None | `.text` (`string`) | Single-line text input field. |
| `name as gui.text_view, width, height;` | `width` (`integer`), `height` (`integer`) | `.text` (`string`) | Multi-line scrollable text editor (`GtkTextView` + `GtkTextBuffer`). |
| `name as gui.button, label;` | `label` (`string`) | `.text` (`string`) | Clickable push button. |
| `name as gui.checkbox, label;` | `label` (`string`) | `.checked` (`bool`), `.text` (`string`) | Two-state toggle checkbox. |

### Initial Property Assignment
Indent `<property> is <value>;` directly under a widget declaration to set its initial state at construction time:

    notes_box as gui.text_view, 400, 140;
        text is Type multi-line notes here...;

### Runtime Property Access & Mutation
Inside callbacks or functions, read and update widget properties using dot notation:

    "Reading widget state"
    current_text as string is title_entry.text;
    is_enabled as bool is upper_chk.checked;

    "Updating widget state"
    status_lbl.text is Updated.;
    notes_box.text is '';

---

## 4. Event Callbacks

Event handlers are standard `langc` `function` blocks declared inside `start ... end` before the `gui.window` layout. Bind a handler by indenting `<event>, <function_name>;` beneath the target widget.

### Supported Events
| Event Directive | Valid Widgets | Trigger Condition |
|---|---|---|
| `on_click, handler_fn;` | `gui.button` | Fires when the user clicks the button. |
| `on_toggle, handler_fn;` | `gui.checkbox` | Fires when the checkbox changes between checked and unchecked. |
| `on_change, handler_fn;` | `gui.entry` | Fires whenever the text inside the entry changes. |

### Callback Scoping Rules
* Event handlers take no `params` and return no value (`none`).
* Widgets declared in the `gui.window` layout are accessible by name inside callback bodies (`status_lbl.text`, `notes_box.text`, `upper_chk.checked`, etc.).

---

## 5. Modal Dialogs

Modal dialogs block interaction with the parent window until dismissed and return control (or a `bool` choice) to the caller.

| Signature | Parameters | Returns | Description |
|---|---|---|---|
| `gui.message, parent, title, body;` | `parent` (`object`), `title` (`string`), `body` (`string`) | `none` | Shows an informational message dialog with an OK button. |
| `gui.confirm, parent, title, question;` | `parent` (`object`), `title` (`string`), `question` (`string`) | `bool` | Shows a Yes/No confirmation dialog; returns `true` if Yes is clicked, `false` otherwise. |

Pass `win` as `parent` to attach the dialog to the main application window:

    gui.message, win, Notice, Operation completed.;

    confirmed as bool is gui.confirm, win, Confirm Reset, Clear all fields'?';
    if confirmed;
        title_entry.text is '';

---

## 6. Complete Example (`examples/gui_new_syntax.lc`)

    imports;
        gui;
        strings;

    start
        "Toggle callback updates the status bar when the checkbox state changes"
        function on_toggle_upper;
            body
                checked as bool is upper_chk.checked;
                if checked;
                    status_lbl.text is Uppercase mode enabled.;
                else;
                    status_lbl.text is Normal case mode.;

        "Button callback reads inputs, transforms text if checked, and shows a dialog"
        function on_preview;
            body
                heading as string is title_entry.text;
                notes as string is notes_box.text;
                checked as bool is upper_chk.checked;
                if checked;
                    heading is strings.to_upper, heading;
                    notes is strings.to_upper, notes;
                gui.message, win, {heading}, {notes};

        "Button callback confirms before clearing the multi-line text view"
        function on_clear;
            body
                ok as bool is gui.confirm, win, Confirm Clear, Clear all notes'?';
                if ok;
                    notes_box.text is '';
                    status_lbl.text is Notes cleared.;

        "Declarative window and container layout"
        gui.window, Notes Demo, 420, 280;
            gui.vbox, 8;
                gui.hbox, 6;
                    title_entry as gui.entry;
                    upper_chk as gui.checkbox, Uppercase;
                        on_toggle, on_toggle_upper;
                notes_box as gui.text_view, 400, 140;
                    text is Type multi-line notes here...;
                gui.hbox, 6;
                    preview_btn as gui.button, Preview Dialog;
                        on_click, on_preview;
                    clear_btn as gui.button, Clear Notes;
                        on_click, on_clear;
                status_lbl as gui.label, Ready.;
            gui.run;
    end
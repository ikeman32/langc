#!/usr/bin/env bash
set -euo pipefail

LANGC="${1:-./build/langc}"
TMP_DIR="$(mktemp -d /tmp/langc_test.XXXXXX)"
trap 'rm -rf "$TMP_DIR"' EXIT

PASS=0
FAIL=0

pass() {
    printf "  [PASS] %s\n" "$1"
    PASS=$((PASS + 1))
}

fail() {
    printf "  [FAIL] %s: %s\n" "$1" "$2" >&2
    FAIL=$((FAIL + 1))
}

assert_contains() {
    local label="$1"
    local haystack="$2"
    local needle="$3"
    if printf "%s" "$haystack" | grep -Fq -- "$needle"; then
        return 0
    else
        fail "$label" "expected output to contain '$needle', got: $haystack"
        return 1
    fi
}

echo "=== 1. Compiling & Running examples/*.lc ==="
shopt -s nullglob
EXAMPLES=(examples/*.lc)
shopt -u nullglob

if [ ${#EXAMPLES[@]} -eq 0 ]; then
    fail "examples" "no examples/*.lc files found"
fi

for src in "${EXAMPLES[@]}"; do
    base="$(basename "$src" .lc)"
    bin="$TMP_DIR/$base"
    compile_out=""
    if ! compile_out=$("$LANGC" "$src" -o "$bin" 2>&1); then
        fail "$src" "compilation failed: $compile_out"
        continue
    fi

    # Skip executing interactive GUI windows so gtk_main() does not block headless test runs
    case "$base" in
        gui_demo|gui_*)
            if [ -x "$bin" ]; then
                pass "$src (compiled cleanly; execution skipped for GUI)"
            else
                fail "$src" "expected executable binary at $bin"
            fi
            continue
            ;;
    esac

    # Provide default stdin lines in case the example uses `input`
    run_out=""
    if ! run_out=$(printf "Alice\n42\n3.14\nTrue\nquit\n" | "$bin" 2>&1); then
        fail "$src" "runtime exited with non-zero status: $run_out"
        continue
    fi

    case "$base" in
        stdlib_demo)
            ok=true
            assert_contains "$base (trim/upper)" "$run_out" "Cleaned: alpha,beta,gamma | Upper: ALPHA,BETA,GAMMA" || ok=false
            assert_contains "$base (contains)"   "$run_out" "Contains beta: True" || ok=false
            assert_contains "$base (replace)"    "$run_out" "Replaced: alpha,delta,gamma" || ok=false
            assert_contains "$base (join)"       "$run_out" "Rejoined: alpha -  beta -  gamma" || ok=false
            assert_contains "$base (read_lines)" "$run_out" "Read 3 lines from /tmp/langc_stdlib_test.txt:" || ok=false
            assert_contains "$base (IOError)"    "$run_out" "Caught IOError for missing file: /tmp/does_not_exist_langc.txt" || ok=false
            [ "$ok" = true ] && pass "$src"
            ;;
        math_demo)
            ok=true
            assert_contains "$base (pi/hypot/clamp)" "$run_out" "pi = 3.14159 | hypot = 5 | clamped = 100" || ok=false
            assert_contains "$base (ValueError)"     "$run_out" "Caught ValueError: sqrt domain error: negative input" || ok=false
            [ "$ok" = true ] && pass "$src"
            ;;
        *)
            pass "$src (compiled & exited 0)"
            ;;
    esac
done

echo ""
echo "=== 2. Verifying Compile-Time & Runtime Diagnostics ==="

expect_compile_error() {
    local name="$1"
    local expected_diag="$2"
    local code="$3"
    local lc_file="$TMP_DIR/${name}.lc"
    local out_bin="$TMP_DIR/${name}"

    printf "%s\n" "$code" > "$lc_file"
    set +e
    local err_out
    err_out=$("$LANGC" "$lc_file" -o "$out_bin" 2>&1)
    local rc=$?
    set -e

    if [ "$rc" -eq 0 ]; then
        fail "diag:$name" "expected compilation failure, but succeeded"
        return
    fi
    if assert_contains "diag:$name" "$err_out" "$expected_diag"; then
        pass "diag:$name ($expected_diag)"
    fi
}

# 2a. Lexer error: unterminated single-quoted literal
expect_compile_error "lex_unterminated_quote" "error: unterminated single-quoted literal" \
'start
    s as string is '\''unterminated;
end'

# 2b. Parser error: missing start block
expect_compile_error "parse_missing_start" "parse error:" \
'    x as integer is 10;
end'

# 2c. Type error: assigning string variable to integer variable
expect_compile_error "type_mismatch_decl" "type error: cannot initialize 'count' of type 'integer' with 'string'" \
'start
    msg as string is hello;
    count as integer is msg;
end'

# 2d. Type error: wrong argument type to stdlib function
expect_compile_error "type_wrong_arg" "type error: argument 1 of 'sqrt' expects 'float', got 'string'" \
'imports, math;
start
    x as float is math.sqrt, '\''not_a_number'\'';
end'

# 2e. Type error: undefined variable
expect_compile_error "type_undef_var" "type error: undefined variable 'missing_var'" \
'start
    print {missing_var};
end'

# 2f. Type error: break outside loop
expect_compile_error "type_break_outside_loop" "type error: 'break' outside of loop" \
'start
    break;
end'

# 2g. Type error: return type mismatch
expect_compile_error "type_return_mismatch" "type error: function 'get_num' expects return type 'integer', got 'string'" \
'start
    function get_num;
        params, returns integer;
        body
            msg as string is wrong_type;
            return msg;
end'

# 2h. Runtime exception: ZeroDivisionError caught by try/exception
cat > "$TMP_DIR/rt_div_zero.lc" <<'EOF'
start
    try;
        x as integer is 10 \ 0;
        print {x};
    exception ZeroDivisionError;
        print Caught div zero':' {error_message};
end
EOF

if "$LANGC" "$TMP_DIR/rt_div_zero.lc" -o "$TMP_DIR/rt_div_zero" >/dev/null 2>&1; then
    div_out=$("$TMP_DIR/rt_div_zero" 2>&1)
    if assert_contains "runtime:ZeroDivisionError" "$div_out" "Caught div zero: division by zero"; then
        pass "runtime:ZeroDivisionError"
    fi
else
    fail "runtime:ZeroDivisionError" "failed to compile ZeroDivisionError test"
fi

# --- Comment Syntax Test ("..." single-line & ""..."" multi-line) ---
cat << 'EOF' > "$TMP_DIR/comments_test.lc"
"Top-level single-line comment"
""
Top-level multi-line comment
spanning multiple lines before start
""
start
    "Indented single-line comment"
    x as integer is 10; "Inline trailing comment"
    ""
    Indented multi-line comment
    inside the start block
    ""
    if x == 10;
        "Comment inside conditional block"
        x is x + 5;
    print Result':' {x};
end
EOF

if "$LANGC" "$TMP_DIR/comments_test.lc" -o "$TMP_DIR/comments_test_bin" >"$TMP_DIR/comments_compile.log" 2>&1; then
    run_out=$("$TMP_DIR/comments_test_bin" 2>&1)
    assert_contains "runtime:comments_syntax" "$run_out" "Result: 15"
else
    fail "runtime:comments_syntax" "failed to compile comments test: $(cat "$TMP_DIR/comments_compile.log")"
fi

echo ""
printf "Results: %d passed, %d failed\n" "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]


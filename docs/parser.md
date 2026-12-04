# Maintainer Guide: Parser Module

> **Audience:** Developers maintaining or extending the recursive descent parser in `src/ti_build_parser.c`.

---

## 1. Struct: `parser_t` (`struct PARSER_STRUCT`)

Defined in `src/include/ti_build_parser.h`:

```c
typedef struct PARSER_STRUCT {
    alloc_hdr_t **alloc_list; // Dedicated allocation list pointer
    lexer_t *lexer;         // Underlying lexer token generator
    token_t *current_token; // Active lookahead token (LL(1) window)
} parser_t;
```

### Purpose & Field Contribution
The parser uses an **LL(1)** recursive descent strategy with selective **LL(2)** lookahead.

| Field | Type | Purpose & Contribution to Logic |
| :--- | :--- | :--- |
| `alloc_list` | `alloc_hdr_t **` | **Build Allocation Tracking List:** Pointer to build-time allocation list head pointer. Passed to all `ast_init` calls and dynamic array resizes. |
| `lexer` | `lexer_t *` | **Input Token Producer:** Retains a reference to the active lexer. Called whenever the parser needs to consume and advance the token stream. |
| `current_token` | `token_t *` | **Lookahead Window:** Always stores the token currently being inspected. Functions query `parser->current_token->type` to decide grammar branches without consuming input prematurely. |

---

## 2. Fundamental Operations: `parser_eat` & `parser_peek`

### `parser_eat(parser_t *parser, int expected_type)`
- **Purpose:** Verifies that the current token matches the grammar's expected terminal symbol, deallocates the eaten token, and advances to the next token.
- **Internal Mechanics:**
  ```c
  if ((int)parser->current_token->type == expected_type) {
      token_t *old_token = parser->current_token;
      parser->current_token = lexer_get_next_token(parser->lexer);
      if (old_token->value != NULL) {
          tracked_free(parser->alloc_list, old_token->value); // Free payload string (e.g. keywords, literals)
          old_token->value = NULL;
      }
      tracked_free(parser->alloc_list, old_token);
      old_token = NULL;
  } else {
      ti_log("[Parser Error] Unexpected token %s ('%s') at " TI_BUILD_AT_FMT "\n",
             token_to_str(parser->current_token->type),
             parser->current_token->value ? parser->current_token->value : "<eof>",
             TI_BUILD_AT_ARGS(parser->lexer, parser->lexer->line_num));
      ti_log_line(parser->lexer->line);
      ti_log("Expected token %s, but received %s\n",
             token_to_str(expected_type),
             token_to_str(parser->current_token->type));
      lexer_abort(parser->lexer);
  }
  ```
- **Error Behavior:** Any syntax deviation logs the error with its file and line (`at <path>:<line>`, or `at line <line>` when the source has no path), then the offending line from `parser->lexer->line`, then calls `lexer_abort()`. It does not return: it jumps back to `ti_program_compile()`, which frees the whole program and returns `NULL` with `TI_ERR_SYNTAX`. The host program keeps running.
- **Import names:** `import` reads a module name as `('./' | '../')* ID ('/' ID)*` with `parser_eat` for every token (`TOKEN_DOT`, `TOKEN_SLASH`, `TOKEN_ID`), so any other token there is reported by this same message. The tokens are joined back into one string (`"../lib/a"`); without `as`, the alias is the last `ID`.
- **Memory Invariant:** Frees both the eaten `token_t` struct and any associated heap-allocated `value` payload (`tracked_free(old_token->value)`), preventing memory accumulation during parsing.

### `parser_eat_word(parser_t *parser, const char *word)`
- Eats a **contextual word**: a `TOKEN_ID` whose text is exactly `word` (`strcmp`). Used for `error` and `as` in the catch header, which are not keywords so scripts can still use them as names.
- Any other token logs the same `[Parser Error] Unexpected token ...` header and source line as `parser_eat`, then `Expected '<word>', but received <token>`, and calls `lexer_abort()`.
- (`import ... as` predates it and still checks `"as"` inline.)

### `parser_peek(parser_t *parser)` (Tricky / Hard Logic)
- **Purpose:** Inspects the *token after next* without consuming anything from the real lexer.
- **Why this function exists:**
  When parsing a type keyword like `int`, the parser cannot know whether it is encountering:
  1. A variable definition: `int x = 5;` (peek sees identifier, then `=`)
  2. A function definition: `int add(int a, int b) { ... }` (peek sees identifier, then `(`)
- **Implementation Mechanics:**
  ```c
  static token_t *parser_peek(parser_t *parser)
  {
      lexer_t *temp_lexer = lexer_copy(parser->lexer);
      token_t *discarded = lexer_get_next_token(temp_lexer);
      if (discarded->value != NULL) {
          tracked_free(discarded->value);
      }
      tracked_free(discarded);
      token_t *next_token = lexer_get_next_token(temp_lexer);
      tracked_free((void *)temp_lexer);
      return next_token;
  }
  ```
- **Maintainer Caveat:** It clones the entire lexer state with `lexer_copy()`, scans ahead on the clone, safely deallocates the intermediate lookahead token (`discarded`), returns `next_token`, and destroys the cloned lexer. The caller (e.g. `parser_parse_definition`) is strictly responsible for freeing `next_token->value` and `next_token` immediately after checking `next_token->type`.

---

## 3. Expression Grammar & Precedence Climbing

Expressions are parsed using a strict precedence hierarchy where lower precedence functions call higher precedence functions.

```
parser_parse_expr()        [Precedence 1: Logical OR (||), Logical AND (&&)]
       │
       ▼
parser_parse_comparison()  [Precedence 2: Relational (==, !=, <, <=, >, >=)]
       │
       ▼
parser_parse_bit_or()      [Precedence 3: Bitwise OR (|)]
       │
       ▼
parser_parse_bit_xor()     [Precedence 4: Bitwise XOR (^)]
       │
       ▼
parser_parse_bit_and()     [Precedence 5: Bitwise AND (&)]
       │
       ▼
parser_parse_shift()       [Precedence 6: Shift (<<, >>)]
       │
       ▼
parser_parse_additive()    [Precedence 7: Addition (+), Subtraction (-)]
       │
       ▼
parser_parse_term()        [Precedence 8: Multiplication (*), Division (/), Remainder (%)]
       │
       ▼
parser_parse_primary()     [Precedence 9: Unary (!, ~, -, +), Grouping (expr), Literals, Identifiers, Calls]
```

Bitwise levels sit **above** comparisons (as in Python, unlike C), so `x & 0x80 == 0x80` parses as `(x & 0x80) == 0x80`. The four bitwise/shift levels share `parser_parse_binary_level()`, which builds the left-associative `AST_BINARY_EXPR` chain for the operator tokens of one level.

### Precedence Level Implementations

#### Level 1: `parser_parse_expr(parser_t *parser)`
- Evaluates logical OR (`||`) and logical AND (`&&`) (same level, left-associative).
- First calls `parser_parse_comparison()`.
- While the current token is `TOKEN_LOGIC_OR` or `TOKEN_LOGIC_AND`, consumes it and wraps left and right sub-trees into an `AST_BINARY_EXPR` with `OP_LOGICAL_OR` / `OP_LOGICAL_AND`.

#### Level 2: `parser_parse_comparison(parser_t *parser)`
- Evaluates comparisons (`==`, `!=`, `<`, `<=`, `>`, `>=`).
- Calls `parser_parse_bit_or()`.
- While the current token is a comparison, builds left-associative `AST_BINARY_EXPR` nodes.

#### Levels 3-6: bitwise and shift (`int` operands, checked at run time)
- `parser_parse_bit_or` (`|` &rarr; `OP_BIT_OR`), `parser_parse_bit_xor` (`^` &rarr; `OP_BIT_XOR`), `parser_parse_bit_and` (`&` &rarr; `OP_BIT_AND`), `parser_parse_shift` (`<<` &rarr; `OP_SHL`, `>>` &rarr; `OP_SHR`).
- Each calls the next level down (`bit_or` &rarr; `bit_xor` &rarr; `bit_and` &rarr; `shift` &rarr; `additive`) through `parser_parse_binary_level()`.

#### Level 7: `parser_parse_additive(parser_t *parser)`
- Evaluates `+` and `-`.
- Calls `parser_parse_term()`.
- Converts token type to `OP_ADD` or `OP_SUB` via `token_type_to_op()`.

#### Level 8: `parser_parse_term(parser_t *parser)`
- Evaluates `*`, `/` and `%` (`TOKEN_PERCENT`), left-associative.
- Calls `parser_parse_primary()`.
- Converts token type to `OP_MUL`, `OP_DIV` or `OP_MOD`.
- **Compound assignment** (`parser_parse_assignment_expr`): `+=`, `-=`, `*=`, `/=`, `%=` (`TOKEN_PERCENT_EQUALS` &rarr; `OP_MOD`) and `++` / `--` become `target = target <op> rhs` (the target is cloned with `ast_clone`). `parser_is_update_token` lists the same tokens, so a statement or a `for` step starting with them is an assignment.

#### Level 9: `parser_parse_primary(parser_t *parser)` (Leaves & Unary)
- **Parenthesized Expressions:** If `current_token == TOKEN_LPAREN`, eats `(`, calls root `parser_parse_expr()`, and eats `)`.
- **Unary Operators:** If `current_token` is `!`, `~`, `-`, or `+`, eats the operator, recursively calls `parser_parse_primary()`, and wraps into an `AST_UNARY_EXPR` (`OP_NOT`, `OP_BNOT`, `OP_NEG`, `OP_POS`).
- **Literals:** Directly constructs `AST_INT_LITERAL`, `AST_FLOAT_LITERAL`, `AST_STRING_LITERAL`, `AST_BOOLEAN`, or `AST_NULL` (`TOKEN_KW_NULL`, a leaf with no payload). An integer token starting with `0x`/`0X` is converted with `strtoul(..., 16)` (wraps to 32-bit like C). Every other integer uses `strtoll` (it saturates instead of wrapping) and must be `<= INT_MAX`, otherwise `[Parser Error] Integer literal <text> does not fit an int (max 2147483647)` and `lexer_abort` (`TI_ERR_SYNTAX`). The literal is always positive: a leading `-` is a separate `AST_UNARY_EXPR`, so `-2147483648` is rejected as well (no special case; scripts write `-2147483647 - 1`).
- **Identifiers vs Calls:** If `TOKEN_ID`:
  - Saves the identifier name.
  - Eats `TOKEN_ID`.
  - If next token is `TOKEN_LPAREN`, delegates to `parser_parse_function_call(parser, func_name)`.
  - Otherwise, builds `AST_IDENTIFIER`.
  - Then, while the next token is `[`, wraps the node so far into `AST_ARRAY_ACCESS { object = node, index_expr }` (`s[0]["k"]`, `f()[1]`): the container of a subscript is an expression (`ast_t *object`), like the receiver of `method_call` / `attribute`. Then `.member` chains are parsed by `parser_parse_member_access`.

---

## 4. Statement & Declaration Logic

### Disambiguating Function Definition vs Variable Definition
In `parser_parse_definition(parser_t *parser)`:
1. The parser sees a type keyword (`int`, `float`, `string`, `bool`, `void`).
2. It calls `parser_peek(parser)` to check the token following the identifier:
   - If the peeked token is `(`, it branches to `parser_parse_function_definition()`.
   - Otherwise, it branches to `parser_parse_variable_definition()`.

### Variable Definition: `parser_parse_variable_declaration`
- Called after `<type> <name>` by `parser_parse_definition` (statement; it routes `=`, `[` and `;` here) and by the `for` init. It never eats `;`: the statement caller eats it, the `for` header eats it as its separator.
- Forms: `<type> name;` (`value` and `size` NULL: the runtime creates the default value), `<type> name = <expr>;` (`value`), `list <elem> name[<expr>];` (`size`).
- `[` with a non-list type logs `Only a list can be declared with a size ('name')` and aborts. After `]` nothing else is parsed, so `= ...` hits the caller's `parser_eat(TOKEN_SEMI)`.
- The size is any expression; its type and range are checked by the runtime (`eval_sized_list` in `ti_runtime_eval_variable.c`).

### Function Definition & Typed Parameters
- **`parser_parse_param(parser_t *parser)`:** Parses a typed parameter declaration `<type> <param_name>` (e.g. `int a`, `string s`). Returns an `AST_PARAM` node storing `param_type` and `param_name`.
- **`parser_parse_function_definition(parser_t *parser)`:** Parses `<return_type> <func_name>(<type> param1, <type> param2, ...) { <body> }`.
  - Consumes return type and function identifier.
  - Consumes `(` and iterates over comma-separated parameter declarations using `parser_parse_param()`, storing them in an `ast_t **params` array and counting them in `param_count`.
  - Parses the function body compound block via `parser_parse_statements()`.
  - Returns an `AST_FUNCTION_DEFINITION` node.

### `parser_parse_statements` & Compound Block Building
- Gathers a sequence of statements inside curly braces `{ ... }` or at the file top-level.
- Dynamically resizes an array of `ast_t *` pointers (`statements`) using `tracked_realloc`.
- Returns an `AST_COMPOUND` node storing the statement count and array of statement ASTs.

### Jump & Control Flow Statements (`return`, `break`, `continue`)
- **`parser_parse_return_statement(parser_t *parser)`:**
  - Consumes `TOKEN_KW_RETURN`.
  - Checks if lookahead token is `TOKEN_SEMI` (void `return;`). If so, sets `return_statement.value = NULL`.
  - Otherwise, parses the return expression via `parser_parse_expr(parser)`.
  - Consumes `TOKEN_SEMI` and returns `AST_RETURN_STATEMENT`.
- **`parser_parse_break_statement(parser_t *parser)`:**
  - Consumes `TOKEN_KW_BREAK` and `TOKEN_SEMI`.
  - Returns leaf node `AST_BREAK_STATEMENT`.
- **`parser_parse_continue_statement(parser_t *parser)`:**
  - Consumes `TOKEN_KW_CONTINUE` and `TOKEN_SEMI`.
  - Returns leaf node `AST_CONTINUE_STATEMENT`.
- **Contextual Validation Strategy:**
  - In accordance with the decoupling architecture (Method 2), the parser parses `break;` and `continue;` unconditionally into valid AST nodes without loop depth tracking. Contextual validation (verifying whether a `break`/`continue` statement resides inside an active loop boundary) is enforced by the Visitor during runtime execution.

### `try` statement: `parser_parse_try_statement(parser_t *parser)`
- Grammar: `try <compound> catch ( error as <ID> ) <compound>`. Reached from `case TOKEN_KW_TRY:` in `parser_parse_statement`.
- `int line = parser->lexer->line_num` is read **before** eating `try`, so the node carries the line of `try` (not of the end of the catch block).
- Sequence: `parser_eat(TOKEN_KW_TRY)`, `body = parser_parse_statements` (requires `{`), `parser_eat(TOKEN_KW_CATCH)`, `parser_eat(TOKEN_LPAREN)`, `parser_eat_word("error")`, `parser_eat_word("as")`, `error_name = parser_take_identifier` (moves the string out of the token: the AST owns it), `parser_eat(TOKEN_RPAREN)`, `catch_body = parser_parse_statements`.
- Builds `AST_TRY_STATEMENT` with `try_statement.body`, `.error_name`, `.catch_body`.
- Errors: no `catch` → `Expected token 'catch'`; no brace → `Expected token '{'`; `catch (dict e)` → `Expected 'error', but received 'dict'`; `catch (error e)` → `Expected 'as', but received ID`; `catch (error as)` → `Expected token ID, but received ')'`.
- Keywords: `try` → `TOKEN_KW_TRY`, `catch` → `TOKEN_KW_CATCH` (in `lexer_collect_id`, after `import`).


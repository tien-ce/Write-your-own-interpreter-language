# Native Functions

> **Audience:** C developers exposing hardware drivers (GPIO, I2C, Modbus, MQTT) and system services to TI scripts. Values in C: [VALUES.md](VALUES.md). Raising errors: [ERRORS.md](ERRORS.md).

---

## 1. The Signature (`native_fn_t`)

Defined in `src/include/ti_type.h`:
```c
typedef value_t *(*native_fn_t)(ti_handle_t handle, value_t **args, int argc);
```
* **`handle` (`ti_handle_t`)**: an opaque, generation-checked reference to the calling runtime. A native never sees `ti_runtime_t *`; every interaction (raising an error, waiting, posting) goes through the handle.
* **`args` (`value_t **`)**: the evaluated arguments, **borrowed** (section 4).
* **`argc`**: the number of arguments the script passed.
* **Return (`value_t *`)**: a newly allocated value the interpreter takes over (section 5), or `NULL` after `ti_raise_error` ([ERRORS.md](ERRORS.md)).

---

## 2. Registering

### 2.1 One function
```c
bool register_builtin_function(const char *name,
                               val_type_t return_type,
                               const param_t *params,
                               int param_count,
                               native_fn_t function);
```
Defined in `src/include/ti_type_func.h`:
* `name`: identifier used by scripts.
* `return_type`: the type the native returns (`VAL_INT`, `VAL_VOID`, `VAL_DICT`, ...). Informational: the runtime does not check what a native returns.
* `params`: array of `param_t` (`{ type, name, element_type, handle_type }`). Build each entry with a macro from `src/include/ti_type_func.h`; the fields a macro does not take get their "accept any" value:

  | Macro | Accepts |
  | :--- | :--- |
  | `PARAM("ms", VAL_INT)` | a value of that type (`VAL_ANY` accepts any type, see 3.3) |
  | `PARAM_INT("ms")`, `PARAM_FLOAT`, `PARAM_BOOL`, `PARAM_STRING`, `PARAM_BYTES`, `PARAM_DICT`, `PARAM_FUNC`, `PARAM_ANY` | same as `PARAM` with that type |
  | `PARAM_LIST("names", VAL_STRING)` | a list whose elements have that type (`VAL_NULL`: any list) |
  | `PARAM_HANDLE("dev", &s_device_type)` | a handle of that type descriptor (`NULL`: any handle), see [HANDLES.md](HANDLES.md) |
* `param_count`: number of entries in `params`; the runtime rejects calls with a different argument count. `-1` declares a **fully variadic** function (neither count nor types are checked). `params` may be `NULL` only when `param_count` is `0` or `-1`; otherwise registration fails.
* `function`: the `native_fn_t`.

### 2.2 Many functions with a table
A file that owns several natives lists them in a `ti_builtin_def_t` table (the same five values, one row each) and registers them in one call:
```c
static const param_t s_bytes_param[] = { PARAM("data", VAL_BYTES) };

static const ti_builtin_def_t s_defs[] = {
    { "bytes_to_string", VAL_STRING, s_bytes_param, 1, builtin_bytes_to_string },
    { "crc16",           VAL_INT,    s_bytes_param, 1, builtin_crc16           },
};

void my_topic_register(void)
{
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
}
```
`ti_register_builtin_table` returns `false` if any row failed (for example a duplicate name) but still registers the other rows. Parameter tables are borrowed, never copied: they must outlive the call, so keep them `static const` (2.3).

### 2.3 Parameter tables are `const`
`params` is `const param_t *` everywhere (`register_builtin_function`, `ti_builtin_def_t.params`, `function_t.params`), and `param_t.name` is `const char *`. Declare every table `static const`:
```c
static const param_t s_params[] = { PARAM("port", VAL_INT), PARAM_HANDLE("self", &s_uart_type) };
```
* **Why:** a `static const` table goes to read-only memory (flash on ESP32, `.rodata` on Linux) instead of RAM, and the interpreter never writes to it. Method tables ([HANDLES.md](HANDLES.md)) and module tables ([MODULES.md](MODULES.md)) are `static const` too, so a whole native type or module can live in flash.
* **C++ (ESP32 sketches):** `PARAM("name", ...)` stores a string literal; with `const char *name` this compiles in C++ too.
* **Migration from v2.2.0 and earlier:** `static param_t` tables still compile (non-`const` converts to `const`), but code that writes to `func->params[i]` or assigns `params[i].name` to a `char *` must be changed.

### 2.4 Function or module?
Register a global function (`register_builtin_function`) for what every script uses (`print`, `delay`). Group an API that only some scripts need (`machine`, `modbus`) into a module ([MODULES.md](MODULES.md)).

---

## 3. Patterns

### 3.1 Strictly typed
With exact parameter types, `run_function()` checks the argument count and types **before** calling the native, reports a clear error and unwinds on a mismatch:
```c
#include "src/TienInterpreter.h"
#include "src/include/ti_type.h"
#include "src/include/ti_type_value.h"

static value_t *native_relay_set(ti_handle_t handle, value_t **args, int argc)
{
    (void)argc; /* guaranteed to be 2 by the interpreter */

    int relay_id = args[0]->int_val;
    bool state   = args[1]->bool_val;

    hardware_set_relay(relay_id, state);
    return ti_native_check_alloc(handle, val_new_void(), "relay_set");
}

void register_relay_functions(void)
{
    static const param_t relay_params[] = {
        PARAM("id",    VAL_INT),
        PARAM("state", VAL_BOOL)
    };
    register_builtin_function("relay_set", VAL_VOID, relay_params, 2, native_relay_set);
}
```

### 3.2 Variadic (`param_count = -1`)
For a dynamic number of arguments of any type (such as `print`). Nothing is checked: test `argc` and every `args[i]->type` yourself.
```c
static value_t *native_custom_log(ti_handle_t handle, value_t **args, int argc)
{
    for (int i = 0; i < argc; i++) {
        if (args[i]->type == VAL_STRING) {
            printf("%s ", args[i]->string_val);
        } else if (args[i]->type == VAL_INT) {
            printf("%d ", args[i]->int_val);
        }
    }
    printf("\n");
    return ti_native_check_alloc(handle, val_new_void(), "custom_log");
}

void register_variadic_log(void)
{
    register_builtin_function("custom_log", VAL_VOID, NULL, -1, native_custom_log);
}
```

### 3.3 Any-typed parameters (`VAL_ANY`)
Use `VAL_ANY` when one parameter may be any type but the **argument count (and the other parameters' types) must still be enforced**. This avoids `-1` and re-checking `argc` by hand.
```c
/* log_value(string label, any value): label must be a string, value can be anything */
static value_t *native_log_value(ti_handle_t handle, value_t **args, int argc)
{
    (void)argc; /* guaranteed to be 2 by the interpreter */

    /* args[1] has whatever type the script passed, so branch on it */
    switch (args[1]->type) {
    case VAL_INT:
        printf("%s = %d\n", args[0]->string_val, args[1]->int_val);
        break;
    case VAL_STRING:
        printf("%s = %s\n", args[0]->string_val, args[1]->string_val);
        break;
    default:
        ti_raise_error(handle, TI_ERR_TYPE_MISMATCH, "log_value: 'value' must be int or string, got %s",
                       val_type_to_str(args[1]->type));
        return NULL;
    }
    return ti_native_check_alloc(handle, val_new_void(), "log_value");
}

void register_log_value(void)
{
    static const param_t params[] = {
        PARAM("label", VAL_STRING),
        PARAM("value", VAL_ANY),
    };
    register_builtin_function("log_value", VAL_VOID, params, 2, native_log_value);
}
```
Script: `log_value("n", 5);` prints `n = 5`; `log_value("f", 1.5);` stops the script with `log_value: 'value' must be int or string, got float` at that line.

* `VAL_ANY` is for **native parameters only**. Scripts have no `any` keyword, and no value, variable or return type is ever `VAL_ANY` (`val_init(VAL_ANY)` returns `NULL`). `run_function` skips the type check for such a parameter.
* The native must check `args[i]->type` itself before reading a union member.
* Use `-1` only when the argument **count** is also open (like `print`, or an optional argument such as `to_int(value [, base])`).
* When the result type follows the arguments (`abs`, `min`, `max`), declare the return type as `VAL_ANY`.
* The core `to_string(any)`, `to_float(any)` and `to_bool(any)` are registered this way.

---

## 4. Arguments: What the Runtime Checked

Before your C function runs, the runtime already checked, for every call:

| Check | Done by runtime? | Error raised |
| :--- | :--- | :--- |
| Argument **count** equals `param_count` | Yes, unless `param_count == -1` | `TI_ERR_INVALID_ARG` |
| Argument **type** equals `params[i].type` | Yes, unless that parameter is `VAL_ANY` (or the function is variadic) | `TI_ERR_TYPE_MISMATCH` |
| `list` element type equals `params[i].element_type` | Yes, when `element_type` is not `VAL_NULL` | `TI_ERR_TYPE_MISMATCH` |
| Handle type equals `params[i].handle_type` | Yes, when it is not `NULL` | `TI_ERR_TYPE_MISMATCH` |
| **Value** is acceptable (range, length, protocol rule) | **No, this is your job** | you raise it ([ERRORS.md](ERRORS.md)) |

| Situation | Declare |
| :--- | :--- |
| Fixed count, known types | `param_count = N` with exact types |
| Fixed count, one parameter accepts several types | `VAL_ANY` for that parameter, then check `args[i]->type` and raise `TI_ERR_TYPE_MISMATCH` for the types you refuse |
| Count is open (`print`) or an argument is optional (`to_int(value [, base])`) | `param_count = -1` (check `argc` and types yourself) |

Script side:
```c
relay_set(1, true);       // OK
relay_set("1", true);     // TI_ERR_TYPE_MISMATCH, raised by the runtime
relay_set(1);             // TI_ERR_INVALID_ARG, raised by the runtime
relay_set(99, true);      // OK for the runtime; your native decides if 99 is a valid relay
```

Arguments are **borrowed**: they are valid until your function returns. Never free them, never keep a `value_t *` from `args`, and copy anything you need to keep (`strdup`, `val_copy`). Reading values: [VALUES.md](VALUES.md), section 2.

---

## 5. Return Values

Return a newly allocated `value_t *`; the interpreter owns it from then on:
```c
return val_new_int(42);            // script: int x = my_func();
return val_new_void();             // void function (never val_new_null())
return val_new_string("ok");
return val_new_null();             // "no value" (declared type stays the real one, e.g. VAL_INT)
```

* Return the type you declared as `return_type`, or `null`. The runtime does **not** re-check a native's return type, so a mismatch surfaces later as a confusing error in the script.
* A `VAL_VOID` native returns `val_new_void()`, never `val_new_null()`.
* `null` or an error? Return `null` when the script can go on without the value and should decide (`if (t == null) ...`, e.g. one sensor of several did not answer). Raise an error when continuing would be wrong ([ERRORS.md](ERRORS.md)).
* Never `val_free` what you return. Never return a pointer you got from `args`.
* To return several fields use a `dict`, a `list` or `bytes`. Do **not** use this to report failure (no `{"ok": false, "code": 3}`): raise an error so the script cannot forget to check.
* Returning `NULL` means **"I failed"**, and only after `ti_raise_error`. Never return `NULL` without raising: the runtime has no error to report.
* A `val_new_*` that returns `NULL` (out of memory) is covered by `return ti_native_check_alloc(handle, val_new_int(n), "name");` ([ERRORS.md](ERRORS.md), section 2).
* If the script ignores the result (`my_func();`), the interpreter frees it at the statement boundary.

**Binary links (serial, Modbus...):** return the received frame as one `bytes` value (`val_new_bytes(buf, len)`) instead of writing a native per data type. The script converts it with its own tools: `b[i]` and `b.sub(from, to)` for fields, `b.to_text()` for text, `to_string(b)` for a hex dump, and `x"..."`, `b.push(byte)`, `b.append(other)` or `s.to_bytes()` to build the frame to send back.

---

## 6. Rules and Checklist

1. Declare exact `param_t` types; use `VAL_ANY` for open types and `-1` only for open counts.
2. Validate **values** (ranges, lengths, protocol rules); raise with the right kind ([ERRORS.md](ERRORS.md)).
3. Every error path: free temporaries, `ti_raise_error`, `return NULL`. Never call `exit()` or abort.
4. Expected non-errors (miss, empty) return values, not errors.
5. Return the declared type, newly allocated; never free what you return.
6. **Never keep pointers from `args`** across calls: copy with `strdup` or `val_copy`.
7. **Keep it short.** A native runs while holding the runtime's execution lock, so a long C loop blocks events and `ti_call` callers. Wait with `ti_wait` (time) or `ti_wait_flag` (another thread's I/O), never `sleep()` / `usleep()` or a busy loop ([WAITING.md](WAITING.md)).
8. Reach back into the script only with `ti_post_event` (no answer needed) or `ti_call` (answer needed), never while holding your own lock ([EVENTS_AND_CALLBACKS.md](EVENTS_AND_CALLBACKS.md)).
9. Values are not thread-safe (reference counts are not atomic): never hand a `value_t *` to another thread.

---

## 7. The Core Built-ins (inside the library)

The language's own built-ins ([BUILTINS.md](../script/BUILTINS.md) and the methods in [LANGUAGE.md](../script/LANGUAGE.md)) are natives like yours. They live in flat files in `src/`, one per topic. Each topic with global functions has one `ti_runtime_builtin_<topic>_register()`, called by `ti_register_core_builtins()` (`src/ti_runtime_builtin.c`):

| File | Contains |
| :--- | :--- |
| `ti_runtime_builtin_convert.c` | Globals `to_string`, `to_int`, `to_float`, `to_bool`, `format` |
| `ti_runtime_builtin_math.c` | Globals `pow`, `sqrt`, `exp`, `log`, `log10`, `sin`, `cos`, `tan`, `atan2`, `pi`, `floor`, `ceil`, `round`, `abs`, `min`, `max` |
| `ti_runtime_builtin_bytes.c` | Globals `bytes_to_string`, `string_to_bytes`, and the bytes methods `len`, `push`, `append`, `sub`, `clear`, `to_text` |
| `ti_runtime_builtin_json.c` | Global `from_json` (its own JSON parser, no library) |
| `ti_runtime_error.c/.h` | The `error` handle type of `catch (error as e)` (`ti_error_handle_type`, `ti_error_handle_new`) the global `throw`, and the core module `error` (`error.new`, `error.to_str`, `error.format`, kind constants such as `error.DIV_ZERO`), registered with `ti_register_module` like a host module. Named `ti_runtime_` (not `_builtin_`) because the interpreter itself creates the handle; its register function is `ti_runtime_error_register()`. Details: `docs/visitor.md` 3.6 |
| `ti_runtime_builtin_string.c` | String methods `len`, `trim`, `find`, `sub`, `split`, `to_bytes` |
| `ti_runtime_builtin_list.c` | List methods `len`, `push`, `pop`, `remove`, `clear` |
| `ti_runtime_builtin_dict.c` | Dict methods `len`, `has`, `keys`, `remove`, `clear` |
| `ti_runtime_builtin_text.c/.h` | Internal text buffer shared by the topic files (not public API, not for hosts): `ti_text_buffer_t`, `ti_text_append` (printf-style), `ti_text_append_raw`, `ti_text_append_value` (the text form behind `to_string`) |

### 7.1 Adding a core topic
Create `ti_runtime_builtin_<topic>.c` with its own `static const ti_builtin_def_t` table, declare `ti_runtime_builtin_<topic>_register()` in `include/ti_runtime_builtin.h`, and call it from `ti_register_core_builtins()`. Core built-ins must work on every host, so anything that needs the OS or hardware belongs in the host layer instead (for the CLI: `cli/builtin/`).

### 7.2 Adding methods to a value type (`value.name(...)`)
Create `ti_runtime_builtin_<type>.c` with a `static const ti_builtin_def_t` table whose rows take the receiver as parameter 0 (`param_count` includes it, which is why method errors count self), export only `ti_runtime_builtin_<type>_find_method(name)` from `include/ti_runtime_builtin.h`, and add one `case VAL_<TYPE>:` calling it in the `switch ((int)argv[0]->type)` of `eval_method_call` (`src/ti_runtime_eval_func.c`). Do not call `ti_register_builtin_table` for it: methods are not global functions, so scripts can still name a function `len`. A method native raises with `ti_raise_error`; the `val_<type>_*` layer it calls only returns `ti_status_t`. There is no forwarding layer: each value type is one `case`.

### 7.3 Implementation notes per file

**String methods** (`ti_runtime_builtin_string.c`): static table `s_string_methods`, natives `string_method_*`, exported `ti_runtime_builtin_string_find_method(name)` (`case VAL_STRING:`). Each native reads `argv[0]->string_val`, treating `NULL` (a string never assigned) as `""`. Two static helpers sit in their own section: `string_is_space(c)` (ASCII only: `isspace()` depends on the locale and is undefined for the negative `char` of UTF-8 bytes) and `string_new_slice(handle, start, length, what)`, which creates `val_init(VAL_STRING)`, allocates exactly `length + 1` bytes with `ti_raw_malloc`, copies and attaches them (one copy, no `val_new_string` duplicate) or raises `"<what>: out of memory"`. `trim`, `sub` and every part of `split` go through it. `split` creates the list with `val_new_list(VAL_STRING)`, then loops `strstr(cursor, sep)`: each part is pushed with `val_list_push` (which owns it, also on failure), `cursor` moves past the whole `sep`, and the part after the last `sep` ends the loop; on any failure the whole list is freed before raising. `to_bytes` checks the length against `TI_MAX_BYTES_LEN` first, so a `NULL` from `val_new_bytes` can only mean out of memory.

**List methods** (`ti_runtime_builtin_list.c`): static table `s_list_methods`, natives `list_method_*`, exported `ti_runtime_builtin_list_find_method(name)` (`case VAL_LIST:`). Each native receives the list as `argv[0]` and calls the matching `val_list_*` function ([VALUES.md](VALUES.md), section 4).

**Dict methods** (`ti_runtime_builtin_dict.c`): static table `s_dict_methods`, natives `dict_method_*`, exported `ti_runtime_builtin_dict_find_method(name)` (`case VAL_DICT:`). `len` uses `val_dict_count` and `clear` uses `val_dict_clear`. `keys` reserves the list with `val_list_reserve(count)`, then fills it through `val_dict_foreach` with the callback `dict_collect_key_cb`, which only records a failure in `dict_keys_ctx_t.status` and stops the walk; `dict_method_keys` frees the partial list and raises once.

**Bytes** (`ti_runtime_builtin_bytes.c`): two sections. The global converters `bytes_to_string` / `string_to_bytes` (table `s_defs`, registered by `ti_runtime_builtin_bytes_register`) and the methods (static table `s_bytes_methods`, natives `bytes_method_*`, exported `ti_runtime_builtin_bytes_find_method(name)` for `case VAL_BYTES:`). The `to_text` row points at `builtin_bytes_to_string` itself, so an out of memory message there names `bytes_to_string`. The methods call `val_bytes_len`, `val_bytes_push`, `val_bytes_append`, `val_bytes_slice` and `val_bytes_clear` ([VALUES.md](VALUES.md), section 6). `push`, `append` and `clear` allocate their void result first, so a failure leaves the bytes unchanged.

**`format`** (`ti_runtime_builtin_convert.c`): sections Static Helper Functions and Static Built-in Functions. `format_spec_t { start, length, conversion }` marks one specification inside `fmt` (flag, width and precision stay inside that text; `vsnprintf` applies them). `format_parse_spec(at, spec)` reads `% [0] [width] [.precision] conversion` from the `%` at `at`; it returns `false` for a cut-off spec, an unsupported conversion (anything outside `diuxXocfegs%`, so other flags, `*`, length modifiers and a second `.` all land there), `%%` with something between, or a spec longer than `FORMAT_SPEC_MAX_LEN` (31); `start` / `length` are set also on failure, for the message. It never raises. `format_append_spec(text, spec, value)` copies the spec into `char[FORMAT_SPEC_MAX_LEN + 1]` (the text inside `fmt` has no `'\0'`), checks the value type for the conversion and passes exactly one C value of the matching type to `ti_text_append`: `int` for `d i c`, `(unsigned int)` for `u x X o`, `(double)` for `f e g` (from a float or an int), the string for `s`; it returns `TI_ERR_TYPE_MISMATCH` and never raises. The user's `fmt` is never passed to `vsnprintf` as a whole: C cannot build a `va_list` from `argv`, and a malformed spec or a wrong type there is undefined behaviour, not an error code. `builtin_format` (registered with `param_count = -1`) walks `fmt` twice with `strchr(cursor, '%')`: pass 1 parses every spec (raises with the position) and counts those that take a value, then compares the count with `argc - 1`; pass 2 writes `[cursor, p)` with `ti_text_append_raw`, parses the spec again (same result), writes it with `format_append_spec` and moves `cursor` past it, then writes the tail. Nothing is stored between the passes. One `ti_text_buffer_t` grows for the whole call; on success its `data` is handed to `val_init(VAL_STRING)` without a copy, on every failure it is freed with `ti_raw_free` before raising.

**`from_json`** (`ti_runtime_builtin_json.c`): a recursive-descent parser written for TI, no cJSON. State is `json_parser_t { text, at, kind, position, message[JSON_MESSAGE_SIZE] }`; every `json_parse_*` helper returns a new value or `NULL`, and on `NULL` the reason is already in the parser through `json_fail(p, kind, fmt, ...)`, which keeps only the **first** error and its offset `at - text` (a helper that detects an error at an earlier point moves `p->at` back first, so the position names the start of the bad element, escape or array). Helpers never raise; `builtin_from_json` parses one value with `json_parse_value(p, 0)`, requires only whitespace after it, then raises once with `"from_json: %s at position %d"`. Dispatch is on the first character: `{` object, `[` array, `"` string, `-`/digit number, `\0` end of text, anything else `json_parse_literal` (`true`, `false`, `null`). `depth` counts the containers around a value; `json_parse_object` / `json_parse_array` fail with `TI_ERR_LIMIT_EXCEEDED` when `depth + 1 > TI_MAX_CONTAINER_DEPTH`, which also bounds the C recursion (at most 4 levels). The tree is built fresh, so children go in with `val_list_push_raw` / `val_dict_set_raw` (no deep copy); the 1024-element limit comes back from `val_list_push_raw`, the 1024-key limit is counted in `json_parse_object` because `val_dict_set_raw` has none. Arrays: `[]` fails before any element (no element type to give the list); the list is created with `val_new_list(first->type)` after the first element; `json_list_add` rejects `null`, widens numbers (a new int when the list is float, or all stored ints in place plus `elem_type = VAL_FLOAT` when a float arrives in an int list) and rejects any other mismatch with `"an array of %s cannot contain %s"`. Objects: a repeated key is `val_dict_remove`d first, because `val_dict_set_raw` refuses a new value of another type. Strings: `json_parse_string_text` appends runs of plain characters with one `ti_text_append_raw` each and decodes escapes in `json_parse_escape`; `\uXXXX` goes through `json_read_hex4` and `json_append_utf8` (1 to 4 bytes), a high surrogate must be followed by a `\u` low surrogate, a lone low surrogate and `\u0000` are errors, and control characters below 0x20 must be escaped. A value string hands the buffer to `val_init(VAL_STRING)` without a copy (`""` uses `val_new_string("")`, since nothing was appended); a key buffer is freed after `val_dict_set_raw` (the map copies keys). Numbers: the JSON grammar is checked by hand first, so `strtol` / `strtof` always stop at the checked end; no `.` and no exponent gives an `int` (`errno == ERANGE` or outside `INT_MIN..INT_MAX` is `TI_ERR_VALUE_OUT_OF_RANGE`, correct with a 32-bit `long` too), otherwise a `float` that must be finite (an underflow to zero is accepted).

**Text buffer** (`ti_runtime_builtin_text.c`): `ti_text_append(text, fmt, ...)` measures with `vsnprintf(NULL, 0, ...)` on a `va_copy`, grows once with `text_reserve` (doubling from 32, `ti_raw_realloc` into a temporary so a failure keeps the old block), then writes with a limit of exactly `needed + 1`, so it never overflows; a negative `vsnprintf` result is `TI_ERR_INTERNAL`. `vsnprintf` always returns the full length the text would have, whatever the buffer, so `NULL, 0` is just its measuring form. `ti_text_append_raw(text, chunk, length)` copies with `memcpy` (no `'\0'` needed in `chunk`) and also makes `data` non-NULL for `length == 0`. `fmt` must be a valid C format matching the arguments.

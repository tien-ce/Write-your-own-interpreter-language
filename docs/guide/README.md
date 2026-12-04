# TI Interpreter Guides

Pick the folder by what you write:

| You write | Read | Files |
| :--- | :--- | :--- |
| **TI scripts** (`.ti` files) | [`script/`](script/) | [LANGUAGE.md](script/LANGUAGE.md): syntax, types, operators, control flow, functions, methods of every type, `import` |
| | | [BUILTINS.md](script/BUILTINS.md): every global built-in function (`to_*`, `format`, math, bytes converters) |
| **C code for the host** (natives, drivers, modules) | [`native/`](native/) | [NATIVE_FUNCTIONS.md](native/NATIVE_FUNCTIONS.md): `native_fn_t`, registering functions, parameter tables, arguments, return values, where the core built-ins live |
| | | [VALUES.md](native/VALUES.md): `value_t` types, reading and creating values, lists / dicts / bytes in C, memory ownership |
| | | [ERRORS.md](native/ERRORS.md): `ti_raise_error`, `ti_native_check_alloc`, choosing the error kind, what the script sees |
| | | [HANDLES.md](native/HANDLES.md): native objects (`VAL_HANDLE`): type descriptor, methods, attributes |
| | | [MODULES.md](native/MODULES.md): native modules (`ti_module_t`): functions and constants under one `import` name |
| | | [SCRIPT_MODULES.md](native/SCRIPT_MODULES.md): the module loader that lets `import` load other `.ti` files |
| | | [EVENTS_AND_CALLBACKS.md](native/EVENTS_AND_CALLBACKS.md): `ti_post_event`, `ti_call`, the execution lock, runtime ownership |
| | | [WAITING.md](native/WAITING.md): `ti_wait`, `ti_wait_flag`, `ti_signal_flag`, `ti_give` |

Interpreter internals (lexer, parser, AST, visitor, error unwinding) are in the files directly under [`docs/`](../).

## Native ↔ script: every channel

| I want to... | Direction | Mechanism | Guide |
| :--- | :--- | :--- | :--- |
| Run C code from a script | script → native | Call a registered native function | [NATIVE_FUNCTIONS.md](native/NATIVE_FUNCTIONS.md) |
| Send data into C | script → native | Arguments (`value_t **argv`) | [NATIVE_FUNCTIONS.md](native/NATIVE_FUNCTIONS.md), section 4 |
| Get data back from C | native → script | Return value (`value_t *`) | [NATIVE_FUNCTIONS.md](native/NATIVE_FUNCTIONS.md), section 5 |
| Tell the script "this call failed" | native → script | `ti_raise_error` + `return NULL` | [ERRORS.md](native/ERRORS.md) |
| Give the script an object with methods and attributes | native → script | `VAL_HANDLE` | [HANDLES.md](native/HANDLES.md) |
| Group functions and constants under one `import` name | native → script | `ti_module_t` | [MODULES.md](native/MODULES.md) |
| Push an external event into the script (fire and forget) | native → script | `ti_post_event` | [EVENTS_AND_CALLBACKS.md](native/EVENTS_AND_CALLBACKS.md) |
| Ask the script a question and wait for the answer | native → script | `ti_call` | [EVENTS_AND_CALLBACKS.md](native/EVENTS_AND_CALLBACKS.md) |
| Wait inside a native without freezing the script's events | native | `ti_wait` | [WAITING.md](native/WAITING.md) |
| Block a native until another thread finishes I/O | native ← I/O thread | `ti_wait_flag` + `ti_signal_flag` | [WAITING.md](native/WAITING.md) |

What the two sides **cannot** do:

* A native cannot read or write script variables directly. Data crosses only through arguments, return values, and event/callback arguments. This keeps ownership simple.
* A raised error unwinds to the nearest `try` / `catch` in the script ([LANGUAGE.md](script/LANGUAGE.md), section 15.1); without one it ends the script. Event handler and callback errors are consumed by the runtime instead and never reach a `try` ([EVENTS_AND_CALLBACKS.md](native/EVENTS_AND_CALLBACKS.md)). `ti_stop` is never caught.
* Native code never receives a `ti_runtime_t *`, only an opaque `ti_handle_t`.

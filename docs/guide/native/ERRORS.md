# Errors from Native Code

> **Audience:** C developers whose natives must tell the script "this call failed". The runtime's internal error machinery (`ti_raise`, unwinding): [`docs/ti_error.md`](../../ti_error.md).

The runtime checks argument **count** and **type** ([NATIVE_FUNCTIONS.md](NATIVE_FUNCTIONS.md), section 4); a native checks **values** (ranges, lengths, which types of a `VAL_ANY` it supports, protocol rules) and reports problems itself.

---

## 1. `ti_raise_error`

```c
void ti_raise_error(ti_handle_t handle, ti_status_t kind, const char *fmt, ...);
```

Always the same two steps, in this order:
```c
if (slave < 1 || slave > MODBUS_MAX_SLAVE) {
    ti_raise_error(handle, TI_ERR_VALUE_OUT_OF_RANGE,
                   "modbus_read_request: slave must be 1..%d, got %d", MODBUS_MAX_SLAVE, slave);
    return NULL;                     /* mandatory: the raise does not jump out of your function */
}
```

* `ti_raise_error` does **not** leave your function (no `longjmp`). It records the error; your `return NULL` is what unwinds.
* Free every temporary you allocated **before** `return NULL` (the interpreter frees only the arguments and the values it owns).
* The message is formatted with `printf` rules into a fixed buffer (`TI_ERROR_MESSAGE_SIZE`) and truncated if longer. Put the function name first so the log is searchable (`"modbus_read_request: ..."`, `"bytes.push: ..."` for a method).
* The error line is the line of the **call in the script**. You do not pass one.
* Only the **first** error of a run is kept. A second raise is ignored.
* Never call `exit()` or abort from a native.

---

## 2. Out of Memory: `ti_native_check_alloc`

```c
value_t *ti_native_check_alloc(ti_handle_t handle, value_t *value, const char *what);   /* TienInterpreter.h */
```
It returns `value` unchanged and, when it is `NULL`, raises `TI_ERR_NO_MEMORY` with the message `"<what>: out of memory"`. A native that returns the new value does it in one line; a void native allocates its result first, so a failure changes nothing:
```c
return ti_native_check_alloc(handle, val_new_int(count), "sensor.count");

value_t *result = ti_native_check_alloc(handle, val_new_void(), "dict.remove");
if (result == NULL) {
    return NULL;   /* already raised */
}
```
Use it only where `NULL` can only mean out of memory: `val_new_list` also returns `NULL` for an invalid element type, `val_new_func` for a `NULL` function, and `val_copy` for a `NULL` source or an unknown type.

**Evaluator side (internal, not for natives): `ti_check_alloc(rt, node, value, what)`** (`include/ti_runtime.h`, defined next to `ti_raise` in `ti_runtime.c`). Same contract, but it takes the runtime and the AST node and raises at `node->line` (`node == NULL`: line 0, unknown). Natives never see `rt`, so they use `ti_native_check_alloc`. The `ti_type_value_*.c` layer never raises: it returns `TI_ERR_NO_MEMORY`, and the native or evaluator that called it raises.

---

## 3. Choosing `kind`

| Situation | `kind` |
| :--- | :--- |
| Argument has the right type but a value outside the allowed range (slave id, address, count, shift) | `TI_ERR_VALUE_OUT_OF_RANGE` |
| `VAL_ANY` parameter received a type you do not support | `TI_ERR_TYPE_MISMATCH` |
| Right type but unusable content (`to_int("abc")`, a bad format specification) | `TI_ERR_INVALID_VALUE` |
| Argument is empty, malformed, or the count is wrong for a variadic native | `TI_ERR_INVALID_ARG` |
| An index outside the valid range | `TI_ERR_INDEX_OUT_OF_RANGE` |
| `val_new_*` or `malloc` returned `NULL` | `TI_ERR_NO_MEMORY` |
| A script-visible name does not exist (unknown device, unknown function name) | `TI_ERR_UNDEFINED` |
| A dict key you require is missing | `TI_ERR_KEY_NOT_FOUND` |
| Hardware or I/O failure (bus timeout, device NACK, HTTP failure) | `TI_ERR_RUNTIME` |
| A wait ran out of time | `TI_ERR_TIMEOUT` |
| A configured limit was reached | `TI_ERR_LIMIT_EXCEEDED` |
| A value can be read but not written (handle attribute fixed at open, returned by `set_attr`) | `TI_ERR_READ_ONLY` |

---

## 4. What the Script Sees

A raised error unwinds every call frame and frees all temporaries up to the nearest `try` in the script. If a `try` encloses the call, its `catch (error as e)` block runs with `e.kind` = your `kind`, `e.message` = your formatted message, and the line of the script call ([LANGUAGE.md](../script/LANGUAGE.md), section 15.1). Without a `try` the error **ends the script**: `ti_execute` logs the message with its file and line (`[Runtime Error] ... at main.ti:12`), and returns the error kind to the host. The host program keeps running and decides what to do (log it, run another script, exit).

Your native does nothing different in either case: raise, return `NULL`. Choose `kind` carefully (section 3), because a script can branch on it.

So raise only for a real failure, one the script should not simply carry on after:

* **Raise** when the **caller made a mistake** (bad type, out-of-range value) or the **system failed** (no memory, hardware dead).
* **Do not raise** for an expected outcome ("no data yet", "not found, which is fine"). Return a value the script can test instead: `null`, an empty `list` / `bytes`, `-1`, or a `bool`.

```c
/* Expected "miss": return a value */
if (!found) return val_new_bool(false);

/* Caller bug: raise */
ti_raise_error(handle, TI_ERR_INVALID_ARG, "storage_get: key must not be empty");
return NULL;
```

Errors inside an event handler or a `ti_call` callback do not end the script: [EVENTS_AND_CALLBACKS.md](EVENTS_AND_CALLBACKS.md).

Natives in the CLI that raise errors, as references: `cli/builtin/builtin_bytes.c` (`modbus_read_request`), `cli/builtin/builtin_callback.c`.

# Native Objects (`VAL_HANDLE`)

> **Audience:** C developers giving scripts an object that has no TI type (driver config, socket, context struct), with methods (`dev.read()`) and attributes (`dev.baud`). Script side: [LANGUAGE.md](../script/LANGUAGE.md), section 13.

API: `src/include/ti_type_value_handle.h`.

**Reference code:** `cli/builtin/builtin_device.c` (functions, methods and attributes of one type), `cli/module/module_machine.c` (a handle returned by a module function). Script: `examples/ti/handle_device.ti`.

---

## 1. The Type Descriptor (`ti_handle_type_t`)

One `static const` descriptor per C type. Its **address** is the type identity: two descriptors with the same name are different types.

| Field | Meaning |
| :--- | :--- |
| `name` | Shown by `print`, `to_string` and error messages. Must not be empty. |
| `destroy` | `void (*)(void *ptr)`: called once, when the last copy is released or on close. `NULL`: the native keeps ownership. |
| `methods`, `method_count` | `ti_builtin_def_t` rows called as `obj.name(...)`. `params[0]` is self, so a free function's row can be reused. |
| `get_attr` | `ti_status_t (*)(void *ptr, const char *name, value_t **out)`: reads `obj.name`. `NULL`: no readable attribute. |
| `set_attr` | `ti_status_t (*)(void *ptr, const char *name, const value_t *value)`: writes `obj.name = value`. `NULL`: no writable attribute. |

---

## 2. Functions

| Function | Use |
| :--- | :--- |
| `val_new_handle(ptr, &type)` | New handle owning `ptr`. On `NULL` (bad argument, out of memory) `ptr` is still yours: free it. |
| `val_handle_get(value, &type)` | `ptr` back, or `NULL` if not a handle, wrong type, empty or closed. |
| `val_handle_close(value, &type)` | Destroy now; every copy reads as closed. `TI_ERR_TYPE_MISMATCH` (wrong type), `TI_ERR_INVALID_VALUE` (already closed). |
| `val_handle_type(value)` | The descriptor (also for a closed handle), for messages: `val_handle_type(v)->name`. |
| `val_handle_is_open(value)` | `true` while the object exists. |
| `handle_type_find_method(&type, name)` | The row the interpreter runs for `obj.name(...)`. |
| `PARAM_HANDLE("dev", &type)` | Parameter entry that accepts only that type (checked before the native runs). |

```c
device_cfg_t *cfg = val_handle_get(argv[0], &s_device_type);   /* NULL here only means "closed" */
```

---

## 3. What the Interpreter Does for You

* **Method call** `obj.m(a)`: the row runs like any native with `argv[0] = obj`, `argv[1] = a`. Count and type errors count self.
* **Attribute** `obj.x` / `obj.x = v`: a closed or empty handle is rejected first, so `ptr` is never `NULL`. `get_attr` / `set_attr` return a status and **never raise**; the interpreter reports it:

| Status | Script error |
| :--- | :--- |
| `TI_ERR_UNDEFINED` (or the function is `NULL`) | `Handle <type> has no attribute 'x'` |
| `TI_ERR_READ_ONLY` | `Cannot set attribute 'x' of handle <type>: read-only` |
| other | `Cannot get/set attribute 'x' of handle <type>: <status>` |

* `get_attr` stores a **new** value in `*out`; `set_attr` receives a **borrowed** value and must check its type.
* Copies of a handle (variables, arguments, containers) share the same object through a reference count; `destroy` runs when the last one is released.

---

## 4. Rules

* Declare the type in the parameter table (`PARAM_HANDLE`), so `val_handle_get` returning `NULL` only means "closed".
* The descriptor must outlive every handle: `static const`, never freed.
* `destroy` runs on the script's context (end of scope, close) or inside `ti_destroy`. Keep it short; never call TI functions from it.
* Reference counts are not atomic: never keep a handle value in another thread.

# Native Modules (`ti_module_t`)

> **Audience:** C developers grouping native functions and constants under one name that scripts `import` (`import machine;`). Script side: [LANGUAGE.md](../script/LANGUAGE.md), section 14. Modules written as `.ti` files: [SCRIPT_MODULES.md](SCRIPT_MODULES.md).

Nothing is copied into the builtin table: the module stays in its `static const` tables, and the registry keeps one pointer per module. API: `src/include/ti_type_module.h`.

**Reference code:** `cli/module/module_machine.c` (module `machine`), registered by `ti_init_modules()` in `cli/module/module.c`.

---

## 1. The Descriptor (`ti_module_t`)

| Field | Meaning |
| :--- | :--- |
| `name` | Name used by `import`. Must not be empty and must be unique. `error` is taken by the language's own module (registered by `ti_create`). |
| `funcs`, `func_count` | `ti_builtin_def_t` rows called as `module.f(args)`, without self (`argv[0]` is the first argument). |
| `consts`, `const_count` | `ti_module_const_t { name, value }` rows read as `module.NAME`. |

Build each constant row with a helper (`val_new_*` allocates, so it cannot be used in a static table):

| Helper | Constant |
| :--- | :--- |
| `TI_CONST_INT("SERIAL_8N1", 0x800001c)` | `int` |
| `TI_CONST_FLOAT("VREF", 3.3f)` | `float` |
| `TI_CONST_BOOL("HAS_PSRAM", true)` | `bool` |
| `TI_CONST_STRING("VERSION", "1.0")` | `string` (the literal is never written or freed) |

* Only these four types are possible: a list, dict, bytes or handle needs the heap. A script read gets a copy; the table is never written or freed.
* The helpers pick the union member with a designated initializer (`.float_val = ...`), which C++17 does not have: **define constant tables in a `.c` file**. A `.cpp` file can still register the module (the headers are `extern "C"`).
* Writing `{ VAL_FLOAT, 3.3f }` by hand is wrong: without a member name the value goes into the first union member (`int_val`), so C stores `3` and reads it back as a tiny float, and C++ rejects it as a narrowing conversion.

---

## 2. Functions

| Function | Use |
| :--- | :--- |
| `ti_register_module(&module)` | Make it importable. `false` for `NULL`, an empty name, a duplicate name, or a full registry (`TI_MAX_MODULES`, default 16; the core module `error` uses one slot). |
| `ti_module_native_find(name)` | Registered module or `NULL` (script modules are never in this registry). |
| `ti_module_find_func(module, name)` | Function row or `NULL`. |
| `ti_module_find_const(module, name)` | Constant row or `NULL`. |

```c
void module_machine_register(void) { ti_register_module(&s_machine_module); }
```

---

## 3. Rules

* Register at startup, from one thread, before any runtime is created: the registry is not locked.
* Use a module for an API only some scripts need (`machine`, `modbus`); keep `register_builtin_function` for functions every script uses (`print`, `delay`).
* Module functions are natives like any other: same checks, same error rules ([ERRORS.md](ERRORS.md)). A module function may return a handle ([HANDLES.md](HANDLES.md)).
* When a native module and a script module have the same name, the native module wins.

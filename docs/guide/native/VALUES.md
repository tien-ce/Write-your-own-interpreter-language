# Values in C

> **Audience:** C developers reading arguments, building return values and working with lists, dicts and bytes inside a native. Script-side behaviour of every type: [LANGUAGE.md](../script/LANGUAGE.md).

---

## 1. The Type System (`value_t`, `val_type_t`)

Every runtime value is a tagged union, `value_t` (`src/include/ti_type_value.h`). Its `type` is a `val_type_t` (`src/include/ti_type.h`):

| Type | Payload | Notes |
| :--- | :--- | :--- |
| `VAL_INT` | `int int_val` | signed 32-bit |
| `VAL_FLOAT` | `float float_val` | single precision |
| `VAL_STRING` | `char *string_val` | NUL-terminated, owned by the value (`NULL` for a string never assigned: treat it as `""`) |
| `VAL_BOOL` | `bool bool_val` | |
| `VAL_VOID` | none | returned by void functions |
| `VAL_NULL` | none | the script's `null` ("no value", section 7). Internally it also marks "no type" (an unset `element_type`) and is the type of the `TI_VAL_OK` statement sentinel, which never reaches a script |
| `VAL_BYTES` | `bytes_t *bytes_val` | reference-counted byte buffer, at most `TI_MAX_BYTES_LEN` (4096) bytes (section 6) |
| `VAL_LIST` | `list_t *list_val` | homogeneous, reference-counted array (section 4) |
| `VAL_DICT` | `dict_t *dict_val` | string-keyed hash map, reference-counted (section 5) |
| `VAL_HANDLE` | `handle_t *handle_val` | opaque, reference-counted wrapper around a native C object ([HANDLES.md](HANDLES.md)) |
| `VAL_FUNC` | `function_t *func_val` | a script function value (not owned: the function lives until the runtime is destroyed); copying it copies only the pointer. `val_func_name(value)` gives its name, `NULL` for the empty function `func f;` ([EVENTS_AND_CALLBACKS.md](EVENTS_AND_CALLBACKS.md)) |
| `VAL_MODULE` | `ti_module_instance_t *module_val` | a module bound by `import`, the runtime's instance of a native module table or a script module. The instance lives until the runtime is destroyed, so copying or freeing the value does nothing else |
| `VAL_ANY` | **not a value type** | a wildcard used only in a native's parameter table (`param_t.type`): "any type is accepted here". No `value_t` ever carries it (`val_init(VAL_ANY)` returns `NULL`), scripts cannot declare it, and `val_type_to_str` prints it as `any` ([NATIVE_FUNCTIONS.md](NATIVE_FUNCTIONS.md), section 3.3) |

---

## 2. Reading Arguments

Check the type before reading a union member (the runtime already did for exactly-typed parameters; you must for `VAL_ANY` and variadic ones):
```c
if (argv[0]->type == VAL_INT) {
    int val = argv[0]->int_val;
} else if (argv[0]->type == VAL_FLOAT) {
    float val = argv[0]->float_val;
} else if (argv[0]->type == VAL_STRING) {
    const char *str = argv[0]->string_val;   /* may be NULL: treat as "" */
} else if (argv[0]->type == VAL_BOOL) {
    bool flag = argv[0]->bool_val;
} else if (argv[0]->type == VAL_LIST) {
    list_t *list = argv[0]->list_val;
} else if (argv[0]->type == VAL_DICT) {
    dict_t *dict = argv[0]->dict_val;
} else if (argv[0]->type == VAL_BYTES) {
    const uint8_t *data = val_bytes_data(argv[0]);
    int length = val_bytes_len(argv[0]);
}
```
`val_type_to_str(type)` gives the script name of a type for messages (`"int"`, `"list"`, ...).

---

## 3. Creating Values

Always use the constructors in `src/include/ti_type_value.h`. Every one returns `NULL` when out of memory: wrap the return in `ti_native_check_alloc` ([ERRORS.md](ERRORS.md), section 2).

| Type | C constructor | Description |
| :--- | :--- | :--- |
| `int` | `val_new_int(int v)` | `VAL_INT` |
| `float` | `val_new_float(float v)` | `VAL_FLOAT` |
| `string` | `val_new_string(const char *s)` | `VAL_STRING`, duplicates the string |
| `bool` | `val_new_bool(bool b)` | `VAL_BOOL` |
| `void` | `val_new_void()` | `VAL_VOID`: what every native declared `VAL_VOID` returns |
| `null` | `val_new_null()` | `VAL_NULL`: the script's `null` (never the result of a void native) |
| `dict` | `val_new_dict()` | empty `VAL_DICT`, refcount 1 |
| `list` | `val_new_list(val_type_t elem_type)` | empty `VAL_LIST` of that element type (`NULL` also for an invalid element type) |
| `bytes` | `val_new_bytes(const uint8_t *data, int length)` | `VAL_BYTES` holding a copy of `data` (`src/include/ti_type_value_bytes.h`) |
| `handle` | `val_new_handle(void *ptr, const ti_handle_type_t *type)` | wraps a native object (`src/include/ti_type_value_handle.h`), see [HANDLES.md](HANDLES.md) |

`val_free(value)` releases a value you own (`NULL` is fine). `val_copy(value)` gives a new `value_t` you own: a string is duplicated, a list, dict, bytes or handle is **shared** (reference count + 1).

---

## 4. Lists (`src/include/ti_type_value_list.h`)

```c
/* Create a list of integers */
value_t *list_val = val_new_list(VAL_INT);
list_t *list = list_val->list_val;

/* Optional: when the count is known, allocate the element storage once
 * (otherwise it starts at 4 slots and doubles with realloc when full) */
val_list_reserve(list, 2);   // TI_OK, TI_ERR_LIMIT_EXCEEDED (> TI_MAX_LIST_ITEMS), TI_ERR_NO_MEMORY

/* Append elements (ownership of val_new_int is transferred to the list) */
val_list_push(list, val_new_int(10));
val_list_push(list, val_new_int(20));

/* Query count */
int count = val_list_count(list);

/* Read an element: out receives a value you own (a list/dict/bytes/handle inside is shared) */
value_t *elem = NULL;
ti_status_t st = val_list_get(list, 0, &elem);
if (st == TI_OK) {
    printf("First element: %d\n", elem->int_val);
    val_free(elem);
}

/* Remove one element: frees its payload and moves the later elements left (never allocates) */
val_list_remove(list, 0);    // TI_OK, TI_ERR_INDEX_OUT_OF_RANGE, TI_ERR_INVALID_ARG

/* Remove every element: frees their payloads and keeps the capacity */
val_list_clear(list);        // TI_OK, TI_ERR_INVALID_ARG

return list_val;
```

---

## 5. Dictionaries (`src/include/ti_type_value_dict.h`)

```c
/* Create a new dictionary */
value_t *dict_val = val_new_dict();
dict_t *dict = dict_val->dict_val;

/* Insert key-value pairs (ownership of the values is transferred to the dict) */
val_dict_set(dict, "ip", val_new_string("192.168.1.50"));
val_dict_set(dict, "port", val_new_int(1883));
val_dict_set(dict, "enabled", val_new_bool(true));

/* Read a key: out receives a value you own */
value_t *ip_val = NULL;
if (val_dict_get(dict, "ip", &ip_val) == TI_OK) {
    printf("IP is: %s\n", ip_val->string_val);
    val_free(ip_val);
}

/* Count the entries: chashmap keeps no size, so this walks every entry (O(n)) */
int entries = val_dict_count(dict);

/* Remove one entry: frees its value */
val_dict_remove(dict, "port");   // TI_OK, TI_ERR_KEY_NOT_FOUND, TI_ERR_INVALID_ARG

/* Remove every entry: an empty map is allocated first and swapped in, then the old one is destroyed,
 * so TI_ERR_NO_MEMORY leaves every entry in place */
val_dict_clear(dict);            // TI_OK, TI_ERR_NO_MEMORY, TI_ERR_INVALID_ARG

return dict_val;
```
`val_dict_foreach(dict, callback, context)` walks every entry; the callback returns `false` to stop.

---

## 6. Bytes (`src/include/ti_type_value_bytes.h`)

The `value_t` functions take the value; the others take its `bytes_t *` (`value->bytes_val`).

| Function | Use |
| :--- | :--- |
| `val_new_bytes(src, length)` | New bytes holding a copy of `src` (`NULL` when out of memory or `length` above `TI_MAX_BYTES_LEN`) |
| `val_new_bytes_alloc(length, &data)` | New zero-filled bytes; `data` receives the storage to fill directly (read a UART straight into it, no second copy) |
| `val_new_bytes_take(buf, length)` | New bytes that adopts `buf` (allocated with `ti_raw_malloc`) and frees it with `ti_raw_free`; on failure the caller keeps `buf` |
| `val_bytes_data(value)`, `val_bytes_len(value)` | Read the buffer (no copy, valid only while the value is alive and unchanged) and its length |
| `val_bytes_get(bytes, index, &out)`, `val_bytes_set(bytes, index, byte)` | One element; `TI_ERR_INDEX_OUT_OF_RANGE`, and `set` checks `0..255` |
| `val_bytes_push(bytes, byte)` | Append one byte: `TI_ERR_VALUE_OUT_OF_RANGE` outside `0..255`, `TI_ERR_LIMIT_EXCEEDED` at 4096 |
| `val_bytes_append(bytes, src, length)` | Append `length` bytes from `src`; `TI_ERR_LIMIT_EXCEEDED` above 4096 (unchanged on failure) |
| `val_bytes_slice(bytes, from, to, &out)` | New bytes holding `[from, to)` |
| `val_bytes_clone(bytes, &out)`, `val_bytes_concat(left, right, &out)` | New independent copy; new bytes holding both (the script's `+`) |
| `val_bytes_equal(left, right)` | Same length and content (the script's `==`) |
| `val_bytes_clear(bytes)` | `length = 0`, keeps `capacity`; `TI_ERR_INVALID_ARG` for `NULL` |

* The buffer starts at 16 bytes (`BYTES_INITIAL_CAPACITY`) and doubles, capped at 4096.
* `val_bytes_append` accepts a `src` that points into `bytes->data` itself: before `bytes_reserve` may `realloc` (and free) the block, it saves `src - bytes->data` and rebuilds `src` from the new block afterwards, so `b.append(b)` and a native passing `b->data + i` never read freed memory.

---

## 7. `null` in C

* A native returns `val_new_null()` for "no value"; declare the real return type (`VAL_INT`, ...), not `VAL_ANY`: the runtime does not check a native's return type, and the table then tells the reader what the function gives. Use `ti_raise_error` instead when the script must not continue. A `VAL_VOID` native returns `val_new_void()`, never `val_new_null()`.
* The storing rule ("a slot holding T accepts T or `null`; a slot holding `null` accepts nothing") is `val_can_replace(current, incoming)` (`ti_type_value.h`): `false` when `current` is `VAL_NULL`, otherwise `incoming == VAL_NULL || incoming == current`. `eval_variable_definition` (with the declared type as `current`), `eval_assignment`, `val_list_set` (with the element held now) and `val_dict_set` / `val_dict_set_raw` (existing key) all use it. `val_list_push_raw` also takes `null`, because `val_deep_copy` uses it to copy lists that hold `null`; `val_list_push` does not.

---

## 8. Copy and Share

Script rule ([LANGUAGE.md](../script/LANGUAGE.md), section 9): putting a list or dict **into** a container stores a deep copy; every other way of handing it around shares it. In C:

* `val_list_get` and `val_dict_get` return `val_copy` of the element: a new `value_t` the caller owns, whose list, dict, bytes or handle is the **same** object (reference count + 1).
* `val_list_set`, `val_dict_set` and `val_list_push` deep-copy a list or dict value (`val_deep_copy`) and free the one passed in. `val_deep_copy` recurses only into lists and dicts and gives every other value to `val_copy`, which shares a bytes or handle (reference count + 1) and duplicates a string. So bytes and handles are always shared, also inside a copied tree; they hold no TI values and can never form a cycle.
* **Depth:** a tree holds at most `TI_MAX_CONTAINER_DEPTH` (4) lists and dicts nested in one another; the scalars at the bottom do not count (`{"b": {"c": [{"x": 1}]}}` is 4, the limit, the same as `from_json`). `ti_status_t val_deep_copy(const value_t *src, uint8_t max_depth, value_t **out)` counts only containers: a list or dict met with `max_depth == 0` is `TI_ERR_LIMIT_EXCEEDED`, a scalar at 0 is still copied. The set and push functions copy with `TI_MAX_CONTAINER_DEPTH - 1`, because the container receiving the value is one level, and they return the copy's status as it is. A native that sends a whole value somewhere (a queue) copies it with `TI_MAX_CONTAINER_DEPTH`, which accepts every tree a script can build this way.
* `val_deep_copy` returns `TI_OK` with the copy in `*out`, or leaves `*out` `NULL` (a partial copy is freed) and says why: `TI_ERR_INVALID_ARG` (`src` or `out` is `NULL`), `TI_ERR_LIMIT_EXCEEDED` (too deep), `TI_ERR_NO_MEMORY` (an allocation failed), or the status of `val_list_push_raw` / `val_dict_set_raw`.
* Not checked: a write into a container that is itself nested (`root["k"]["m"]["n"] = v`, `root["k"].push(v)`) counts only from that inner container, because it does not know how deep it sits. Such a tree can exceed 4 and then fails only when it is copied whole.
* `eval_array_access` and the `arr[i] = v` branch of `eval_assignment` evaluate the left side with `visitor_visit` (a shared reference, freed after use) and read or write through it.

---

## 9. Ownership Rules

1. **Returning from a native:** the returned `value_t *` belongs to the interpreter. If the script assigns it (`int x = my_func();`), the variable owns it; if it ignores it (`my_func();`), the interpreter frees it at the statement boundary. **Never `val_free` what you return.**
2. **Inserting (`val_dict_set`, `val_list_push`):** both take ownership of `val`. On success the container keeps it (a list or dict as a deep copy, section 8); on failure (type mismatch, out of memory, too deep) they `val_free(val)` themselves. **Never `val_free(val)` after passing it in.** `val_dict_set_raw` and `val_list_push_raw` store `val` as it is, without the copy: they exist for `val_deep_copy`, which already built a fresh tree; natives use the normal functions.
3. **Reading (`val_dict_get`, `val_list_get`):** `*out` is a value you own. **`val_free(*out)` when done.**
4. **Arguments** are borrowed for the duration of the call: never free them, never keep them; `val_copy` what you need later.
5. **Buffers handed to the library without a release callback** (a module loader's text and path, `ti_run_string_take`'s source) are allocated with `ti_raw_malloc` and freed by the library with `ti_raw_free`.

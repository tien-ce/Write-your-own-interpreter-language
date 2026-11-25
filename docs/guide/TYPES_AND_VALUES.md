# Developer Guide: Types, Values & Memory Ownership

> **Audience:** Developers writing TI scripts and C native built-in functions interacting with values, lists, and dictionaries.

---

## 1. Overview & Type System

The `TienInterpreter` features a **static, strongly typed** value system. Every runtime value is encapsulated in a tagged union structure: `value_t` (defined in `src/include/ti_type_value.h`).

### Supported Type Enumeration (`val_type_t`)
Defined in `src/include/ti_type.h`:
* `VAL_INT`: Signed 32-bit integer (`int`).
* `VAL_FLOAT`: Single-precision floating point (`float`).
* `VAL_STRING`: Null-terminated dynamically allocated string (`char *`).
* `VAL_BOOL`: Boolean (`bool`: `true` or `false`).
* `VAL_VOID`: Void sentinel, returned by void functions.
* `VAL_NULL`: The script's `null` ("no value", e.g. a native that could not read its sensor); see 2.9. Internally it also marks "no type" (an unset `element_type`) and is the type of the `TI_VAL_OK` statement sentinel, which never reaches a script.
* `VAL_BYTES`: Reference-counted raw byte buffer (`bytes_t *`), at most `TI_MAX_BYTES_LEN` (4096) bytes; see 2.10.
* `VAL_LIST`: Homogeneous, reference-counted array of elements (`list_t *`).
* `VAL_DICT`: String-keyed hash map (`dict_t *`).
* `VAL_HANDLE`: Opaque, reference-counted wrapper around a native C object (`handle_t *`). Scripts hold it and use the methods and attributes of its type; see 2.7.
* `VAL_MODULE`: A module bound by `import` (`ti_module_instance_t *module_val`, the runtime's instance of a native module table or of a script module; the instance lives until the runtime is destroyed, so copying or freeing the value does nothing else). See 2.8.
* `VAL_ANY`: **Not a value type.** A wildcard used only in the parameter table of a native C function (`param_t.type`) meaning "any type is accepted here". No `value_t` ever carries it (`val_init(VAL_ANY)` returns `NULL`), scripts cannot declare it, and `val_type_to_str` prints it as `any`. See [Functions & Native C Extension API](FUNCTIONS_AND_NATIVE_API.md), section 4.3.

---

## 2. Using Types in TI Scripts

### 2.1 Primitive Types
```c
int count = 100;
float temperature = 26.5;
string topic = "sensors/temperature";
bool is_online = true;
```

#### String methods
```c
string line = "  speed = 120  ";

int n = line.len();                        // 15
string clean = line.trim();                // "speed = 120"
int eq = line.find("=");                   // 8
string key = line.sub(0, eq).trim();       // "speed": sub(0, 8) is "  speed ", without the '=' at 8
string value = line.sub(eq + 1, n).trim(); // "120"

string csv = "26.5,,80";
list string parts = csv.split(",");        // ["26.5","","80"]

string cmd = "AT";
bytes tx = cmd.to_bytes();                 // x"41 54", same as string_to_bytes(cmd)
```
| Method | Returns | Result | Errors |
| :--- | :--- | :--- | :--- |
| `s.len()` | `int` | Number of **bytes** (not UTF-8 characters: `"café".len()` is 5) | None |
| `s.trim()` | `string` | `s` without the ASCII whitespace (`' '`, `\t`, `\n`, `\v`, `\f`, `\r`) at both ends; inner whitespace is kept, only whitespace gives `""` | None |
| `s.find(text)` | `int` | Byte index of the **first** occurrence of `text`; `-1` when missing; `0` for `find("")` | `text` not a string: `TI_ERR_TYPE_MISMATCH` |
| `s.sub(from, to)` | `string` | The bytes `[from, to)`: **`to` is not included** | Not `0 <= from <= to <= len`: `TI_ERR_INDEX_OUT_OF_RANGE` (no negative indexes) |
| `s.split(sep)` | `list string` | The parts between every occurrence of `sep`; **empty parts are kept**, so there are always (occurrences + 1) parts | `sep` empty: `TI_ERR_INVALID_ARG`. More than 1024 parts: `TI_ERR_LIMIT_EXCEEDED` (no partial list) |
| `s.to_bytes()` | `bytes` | A new bytes value holding the characters, without the terminator; same as the global `string_to_bytes(s)` (kept). Changing the bytes never changes `s` | More than `TI_MAX_BYTES_LEN` (4096) bytes: `TI_ERR_LIMIT_EXCEEDED` |

* **`sub(from, to)` ends before `to`**, like Python `s[a:b]` and JavaScript `substring(a, b)`. So the length of the result is `to - from`, `sub(i, i)` is `""`, `sub(0, s.len())` is the whole string, and `s.sub(0, s.find(sep))` is the part before `sep` without it. (C++ `substr(pos, n)` takes a length instead of an end.)
* **Indexes and lengths are bytes.** `len`, `find` and `sub` use the same unit, so the result of `find` can be passed to `sub` directly. A `sub` that cuts inside a multi-byte UTF-8 character gives a string with half a character.
* **Strings never change in place**: every method returns a new value and `s` is unchanged (`s.trim();` alone does nothing useful: assign it, `s = s.trim();`).
* `split` matches left to right without overlap (`"aaa".split("aa")` is `["","a"]`), and `sep` may be several bytes (`"k=>v".split("=>")`). `"abc".split(",")` is `["abc"]`, `"".split(",")` is `[""]`. The list is a normal `list string`.
* A string declared without a value (`string s;`) is `""` for every method.
* **Receiver:** a variable, a subscript (`fields[i].trim()`), a function's result (`make_text().trim()`) or another method (`line.sub(0, eq).trim()`). A literal cannot be the receiver: `"a b".split(" ")` is a parser error, store it in a variable first.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on string`). The argument count in errors includes the string itself: `s.sub(0)` reports `expects 3 argument(s), but received 2`.
* Time: `len` and `trim` are O(n). `find` and `split` use `strstr`, O(n + m) with glibc; newlib (ESP32) built for size uses a simple loop, O(n·m) in the worst case (`"aaaa…ab"` searched for `"aaab"`), near O(n) for normal text. `split` continues each search where the last one stopped, so it scans the text once.
* Runnable cases and the common errors: `examples/ti/string.ti`.

**C side.** `src/ti_runtime_builtin_string.c` holds the static table `s_string_methods` and the natives `string_method_*`, and exports only `ti_runtime_builtin_string_find_method(name)`, called from `case VAL_STRING:` of `eval_method_call`. Each native reads `argv[0]->string_val`, treating `NULL` (a string never assigned) as `""`. Two static helpers sit in their own section: `string_is_space(c)` (ASCII only: `isspace()` depends on the locale and is undefined for the negative `char` of UTF-8 bytes) and `string_new_slice(handle, start, length, what)`, which creates `val_init(VAL_STRING)`, allocates exactly `length + 1` bytes with `ti_raw_malloc`, copies and attaches them (one copy, no `val_new_string` duplicate) or raises `"<what>: out of memory"`. `trim`, `sub` and every part of `split` go through it. `split` creates the list with `val_new_list(VAL_STRING)`, then loops `strstr(cursor, sep)`: each part is pushed with `val_list_push` (which owns it, also on failure), `cursor` moves past the whole `sep`, and the part after the last `sep` ends the loop; on any failure the whole list is freed before raising. `to_bytes` checks the length against `TI_MAX_BYTES_LEN` first, so a `NULL` from `val_new_bytes` can only mean out of memory; the global `string_to_bytes` in `ti_runtime_builtin_bytes.c` does the same and stays registered.

### 2.2 Homogeneous Lists (`list <elem_type>`)
Lists in TI are **strictly homogeneous** (every element must share the same type). The element type is `int`, `float`, `string`, `bool`, `dict` or `list`:
```c
/* Declaration & Literal initialization: elements may be any expression */
int base = 10;
list int numbers = [base, base * 2, 30];
list string names = ["Alice", "Bob"];
list int empty = [];

int first = numbers[0];  // Index access (0-based)
numbers[1] = 25;         // Subscript assignment (same type only, or null: see 2.9)
```
> **Note:** An element of the wrong type (`list int l = [1, "a"];`) is caught at runtime with `TI_ERR_TYPE_MISMATCH`, reported with the element index and the line.

#### Sized declaration: `list <elem_type> name[size];`
Creates `size` elements, each the default value of the element type (`0`, `0.0`, `false`, `""`, `{}`), like `int x;` does for one variable. Use it when the elements start empty; when the values are known, write a literal instead.
```c
list dict stations[config["station_count"]];  // N empty dicts
list int samples[8];                           // [0,0,0,0,0,0,0,0]

while (true) {
    list dict fresh[3];   // a new list every iteration: the body is a new scope
    dict first = fresh[0];
    first["id"] = 1;      // fills fresh[0] (a variable shares the element)
}
```
| Rule | Otherwise |
| :--- | :--- |
| Only for `list` | `int x[3];` is a parser error (`Only a list can be declared with a size`) |
| No initializer after it | `list int l[3] = [...];` is a parser error (`Expected token ';'`) |
| `size` is any `int` expression, evaluated at run time | Not an `int`: `TI_ERR_TYPE_MISMATCH` |
| `0 <= size <= TI_MAX_LIST_ITEMS` (1024) | `TI_ERR_VALUE_OUT_OF_RANGE` |
| The element type has a default | `list list l[2];` is `TI_ERR_TYPE_MISMATCH` (an inner list has no element type) |

Also allowed as a `for` init (`for (list int l[4]; ...; ...)`). The element storage is allocated once for all `size` elements.

#### List methods
```c
list int l = [1, 2, 3];

int n = l.len();       // 3
l.push(4);             // [1,2,3,4]
int last = l.pop();    // 4, l is [1,2,3]
l.remove(0);           // [2,3]
l.clear();             // []

int tail = nested[0][nested[0].len() - 1];   // methods work on any expression and inside expressions
```
| Method | Returns | Effect | Errors |
| :--- | :--- | :--- | :--- |
| `l.len()` | `int` | Number of elements | None |
| `l.push(item)` | void | Appends a copy of `item` | Not the element type (`null` included): `TI_ERR_TYPE_MISMATCH`. Above 1024 elements or 4 container levels: `TI_ERR_LIMIT_EXCEEDED` |
| `l.pop()` | the element | Removes the last element and returns it (a `null` element returns `null`) | Empty list: `TI_ERR_INDEX_OUT_OF_RANGE` |
| `l.remove(index)` | void | Removes the element at `index`, later elements move one slot left | `index` outside `0..len-1`: `TI_ERR_INDEX_OUT_OF_RANGE` (no negative indexes). Not an `int`: `TI_ERR_TYPE_MISMATCH` |
| `l.clear()` | void | Removes every element, keeps the allocated slots | None |

* **Methods change the list itself.** Every name sharing it sees the change (`list int b = a; b.push(1);` changes `a`), and so does a caller whose list was passed as an argument. `nested[0].push(7)` writes into the element.
* **`push` stores a copy of a list or dict** (2.5): after `n.push(a)`, changing `a` does not change `n[0]`. `n.push(n)` stores a snapshot.
* `remove` is O(n) because it moves the later elements. It and `clear` never allocate, and neither shrinks the capacity.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on list`). The argument count in errors includes the list itself: `l.push()` reports `expects 2 argument(s), but received 1`.
* Runnable cases and the common errors: `examples/ti/list.ti`.

**C side.** The table `s_list_methods` and the natives `list_method_*` are static in `src/ti_runtime_builtin_list.c`; only `ti_runtime_builtin_list_find_method(name)` is exported. `eval_method_call` calls it from its `case VAL_LIST:`. The methods are not global functions, so scripts can still name a function `len` or `remove`. Each native receives the list as `argv[0]` and calls the matching `val_list_*` function (4.1). To give another value type methods: add its own table and `ti_runtime_builtin_<type>_find_method`, then one `case` in the `switch` of `eval_method_call`.

### 2.3 Dictionaries (`dict`)
Dictionaries store key-value pairs where keys are always strings:
```c
/* Declaration & Literal initialization */
dict device = {
    "id": 101,
    "name": "Relay_1",
    "active": true
};

/* Read and Update */
string dev_name = device["name"];
device["status"] = "OK";
```
Overwriting an existing key must keep its type (`device["id"] = "x";` is `TI_ERR_TYPE_MISMATCH`), except that any key may be set to `null`, after which it cannot be set again (2.9).

#### Dict methods
```c
dict device = {"id": 101, "name": "Relay_1"};

int n = device.len();                 // 2
bool known = device.has("name");      // true
list string names = device.keys();    // ["id","name"] (hash map order)
device.remove("name");                // {"id":101}
device.clear();                       // {}

if (device.has("id")) {               // remove only an existing key
    device.remove("id");
}
```
| Method | Returns | Effect | Errors |
| :--- | :--- | :--- | :--- |
| `d.len()` | `int` | Number of entries (walks the map: O(n)) | None |
| `d.has(key)` | `bool` | Whether the key exists; a key holding `null` exists | `key` not a string: `TI_ERR_TYPE_MISMATCH` |
| `d.keys()` | `list string` | A new list of every key, in the **hash map's order** (not insertion order) | More than 1024 keys: `TI_ERR_LIMIT_EXCEEDED` (no partial list) |
| `d.remove(key)` | void | Removes the entry and frees its value | Missing key: `TI_ERR_KEY_NOT_FOUND`, like reading `d["key"]`; check `d.has(key)` first |
| `d.clear()` | void | Removes every entry | Out of memory: `TI_ERR_NO_MEMORY`, and the dict is unchanged |

* **Methods change the dict itself**, like list methods: `dict b = a; b.clear();` empties `a`, and so does a function that received it. `outer["in"].remove("k")` and `ld[0].clear()` write into the element.
* The list from `keys()` is independent: changing it never changes the dict.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on dict`). The argument count in errors includes the dict itself.
* Runnable example: `examples/ti/dict.ti`, section 6.

**C side.** `src/ti_runtime_builtin_dict.c` holds the static table `s_dict_methods` and the natives `dict_method_*`, and exports only `ti_runtime_builtin_dict_find_method(name)`, called from `case VAL_DICT:` of `eval_method_call`. `len` uses `val_dict_count` and `clear` uses `val_dict_clear` (4.2). `keys` reserves the list with `val_list_reserve(count)`, then fills it through `val_dict_foreach` with the callback `dict_collect_key_cb`, which only records a failure in `dict_keys_ctx_t.status` and stops the walk; `dict_method_keys` frees the partial list and raises once.

### 2.4 Nesting Containers
A list can hold dictionaries or lists, and a dictionary value can be a list or a dictionary:
```c
dict a = {"key": "value"};
list dict stations = [a, {"name": "tien"}];          // list of dict
dict payload = {"stations": stations, "count": 2};    // dict holding a list
list list grid = [[1, 2], [3, 4]];                   // list of lists

list int row = grid[1];                               // [3,4]
```
* `list dict` requires every element to be a `dict`; `list list` requires every element to be a `list` (the inner lists may have different element types).
* A dictionary does not check what its values are, only that an overwritten key keeps its type.
* **Depth limit:** at most `TI_MAX_CONTAINER_DEPTH` (4) container levels, counted from the outermost one. Going deeper raises `TI_ERR_LIMIT_EXCEEDED`:
  ```c
  dict l1 = {"x": 1};
  dict l2 = {"l": l1};
  dict l3 = {"l": l2};
  dict l4 = {"l": l3};     // 4 levels: OK
  dict l5 = {"l": l4};     // 5 levels: runtime error, limit exceeded
  ```
* **Subscripts chain**, for reading and for writing. Each `[...]` applies to the result of what is on its left, so the left side can be a variable, another subscript or a call:
  ```c
  list dict ld = [{"k": 1, "l": [10, 20]}];
  int v = ld[0]["k"];             // 1
  int w = ld[0]["l"][1];          // 20
  ld[0]["k"] = 5;                 // changes the dict inside ld (see 2.5 for why)
  payload["config"]["retry"] = 3; // also +=, -=, ++, ...
  int first = make_pair()[0];     // subscript of a call's result
  ```
  A level that is not a list, dict or bytes is `TI_ERR_TYPE_MISMATCH` (`l[0][0]` on a `list int`), a missing index or key is the same error as for one level.

### 2.5 Copy Rules: Insert Copies, Everything Else Shares
Scalars (`int`, `float`, `bool`) and `string` are **always copied**: changing one variable never changes another. The rules below are about **containers**: `list` and `dict`. `bytes` and `handle` are **always shared**, also when stored into a container (2.10, 2.7): they hold no TI values, so they can never form a reference cycle and need no copy.

| Operation | Container is | Example |
| :--- | :--- | :--- |
| Store into a container: list or dict literal, `l[i] = v`, `l.push(v)`, `d["k"] = v`, `s[0]["k"] = v` | **copied** (deep, the whole tree; a `bytes` or `handle` inside the tree stays shared) | `l[0] = cfg;` then changing `cfg` does not change `l[0]` |
| Declare from another: `dict q = p;` | **shared** | `q["n"] = 2;` changes `p` too |
| Plain assignment: `q = p;` | **shared** | same as above |
| Pass as an argument: `f(p)` | **shared** | the function can change the caller's container |
| Return from a function | **shared** | the caller gets the same container |
| Read with a subscript: `l[i]`, `d["k"]`, `s[0]["k"]` | **shared** | `dict item = l[0]; item["k"] = 1;` changes `l[0]` |
| Write through a chained subscript: `s[0]["k"] = v` | writes into the **shared** inner container | `s` itself changes; `v` is still copied in (first row) |

So the rule is: **putting a container *into* another one copies it; every other way of handing it around shares it.** A write always lands in the container you reached, never in a copy, and what you write in is a copy.

**Putting a container into another container stores a deep copy** (a snapshot of the whole tree). This happens in a list or dict literal, in `list[i] = value`, in `list.push(value)` and in `dict[key] = value`. Changing the original afterwards does not change the copy:
```c
dict a = {"key": "vala"};
list dict ld = [a];        // ld[0] is a copy of a
a["key"] = "changed";
print(to_string(ld));      // [{"key":"vala"}]

ld[0] = a;                 // copied again: ld[0] is {"key":"changed"}
```
Because every inserted value is a fresh tree that shares nothing with its container, a container can never end up inside itself, so reference counting never leaks a cycle:
```c
dict cfg = {"a": 1};
cfg["self"] = cfg;         // inserts a snapshot of cfg
print(to_string(cfg));     // {"a":1,"self":{"a":1}}
```

**Everything else shares the same container** (no copy): declaring a variable from another, plain assignment, passing an argument, and reading an element with a subscript. A change through either name is seen through both:
```c
dict p = {"n": 1};
dict q = p;                // q and p are the same dict
q["n"] = 2;                // p["n"] is 2 too

void reset(dict d) { d["n"] = 0; }
reset(p);                  // p["n"] is 0: the function changed the caller's dict

list dict ld = [{"key": "v"}];
dict item = ld[0];         // item is the element inside ld
item["key"] = "x";         // ld is now [{"key":"x"}]
```
Both ways edit a nested element in place:
```c
payload["config"]["retry"] = 3;  // chained: payload["config"] is reached by reference, then written

dict cfg = payload["config"];    // or through a variable that shares the inner dict
cfg["retry"] = 3;                // payload["config"]["retry"] is now 3
```
And both copy what you put in:
```c
dict extra = {"v": 1};
payload["config"]["extra"] = extra;   // a copy of extra goes in
extra["v"] = 2;                        // payload["config"]["extra"]["v"] is still 1
```
To get an independent copy of a container, put it through a literal: `dict copy = {"v": p};` then use `copy["v"]`.

**C side.** `val_list_get` and `val_dict_get` return `val_copy` of the element: a new `value_t` the caller owns, whose list, dict, bytes or handle is the **same** object (reference count + 1). `val_list_set`, `val_dict_set`, `val_list_push` deep-copy a list or dict value (`val_deep_copy`); `val_deep_copy` recurses only into lists and dicts and gives every other value to `val_copy`, which shares a bytes or handle (reference count + 1) and duplicates a string. `eval_array_access` and the `arr[i] = v` branch of `eval_assignment` evaluate the left side with `visitor_visit` (a shared reference, freed after use) and read or write through it.

### 2.6 Building JSON with `to_string`
`to_string` of a list gives a **JSON array**, `to_string` of a dict gives a **JSON object**, and nested containers give nested JSON. Scalars on their own are written plainly (`to_string("hi")` is `hi`, `to_string(3.0)` is `3.00`); inside a container they follow JSON rules.

```c
list int nums = [1, 2, 3];
print(to_string(nums));          // [1,2,3]

dict d = {"id": 7, "name": "relay", "on": true, "t": 26.5};
print(to_string(d));             // {"id":7,"name":"relay","on":true,"t":26.5}

dict a = {"key": "value"};
list dict stations = [a, {"name": "tien"}];
dict payload = {"stations": stations, "count": 2};
print(to_string(payload));       // {"count":2,"stations":[{"key":"value"},{"name":"tien"}]}

list list grid = [[1, 2], [3, 4]];
print(to_string(grid));          // [[1,2],[3,4]]
```

| TI value inside a container | JSON output |
| :--- | :--- |
| `int` | number: `7` |
| `float` | number with up to 7 significant digits, always marked as a float: `26.5`, `3.0`, `3.141593` |
| `bool` | `true` / `false` |
| `string` | quoted and escaped: `"he said \"hi\""`, `"line\nnext"` (control characters as `\n`, `\t`, `\uXXXX`) |
| `bytes` | quoted hex string: `"4142"` |
| `handle`, `module`, `func` | no JSON form: `to_string` of the container raises `TI_ERR_TYPE_MISMATCH` |
| `list` | array: `[...]` |
| `dict` | object: `{...}`, **keys sorted** alphabetically, so the same dict always gives the same text |
| empty list / dict | `[]` / `{}` |

Notes:
* The output is compact (no spaces or newlines), ready to publish over MQTT or HTTP.
* A float that is NaN or infinity has no JSON form and raises an error; the math built-ins never produce one.
* Because inserting copies (2.5), build the object **after** the values are final, or set the field again: changing `a` after `stations` was built does not change `payload`.

### 2.7 Native Objects (`handle`)
A `handle` holds a C object that has no TI type: a driver configuration, a socket, a sensor context. Natives create it; the script stores it and uses it through functions, **methods** and **attributes** that the handle's type provides:
```c
handle dev = device_open("/dev/ttyUSB0", 9600);   // native returns a handle of type "device_cfg"
device_set_baud(dev, 115200);                       // function style: the handle is an argument
int sample = dev.read();                            // method style: the handle is self
dev.baud = 57600;                                   // attribute write (the type's set_attr)
print(dev.port + " @ " + to_string(dev.baud));      // attribute read (the type's get_attr)
dev.baud += 100;                                    // read, add, write back
dev.close();
```
Full file: [`examples/ti/handle_device.ti`](../../examples/ti/handle_device.ti) (natives in `cli/builtin/builtin_device.c`).

Rules:
* **Type:** every handle has a type (`device_cfg`), defined by the native as one C descriptor. A native parameter declared with a type accepts only that type, so a UART config can never reach a Modbus function (`TI_ERR_TYPE_MISMATCH`, checked before the native runs). A script function takes a bare `handle` and accepts any type.
* **Methods:** `obj.name(args)` runs the method of the handle's type with `obj` as the first argument (self). Error messages count self: `dev.set_baud()` says `expects 2 argument(s), but received 1`. Any expression can be the receiver: `device_open("/dev/ttyS1", 4800).info()`.
* **Attributes:** `obj.name` and `obj.name = value` are answered by the type. An unknown name is `TI_ERR_UNDEFINED`, a fixed one (`dev.port = ...`) is `TI_ERR_READ_ONLY`, and the type checks the value (`dev.baud = "x"` is `TI_ERR_TYPE_MISMATCH`). `+=`, `-=`, ... work on attributes.
* **Always shared:** declaring from another variable, passing an argument, and even putting it in a list or dict share the **same** C object (a C object cannot be deep copied). A handle holds no TI values, so it can never create a reference cycle.
* **Lifetime:** the native object is destroyed when the last copy is released (end of scope, overwritten variable, freed container), or earlier when a native closes it (`dev.close()`). After a close every copy reads as closed: methods report an error and attributes raise `Cannot access attribute 'x': handle device_cfg is closed`, instead of crashing.
* **Empty handle:** `handle h;` starts empty (no object, no type). It cannot be passed to a typed parameter and has no methods or attributes. Assign a real one later: `h = device_open(...);`.
* **What a script can do with it:** assign, pass, store in a dict, call methods, use attributes, `==` / `!=` (same C object, or both empty), `to_string` / `print`. No arithmetic, no subscript, no JSON.

| Value | `to_string` / `print` |
| :--- | :--- |
| open handle | `<handle device_cfg>` |
| closed handle | `<handle device_cfg closed>` |
| empty handle (`handle h;`) | `<handle none>` |

### 2.8 Modules (`import`)
`import` binds a module to a variable. A module is one of two kinds; the script uses both the same way:

| Kind | Made of | Members |
| :--- | :--- | :--- |
| **Native module** | A table of C functions and constants registered by the host (for example `machine` in the CLI) | `m.f(args)` native functions, `m.NAME` constants |
| **Script module** | Another `.ti` file, provided by the host's module loader | `m.f(args)` its top-level functions, `m.name` its top-level variables |

When both exist for a name, the native module wins.

#### 2.8.1 Syntax
```c
import machine;                        // native module, variable 'machine'
import machine as m;                   // same module under another name
import config;                         // script module, variable 'config'
import sensors/temperature;            // variable 'temperature' (the last part)
import ../shared/math as m2;           // variable 'm2'
```
* The module name is a path written without quotes and without the file extension: `('./' | '../')* name ('/' name)*`. `./` and `../` may only come first; every `name` is an identifier.
* Any other token is a syntax error: no strings (`import "lib/a"`), no `.` inside a name (`import lib.a;`), no empty part (`import lib/;`), no `...` or `..` without `/`, no `..` in the middle (`import lib/../a;`), no number (`import lib/2;`). Spaces between the tokens are allowed by the lexer (`lib / a` is `lib/a`); `//` starts a comment.
* Without `as`, the variable is named after the **last** part (`../shared/math` binds `math`).
* The library gives the name no meaning: the host's loader (2.8.3) turns it into a file. The CLI reads it as a path relative to the **file that has the `import`** (main or a module), plus `.ti`.

#### 2.8.2 Using a module
```c
import machine;
handle u = machine.UART(1, 9600, machine.SERIAL_8N1);   // native function, native constant

import util/counter as c;
c.increase();                          // runs inside util/counter.ti: it changes that file's 'count'
int n = c.count;                       // reads a top-level variable of the module: a copy
```
Full example: [`examples/ti/project_1/main.ti`](../../examples/ti/project_1/main.ti) (script modules); a native module: `cli/module/module_machine.c`.

Rules:
* **Scope:** `import` declares a variable in the current scope. A top-level import is visible inside functions; an import inside a function or block is local to it. Importing the same name twice in one scope is an error.
* **Functions:** `m.f(args)` has no self; count and types are checked like any call. A script module's function runs in its own module: it sees the module's variables and calls the module's other functions, never main's (main and a module may both define `count` or `helper()` without clashing).
* **Constants and variables:** `m.NAME` gives a copy. Changing the copy never changes the module. A member cannot be assigned from outside: `machine.SERIAL_8N1 = 5;` and `c.count = 5;` raise `TI_ERR_READ_ONLY`. A script module changes its own variables through its functions (`c.increase()`).
* **One module per file per runtime:** the first import of a file loads it; every later import of that file, anywhere in the main script or in another module and under any name, gives the **same** module (`==` is true). A script module's top level runs once, on its first import. Identity is the path the loader returns: in the CLI, `sensors/temperature.ti` writes `import calibration;` and main writes `import sensors/calibration as ca;`, and both get the same module with one set of variables.
* **Modules can import modules.** A circular import (`a` imports `b`, `b` imports `a`) does not loop: the second import gets the module that is still running its top level, so variables defined after that point are not there yet.
* **What a script can do with a module:** call its functions, read its members, store it in a variable or a dict, `==` / `!=` (same module). There is no `module` type keyword, so it cannot be declared as a typed variable (`int x = machine;` is a type error). It has no text form: `to_string(machine)` raises `TI_ERR_TYPE_MISMATCH`, and it has no JSON form.

Errors:

| Error | Example message |
| :--- | :--- |
| No module with that name | `Unknown module 'util/missing'` |
| The loader failed for another reason | `Cannot load module 'x': <reason>` |
| The module's file does not compile | `Cannot import module 'lib/count': syntax error` (after the parser's own message, which names the module's file and line) |
| An error in the module's top level | That error, with the module's file and line |
| Unknown member | `Module machine has no function 'x'`, `Module machine has no constant 'x'`, `Module util/counter has no variable 'x'` |

A runtime error names the file whose code raised it: `[Runtime Error] Division by zero error at /home/me/project/sensors/calibration.ti:4` (the CLI's loader returns absolute paths; only the line when the script has no path).

#### 2.8.3 Where script modules come from
The library does not read files. The host registers a **module loader** callback that turns a module name into source text and a path; without one, only native modules exist. The loader gets the path of the file that has the `import`; for the main script that is the path the host gave when compiling it (`ti_compile(source, path)`, `ti_run_string(source, path)` or `ti_run_string_take(source, path)`). Writing a loader: [Functions & Native C Extension API](FUNCTIONS_AND_NATIVE_API.md), section 4.7.

Writing a native module in C: [Functions & Native C Extension API](FUNCTIONS_AND_NATIVE_API.md), section 4.6.

### 2.9 `null`
`null` is a value meaning "no value". Its main use is a native that returns its declared type, or `null` when it has nothing to give (a sensor that did not answer), so the script decides what to do instead of stopping on an error:
```c
int t = sensor_read();        // int, or null
if (t == null) {
    print("sensor offline");
} else {
    total = total + t;
}
```

**Comparing.** `==` and `!=` accept `null` on either side with **any** type, and `null` is equal only to `null`: `5 == null` is `false`, `5 != null` is `true`, `null == null` is `true`. An empty handle (`handle h;`), `0`, `""`, `[]` and `{}` are **not** `null`.

**Every other operator rejects it** with `TI_ERR_TYPE_MISMATCH`: `5 + null`, `null < null`, `null && true`, `x & null`, `!null`, `-null`. There is no truthiness: test `x == null`, never `!x`. A condition (`if`, `while`) must still be a `bool`.

**Storing it: one rule for variables, list elements and dict entries.** A slot that holds a value of type T accepts a value of type T or `null`; a slot that holds `null` accepts **nothing** more:

| Script | Result |
| :--- | :--- |
| `int a = null;` | ok: any declared type accepts `null` |
| `int a = 5;  a = null;` | ok: the `5` is freed, `a` holds `null` |
| `a = 7;` or `a = null;` while `a` holds `null` | `TI_ERR_TYPE_MISMATCH` (`Variable 'a' is null and cannot be assigned`) |
| `a += 1;` while `a` holds `null` | `TI_ERR_TYPE_MISMATCH` (from `a + 1`) |
| `l[0] = null;` (`list int l`) | ok; `l[0] = 2;` afterwards is `TI_ERR_TYPE_MISMATCH` |
| `d["k"] = null;` | ok for a new or an existing key; `d["k"] = 2;` afterwards is `TI_ERR_TYPE_MISMATCH` |
| `list int l = [1, null];`, `to_string([null, 1])` | `TI_ERR_TYPE_MISMATCH`: a literal (and a push) never takes `null`; a literal without a declared type cannot take its element type from a `null` first element |
| `int x = some_void_native();` | `TI_ERR_TYPE_MISMATCH` (`void` is not `null`) |

A list whose elements were set to `null` is copied with them (`[[null,2]]` when inserted into another container).

**Text.** `to_string(null)`, `print(null)` and JSON give `null`: `[null,2,30]`, `{"k":null}`.

**Function parameters and returns of script functions** do not accept `null` (`void f(int x)` called with `null` is a type error; an `int` function cannot `return null;`).

**C side.**
* A native returns `val_new_null()` for "no value"; declare the real return type (`VAL_INT`, ...), not `VAL_ANY`: the runtime does not check a native's return type, and the table then tells the reader what the function gives. Use `ti_raise_error` instead when the script must not continue. A `VAL_VOID` native returns `val_new_void()`, never `val_new_null()`.
* The storing rule is `val_can_replace(current, incoming)` (`ti_type_value.h`): `false` when `current` is `VAL_NULL`, otherwise `incoming == VAL_NULL || incoming == current`. `eval_variable_definition` (with the declared type as `current`), `eval_assignment`, `val_list_set` (with the element held now) and `val_dict_set` / `val_dict_set_raw` (existing key) all use it. `val_list_push_raw` also takes `null`, because `val_deep_copy` uses it to copy lists that hold `null`; `val_list_push` does not.

### 2.10 Bytes (`bytes`)
`bytes` holds raw binary data: a serial or Modbus frame, a sensor packet. Each element is an `int` in `0..255`.
```c
bytes frame = x"01 03 00 0A";   // literal: hex pairs, spaces optional; x"" is empty
bytes rx;                       // empty (length 0)

int code = frame[1];            // 3: read one byte as an int
frame[3] = 0x0B;                // write one byte (0..255)
print(to_string(frame));        // 0103000B: hex text for logging
bytes joined = frame + rx;      // + gives a new bytes holding both
bool same = frame == x"01 03 00 0B";   // true: == compares length and content
```
* At most `TI_MAX_BYTES_LEN` (4096) bytes; going past it is `TI_ERR_LIMIT_EXCEEDED`.
* Storing a value outside `0..255` into an element is `TI_ERR_VALUE_OUT_OF_RANGE`; an index outside `0..len-1` is `TI_ERR_INDEX_OUT_OF_RANGE`. Bitwise results are plain `int`s, so mask with `& 0xFF` before storing.
* **Always shared**, like a handle: declaring from another variable, assigning, passing an argument, returning, and even putting it in a list or dict share the **same** buffer (only lists and dicts are deep copied on insert, 2.5). `bytes copy = frame; copy.push(1);` changes `frame`; `dict d = {"f": frame};` then `frame.push(1);` changes `d["f"]`. For an independent copy use `frame.sub(0, frame.len())`.
* `to_string(b)` gives **hex** text (`"4142"`), and JSON gives a quoted hex string (2.6). To read the bytes as characters use `b.to_text()` or `bytes_to_string(b)` (`"AB"`).

#### Bytes methods
```c
bytes tx;
tx.push(0x01);                  // 01
tx.append(x"03 00 0A");         // 0103000A
int n = tx.len();               // 4
bytes header = tx.sub(0, 2);    // 0103: bytes [0, 2), byte 2 is not included
tx.clear();                     // empty, every name sharing tx sees it

bytes reply = x"4F 4B";
string text = reply.to_text();  // "OK"
```
| Method | Returns | Effect | Errors |
| :--- | :--- | :--- | :--- |
| `b.len()` | `int` | Number of bytes | None |
| `b.push(byte)` | void | Appends one byte | Outside `0..255`: `TI_ERR_VALUE_OUT_OF_RANGE` (`bytes.push: 256 is not a byte (0..255)`). Already 4096 bytes: `TI_ERR_LIMIT_EXCEEDED` |
| `b.append(other)` | void | Appends every byte of `other`; `other` is unchanged and may be `b` itself (`b.append(b)` doubles it) | Result above 4096 bytes: `TI_ERR_LIMIT_EXCEEDED`, and `b` is unchanged |
| `b.sub(from, to)` | `bytes` | A **new** bytes holding `[from, to)`: **`to` is not included**, like `string.sub` and Python `b[a:b]`. Changing it never changes `b` | Not `0 <= from <= to <= len`: `TI_ERR_INDEX_OUT_OF_RANGE` (no negative indexes) |
| `b.clear()` | void | Removes every byte, keeps the allocated buffer | None |
| `b.to_text()` | `string` | A new string holding the bytes as characters; the same native as the global `bytes_to_string(b)` (kept) | None |

* **`push`, `append` and `clear` change the bytes itself**: every name sharing it sees the change (`bytes alias = b; alias.clear();` empties `b`), and so does a caller whose bytes was passed as an argument. `sub` and `to_text` return new values.
* `to_text` copies a `0x00` too, but string operations such as `print` and `==` stop at it (see `bytes_to_string` in [TI Interpreter Guide](TI_INTERPRETER_GUIDE.md), section 4). The reverse is `s.to_bytes()` (2.1) or `string_to_bytes(s)`.
* `push` and `append` grow the buffer geometrically (an empty buffer starts at 16 bytes, then the capacity doubles, capped at 4096), so repeated pushes are amortised O(1). `clear` never frees the buffer.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on bytes`). The argument count in errors includes the bytes itself: `b.push()` reports `expects 2 argument(s), but received 1`.
* Runnable cases and the common errors: `examples/ti/bytes.ti`.

**C side.** `src/ti_runtime_builtin_bytes.c` has two sections: the global converters `bytes_to_string` / `string_to_bytes` (table `s_defs`, registered by `ti_runtime_builtin_bytes_register`) and the methods (static table `s_bytes_methods`, natives `bytes_method_*`), found through the exported `ti_runtime_builtin_bytes_find_method(name)` from `case VAL_BYTES:` of `eval_method_call`. The `to_text` row points at `builtin_bytes_to_string` itself, so an out of memory message there names `bytes_to_string`. The methods call the value functions in `src/include/ti_type_value_bytes.h`: `val_bytes_len`, `val_bytes_push`, `val_bytes_append`, `val_bytes_slice` and `val_bytes_clear` (sets `length = 0`, keeps `capacity`). `val_bytes_append(bytes, src, length)` accepts a `src` that points into `bytes->data` itself: before `bytes_reserve` may `realloc` (and free) the block it saves `src - bytes->data`, and rebuilds `src` from the new block afterwards, so `b.append(b)` and a native passing `b->data + i` never read freed memory. `push`, `append` and `clear` allocate their void result first, so a failure leaves the bytes unchanged.

---

## 3. C Native API: Interacting with Values

When implementing native C functions (`native_fn_t`), arguments are received as an array of `value_t **argv`, and the function returns a `value_t *`.

### 3.1 Extracting Values from Arguments
```c
/* Inspect argument type before accessing union payload */
if (argv[0]->type == VAL_INT) {
    int val = argv[0]->int_val;
} else if (argv[0]->type == VAL_FLOAT) {
    float val = argv[0]->float_val;
} else if (argv[0]->type == VAL_STRING) {
    const char *str = argv[0]->string_val;
} else if (argv[0]->type == VAL_BOOL) {
    bool flag = argv[0]->bool_val;
} else if (argv[0]->type == VAL_LIST) {
    list_t *list = argv[0]->list_val;
} else if (argv[0]->type == VAL_DICT) {
    dict_t *dict = argv[0]->dict_val;
}
```

### 3.2 Creating Return Values
Always use the dedicated constructors in `src/include/ti_type_value.h`:

| Type | C Constructor | Description |
| :--- | :--- | :--- |
| `int` | `val_new_int(int v)` | Allocates `VAL_INT` |
| `float` | `val_new_float(float v)` | Allocates `VAL_FLOAT` |
| `string` | `val_new_string(const char *s)` | Allocates `VAL_STRING` (duplicates string internally) |
| `bool` | `val_new_bool(bool b)` | Allocates `VAL_BOOL` |
| `void` | `val_new_void()` | Allocates `VAL_VOID`: what every native declared `VAL_VOID` returns |
| `null` | `val_new_null()` | Allocates `VAL_NULL`: the script's `null` (never the result of a void native) |
| `dict` | `val_new_dict()` | Allocates empty `VAL_DICT` with refcount = 1 |
| `list` | `val_new_list(val_type_t elem_type)` | Allocates empty `VAL_LIST` of specified element type |
| `handle` | `val_new_handle(void *ptr, const ti_handle_type_t *type)` | Wraps a native object (`src/include/ti_type_value_handle.h`); see [Functions & Native C Extension API](FUNCTIONS_AND_NATIVE_API.md), section 4.5 |

---

## 4. Manipulating Collections in C

### 4.1 Working with Lists (`src/include/ti_type_value_list.h`)
```c
/* Create a list of integers */
value_t *list_val = val_new_list(VAL_INT);
list_t *list = list_val->list_val;

/* Optional: when the count is known, allocate the element storage once
 * (otherwise it starts at 4 slots and doubles with realloc when full) */
val_list_reserve(list, 2);   // TI_OK, TI_ERR_LIMIT_EXCEEDED (> TI_MAX_LIST_ITEMS), TI_ERR_NO_MEMORY

/* Append elements (Ownership of val_new_int is transferred to list) */
val_list_push(list, val_new_int(10));
val_list_push(list, val_new_int(20));

/* Query count */
int count = val_list_count(list);

/* Read an element (Returns a deep copy into out) */
value_t *elem = NULL;
ti_status_t st = val_list_get(list, 0, &elem);
if (st == TI_OK) {
    printf("First element: %d\n", elem->int_val);
    val_free(elem); // Free the retrieved copy when done
}

/* Remove one element: frees its payload and moves the later elements left (never allocates) */
val_list_remove(list, 0);    // TI_OK, TI_ERR_INDEX_OUT_OF_RANGE, TI_ERR_INVALID_ARG

/* Remove every element: frees their payloads and keeps the capacity */
val_list_clear(list);        // TI_OK, TI_ERR_INVALID_ARG

return list_val; // Return list to script
```

### 4.2 Working with Dictionaries (`src/include/ti_type_value_dict.h`)
```c
/* Create a new dictionary */
value_t *dict_val = val_new_dict();
dict_t *dict = dict_val->dict_val;

/* Insert key-value pairs (Ownership of values is transferred to dict) */
val_dict_set(dict, "ip", val_new_string("192.168.1.50"));
val_dict_set(dict, "port", val_new_int(1883));
val_dict_set(dict, "enabled", val_new_bool(true));

/* Read a key (Returns a deep copy into out) */
value_t *ip_val = NULL;
if (val_dict_get(dict, "ip", &ip_val) == TI_OK) {
    printf("IP is: %s\n", ip_val->string_val);
    val_free(ip_val); // Free the retrieved copy
}

/* Count the entries: chashmap keeps no size, so this walks every entry (O(n)) */
int entries = val_dict_count(dict);

/* Remove one entry: frees its value */
val_dict_remove(dict, "port");   // TI_OK, TI_ERR_KEY_NOT_FOUND, TI_ERR_INVALID_ARG

/* Remove every entry: an empty map is allocated first and swapped in, then the old one is destroyed,
 * so TI_ERR_NO_MEMORY leaves every entry in place */
val_dict_clear(dict);            // TI_OK, TI_ERR_NO_MEMORY, TI_ERR_INVALID_ARG

return dict_val; // Return dictionary to script
```

---

## 5. Memory Ownership Rules (Strict Invariants)

1. **Returning Values from C Native Functions:**
   - Any `value_t *` returned by a native function transfers ownership to the interpreter.
   - If the script assigns the result to a variable (`int x = my_func();`), the variable owns it.
   - If the script ignores the return value (`my_func();`), the interpreter's compound statement evaluator automatically calls `val_free(result)` immediately at the statement boundary.
   - **Rule:** Never call `val_free()` on the pointer you return from a native function.

2. **Inserting into Containers (`val_dict_set` and `val_list_push`):**
   - Both functions take ownership of the inserted `value_t *val`.
   - On success, the container retains the value.
   - On failure (e.g. type mismatch or out of memory), the function automatically calls `val_free(val)` to prevent memory leaks.
   - If `val` is a list or dict, the container stores a **deep copy** of it (up to `TI_MAX_CONTAINER_DEPTH` levels) and frees `val`. A tree that is too deep fails with `TI_ERR_LIMIT_EXCEEDED`. This is what keeps containers free of reference cycles (see 2.5).
   - A handle is never copied: the container shares it (refcount), like every other copy of a handle.
   - `val_dict_set_raw` and `val_list_push_raw` store `val` as it is, without the copy. They exist for `val_deep_copy`, which already built a fresh tree; natives should use the normal functions.
   - **Rule:** Do NOT call `val_free(val)` after passing it into `val_dict_set` or `val_list_push`.

3. **Reading from Containers (`val_dict_get` and `val_list_get`):**
   - Both functions populate their `value_t **out` parameter with an independent **deep copy** of the stored value.
   - **Rule:** You MUST call `val_free(*out)` when you are finished processing the extracted value in C.

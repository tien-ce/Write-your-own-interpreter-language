# TI Script Language

> **Audience:** people writing `.ti` scripts. Global built-in functions (`to_string`, `format`, math, ...) are in [BUILTINS.md](BUILTINS.md). Writing natives in C: [`../native/`](../native/).

---

## 1. Variables and Types

TI is **statically and strongly typed**. Every variable is declared with its type:

```c
int a = 10;
float b = 3.14;
string name = "ESP32";
bool is_active = true;
```

| Keyword | Holds | Section |
| :--- | :--- | :--- |
| `int` | signed 32-bit integer | 2 |
| `float` | 32-bit float | 2 |
| `string` | text (copied on every assignment, never changed in place) | 5 |
| `bool` | `true` / `false` | |
| `list <type>` | homogeneous list | 6 |
| `dict` | string-keyed map | 7 |
| `bytes` | raw binary data, `0..255` per element | 11 |
| `handle` | an opaque C object returned by a native | 13 |
| `func` | a function value (`func f = add;`) | 4.4 |

* A declaration without a value gets the type's default: `0`, `0.0`, `false`, `""`, `[]`, `{}`, empty bytes, empty handle (`handle h;`), empty function (`func f;`).
* Any variable may also hold `null` (section 12).
* An assignment must keep the variable's type: `int x = 1; x = "a";` is `TI_ERR_TYPE_MISMATCH`.
* Assignment is a statement, not an expression: `a = b = 1;` and `if ((x = 1) == 1)` do not exist.

---

## 2. Operators

### 2.1 Arithmetic

| Operator | Operands | Notes |
|---|---|---|
| `a + b`, `a - b`, `a * b` | `int`, `float` (`+` also joins `string`, and `bytes`) | `int` with `int` gives `int`; if either side is a `float` the result is a `float` (`1 + 2.5` is `3.5`). No other mix of types is allowed |
| `a / b` | `int`, `float` | `int` by `int` truncates toward zero (`7 / 2` is `3`); with a `float` on either side it does not (`7 / 2.0` is `3.5`); dividing by `0` is `TI_ERR_DIV_ZERO` |
| `a % b` | `int` only | Remainder; its sign follows `a` like C (`-7 % 3` is `-1`, `7 % -3` is `1`); `% 0` is `TI_ERR_DIV_ZERO`; `float` is `TI_ERR_TYPE_MISMATCH` |

* `%` has the precedence of `*` and `/` (`2 + 7 % 4 * 3` is `11`) and groups left to right (`17 % 5 % 3` is `2`).
* **`int` overflow is an error, never a wrap.** `int` is 32-bit (`-2147483648..2147483647`). An `int` result outside that range raises `TI_ERR_VALUE_OUT_OF_RANGE` (`Integer overflow in '+': 2147483647 + 1`): `+`, `-`, `*`, `/` (only `-2147483648 / -1`), unary `-` (only `-(-2147483648)`), and through them `+=`, `-=`, `*=`, `/=`, `++`, `--`. The script stops; the host keeps running. `x % -1` is always `0`. Bitwise operators and hex literals still wrap on purpose (2.3).
* **A decimal literal must fit `0..2147483647`**, otherwise the script does not compile (`TI_ERR_SYNTAX`, `Integer literal 2147483648 does not fit an int`). A literal is always read as a positive number and a `-` before it is applied afterwards, so `-2147483648` is rejected too; write the smallest `int` as `-2147483647 - 1`.
* `float` arithmetic is not range-checked.
* Compound assignment: `+=`, `-=`, `*=`, `/=`, `%=` (`x %= 5;`), also on list elements, dict entries and attributes. `++` / `--` add or subtract 1.
* **`int` and `float` mix only in `+ - * /` and comparisons.** Storing stays strict: definitions, assignments, parameters, `return` and list elements never convert. `float f = 1;` and `float f = 1 + 2;` are type errors (write `1.0`, or `to_float(n)`: [BUILTINS.md](BUILTINS.md)). With `float f`, `f += 1` and `f++` work; with `int i`, `i += 0.5` is a type error, because the result is a `float`.
* **A `float` is exact only for whole numbers up to 16777216 (2^24).** Above that the stored value is rounded with no error: `16777217 + 0.0` is `16777216.0`. Keep large counters and timestamps in `int`.

### 2.2 Comparison and logic

* Both operands must have the same type, except that `int` compares with `float` (`1 < 1.5`, `1 == 1.0` are `true`); the result is a `bool`. That comparison is exact: `16777217 == 16777216.0` is `false`. The literal `16777217.0` is itself stored as `16777216.0`, so `16777217 == 16777217.0` is `false` too.
* `<`, `<=`, `>`, `>=`: `int`, `float`, `string` (byte order, like `strcmp`).
* `==`, `!=`: also `bool`, `bytes` (length and content), `handle` and module (same object), and `null` against any type (section 12). Lists and dicts cannot be compared: `[1] == [1]` is an error.
* `&&`, `||`, `!` take `bool` only. There is no truthiness: a condition (`if`, `while`, `for`) must be a `bool`.

Runnable cases of mixing `int` and `float`: `examples/ti/mix_number.ti`.

### 2.3 Bitwise (`int` only)

| Operator | Meaning |
|---|---|
| `a & b`, `a \| b`, `a ^ b` | AND, OR, XOR |
| `~a` | Complement |
| `a << n`, `a >> n` | Shift left; shift right (arithmetic: the sign is kept) |

* Operands must be `int` (32-bit signed). `bool`, `float`, `string` and `bytes` are a type error; use `&&` / `||` for `bool`.
* **Precedence** (high to low): `~ ! + -` (unary), `* / %`, `+ -`, `<< >>`, `&`, `^`, `\|`, comparisons, `&& \|\|`. Unlike C, bitwise operators bind tighter than comparisons, so `x & 0x80 == 0x80` means `(x & 0x80) == 0x80`.
* A shift count must be `0..31`, otherwise `TI_ERR_VALUE_OUT_OF_RANGE`. Bits shifted past the sign bit wrap (`1 << 31` is `-2147483648`).
* Hexadecimal literals: `0x1F`, `0xFF`, up to 8 digits. A hex literal is an ordinary 32-bit `int` (not limited to one byte): `0xFFF` is `4095`, and `0xFFFFFFFF` wraps to `-1`. Decimal literals are unchanged (`010` is still `10`).
* Shift operators bind tighter than `&`, so `a & b << 1` means `a & (b << 1)`.
* The result is a plain `int`, never limited to a byte. Only **storing** into a `bytes` element is range-checked (`0..255`, else `TI_ERR_VALUE_OUT_OF_RANGE`), so mask explicitly when you need a byte:
  ```c
  bytes b = x"01 FF";
  b[0] = (b[1] << 4) & 0xFF;   // OK: 0xF0
  b[0] = b[1] << 4;            // runtime error: 4080 does not fit a byte
  int hi = (b[1] >> 4) & 0x0F; // nibbles
  ```

---

## 3. Control Flow

### 3.1 `if` / `else`
```c
if (a > 5) {
    print("Greater than 5");
} else {
    print("5 or less");
}
```

### 3.2 `while`
Runs as long as the condition is `true`. Supports `break` and `continue`:
```c
int i = 0;
while (i < 5) {
    i = i + 1;
    if (i == 2) {
        continue;
    }
    if (i == 4) {
        break;
    }
    print(i);
}
```

### 3.3 `for`
C style: `for (init; condition; step)`. The init may declare a variable (also a sized list, 6.2); it lives only inside the loop. `break` and `continue` work as in `while`.
```c
list int a = [7, 2, 5, 4];
int count = a.len();
for (int i = 0; i < count; i++) {
    print(a[i]);
}
```
There is no `for (x in list)`: index the list.

---

## 4. Functions

### 4.1 Declaring
Return type and parameter types are required:
```c
void log_status(string tag, int code) {
    print(tag);
    print(code);
}

int calculate_sum(int a, int b) {
    return a + b;
}
```

### 4.2 Calling
```c
log_status("STATUS_OK", 200);
int total = calculate_sum(15, 25);
```

### 4.3 Rules
* **Types are checked at run time.** An argument or a returned value of the wrong type raises `TI_ERR_TYPE_MISMATCH`. Parameters and returns of script functions do not accept `null`.
* **Argument count:** too few or too many raises `TI_ERR_INVALID_ARG`.
* **Missing return:** a non-void function that reaches the end of its body without `return` raises `TI_ERR_RUNTIME`.
* **Recursion limit:** the call depth is limited (default 64) to protect the stack on embedded targets. Going deeper raises `TI_ERR_LIMIT_EXCEEDED`.
* **Define functions at file scope.** A function defined inside another function, a loop or a handler is a user error.
* Lists, dicts, bytes and handles passed as arguments are **shared**: the function can change the caller's value (section 9).
* The names of global built-ins ([BUILTINS.md](BUILTINS.md)) are reserved: a script cannot define its own `min`, `abs`, `format`, ...

### 4.4 Function values (`func`)
A function name without `()` is a value of type `func`. It can be stored and called:
```c
int add(int a, int b) { return a + b; }

func op = add;
print(op(2, 1));          // 3
func none;                // empty function value: calling it is an error
```
Natives receive function values to call back into the script (for example `register_event(on_message)` in the CLI, see [EVENTS_AND_CALLBACKS.md](../native/EVENTS_AND_CALLBACKS.md)).

---

## 5. Strings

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

string joined = "a" + "b";                 // "ab"
```

| Method | Returns | Result | Errors |
| :--- | :--- | :--- | :--- |
| `s.len()` | `int` | Number of **bytes** (not UTF-8 characters: `"café".len()` is 5) | None |
| `s.trim()` | `string` | `s` without the ASCII whitespace (`' '`, `\t`, `\n`, `\v`, `\f`, `\r`) at both ends; inner whitespace is kept, only whitespace gives `""` | None |
| `s.find(text)` | `int` | Byte index of the **first** occurrence of `text`; `-1` when missing; `0` for `find("")` | `text` not a string: `TI_ERR_TYPE_MISMATCH` |
| `s.sub(from, to)` | `string` | The bytes `[from, to)`: **`to` is not included** | Not `0 <= from <= to <= len`: `TI_ERR_INDEX_OUT_OF_RANGE` (no negative indexes) |
| `s.split(sep)` | `list string` | The parts between every occurrence of `sep`; **empty parts are kept**, so there are always (occurrences + 1) parts | `sep` empty: `TI_ERR_INVALID_ARG`. More than 1024 parts: `TI_ERR_LIMIT_EXCEEDED` (no partial list) |
| `s.to_bytes()` | `bytes` | A new bytes value holding the characters, without the terminator; same as the global `string_to_bytes(s)`. Changing the bytes never changes `s` | More than 4096 bytes: `TI_ERR_LIMIT_EXCEEDED` |

* **`sub(from, to)` ends before `to`**, like Python `s[a:b]` and JavaScript `substring(a, b)`. So the length of the result is `to - from`, `sub(i, i)` is `""`, `sub(0, s.len())` is the whole string, and `s.sub(0, s.find(sep))` is the part before `sep` without it. (C++ `substr(pos, n)` takes a length instead of an end.)
* **Indexes and lengths are bytes.** `len`, `find` and `sub` use the same unit, so the result of `find` can be passed to `sub` directly. A `sub` that cuts inside a multi-byte UTF-8 character gives a string with half a character.
* **Strings never change in place**: every method returns a new value and `s` is unchanged (`s.trim();` alone does nothing useful: assign it, `s = s.trim();`).
* `split` matches left to right without overlap (`"aaa".split("aa")` is `["","a"]`), and `sep` may be several bytes (`"k=>v".split("=>")`). `"abc".split(",")` is `["abc"]`, `"".split(",")` is `[""]`. The list is a normal `list string`.
* A string declared without a value (`string s;`) is `""` for every method.
* **Receiver:** a variable, a subscript (`fields[i].trim()`), a function's result (`make_text().trim()`) or another method (`line.sub(0, eq).trim()`). A literal cannot be the receiver: `"a b".split(" ")` is a parser error, store it in a variable first. This holds for every type's methods.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on string`). The argument count in errors includes the string itself: `s.sub(0)` reports `expects 3 argument(s), but received 2`.
* Time: `len` and `trim` are O(n). `find` and `split` use `strstr`, O(n + m) with glibc; newlib (ESP32) built for size uses a simple loop, O(n·m) in the worst case (`"aaaa…ab"` searched for `"aaab"`), near O(n) for normal text. `split` continues each search where the last one stopped, so it scans the text once.
* Building text from values: `format("t=%.1f id=%02X", t, id)` ([BUILTINS.md](BUILTINS.md), section 2).
* Runnable cases and the common errors: `examples/ti/string.ti`.

---

## 6. Lists (`list <type>`)

### 6.1 Literals and subscripts
Lists are **strictly homogeneous**. The element type is `int`, `float`, `string`, `bool`, `dict` or `list`:
```c
int base = 10;
list int numbers = [base, base * 2, 30];   // elements may be any expression
list string names = ["Alice", "Bob"];
list int empty = [];

int first = numbers[0];  // index access (0-based)
numbers[1] = 25;         // subscript assignment (same type only, or null: see section 12)
```
An element of the wrong type (`list int l = [1, "a"];`) is caught at run time with `TI_ERR_TYPE_MISMATCH`, reported with the element index and the line. An index outside `0..len-1` is `TI_ERR_INDEX_OUT_OF_RANGE`.

### 6.2 Sized declaration: `list <type> name[size];`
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
| `0 <= size <= 1024` | `TI_ERR_VALUE_OUT_OF_RANGE` |
| The element type has a default | `list list l[2];` is `TI_ERR_TYPE_MISMATCH` (an inner list has no element type) |

Also allowed as a `for` init (`for (list int l[4]; ...; ...)`).

### 6.3 List methods
```c
list int l = [1, 2, 3];

int n = l.len();       // 3
l.push(4);             // [1,2,3,4]
int last = l.pop();    // 4, l is [1,2,3]
l.remove(0);           // [2,3]
l.clear();             // []

int tail = nested[0][nested[0].len() - 1];   // methods work on any receiver and inside expressions
```
| Method | Returns | Effect | Errors |
| :--- | :--- | :--- | :--- |
| `l.len()` | `int` | Number of elements | None |
| `l.push(item)` | void | Appends a copy of `item` | Not the element type (`null` included): `TI_ERR_TYPE_MISMATCH`. Above 1024 elements or 4 container levels: `TI_ERR_LIMIT_EXCEEDED` |
| `l.pop()` | the element | Removes the last element and returns it (a `null` element returns `null`) | Empty list: `TI_ERR_INDEX_OUT_OF_RANGE` |
| `l.remove(index)` | void | Removes the element at `index`, later elements move one slot left | `index` outside `0..len-1`: `TI_ERR_INDEX_OUT_OF_RANGE` (no negative indexes). Not an `int`: `TI_ERR_TYPE_MISMATCH` |
| `l.clear()` | void | Removes every element, keeps the allocated slots | None |

* **Methods change the list itself.** Every name sharing it sees the change (`list int b = a; b.push(1);` changes `a`), and so does a caller whose list was passed as an argument. `nested[0].push(7)` writes into the element.
* **`push` stores a copy of a list or dict** (section 9): after `n.push(a)`, changing `a` does not change `n[0]`. `n.push(n)` stores a snapshot.
* `remove` is O(n) because it moves the later elements. It and `clear` never allocate, and neither shrinks the capacity.
* Method names are not global functions, so a script can still name a function `len` or `remove`.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on list`). The argument count in errors includes the list itself: `l.push()` reports `expects 2 argument(s), but received 1`.
* Runnable cases and the common errors: `examples/ti/list.ti`.

---

## 7. Dictionaries (`dict`)

### 7.1 Literals and subscripts
Keys are always strings:
```c
dict device = {
    "id": 101,
    "name": "Relay_1",
    "active": true
};

string dev_name = device["name"];
device["status"] = "OK";
```
Reading a missing key is `TI_ERR_KEY_NOT_FOUND`. Overwriting an existing key must keep its type (`device["id"] = "x";` is `TI_ERR_TYPE_MISMATCH`), except that any key may be set to `null`, after which it cannot be set again (section 12).

### 7.2 Dict methods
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

---

## 8. Nesting Containers

A list can hold dicts or lists, and a dict value can be a list or a dict:
```c
dict a = {"key": "value"};
list dict stations = [a, {"name": "tien"}];          // list of dict
dict payload = {"stations": stations, "count": 2};    // dict holding a list
list list grid = [[1, 2], [3, 4]];                   // list of lists

list int row = grid[1];                               // [3,4]
```
* `list dict` requires every element to be a `dict`; `list list` requires every element to be a `list` (the inner lists may have different element types).
* A dict does not check what its values are, only that an overwritten key keeps its type.
* **Depth limit:** at most 4 container levels, counted from the outermost one. Going deeper raises `TI_ERR_LIMIT_EXCEEDED`:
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
  ld[0]["k"] = 5;                 // changes the dict inside ld (see section 9 for why)
  payload["config"]["retry"] = 3; // also +=, -=, ++, ...
  int first = make_pair()[0];     // subscript of a call's result
  ```
  A level that is not a list, dict or bytes is `TI_ERR_TYPE_MISMATCH` (`l[0][0]` on a `list int`); a missing index or key is the same error as for one level.

---

## 9. Copy Rules: Insert Copies, Everything Else Shares

Scalars (`int`, `float`, `bool`) and `string` are **always copied**: changing one variable never changes another. The rules below are about **containers**: `list` and `dict`. `bytes` and `handle` are **always shared**, also when stored into a container (sections 11, 13): they hold no TI values, so they can never form a reference cycle and need no copy.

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

**Putting a container into another container stores a deep copy** (a snapshot of the whole tree). Changing the original afterwards does not change the copy:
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

---

## 10. JSON with `to_string`

`to_string` of a list gives a **JSON array**, of a dict a **JSON object**, and nested containers give nested JSON. Scalars on their own are written plainly (`to_string("hi")` is `hi`, `to_string(3.0)` is `3.00`); inside a container they follow JSON rules.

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
| `null` | `null` |
| `handle`, `module`, `func` | no JSON form: `to_string` of the container raises `TI_ERR_TYPE_MISMATCH` |
| `list` | array: `[...]` |
| `dict` | object: `{...}`, **keys sorted** alphabetically, so the same dict always gives the same text |
| empty list / dict | `[]` / `{}` |

* The output is compact (no spaces or newlines), ready to publish over MQTT or HTTP.
* A float that is NaN or infinity has no JSON form and raises an error; the math built-ins never produce one.
* Because inserting copies (section 9), build the object **after** the values are final, or set the field again: changing `a` after `stations` was built does not change `payload`.
* Reading JSON text back into values is `from_json` ([BUILTINS.md](BUILTINS.md), section 5): `dict d = from_json(text);`.

---

## 11. Bytes (`bytes`)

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
* At most 4096 bytes; going past it is `TI_ERR_LIMIT_EXCEEDED`.
* Storing a value outside `0..255` into an element is `TI_ERR_VALUE_OUT_OF_RANGE`; an index outside `0..len-1` is `TI_ERR_INDEX_OUT_OF_RANGE`. Bitwise results are plain `int`s, so mask with `& 0xFF` before storing.
* **Always shared**, like a handle: declaring from another variable, assigning, passing an argument, returning, and even putting it in a list or dict share the **same** buffer (only lists and dicts are deep copied on insert, section 9). `bytes copy = frame; copy.push(1);` changes `frame`; `dict d = {"f": frame};` then `frame.push(1);` changes `d["f"]`. For an independent copy use `frame.sub(0, frame.len())`.
* `to_string(b)` gives **hex** text (`"4142"`), and JSON gives a quoted hex string (section 10). To read the bytes as characters use `b.to_text()` or `bytes_to_string(b)` (`"AB"`).

### 11.1 Bytes methods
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
| `b.to_text()` | `string` | A new string holding the bytes as characters; same as the global `bytes_to_string(b)` | None |

* **`push`, `append` and `clear` change the bytes itself**: every name sharing it sees the change (`bytes alias = b; alias.clear();` empties `b`), and so does a caller whose bytes was passed as an argument. `sub` and `to_text` return new values.
* `to_text` copies a `0x00` too, but string operations such as `print` and `==` stop at it (see `bytes_to_string` in [BUILTINS.md](BUILTINS.md), section 4). The reverse is `s.to_bytes()` (section 5) or `string_to_bytes(s)`.
* `push` and `append` grow the buffer geometrically (an empty buffer starts at 16 bytes, then the capacity doubles, capped at 4096), so repeated pushes are amortised O(1). `clear` never frees the buffer.
* An unknown method is `TI_ERR_TYPE_MISMATCH` (`Cannot call method 'nope' on bytes`). The argument count in errors includes the bytes itself: `b.push()` reports `expects 2 argument(s), but received 1`.
* Runnable cases and the common errors: `examples/ti/bytes.ti`.

---

## 12. `null`

`null` means "no value". Its main use is a native that returns its declared type, or `null` when it has nothing to give (a sensor that did not answer), so the script decides what to do instead of stopping on an error:
```c
int t = sensor_read();        // int, or null
if (t == null) {
    print("sensor offline");
} else {
    total = total + t;
}
```

**Comparing.** `==` and `!=` accept `null` on either side with **any** type, and `null` is equal only to `null`: `5 == null` is `false`, `5 != null` is `true`, `null == null` is `true`. An empty handle (`handle h;`), `0`, `""`, `[]` and `{}` are **not** `null`.

**Every other operator rejects it** with `TI_ERR_TYPE_MISMATCH`: `5 + null`, `null < null`, `null && true`, `x & null`, `!null`, `-null`. There is no truthiness: test `x == null`, never `!x`.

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

**Script functions** do not accept `null` as a parameter or a return value (`void f(int x)` called with `null` is a type error; an `int` function cannot `return null;`).

---

## 13. Native Objects (`handle`)

A `handle` holds a C object that has no TI type: a driver configuration, a socket, a sensor context. Natives create it; the script stores it and uses it through functions, **methods** and **attributes** that the handle's type provides:
```c
handle dev = device_open("/dev/ttyUSB0", 9600);   // native returns a handle of type "device_cfg"
device_set_baud(dev, 115200);                       // function style: the handle is an argument
int sample = dev.read();                            // method style: the handle is self
dev.baud = 57600;                                   // attribute write
print(dev.port + " @ " + to_string(dev.baud));      // attribute read
dev.baud += 100;                                    // read, add, write back
dev.close();
```
Full file: [`examples/ti/handle_device.ti`](../../../examples/ti/handle_device.ti) (natives in `cli/builtin/builtin_device.c`). Writing such natives: [HANDLES.md](../native/HANDLES.md).

* **Type:** every handle has a type (`device_cfg`), defined by the native. A native parameter declared with a type accepts only that type, so a UART config can never reach a Modbus function (`TI_ERR_TYPE_MISMATCH`, checked before the native runs). A script function takes a bare `handle` and accepts any type.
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

---

## 14. Modules (`import`)

`import` binds a module to a variable. A module is one of two kinds; the script uses both the same way:

| Kind | Made of | Members |
| :--- | :--- | :--- |
| **Native module** | A table of C functions and constants registered by the host (for example `machine` in the CLI), or by the language itself (`error`, on every host: [BUILTINS.md](BUILTINS.md), section 6) | `m.f(args)` native functions, `m.NAME` constants |
| **Script module** | Another `.ti` file, provided by the host's module loader | `m.f(args)` its top-level functions, `m.name` its top-level variables |

When both exist for a name, the native module wins.

### 14.1 Syntax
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
* The language gives the name no meaning: the host's module loader turns it into a file ([SCRIPT_MODULES.md](../native/SCRIPT_MODULES.md)). The CLI reads it as a path relative to the **file that has the `import`** (main or a module), plus `.ti`. Without a loader, only native modules exist.

### 14.2 Using a module
```c
import machine;
handle u = machine.UART(1, 9600, machine.SERIAL_8N1);   // native function, native constant

import util/counter as c;
c.increase();                          // runs inside util/counter.ti: it changes that file's 'count'
int n = c.count;                       // reads a top-level variable of the module: a copy
```
Full example: [`examples/ti/project_1/main.ti`](../../../examples/ti/project_1/main.ti) (script modules); a native module: `cli/module/module_machine.c`.

* **Scope:** `import` declares a variable in the current scope. A top-level import is visible inside functions; an import inside a function or block is local to it. Importing the same name twice in one scope is an error.
* **Functions:** `m.f(args)` has no self; count and types are checked like any call. A script module's function runs in its own module: it sees the module's variables and calls the module's other functions, never main's (main and a module may both define `count` or `helper()` without clashing).
* **Constants and variables:** `m.NAME` gives a copy. Changing the copy never changes the module. A member cannot be assigned from outside: `machine.SERIAL_8N1 = 5;` and `c.count = 5;` raise `TI_ERR_READ_ONLY`. A script module changes its own variables through its functions (`c.increase()`).
* **One module per file per runtime:** the first import of a file loads it; every later import of that file, anywhere in the main script or in another module and under any name, gives the **same** module (`==` is true). A script module's top level runs once, on its first import. In the CLI, `sensors/temperature.ti` writes `import calibration;` and main writes `import sensors/calibration as ca;`, and both get the same module with one set of variables.
* **Import at top level.** The loader runs (and reads the file) every time an `import` statement runs, also when the module is already loaded, so do not import inside a function called in a loop.
* **Modules can import modules.** A circular import (`a` imports `b`, `b` imports `a`) does not loop: the second import gets the module that is still running its top level, so variables defined after that point are not there yet.
* **What a script can do with a module:** call its functions, read its members, store it in a variable or a dict, `==` / `!=` (same module). There is no `module` type keyword, so it cannot be declared as a typed variable (`int x = machine;` is a type error). It has no text form: `to_string(machine)` raises `TI_ERR_TYPE_MISMATCH`, and it has no JSON form.

| Error | Example message |
| :--- | :--- |
| No module with that name | `Unknown module 'util/missing'` |
| The loader failed for another reason | `Cannot load module 'x': <reason>` |
| The module's file does not compile | `Cannot import module 'lib/count': syntax error` (after the parser's own message, which names the module's file and line) |
| An error in the module's top level | That error, with the module's file and line |
| Unknown member | `Module machine has no function 'x'`, `Module machine has no constant 'x'`, `Module util/counter has no variable 'x'` |

---

## 15. Runtime Errors

A runtime error (wrong type, index out of range, a native that raises) unwinds to the nearest enclosing `try` (15.1). Without one it **ends the script**: the host logs the message with the file and line of the code that raised it and keeps running:

```text
[Runtime Error] Division by zero error at /home/me/project/sensors/calibration.ti:4
```

(Only the line is shown when the script has no path.) Every section above lists the errors its operations raise. A native returns `null` instead of raising when "no value" is a normal outcome the script should handle (section 12).

### 15.1 `try` / `catch`

```c
import error;                        // only for error.DIV_ZERO and error.format below

int x = 0;
try {
    x = 1;
    int y = 10 / 0;                  // raises: the rest of the try block is skipped
    x = 2;
} catch (error as e) {
    print(e.message);                // Division by zero error
    print(e.kind == error.DIV_ZERO); // true
    print(error.format(e));          // Division by zero error at main.ti:6
}
print(x);                            // 1: the script goes on after the catch
```

* Syntax: `try { ... } catch (error as <name>) { ... }`. Both blocks need braces, and every `try` has exactly one `catch`. There is no `finally`. To raise an error yourself, use `throw(err)` (15.2).
* `try` and `catch` are keywords. `error` and `as` are not: only their place in the catch header is fixed, so they still work as variable names.
* The catch block runs only when the try block raised an error. The error is cleared before it runs, so the catch block runs normally and may raise a new error.
* `e` is a read-only `handle` of type `error`, visible only inside its catch block (it can be copied out: `saved = e;`). Its attributes:

| Attribute | Type | Value |
| :--- | :--- | :--- |
| `e.kind` | `int` | Error kind. Compare it with the constants of the module `error`: `e.kind == error.DIV_ZERO`; `error.to_str(e.kind)` gives its name (`"division by zero"`) |
| `e.message` | `string` | The message an uncaught error would log |
| `e.line` | `int` | Line where the error was raised (0 if unknown) |
| `e.file` | `string` or `null` | File of that line; `null` when the script has no path |

  Writing one (`e.kind = 1;`) raises `read-only`.
* Catching, reading `e` and rethrowing need no import. The kind constants, `error.new`, `error.to_str` and `error.format` come from the core module `error` (`import error;`): [BUILTINS.md](BUILTINS.md), section 6. In the catch header `error` is a fixed word, so `catch (error as e)` works whether or not the module is imported.
* Variables of the try block are gone in the catch block, like any block scope.
* An error anywhere inside the try block is caught: in a function it calls (at any depth), the recursion limit, a native, a module's code.
* Nesting: the innermost `try` catches first. An error raised inside a catch block goes to the next `try` out.
* `return`, `break` and `continue` pass through `try` and `catch` unchanged: `return` in either block returns from the function, `break` / `continue` act on the enclosing loop.
* Not caught:
  * A stop request from the host (`ti_stop`): the script always stops.
  * An error that leaves an event handler or a `ti_call` callback: the runtime consumes it on its own (`[Event Error]` / `[Call Error]`), so a `try` of the main script around the point where the event ran never sees it.
  * Build errors (`[Parser Error]`): the script never starts.
* A `try` **inside** an event handler or callback works like anywhere else: the handler is an ordinary function call, so its error unwinds to the handler's own `try` first, and the handler goes on after the catch. Only an error the handler does not catch reaches the runtime (above).

  ```c
  void on_message(string text) {
      try {
          dict msg = from_json(text);
          print(msg["cmd"]);
      } catch (error as e) {
          print("bad message: " + e.message);   // the handler goes on, no [Event Error]
      }
  }
  ```

### 15.2 `throw(err)`

`throw` raises an error from the script. It takes an error value (`error.new`, or the `e` of a catch) and raises a **new** error with its `kind` and `message`:

```c
import error;

void read_sensor(int value) {
    if (value < 0) {
        throw(error.new(error.VALUE_OUT_OF_RANGE, "sensor value is negative"));
    }
}

try {
    read_sensor(-3);
} catch (error as e) {
    print(error.format(e));          // sensor value is negative at main.ti:5
}
```

* The error is reported at the line and file of the `throw` call (inside a module: the module's file), exactly like an error raised by any built-in. The `line` and `file` stored in `err` are not used.
* It behaves like any runtime error: the statements after it do not run, the nearest `try` catches it, and without one it ends the script (`[Runtime Error] sensor value is negative at main.ti:5`).
* Rethrow from a catch: `throw(e);` passes the error on with the same `kind` and `message`, now at the line of `throw(e)`.
* `throw` is a global built-in function, not a keyword: it needs no import and always needs parentheses. Its argument must be an error handle: `throw(5)` is a parameter type error. Only creating a new error (`error.new`) needs `import error;`.

Runnable cases: `examples/ti/try_catch.ti`.

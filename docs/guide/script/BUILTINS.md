# TI Built-in Functions

> **Audience:** people writing `.ti` scripts. These global functions are part of the language: they exist on every host (CLI and ESP32). Methods of a value (`s.len()`, `l.push(x)`, ...) are not global functions: they are in [LANGUAGE.md](LANGUAGE.md) with their type.

| Function | Returns | Section |
| :--- | :--- | :--- |
| `to_string(value)` | `string` | 1 |
| `to_int(value [, base])` | `int` | 1 |
| `to_float(value)` | `float` | 1 |
| `to_bool(value)` | `bool` | 1 |
| `format(fmt, value...)` | `string` | 2 |
| `pow sqrt exp log log10 sin cos tan atan2 pi floor ceil round abs min max` | `float` / `int` | 3 |
| `bytes_to_string(data)` | `string` | 4 |
| `string_to_bytes(text)` | `bytes` | 4 |
| `from_json(json)` | `dict`, `list`, or a scalar (depends on the text) | 5 |
| `throw(err)` | does not return: raises `err` | 6 |

* These names are reserved: a script cannot define its own function called `min`, `format`, `to_int`, ...
* The language also has one core module, `error` (section 6): `import error;` on every host.
* `print`, `delay`, `register_event`, `register_callback` and the other functions used in the examples come from the **host** (the CLI registers them in `cli/builtin/`), not from the language. Another host may provide different ones.

---

## 1. Conversions

| Function | From `int` | From `float` | From `bool` | From `string` | Other types |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `to_string(v)` | `"42"` | `"3.14"` (2 decimals) | `"true"` / `"false"` | unchanged | list / dict: JSON; bytes: hex (`"4142"`); `null`: `"null"`; handle: `<handle type>`; func: `<func name>` |
| `to_int(v)` | unchanged | truncated toward zero (`3.9` → `3`, `-3.9` → `-3`) | `1` / `0` | parsed (`" 42 "` → `42`) | `TI_ERR_TYPE_MISMATCH` |
| `to_int(text, base)` | | | | parsed in base 2..36 (`to_int("FF", 16)` → `255`) | |
| `to_float(v)` | converted | unchanged | `1.0` / `0.0` | parsed (`"2.5"` → `2.5`) | `TI_ERR_TYPE_MISMATCH` |
| `to_bool(v)` | `v != 0` | `v != 0.0` | unchanged | exactly `"true"` or `"false"` | `TI_ERR_TYPE_MISMATCH` |

```c
int n = to_int("  120 ");         // 120
int h = to_int("1A", 16);         // 26
float f = to_float(n);            // storing an int in a float needs a conversion
string s = to_string([1, 2]);     // "[1,2]"
bool on = to_bool("true");        // true
```

* **Strings are parsed whole.** Whitespace around the number is allowed; anything else left over is `TI_ERR_INVALID_VALUE` (`to_int("12abc")`, `to_float("x")`, `to_bool("yes")`, `to_bool("")`).
* **Out of range is an error:** a string or float that does not fit an `int`, or a float string that overflows, is `TI_ERR_VALUE_OUT_OF_RANGE`. `to_float("nan")` and `to_float("inf")` are `TI_ERR_INVALID_VALUE`: a script never holds NaN or infinity.
* `to_int(text, base)`: the base needs a string value (`to_int(5, 16)` is `TI_ERR_TYPE_MISMATCH`), and a base outside `2..36` is `TI_ERR_VALUE_OUT_OF_RANGE`.
* `to_string`, `to_float` and `to_bool` take exactly one argument of any type; `to_int` takes one or two.
* JSON rules of `to_string` for lists and dicts: [LANGUAGE.md](LANGUAGE.md), section 10. The other direction, JSON text to values, is `from_json` (section 5).
* Error message: `to_int cannot convert "12abc": invalid value` (the text is shown up to 32 characters).

---

## 2. `format(fmt, value...)`

Builds a string the way C `printf` does: the text of `fmt` is copied, and every specification (`%...`) is replaced by the next value.

```c
int port = 80;
float temp = 23.45;
string line = format("port=%05d temp=%.1f id=0x%02X name=%s load=%d%%", port, temp, 10, "dev", 75);
// "port=00080 temp=23.5 id=0x0A name=dev load=75%"
```

### 2.1 Specification
```
%  [0]  [width]  [.precision]  conversion
```

| Part | Meaning | Example |
| :--- | :--- | :--- |
| `0` | Pad with zeros instead of spaces. The only flag supported | `%05d` → `00042` |
| width | Minimum number of characters, padded on the left. **Never cuts**: a longer value is written whole | `%5d` → `   42`; `%2d` of `12345` → `12345` |
| `.precision` | `f e g`: digits after the point (`%.f` means 0). `s`: maximum number of characters written | `%.1f` → `23.5`; `%.2s` of `"dev"` → `de` |
| conversion | Which value type is read and how it is written (table below) | |

| Conversion | Value | Writes |
| :--- | :--- | :--- |
| `d`, `i` | `int` | decimal: `-7` |
| `u` | `int` | unsigned decimal (a negative `int` is read as its 32-bit two's complement) |
| `x`, `X` | `int` | hex, lower / upper case: `ff`, `FF`; `%x` of `-1` is `ffffffff` |
| `o` | `int` | octal: `10` for 8 |
| `c` | `int` | the character with that code: `65` → `A` |
| `f` | `float` or `int` | fixed point, 6 decimals by default: `1.500000` |
| `e` | `float` or `int` | scientific: `1.23e+03` |
| `g` | `float` or `int` | the shorter of `f` and `e` |
| `s` | `string` | the text |
| `%%` | none | one `%` |

* The specification ends at its conversion: in `"%.3ff"` the spec is `%.3f` and the last `f` is plain text.
* Every specification except `%%` takes exactly one value, in order.
* A `float` is 32-bit, so `23.45` is really `23.4500007…` and `%.1f` gives `23.5`.
* The result is a normal string: `format("%03d", 7).trim()`, `format("<%s>", format("%d", 7))`.
* Not supported: other flags (`-`, `+`, space, `#`), `*` width, length modifiers (`l`, `h`, `ll`), `%n`, `%p`, and a specification longer than 31 characters. Each one is an error, never undefined behaviour.

### 2.2 Errors
`format` checks the whole `fmt` and the value count **before** writing anything, then checks each value's type as it writes it. Every error raises (catchable with `try`, LANGUAGE.md section 15):

| Problem | Example | Message |
| :--- | :--- | :--- |
| Invalid specification (the text scanned up to the bad character, and the position of its `%`, from 0) | `format("id=%ld", 1)` | `format: invalid specifier "%l" at position 3` |
| `fmt` ends inside a specification | `format("abc%")` | `format: invalid specifier "%" at position 3` |
| Something between the two `%` of `%%` | `format("%5%")` | `format: invalid specifier "%5%" at position 0` |
| Value count differs from the specification count | `format("%d %d", 1)` | `format: 2 specifier(s) need 2 value(s), but received 1` |
| A value does not suit its specification (value counted from 1) | `format("a=%d b=%s", 1, 2)` | `format: "%s" cannot format value 2 (int)` |
| First argument is not a string | `format(5)` | `format expects a format string as its first argument` |

Kinds: invalid specification `TI_ERR_INVALID_VALUE`, count `TI_ERR_INVALID_ARG`, value type `TI_ERR_TYPE_MISMATCH`.

Runnable cases and every error above: `examples/ti/text.ti`.

---

## 3. Math

Arguments may be `int` or `float`; any other type is `TI_ERR_TYPE_MISMATCH`.

| Function | Result | Notes |
| :--- | :--- | :--- |
| `pow(x, y)`, `sqrt(x)`, `exp(x)` | `float` | `pow(2, 10)` is `1024.00`; use `to_int` for a whole number |
| `log(x)`, `log10(x)` | `float` | natural / base 10 |
| `sin(x)`, `cos(x)`, `tan(x)`, `atan2(y, x)` | `float` | radians; `atan2` takes `y` first like C |
| `pi()` | `float` | 3.14159... |
| `floor(x)`, `ceil(x)`, `round(x)` | `int` | `round` sends halves away from zero (`2.5` → `3`, `-2.5` → `-3`); an `int` argument is returned unchanged |
| `abs(x)` | same type as `x` | `abs` of the smallest `int` is an error |
| `min(x, y)`, `max(x, y)` | same type as the arguments | both arguments must be the same type: `min(1, 2.0)` is an error, write `min(to_float(1), 2.0)` |

* A result that is not a finite number (`sqrt(-1)`, `log(0)`, `pow(0, -1)`, an overflow) raises `TI_ERR_VALUE_OUT_OF_RANGE`, so a script never holds NaN or infinity.
* `floor` / `ceil` / `round` raise the same error when the value does not fit an `int`.
* Math runs in 32-bit `float`, so an `int` above 2^24 can lose low digits when mixed into a float function.

---

## 4. Bytes ↔ string

Raw conversion for binary links such as a serial port, so a native only has to return `bytes`.

| Function | Result |
| :--- | :--- |
| `bytes_to_string(data)` | A new string holding the bytes as characters (the bytes are not changed, only read differently). Same as the method `data.to_text()` |
| `string_to_bytes(text)` | A new bytes holding the characters without the terminator, at most 4096 (`TI_ERR_LIMIT_EXCEEDED` above). Same as the method `text.to_bytes()` |

```c
bytes rx = x"4F 4B";
string reply = bytes_to_string(rx);   // "OK"
bytes tx = string_to_bytes("AT");     // x"41 54"
```

* A `0x00` stays in the string's buffer, but string operations such as `print` and `==` stop at it, so `bytes_to_string(x"48 49 00 5A")` reads as `"HI"`. Copying that string into a variable also keeps only the text before the `0x00`.
* `to_string(bytes)` is different: it gives the **hex** text (`"4142"`) for logging.

---

## 5. `from_json(json)`

Parses a whole JSON text into TI values, the reverse of `to_string` on a list or dict. The parser is part of the language (no external library), so it works on every host.

```c
dict cfg = from_json("{\"pins\": [4, 5], \"name\": \"pump\", \"on\": true}");
list int pins = cfg["pins"];                  // [4, 5]

list dict stations = from_json("[{\"id\": 1}, {\"id\": 2}]");
int id = stations[1]["id"];                   // 2

dict copy = from_json(to_string(cfg));        // round trip
```

Declare the variable with the type the text gives: `dict d = from_json("[1]");` is a type mismatch, like any other definition.

### 5.1 JSON to TI

| JSON | TI value | Rules |
| :--- | :--- | :--- |
| object `{...}` | `dict` | Values may have different types. A repeated key keeps the **last** value, whatever its type |
| array `[...]` | `list <type>` | The first element fixes the type and every element must have it (lists are homogeneous). Numbers mix: if any element is a float, ints become floats (`[1, 2.5]` → `list float` `[1.0, 2.5]`). Inner arrays may differ (`[[1], ["a"]]` is a `list list`) |
| number without `.` or exponent | `int` | Must fit an `int` |
| number with `.` or exponent | `float` | Must fit a `float`. A value too small for a float becomes `0.0` |
| string | `string` | Escapes `\"` `\\` `\/` `\b` `\f` `\n` `\r` `\t` and `\uXXXX`; `\u` is written as UTF-8, a surrogate pair as one 4-byte character (`"\u00e9"` → bytes `C3 A9`) |
| `true` / `false` | `bool` | |
| `null` | `null` | Allowed as a dict value, **not** inside an array (a list cannot hold `null`) |

* The top level may be any value: `int n = from_json("42");`.
* Whitespace (space, tab, newline, carriage return) is allowed between tokens; nothing else may follow the value.
* The JSON is strict: no comments, no trailing comma, no single quotes, no unquoted keys, no leading zeros (`01`), no `NaN` / `Infinity`.
* Limits are the language's: at most 4 nested containers (section 8 of LANGUAGE.md), 1024 elements per array, 1024 keys per object.

### 5.2 Errors

Every error raises (catchable with `try`, LANGUAGE.md section 15) and names the first problem with its position in the JSON text (counted from 0):

| Problem | Example | Message |
| :--- | :--- | :--- |
| Syntax | `from_json("{\"a\": 1,}")` | `from_json: expected a string key at position 8` |
| Syntax | `from_json("[1 2]")` | `from_json: expected ',' or ']' at position 3` |
| Mixed array | `from_json("[1, \"a\"]")` | `from_json: an array of int cannot contain string at position 4` |
| `null` in an array | `from_json("[1, null]")` | `from_json: an array cannot contain null at position 4` |
| Empty array (no element type) | `from_json("[]")` | `from_json: an empty array has no element type at position 0` |
| Too deep | `from_json("{\"a\": [[[[1]]]]}")` | `from_json: more than 4 nested containers at position 9` |
| Too many elements / keys | 1025 elements | `from_json: an array has more than 1024 elements at position ...` |
| Number out of range | `from_json("2147483648")` | `from_json: number 2147483648 does not fit an int at position 0` |
| Bad string | `from_json("\"\\q\"")` | `from_json: unknown escape '\q' at position 2` |
| `\u0000` (a TI string ends at the first NUL) | `from_json("\"\\u0000\"")` | `from_json: \u0000 cannot be stored in a string at position 1` |
| Text after the value | `from_json("{} x")` | `from_json: unexpected text after the value at position 3` |
| Empty text | `from_json("")` | `from_json: unexpected end of text at position 0` |

Kinds: syntax, mixed / empty array, `null` in an array and bad strings `TI_ERR_INVALID_VALUE`; numbers out of range `TI_ERR_VALUE_OUT_OF_RANGE`; depth and counts `TI_ERR_LIMIT_EXCEEDED`.

Runnable cases and every error above (each caught and checked): `examples/ti/json.ti`.

---

## 6. Errors: `throw` and the module `error`

An error value is the `e` of `catch (error as e)` (LANGUAGE.md section 15.1): a read-only `handle` of type `error` with the attributes `kind`, `message`, `line`, `file`. Catching, reading `e`, and rethrowing with `throw(e)` need no import. Creating errors and naming kinds go through the core module `error`, which every host has:

```c
import error;
```

| Name | Global or `error.` | Returns |
| :--- | :--- | :--- |
| `throw(handle err)` | global | Nothing: raises a new error with `err`'s `kind` and `message`, at the line and file of the `throw` call. `throw(e)` in a catch rethrows. Details: LANGUAGE.md section 15.2 |
| `error.new(int kind, string message)` | module | A new error value. Its `line` is 0 and its `file` is `null` (a function does not know the line it is called from). A message longer than 127 characters is cut |
| `error.to_str(int kind)` | module | The name of an error kind: `error.to_str(error.DIV_ZERO)` → `"division by zero"` |
| `error.format(handle err)` | module | One line, the way an uncaught error is logged without `[Runtime Error]`: `"<message> at <file>:<line>"`, `"<message> in <file>"` (no line), `"<message> at line <line>"` (no file) or `"<message>"` |
| `error.<KIND>` | module | The `int` of a kind (table below), for `e.kind == error.DIV_ZERO` and `error.new(error.INVALID_VALUE, ...)`. Read-only: `error.DIV_ZERO = 1;` raises `Cannot set 'DIV_ZERO' of module error: read-only` |

```c
import error;

try {
    dict cfg = from_json("{\"a\" 1}");
} catch (error as e) {
    print(error.format(e));                    // from_json: expected ':' after a key at position 5 at main.ti:4
    if (e.kind == error.INVALID_VALUE) {
        print("bad JSON");
    }
}

throw(error.new(error.VALUE_OUT_OF_RANGE, "sensor value is negative"));
```

`catch (error as e)` still works after `import error;`: in the catch header `error` is a fixed word, not the module variable.

Kinds (the values of `ti_status_t`, `TI_ERR_<KIND>` in C):

| Constant | `int` | `error.to_str` | | Constant | `int` | `error.to_str` |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `INVALID_ARG` | 1 | `invalid argument` | | `KEY_NOT_FOUND` | 10 | `key not found` |
| `NO_MEMORY` | 2 | `out of memory` | | `LIMIT_EXCEEDED` | 11 | `limit exceeded` |
| `STALE_HANDLE` | 3 | `stale runtime handle` | | `UNDEFINED` | 12 | `undefined name` |
| `QUEUE_FULL` | 4 | `event queue full` | | `DIV_ZERO` | 13 | `division by zero` |
| `INTERRUPTED` | 5 | `interrupted` | | `INTERNAL` | 14 | `internal error` |
| `TYPE_MISMATCH` | 6 | `type mismatch` | | `RUNTIME` | 15 | `runtime error` |
| `INDEX_OUT_OF_RANGE` | 7 | `index out of range` | | `TIMEOUT` | 16 | `timeout` |
| `VALUE_OUT_OF_RANGE` | 8 | `value out of range` | | `READ_ONLY` | 17 | `read-only` |
| `INVALID_VALUE` | 9 | `invalid value` | | `SYNTAX` | 18 | `syntax error` |

Errors (`VALUE_OUT_OF_RANGE`): `error.new` and `error.to_str` with a kind outside 1..18 (`error.to_str(0)` → `error.to_str: kind 0 is not an error kind`). `error.format` and `throw` with anything but an error handle is a parameter type error.

Runnable cases: `examples/ti/try_catch.ti`.

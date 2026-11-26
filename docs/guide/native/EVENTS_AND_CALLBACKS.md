# Events and Callbacks: a Native Runs a Script Function

> **Audience:** C developers connecting drivers that run on their own thread or task (MQTT, Web server, BLE, GPIO interrupts, timers) to TI scripts. Waiting inside a native: [WAITING.md](WAITING.md).

A driver can reach a script function in two ways:

| | **Asynchronous event** | **Synchronous callback** |
|---|---|---|
| API | `ti_post_event(handle, func, args, argc)` | `ti_call(handle, func, args, argc, &result, timeout_ms)` |
| Caller waits? | No. Returns as soon as the event is queued | Yes. Returns after the script function finished |
| Gets a return value? | No | Yes (`value_t *result`) |
| Gets the script's error? | No (logged by the runtime) | Yes (the error kind is the return status) |
| Arguments | **taken over**, even when the call fails | **borrowed**: the caller frees them |
| Runs on | The script's own context, at its next safe point | The **caller's** context, while the script is paused |
| Order | FIFO, one at a time | One caller at a time (first to take the lock) |
| Callable from an ISR | No (it allocates and takes the registry mutex) | No |
| Queue limit | `TI_MAX_PENDING_EVENTS`, then `TI_ERR_QUEUE_FULL` | None (callers wait, up to `timeout_ms`) |
| Script registers with (CLI) | `register_event(handler)` | `register_callback(handler)` |

Both run the script function **to completion**: a handler is never interrupted by another handler, and the main script never runs in the middle of a handler.

---

## 1. When to Use Which

**Use an asynchronous event when the driver only reports that something happened:**
* An MQTT message, a sensor reading, a button press, a periodic timer tick.
* The driver must not wait (it is in a receive loop, a high-priority task, or cannot afford a block).
* Many events may arrive in a burst. They are queued in order, and `TI_ERR_QUEUE_FULL` tells you when to drop.

**Use a synchronous callback when the driver needs the script's answer before it can continue:**
* An HTTP/Web request handler that must return a response body.
* An MQTT command that needs an acknowledgement or a result.
* A validation or lookup (`bool on_authorize(string user)`).
* The driver wants to know whether the script function failed.

**Rule of thumb:** if the driver would otherwise store the event and poll for a reply, use `ti_call`. If it does not care what happens next, use `ti_post_event`.

---

## 2. Getting the Function: a Function Value

The script hands a function over as a **function value** (`VAL_FUNC`) through a native parameter declared `PARAM_FUNC`: `register_event(on_message)`. The native keeps two things:

* the runtime **handle**: it proves the runtime is still alive before the function is touched;
* its own **copy of the value**: `val_copy(argv[0])` copies only the function pointer, nothing inside it is allocated. Arguments are freed after the call, so the native must not keep `argv[0]` itself.

```c
/* In the registration native */
if (val_func_name(argv[0]) == NULL) {
    /* empty function value ('func f;'): nothing to call, reject it */
}
s_handle = handle;
s_func = val_copy(argv[0]);   /* free with val_free when the listener is dropped */
```

* `val_func_name(value)` gives the function's name (`NULL` for the empty function `func f;`).
* Freeing the copy with `val_free` is always safe, also after the runtime is destroyed: freeing a function value never touches the function.
* The runtime only runs a function value after finding its pointer in its own function tables, so a copy kept from another (or a destroyed) runtime is rejected, never run.
* A script module may register one of its own functions: the value points to that module's function, so the handler runs with the module's globals.

---

## 3. How It Works: the Execution Lock

Each runtime has one **execution lock**. Whoever runs TI code holds it.

* `ti_execute` holds it for the whole script run.
* The script gives it up only at **safe points**: statement boundaries, loop iterations, and while inside `delay()` / `ti_wait()` / `ti_wait_flag()`. At a safe point it checks for waiting `ti_call` callers and for queued events.
* A callback (event or `ti_call`) holds it for the whole callback. Nothing else runs TI code meanwhile.

```text
script:      ---run--[safe point]--------------------run---
                          |  lock handed over  ^ lock returned
ti_call:                  +--- callback runs ---+   (caller's stack)
```

Consequences:
* No locks are needed in script code, and there are no data races between the script and its handlers (they never run at the same time).
* A `ti_call` can only be served at a safe point. A script stuck inside one very long native function delays it. That is what `timeout_ms` is for.
* `delay(ms)` is the best place for a script to be waiting. The lock is released for the whole sleep, so events and calls run at once and the delay then **continues for its remaining time** (it ends early only on `ti_stop`).

### 3.1 Generation handles (`ti_handle_t`)

Drivers never hold a runtime pointer, only a `ti_handle_t` (`[ generation:24 | slot:8 ]`). When a runtime is destroyed its slot generation increases, so a late `ti_post_event` / `ti_call` with the old handle fails safely with `TI_ERR_STALE_HANDLE` and never touches freed memory. A `ti_call` that was already waiting for the lock when the runtime was destroyed also returns `TI_ERR_STALE_HANDLE` without running.

### 3.2 Runtime ownership: the owner thread

The thread that calls `ti_create` is the runtime's **owner**. Only the owner may call the lifecycle functions, one after another, never at the same time:

```text
owner thread:   ti_create ──> ti_execute ──> (ti_execute ...) ──> ti_destroy
other threads:  ti_post_event, ti_call, ti_stop, ti_signal_flag, ti_give   (any time, also after destroy: STALE)
```

| Function | Who may call it |
|---|---|
| `ti_create`, `ti_execute`, `ti_destroy` | Owner thread only, sequentially |
| `ti_post_event`, `ti_call`, `ti_stop`, `ti_signal_flag`, `ti_give` | Any thread (not an ISR) |
| `ti_wait`, `ti_wait_flag`, `ti_dispatch_events`, `ti_raise_error` | Only a native running on this runtime |

Consequences:
* `ti_destroy` never runs while `ti_execute` is running, so the script never loses its runtime mid-run. To end a running script from another thread, call `ti_stop` and let the owner destroy the runtime after `ti_execute` returns.
* The runtime outlives a run: its globals and functions stay available to a later `ti_execute` or `ti_call` until `ti_destroy`.
* The rule is documented, not checked at run time. Calling `ti_destroy` from another thread while `ti_execute` is running is undefined behavior (use-after-free).

A typical FreeRTOS host:
```c
void script_task(void *arg)
{
    ti_handle_t h = ti_create();          /* this task becomes the owner */
    publish_handle(h);                    /* drivers only get the handle */
    ti_execute(h, prog);                  /* returns on completion, error or ti_stop */
    ti_destroy(h);                        /* same task, after execute: late drivers get STALE */
    vTaskDelete(NULL);
}
```

### 3.3 Two synchronization layers

| Layer | Lock | Protects | Held by |
|---|---|---|---|
| A. Host ↔ library | **Registry mutex** (one global, port mutex) | The handle table and every short interaction with a runtime: resolve handle, use the runtime, release | `ti_post_event`, `ti_stop`, `ti_give`, `ti_signal_flag`, the start of `ti_call`, `ti_destroy` (detach) |
| B. Between threads running TI code | **Execution lock** (one per runtime) | Interpreter state: only one context runs TI code at a time | `ti_execute`, a `ti_call` callback, event dispatch |

* **Layer A** is a real mutex (not a spinlock or critical section), held for the whole interaction. `ti_destroy` must take the same mutex to detach the handle, so a runtime can never be freed while another thread is inside `ti_post_event` / `ti_stop` / `ti_give`. No reference counting is needed.
* **Layer B** is the execution lock above. `ti_call` registers itself as a waiter while still holding the registry, then releases the registry and waits for the execution lock. `ti_destroy` drains these waiters through the execution lock before freeing anything.
* **Lock order:** holding the execution lock and then taking the registry is allowed (the script does this when it pops an event). Waiting for the execution lock while holding the registry is never done. Since the library never waits in the other direction, the two layers cannot deadlock.
* Because layer A is a mutex, **no public function is callable from an ISR**.

---

## 4. Asynchronous Events (`ti_post_event`)

### 4.1 Script side
```c
int received = 0;

/* Runs at the script's next safe point, in the order the events were posted */
void on_message(string text) {
    received++;
    print("event #" + to_string(received) + ": " + text);
}

register_event(on_message);

while (true) {
    delay(1000);     /* events run during the delay; it keeps its full length */
}
```
Full file: [`examples/ti/async_event.ti`](../../../examples/ti/async_event.ti).

### 4.2 Native side: post from any thread
```c
/* Ownership of every value in args passes to ti_post_event, success or not: do not free them */
value_t *args[1] = { val_new_string(text) };
ti_status_t status = ti_post_event(handle, s_func, args, 1);

if (status == TI_ERR_STALE_HANDLE) {
    /* The script runtime is gone: forget this listener (val_free(s_func) is safe) */
} else if (status == TI_ERR_QUEUE_FULL) {
    /* Too many pending events: drop or retry later */
}
```
Reference implementation: [`cli/builtin/builtin_func_event.c`](../../../cli/builtin/builtin_func_event.c) (`register_event` and `cli_simulate_event`).

### 4.3 Errors inside an event handler
The handler's error is **consumed by the runtime**: it is logged as `[Event Error] ... at line N`, the event is dropped and the main script and the other queued events keep running. A function value of another runtime (a stale copy after a restart, or the wrong handle) is logged as `Callback function is not defined in this runtime` and dropped, never run. Argument count and type are checked first (`TI_ERR_TYPE_MISMATCH`).

---

## 5. Synchronous Callbacks (`ti_call`)

### 5.1 Script side
```c
int served = 0;

/* Runs to completion while the script is paused; the returned value goes back to the caller */
string on_request(string payload) {
    served++;
    return "ok #" + to_string(served) + " for '" + payload + "'";
}

register_callback(on_request);

while (true) {
    delay(500);
}
```
Full file: [`examples/ti/sync_callback.ti`](../../../examples/ti/sync_callback.ti). Handlers may take arguments and return any type; define them at **file scope**.

### 5.2 Native side: call and wait
```c
value_t *arg = val_new_string(text);   /* borrowed by ti_call: you free it */
value_t *args[1] = { arg };
value_t *result = NULL;

/* Wait at most one second for the script to reach a safe point */
ti_status_t status = ti_call(handle, s_func, args, 1, &result, 1000);

val_free(arg);
if (status == TI_OK && result != NULL && result->type == VAL_STRING) {
    use(result->string_val);            /* e.g. send it back as the HTTP body */
}
val_free(result);                       /* result is owned by the caller (NULL is fine) */
```
`*result` is **owned by the caller**: `val_free` it when done. It is `NULL` for a `void` function. Use `timeout_ms = TI_PORT_WAIT_FOREVER` to wait without limit and `0` to try once.

Reference implementation: [`cli/builtin/builtin_callback.c`](../../../cli/builtin/builtin_callback.c) (`register_callback` and `cli_simulate_call`).

### 5.3 Return status of `ti_call`

| Status | Meaning |
|---|---|
| `TI_OK` | Handler returned; `*result` holds its value |
| `TI_ERR_TIMEOUT` | The lock was not free within `timeout_ms` (script busy in a long native). Nothing ran |
| `TI_ERR_STALE_HANDLE` | The runtime was destroyed. Drop the listener |
| `TI_ERR_INTERRUPTED` | The runtime was stopped with `ti_stop` (never swallowed) |
| `TI_ERR_INVALID_ARG` (before running) | `func` is NULL, not a `VAL_FUNC`, or the empty function (`func f;`) |
| `TI_ERR_UNDEFINED` | `func` is not a function of this runtime (e.g. a copy kept from a destroyed runtime) |
| `TI_ERR_INVALID_ARG` / `TI_ERR_TYPE_MISMATCH` | Wrong argument count or types |
| any other `TI_ERR_*` | The handler raised this error while running (division by zero, bad index, ...) |

A native using `ti_call` must **test the return code**.

### 5.4 Errors inside a callback
A callback error behaves like a caught exception: **`ti_call` consumes it**, returns its kind to your driver (the message text is not returned), logs `[Call Error] ... at line N`, and resets the runtime to a healthy state. **The main script keeps running** and later calls work normally. Only `ti_stop` is not consumed: the script still stops.

### 5.5 Calling from inside the script's own context
If a native that the script called itself calls `ti_call` on the same handle, the call runs inline (the lock is already held). It never deadlocks, but it then runs while the script is mid-expression.

---

## 6. Putting It Together

A driver that reads a sensor, asks the script whether to alert, and reports bad configuration:
```c
/* script: alert_on(80, should_alert);   params: PARAM_INT("threshold"), PARAM_FUNC("handler") */
static value_t *native_alert_on(ti_handle_t handle, value_t **args, int argc)
{
    (void)argc;
    int threshold = args[0]->int_val;
    if (threshold < 0 || threshold > 100) {                    /* caller mistake -> raise */
        ti_raise_error(handle, TI_ERR_VALUE_OUT_OF_RANGE,
                       "alert_on: threshold must be 0..100, got %d", threshold);
        return NULL;
    }
    value_t *handler = val_copy(args[1]);                     /* remember how to reach back */
    if (handler == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "alert_on: out of memory");
        return NULL;
    }
    val_free(s_handler);                                       /* replace an earlier registration */
    s_handler = handler;
    s_threshold = threshold;
    s_handle = handle;
    return ti_native_check_alloc(handle, val_new_void(), "alert_on");
}

/* Called from a driver context when a reading arrives */
void on_reading(int value)
{
    value_t *arg = val_new_int(value);   /* ti_call borrows it, so we free it below */
    value_t *answer = NULL;
    if (arg != NULL &&
        ti_call(s_handle, s_handler, &arg, 1, &answer, 200) == TI_OK &&   /* sync question */
        answer != NULL && answer->type == VAL_BOOL && answer->bool_val) {
        trigger_alarm();
    }
    val_free(answer);
    val_free(arg);
}
```

---

## 7. Rules for Drivers

1. **Never hold a module mutex while calling `ti_call`.** The handler may run a native that takes the same mutex. Copy the handle and the function value (`val_copy`) out under your mutex, release it, then call (see `cli_simulate_call`).
2. **Natives that wait must not hold the lock while blocked.** Use `ti_wait` or `ti_wait_flag` ([WAITING.md](WAITING.md)). Do not use `sleep()` / `usleep()` or block on a lock another thread holds while it calls `ti_call`.
3. **Not from an ISR.** `ti_post_event` and `ti_call` allocate, and every handle function (`ti_stop`, `ti_signal_flag` and `ti_give` included) takes the registry mutex. From an ISR, notify a task and let the task post, call or stop.
4. **Dispatcher stack size.** A `ti_call` handler runs on the *caller's* stack. Size the dispatcher task for the interpreter's recursion (`max_call_depth`, 64 by default; deep call chains use a lot) and test the deepest handler.
5. **Priority (FreeRTOS).** The execution lock is a mutex with priority inheritance. A high-priority dispatcher that waits on a low-priority script lifts the script's priority until the next safe point. Keep handlers short.
6. **Values are not shared across threads.** `value_t` reference counts are not atomic. Create the argument values in the calling thread, free them there, and never keep a `value_t *` that belongs to the script. Copy data out (`strdup`, `val_copy`) instead.
7. **Define functions at file scope.** The function table must not change while a handler is running.
8. **Callbacks run to completion.** A long handler delays every other call and event.
9. **Only the owner thread calls `ti_create`, `ti_execute` and `ti_destroy`** (section 3.2). Never destroy from a driver, from inside a handler, or while `ti_execute` is still running. A driver that wants the script gone calls `ti_stop`; the owner destroys after `ti_execute` returns.

---

## 8. Try the Examples

```bash
make
./ti.out examples/ti/async_event.ti      # type a line + Enter: delivered with ti_post_event
./ti.out examples/ti/sync_callback.ti    # type !hello + Enter: delivered with ti_call, answer printed
```

In the CLI, a line starting with `!` is sent as a synchronous call (`cli_simulate_call`); any other line is an asynchronous event (`cli_simulate_event`). Typical output of `sync_callback.ti`:
```text
[main] call "hello" -> status 0, answer "ok #1 for 'hello'"
script alive, ticks=1 served=1
```

Thread-safety tests for both paths are in `tests/test_ti_call.c`, `tests/test_ti_wait.c` and `tests/test_ti_wait_flag.c` (build with `-fsanitize=thread`).

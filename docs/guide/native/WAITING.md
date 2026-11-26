# Waiting Inside a Native

> **Audience:** C developers whose native must wait: for time, or for another thread to finish I/O (a serial reply answered by a UART task, a network reply). Locks and threads in general: [EVENTS_AND_CALLBACKS.md](EVENTS_AND_CALLBACKS.md), section 3.

A native runs while holding the runtime's execution lock, so a plain `sleep()` freezes events and `ti_call` callers. Wait with the functions below instead: they release the lock, run queued events and callbacks, then keep waiting.

| Function | Called from | Use |
| :--- | :--- | :--- |
| `ti_wait(handle, ms)` | the native | Wait for time |
| `ti_wait_flag(handle, &done, timeout_ms)` | the native | Wait until another thread sets `done` |
| `ti_signal_flag(handle, &done)` | the other thread | Set `done` and wake the waiter |
| `ti_give(handle)` | the other thread | Only wake the waiter (low level) |

---

## 1. Waiting for Time (`ti_wait`)

```c
ti_status_t ti_wait(ti_handle_t handle, uint32_t ms);
```
Releases the lock, runs queued events / callbacks immediately, then keeps waiting for the rest of `ms`. It returns `TI_OK` when the time has passed, and early only with `TI_ERR_INTERRUPTED` (`ti_stop`) or `TI_ERR_STALE_HANDLE`. Check the return value if you must stop your own work on interruption. The CLI's `delay(ms)` is built on it.

---

## 2. Waiting for Another Thread (`ti_wait_flag` + `ti_signal_flag`)

When the native starts work that another thread finishes, it blocks on a completion flag instead of polling with `ti_wait`:
```c
ti_status_t ti_wait_flag(ti_handle_t handle, bool *is_done, uint32_t timeout_ms);  /* native, script thread */
ti_status_t ti_signal_flag(ti_handle_t handle, bool *is_done);                     /* any thread, not ISR */
```

While it waits, queued events and `ti_call` callbacks run exactly as during `ti_wait`. `ti_wait_flag` returns:

| Status | When |
| :--- | :--- |
| `TI_OK` | `*is_done` is true (checked first, so an already-set flag returns at once) |
| `TI_ERR_TIMEOUT` | `timeout_ms` passed (`TI_PORT_WAIT_FOREVER` = no limit) |
| `TI_ERR_INTERRUPTED` | `ti_stop` was called |
| `TI_ERR_INVALID_ARG` / `TI_ERR_STALE_HANDLE` | `is_done` is `NULL` / bad handle |

**The producer's two steps, in this order:**
```c
/* I/O thread, when the reply is complete */
s_req.len = n;                              /* 1. write the result                          */
ti_signal_flag(s_req.handle, &s_req.done);  /* 2. publish the flag and wake the waiting native */
```

* `ti_signal_flag` stores the flag with **release ordering** (`__atomic_store_n(is_done, true, __ATOMIC_RELEASE)`), paired with the waiter's acquire load. Release keeps every write before it (the result in step 1) before the flag store, so once the waiter sees the flag it also sees the result, on the other core too.
* The waiter may return as soon as the flag is set, so `ti_signal_flag` never touches `*is_done` after the store; the wake uses only the handle value. It returns `TI_ERR_STALE_HANDLE` when the runtime is already gone (the flag is still set; harmless when the waiter has already returned), and `TI_ERR_INVALID_ARG` for a `NULL` flag.
* Clear the flag **before** starting the I/O, never after: `__atomic_store_n(&s_req.done, false, __ATOMIC_RELAXED);`.
* A wake-up can come from an unrelated event or an earlier signal. That is harmless: the wait re-checks the flag every time.

**`ti_give(handle)`** only wakes the waiter; it does not set the flag. `ti_signal_flag` is the store plus `ti_give`. A producer that writes the flag itself must use `__atomic_store_n(..., __ATOMIC_RELEASE)` (not a plain assignment) and then call `ti_give`; without the store the native sleeps until the timeout, without the wake it sees the flag only at the next wake-up (an event, a stop, or the timeout).

---

## 3. Lifetime: the Most Important Rule

After `TI_ERR_TIMEOUT` or `TI_ERR_INTERRUPTED` the native returns, but the I/O thread may still be running and will later write the result and the flag. So the flag and the result buffer must **outlive the I/O**, not the native call:

* Keep them in static storage or in the driver's own struct, **never on the native's stack**, unless the native cancels the I/O (and waits for the cancel to take effect) before it returns.
* Store the handle the producer will pass to `ti_signal_flag` together with them; a signal after the runtime is destroyed safely returns `TI_ERR_STALE_HANDLE`.
* One flag serves one request at a time. Do not start a new request while the previous one may still complete.

```c
typedef struct {
    ti_handle_t handle;
    bool        done;
    uint8_t     buf[64];
    int         len;
} serial_req_t;

static serial_req_t s_req;                     /* static: survives a timeout */

static value_t *native_serial_query(ti_handle_t handle, value_t **args, int argc)
{
    (void)argc;
    s_req.handle = handle;
    __atomic_store_n(&s_req.done, false, __ATOMIC_RELAXED);   /* clear before starting */
    uart_send_async(args[0], &s_req);          /* your driver: sends the request; its reply task fills s_req */

    ti_status_t st = ti_wait_flag(handle, &s_req.done, 500);
    if (st == TI_ERR_INTERRUPTED) {
        return NULL;                           /* script is stopping */
    }
    if (st != TI_OK) {
        ti_raise_error(handle, TI_ERR_TIMEOUT, "serial_query: no reply in 500 ms");
        return NULL;
    }
    return ti_native_check_alloc(handle, val_new_bytes(s_req.buf, s_req.len), "serial_query");
}
```

Inside an event or callback handler the wait cannot release the lock, so it only sleeps until the flag, timeout or stop, without running other events (same as `ti_wait`).

Test: `tests/test_ti_wait_flag.c`.

**Runnable example (CLI):** `cli/builtin/builtin_autonics.c` implements `autonics_tk_get_pv()` this way: it starts a worker thread that answers after 5 seconds and waits with `ti_wait_flag`. Run `./ti.out examples/ti/wait_flag.ti` and type lines while it waits; each line is delivered to the script's event handler immediately, and the PV arrives at the 5-second mark. On ESP32, replace the pthread worker with a FreeRTOS task (`xTaskCreate` + `vTaskDelay`); the `ti_wait_flag` part is unchanged.

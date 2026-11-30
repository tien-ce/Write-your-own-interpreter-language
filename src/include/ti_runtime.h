#ifndef TI_RUNTIME_H
#define TI_RUNTIME_H

#include "ti_runtime_context.h"
#include "ti_type_func.h"
#include "ti_runtime_namespace.h"
#include "ti_type.h"
#include "ti_port.h"
#include "tracked_memory.h"
#include <stdbool.h>
#include <stdarg.h>

/* Forward declaration: a program is only passed through here (defined in ti_build_program.h) */
struct TI_PROGRAM_STRUCT;
typedef struct TI_PROGRAM_STRUCT ti_program_t;

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- Pending Event Task -------------------- */

/**
 * @brief Event queued by native code, waiting to be dispatched to a TI callback.
 * Allocated as a single raw block: [ti_task_t][args array].
 */
typedef struct TI_TASK_STRUCT {
    struct TI_TASK_STRUCT *next;      /* Next pending task in FIFO order */
    function_t            *func;      /* Target TI callback (borrowed; never dereferenced before
                                         ti_runtime_invoke has checked that the runtime owns it) */
    value_t              **args;      /* Argument values (owned) */
    int                    arg_count; /* Number of arguments */
} ti_task_t;

/* Longest wait for the hand-off signal before a yielding script (or destroy) re-takes the lock (ms) */
#define TI_YIELD_WAIT_MS 10

/* -------------------- Runtime Error Record -------------------- */

/* Capacity of the formatted error message (fixed buffer: no heap use while handling errors) */
#define TI_ERROR_MESSAGE_SIZE 128

/**
 * @brief Execution state of a runtime while a script is running.
 */
typedef enum {
    TI_RT_OK,          // Running normally
    TI_RT_INTERRUPTED, // Cancellation requested (never catchable)
    TI_RT_ERROR,       // Runtime error raised, evaluators unwind to the top level
} ti_rt_status_t;

/**
 * @brief Description of the first runtime error raised on a runtime.
 */
typedef struct {
    ti_status_t kind;                         // Error category (TI_ERR_*)
    int         line;                         // Source line where the error was raised (0 if unknown)
    const char *path;                         // Path of the program whose code raised it (NULL if none); borrowed
                                              // from that program, valid while the runtime is alive
    char        message[TI_ERROR_MESSAGE_SIZE]; // Formatted, null-terminated description
} ti_error_t;

/* -------------------- Module Instance -------------------- */

/*
 * A module (ti_module_t) is a static const table defined by the host, shared by every runtime.
 * A module instance is what one runtime holds after 'import': it wraps either a native module table
 * or a script module namespace, so VAL_MODULE handles both kinds the same way.
 */

/**
 * @brief One imported module of a runtime: a native module table or a script module namespace.
 * Each instance is allocated once and never moves (VAL_MODULE values point at it); the runtime keeps
 * them in a linked list (rt->modules) and frees them when it is destroyed.
 */
typedef struct TI_MODULE_INSTANCE_STRUCT {
    const char        *name;   /* Module name used by 'import' (borrowed: the native table or the importer's AST) */
    const ti_module_t *native; /* Native module: its static const table (NULL for a script module) */
    ti_namespace_t    *ns;     /* Script module: its namespace (NULL for a native module) */
    struct TI_MODULE_INSTANCE_STRUCT *next; /* Next imported module of the same runtime (NULL: last) */
} ti_module_instance_t;

/* -------------------- Runtime Instance Structure -------------------- */

typedef struct TI_RUNTIME_STRUCT {
    /* Identity: generation handle used by every external API */
    ti_handle_t         handle;              /* Handle of this runtime (TI_INVALID_HANDLE once detached; atomic access) */

    /* Memory: allocation tracking, released in one pass on destroy */
    alloc_hdr_t        *alloc_list;          /* Dedicated allocation tracking list for this runtime */

    /* Script state: scopes and functions owned by the running script */
    ti_namespace_t      main_ns;             /* Namespace of the main script: its globals and functions */
    ti_namespace_t     *ns;                  /* Namespace whose code is running (&main_ns outside module code) */
    ti_module_instance_t *modules;           /* Head of the imported module list (NULL: none imported yet) */
    function_t         *on_exit;             /* Hook run once when the main script ends, set by on_exit() (NULL: none) */

    /* Call stack: recursion limits */
    int                 call_depth;          /* Current recursion depth */
    int                 max_call_depth;      /* Recursion depth safety limit (default 64) */

    /* Execution status: cancellation and error propagation */
    bool                is_interrupted;      /* Cancellation flag set from any context (atomic access only) */
    volatile ti_rt_status_t status;          /* Execution state (TI_RT_ERROR after ti_raise) */
    ti_error_t          error;               /* First raised error, valid when status == TI_RT_ERROR */

    /* Event queue: producers post and the executing context pops under the registry mutex */
    ti_task_t          *task_head;           /* Pending event FIFO head (written under registry mutex, atomically) */
    ti_task_t          *task_tail;           /* Pending event FIFO tail (guarded by registry mutex) */
    int                 task_count;          /* Number of pending events (guarded by registry mutex) */

    /* Event dispatch: state of the dispatcher running on the executing context */
    ti_task_t          *active_task;         /* Task being dispatched, reclaimed on destroy if unwound */
    bool                in_dispatch;         /* Re-entrancy guard for the event dispatcher */

    /* Execution lock: serializes script code between the script and ti_call callers */
    ti_mutex_t         *exec_lock;           /* Held by whoever is running TI code */
    ti_caller_t         exec_owner;          /* Identity of the lock holder (TI_CALLER_NONE if free; atomic access) */
    int                 lock_waiters;        /* Callers waiting for exec_lock (atomic access) */
    ti_signal_t        *handoff;             /* Given by a finished ti_call so the yielding script resumes */

    /* Wake-up: interrupts a sleeping delay on new events or stop */
    ti_signal_t        *wake;                /* Given by post_event, stop and ti_give */
} ti_runtime_t;

/**
 * @brief Check whether evaluation must unwind (cancellation requested or a runtime error raised).
 * Every caller of visitor_visit checks this right after the call, before treating a NULL result
 * as a semantic error, then releases whatever it owns and returns NULL.
 * @param rt Pointer to runtime instance (NULL is treated as "keep running").
 * @return true if the caller must stop evaluating and return NULL.
 */
static inline bool ti_should_unwind(const ti_runtime_t *rt)
{
    return rt != NULL && (__atomic_load_n(&rt->is_interrupted, __ATOMIC_RELAXED) || rt->status != TI_RT_OK);
}

/* -------------------- Runtime Lifecycle Functions -------------------- */

/**
 * @brief Allocate, initialize and register a new runtime instance in the handle table.
 * @return Pointer to newly allocated ti_runtime_t, or NULL if out of memory or no free slot.
 */
ti_runtime_t *ti_runtime_create(void);

/**
 * @brief Detach the handle, discard pending events and release all resources.
 * Owner thread only: create, execute and destroy are called on one thread one after another,
 * so no ti_execute can be running here. Detaching is atomic (a second destroy gets STALE), then
 * every ti_call waiter registered before the detach is drained through the execution lock.
 * @param handle Runtime handle.
 * @return TI_OK, or TI_ERR_STALE_HANDLE if the handle is stale or invalid (e.g. already destroyed).
 */
ti_status_t ti_runtime_destroy(ti_handle_t handle);

/**
 * @brief Resolve a handle to its live runtime instance.
 * The returned pointer is only valid while the caller guarantees the runtime is not destroyed
 * concurrently (i.e. the runtime owner thread, or a native call executing on that runtime).
 * @param handle Runtime handle.
 * @return Pointer to runtime instance, or NULL if the handle is stale or invalid.
 */
ti_runtime_t *ti_runtime_resolve(ti_handle_t handle);

/**
 * @brief Request execution cancellation to immediately halt running script.
 * Safe to call from any task/thread, but not from ISR (takes the registry mutex).
 * @param handle Runtime handle.
 * @return TI_OK, or TI_ERR_STALE_HANDLE if the handle is stale or invalid.
 */
ti_status_t ti_runtime_stop(ti_handle_t handle);

/**
 * @brief Check if execution cancellation has been requested.
 * @param rt Pointer to runtime instance.
 * @return true if stopped/interrupted, false otherwise.
 */
bool ti_runtime_is_interrupted(ti_runtime_t *rt);

/**
 * @brief Record a runtime error on the runtime and switch it to TI_RT_ERROR.
 * Only the first error is kept while the runtime is already in the error state. The caller must
 * release what it owns and return NULL so the evaluators unwind to the top level.
 * @param rt Pointer to runtime instance (ignored if NULL).
 * @param kind Error category.
 * @param line Source line where the error occurred (0 if unknown).
 * @param fmt printf-style message format.
 */
void ti_raise(ti_runtime_t *rt, ti_status_t kind, int line, const char *fmt, ...);

/**
 * @brief Raise TI_ERR_NO_MEMORY ("<what>: out of memory") when an allocation returned NULL.
 * Use it only where NULL can only mean out of memory (val_new_list also returns NULL on an invalid
 * element type, val_new_func on a NULL function). Evaluator-side only: natives use ti_raise_error.
 * @param rt Pointer to runtime instance.
 * @param node AST node being evaluated, for the error line (NULL: line unknown).
 * @param value Result of the allocation to check.
 * @param what Short name of what was allocated, used in the message.
 * @return value unchanged (NULL after raising the error).
 */
value_t *ti_check_alloc(ti_runtime_t *rt, const ast_t *node, value_t *value, const char *what);

/**
 * @brief Log the recorded runtime error as "[Runtime Error] <message> at line <n>".
 * @param rt Pointer to runtime instance (ignored if NULL or not in error state).
 */
void ti_runtime_report_error(ti_runtime_t *rt);

/**
 * @brief Run a compiled program in the main namespace of a runtime (the runtime is not destroyed here).
 * A raised runtime error is logged (ti_runtime_report_error) and returned as the status.
 * Then the on_exit hook, if set, runs once with "done", "stopped" or "error: <message>": the error
 * state and the stop flag are cleared first, pending events are discarded, and an error the hook
 * raises is only logged. The hook never changes the returned status.
 * @param handle Runtime handle (owner thread only).
 * @param prog Compiled program to run.
 * @return TI_OK, TI_ERR_INTERRUPTED if stopped, the raised error kind, TI_ERR_STALE_HANDLE or TI_ERR_INVALID_ARG.
 */
ti_status_t ti_runtime_execute(ti_handle_t handle, ti_program_t *prog);

/* -------------------- Module Instance Functions -------------------- */

/**
 * @brief Find the instance of a native module this runtime has already imported.
 * @param rt Pointer to active runtime instance.
 * @param module The native module's registered table.
 * @return The instance in rt->modules wrapping that table, or NULL if not imported yet.
 */
ti_module_instance_t *ti_module_instance_find_native(ti_runtime_t *rt, const ti_module_t *module);

/**
 * @brief Find the instance of a script module this runtime has already loaded from a file.
 * The path is the module's identity: two names the loader resolves to the same path are one module.
 * @param rt Pointer to active runtime instance.
 * @param path Path returned by the module loader.
 * @return The instance in rt->modules whose program has that path, or NULL if not loaded yet.
 */
ti_module_instance_t *ti_module_instance_find_script(ti_runtime_t *rt, const char *path);

/* -------------------- Event Queue Functions -------------------- */

/**
 * @brief Queue an event for a TI callback function on the runtime referenced by handle.
 * Ownership of every value in args is always transferred, whether or not the call succeeds.
 * Safe to call from any task/thread, but not from ISR (allocates memory).
 * @param handle Target runtime handle.
 * @param func VAL_FUNC value of the TI callback (borrowed: only its function pointer is kept).
 * @param args Array of argument values (array is copied, values are owned by the call).
 * @param arg_count Number of arguments.
 * @return TI_OK, TI_ERR_STALE_HANDLE, TI_ERR_QUEUE_FULL, TI_ERR_NO_MEMORY or TI_ERR_INVALID_ARG
 *         (func NULL, not VAL_FUNC or the empty function).
 */
ti_status_t ti_runtime_post_event(ti_handle_t handle, const value_t *func, value_t **args, int arg_count);

/**
 * @brief Remove the oldest pending task from the runtime event queue.
 * @param rt Pointer to runtime instance.
 * @return Detached task owned by the caller, or NULL if the queue is empty.
 */
ti_task_t *ti_runtime_pop_task(ti_runtime_t *rt);

/**
 * @brief Free a task record together with its owned argument values.
 * @param task Pointer to task (or NULL).
 */
void ti_task_free(ti_task_t *task);

/**
 * @brief Execute up to TI_MAX_PENDING_EVENTS queued tasks on their TI callback functions.
 * Re-entrant calls (e.g. from inside a running callback) return immediately.
 * A callback error is logged and consumed; cancellation stops the pass.
 * @param rt Pointer to runtime instance (must be called by the execution lock holder).
 */
void ti_runtime_dispatch_pending_events(ti_runtime_t *rt);

/* -------------------- Execution Lock Functions -------------------- */

/**
 * @brief Take the execution lock (non-recursive) and record the caller as owner.
 * @param rt Pointer to runtime instance.
 * @param timeout_ms Wait limit in ms (TI_PORT_WAIT_FOREVER for no limit).
 * @return true if the lock is now held by the caller, false on timeout.
 */
bool ti_runtime_exec_lock(ti_runtime_t *rt, uint32_t timeout_ms);

/**
 * @brief Release the execution lock held by the caller.
 * @param rt Pointer to runtime instance.
 */
void ti_runtime_exec_unlock(ti_runtime_t *rt);

/**
 * @brief Check whether the calling context currently holds the execution lock.
 * @param rt Pointer to runtime instance.
 * @return true if the caller is the lock owner.
 */
bool ti_runtime_exec_held(ti_runtime_t *rt);

/**
 * @brief Let waiting ti_call callers run: release the lock, wait for the hand-off, take it back.
 * Repeats while callers are still waiting. Does nothing if the caller does not hold the lock.
 * @param rt Pointer to runtime instance.
 */
void ti_runtime_yield(ti_runtime_t *rt);

/**
 * @brief Sleep for ms milliseconds without blocking events or ti_call callers.
 * The lock is released while sleeping; each queued event or call runs, then the sleep continues
 * for the rest of the time. Only cancellation ends it early. Inside a callback (in_dispatch) or
 * without owning the lock it just sleeps and keeps whatever it holds.
 * @param rt Pointer to runtime instance.
 * @param ms Duration in milliseconds.
 * @return TI_OK when the time has elapsed, TI_ERR_INTERRUPTED if the runtime was stopped.
 */
ti_status_t ti_runtime_wait(ti_runtime_t *rt, uint32_t ms);

/**
 * @brief Wait until *is_done becomes true, servicing events and ti_call callers like ti_runtime_wait.
 * The flag is read with acquire ordering; the producer sets it with release ordering, then ti_runtime_give.
 * @param rt Pointer to runtime instance.
 * @param is_done Completion flag owned by the caller.
 * @param timeout_ms Wait limit in ms (TI_PORT_WAIT_FOREVER for no limit).
 * @return TI_OK when the flag is set, TI_ERR_TIMEOUT, TI_ERR_INTERRUPTED if stopped, or TI_ERR_INVALID_ARG.
 */
ti_status_t ti_runtime_wait_flag(ti_runtime_t *rt, const bool *is_done, uint32_t timeout_ms);

/**
 * @brief Wake a wait loop (ti_runtime_wait / ti_runtime_wait_flag) of the runtime referenced by handle.
 * Safe to call from any task/thread, but not from ISR.
 * @param handle Runtime handle.
 * @return TI_OK, or TI_ERR_STALE_HANDLE if the handle is stale or invalid.
 */
ti_status_t ti_runtime_give(ti_handle_t handle);

/**
 * @brief Run a script-defined function as a callback, isolating any error it raises.
 * The callback runs to completion (in_dispatch blocks yields and nested dispatch). A raised error
 * is copied to err, the runtime status is reset to TI_RT_OK and the error kind is returned, so the
 * script that was running is unaffected. Cancellation is reported but never cleared.
 * The caller must hold the execution lock and the runtime must not be unwinding.
 * @param rt Pointer to runtime instance.
 * @param func Script function to run. It may come from another (possibly destroyed) runtime, so it
 *             is only dereferenced after it was found in one of rt's function tables.
 * @param args Borrowed argument values (copied into the callback scope).
 * @param argc Number of arguments.
 * @param result Receives the return value (owned by the caller) or NULL; may be NULL to discard it.
 * @param err Receives the error description on failure; may be NULL.
 * @return TI_OK, TI_ERR_UNDEFINED (func is not a function of rt), TI_ERR_INTERRUPTED or the kind of
 *         the error the callback raised.
 */
ti_status_t ti_runtime_invoke(ti_runtime_t *rt, function_t *func, value_t **args, int argc,
                              value_t **result, ti_error_t *err);

/**
 * @brief Safe point: yield to waiting callers, run queued native events, report whether to unwind.
 * Called only at statement boundaries and loop iterations (not per node), where cancellation and
 * callback errors are noticed. While in_dispatch is set (a callback or event is running) it neither
 * yields nor dispatches, so callbacks always run to completion.
 * @param rt Pointer to runtime instance.
 * @return true if the caller must stop evaluating and return NULL.
 */
static inline bool ti_runtime_safe_point(ti_runtime_t *rt)
{
    if (ti_should_unwind(rt)) {
        return true; // Try to unwind as fast as possible
    }
    if (rt != NULL && !rt->in_dispatch) {
        /* Relaxed unlocked read is only a hint; waiters register before blocking on the lock */
        if (__atomic_load_n(&rt->lock_waiters, __ATOMIC_RELAXED) > 0) {
            ti_runtime_yield(rt);
        }
        if (__atomic_load_n(&rt->task_head, __ATOMIC_RELAXED) != NULL) {
            ti_runtime_dispatch_pending_events(rt);
        }
    }
    return ti_should_unwind(rt); // Stop signal can come to when run envent or ti_callback.
}

#ifdef __cplusplus
}
#endif

#endif /* !TI_RUNTIME_H */

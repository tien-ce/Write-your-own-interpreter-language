#include "include/ti_runtime.h"
#include "include/ti_runtime_registry.h"
#include "include/ti_build_program.h"
#include "include/ti_type_ast.h"
#include "include/tracked_memory.h"
#include "TienInterpreter.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static void runtime_sync_destroy(ti_runtime_t *rt);
static bool runtime_init(ti_runtime_t *rt);
static void runtime_discard_pending_events(ti_runtime_t *rt);
static void runtime_run_exit_hook(ti_runtime_t *rt);

/* -------------------- Runtime Lifecycle Operations -------------------- */

/**
 * @brief Release the lock and signal objects of a runtime (each may be NULL).
 * @param rt Runtime whose synchronization objects are destroyed.
 */
static void runtime_sync_destroy(ti_runtime_t *rt)
{
    ti_mutex_destroy(rt->exec_lock);
    ti_signal_destroy(rt->handoff);
    ti_signal_destroy(rt->wake);
    rt->exec_lock = NULL;
    rt->handoff = NULL;
    rt->wake = NULL;
}

/**
 * @brief Initialize a freshly allocated runtime (not yet registered in the handle table).
 * @param rt Runtime structure to initialize.
 * @return true on success, false if a lock or signal could not be created (rt is left cleaned up).
 */
static bool runtime_init(ti_runtime_t *rt)
{
    if (!rt) {
        return false;
    }

    /* Identity */
    rt->handle = TI_INVALID_HANDLE;

    /* Memory */
    rt->alloc_list = NULL;

    /* Script state */
    /* A failure leaves main_ns.globals NULL, caught by the rollback check below */
    (void)ti_namespace_init(rt, &rt->main_ns);
    rt->ns = &rt->main_ns;
    rt->modules = NULL;
    rt->on_exit = NULL;

    /* Call stack */
    rt->call_depth = 0;
    rt->max_call_depth = 64;

    /* Execution status */
    __atomic_store_n(&rt->is_interrupted, false, __ATOMIC_RELAXED);
    rt->status = TI_RT_OK;
    rt->error.kind = TI_OK;
    rt->error.line = 0;
    rt->error.path = NULL;
    rt->error.message[0] = '\0';

    /* Event queue */
    rt->task_head = NULL;
    rt->task_tail = NULL;
    rt->task_count = 0;

    /* Event dispatch */
    rt->active_task = NULL;
    rt->in_dispatch = false;

    /* Execution lock */
    rt->exec_lock = ti_mutex_create();
    rt->exec_owner = TI_CALLER_NONE;
    rt->lock_waiters = 0;
    rt->handoff = ti_signal_create();

    /* Wake-up */
    rt->wake = ti_signal_create();

    /* Any missing object means the runtime cannot synchronize: roll everything back */
    if (!rt->main_ns.globals || !rt->exec_lock || !rt->handoff || !rt->wake) {
        runtime_sync_destroy(rt);
        tracked_free_all(&rt->alloc_list);
        rt->main_ns.globals = NULL;
        return false;
    }
    return true;
}

/**
 * @brief Take every pending event off the queue and free it, so none runs after the exit hook.
 * @param rt Runtime still attached to its handle (producers may post meanwhile).
 */
static void runtime_discard_pending_events(ti_runtime_t *rt)
{
    /* The handle is still live, so producers may post: take the whole queue under the registry mutex */
    if (ti_registry_lock(__atomic_load_n(&rt->handle, __ATOMIC_ACQUIRE)) == NULL) {
        return;
    }
    ti_task_t *pending = rt->task_head;
    __atomic_store_n(&rt->task_head, NULL, __ATOMIC_RELAXED);
    rt->task_tail = NULL;
    rt->task_count = 0;
    ti_registry_unlock();

    /* Free outside the mutex, as destroy does */
    while (pending != NULL) {
        ti_task_t *next = pending->next;
        ti_task_free(pending);
        pending = next;
    }
}

/**
 * @brief Run the on_exit hook once, after the main script ended for any reason.
 * @param rt Runtime whose execution lock is held; its error state is cleared before the hook runs.
 */
static void runtime_run_exit_hook(ti_runtime_t *rt)
{
    /* Step 1: take the hook, so it runs at most once */
    function_t *hook = rt->on_exit;
    rt->on_exit = NULL;
    if (hook == NULL) {
        return;
    }

    /* Step 2: the reason, built before the error record is cleared (an error wins over a stop,
     * as in ti_runtime_execute) */
    char reason[sizeof("error: ") + TI_ERROR_MESSAGE_SIZE];
    if (rt->status == TI_RT_ERROR) {
        snprintf(reason, sizeof(reason), "error: %s", rt->error.message);
    } else if (__atomic_load_n(&rt->is_interrupted, __ATOMIC_RELAXED)) {
        snprintf(reason, sizeof(reason), "stopped");
    } else {
        snprintf(reason, sizeof(reason), "done");
    }

    /* Step 3: make the runtime runnable again, otherwise the hook's first statement unwinds.
     * A ti_stop from now on sets the flag again and ends the hook at its next safe point. */
    rt->status = TI_RT_OK;
    rt->error.kind = TI_OK;
    rt->error.line = 0;
    rt->error.path = NULL;
    rt->error.message[0] = '\0';
    __atomic_store_n(&rt->is_interrupted, false, __ATOMIC_RELAXED);

    /* Step 4: pending events belong to the script that ended: none may run after the hook */
    runtime_discard_pending_events(rt);

    /* Step 5: run the hook like a callback; an error it raises is only logged */
    value_t *arg = val_new_string(reason);
    if (arg == NULL) {
        ti_log("[Runtime Error] on_exit: out of memory\n");
        return;
    }
    ti_error_t err;
    ti_status_t status = ti_runtime_invoke(rt, hook, &arg, 1, NULL, &err);
    val_free(arg);
    if (status != TI_OK && status != TI_ERR_INTERRUPTED && err.message[0] != '\0') {
        ti_log("[Exit Hook Error] %s at line %d\n", err.message, err.line);
    }
}

/* Allocate, initialize and register a new runtime instance in the handle table */
ti_runtime_t *ti_runtime_create(void)
{
    ti_runtime_t *rt = (ti_runtime_t *)tracked_calloc(NULL, 1, sizeof(ti_runtime_t));
    if (!rt) {
        return NULL;
    }
    if (!runtime_init(rt)) {
        tracked_free(NULL, rt);
        return NULL;
    }

    /* Publish the runtime through a generation handle */
    if (!ti_registry_attach(rt)) {
        ti_log("[Runtime Error] No free runtime slot (TI_MAX_RUNTIMES = %d)\n", TI_MAX_RUNTIMES);
        runtime_sync_destroy(rt);
        tracked_free_all(&rt->alloc_list);
        tracked_free(NULL, rt);
        return NULL;
    }
    return rt;
}

/* Detach the handle, wait until no external caller uses the runtime, then release everything */
ti_status_t ti_runtime_destroy(ti_handle_t handle)
{
    /* Lookup and detach in one registry hold: a second destroy of the same handle gets STALE here */
    ti_runtime_t *rt = ti_registry_detach(handle);
    if (rt == NULL) {
        return TI_ERR_STALE_HANDLE;
    }

    /* Take the whole queue in O(1); no producer can reach it once the slot is released */
    ti_task_t *pending = rt->task_head;
    __atomic_store_n(&rt->task_head, NULL, __ATOMIC_RELAXED);
    rt->task_tail = NULL;
    rt->task_count = 0;

    /*
     * No ti_execute can be running here: create, execute and destroy are called on the owner
     * thread one after another. Only external ti_call callers may still be inside.
     *
     *
     * Drain ti_call callers registered as waiters before the detach. Each one that gets the lock
     * sees rt->handle == TI_INVALID_HANDLE, leaves and gives handoff. No new waiter can register.
     */
    ti_runtime_exec_lock(rt, TI_PORT_WAIT_FOREVER);
    while (__atomic_load_n(&rt->lock_waiters, __ATOMIC_ACQUIRE) > 0) {
        ti_runtime_exec_unlock(rt);
        /* The timeout only bounds a hand-off consumed by someone else */
        ti_signal_take(rt->handoff, TI_YIELD_WAIT_MS);
        ti_runtime_exec_lock(rt, TI_PORT_WAIT_FOREVER);
    }
    ti_runtime_exec_unlock(rt);

    /* Discard events that were never dispatched */
    while (pending != NULL) {
        ti_task_t *next = pending->next;
        ti_task_free(pending);
        pending = next;
    }

    /* Reclaim a task whose callback was unwound by a fatal error mid-dispatch */
    ti_task_free(rt->active_task);
    rt->active_task = NULL;

    /* Script modules: their variables own heap values (handles get destroyed) and each namespace owns
     * its compiled program, which is not on the runtime alloc list */
    for (ti_module_instance_t *instance = rt->modules; instance != NULL; instance = instance->next) {
        if (instance->ns != NULL) {
            ti_namespace_free(rt, instance->ns);
            ti_program_free(instance->ns->prog);
            instance->ns->prog = NULL;
        }
    }

    /* Global variables own heap values (value_t) that are not on the alloc list: release them first */
    context_free_internal(&rt->alloc_list, rt->main_ns.globals);

    /*
     * Batch deallocate 100% of all runtime-allocated objects:
     * Every variable, scope frame, user function, and dynamic string created
     * during execution is linked to rt->alloc_list. A single pass reclaims
     * all memory instantly without requiring manual recursive traversal.
     */
    tracked_free_all(&rt->alloc_list);

    /* Nobody uses the lock or signals anymore */
    runtime_sync_destroy(rt);

    /* Free the runtime container itself */
    tracked_free(NULL, rt);
    return TI_OK;
}

/* Resolve a handle to its live runtime instance */
ti_runtime_t *ti_runtime_resolve(ti_handle_t handle)
{
    /* Only a lookup: the pointer stays valid because the caller runs on this runtime (not pinned) */
    ti_runtime_t *rt = ti_registry_lock(handle);
    if (rt == NULL) {
        return NULL;
    }
    ti_registry_unlock();
    return rt;
}

/* Request execution cancellation to immediately halt running script */
ti_status_t ti_runtime_stop(ti_handle_t handle)
{
    /* Whole interaction under one registry hold: destroy cannot detach (and free) rt meanwhile */
    ti_runtime_t *rt = ti_registry_lock(handle);
    if (rt == NULL) {
        return TI_ERR_STALE_HANDLE;
    }

    /* Set the flag, then wake a sleeping delay so it notices the stop immediately */
    __atomic_store_n(&rt->is_interrupted, true, __ATOMIC_RELAXED);
    ti_signal_give(rt->wake);

    ti_registry_unlock();
    return TI_OK;
}

/* Check if execution cancellation has been requested */
bool ti_runtime_is_interrupted(ti_runtime_t *rt)
{
    return rt ? __atomic_load_n(&rt->is_interrupted, __ATOMIC_RELAXED) : false;
}

/* -------------------- Runtime Error Operations -------------------- */

/* Record a runtime error on the runtime and switch it to TI_RT_ERROR */
void ti_raise(ti_runtime_t *rt, ti_status_t kind, int line, const char *fmt, ...)
{
    /* The first error is the root cause; later ones raised while unwinding are ignored */
    if (rt == NULL || rt->status == TI_RT_ERROR) {
        return;
    }

    rt->error.kind = kind;
    rt->error.line = line;

    /* The running namespace is the one whose code raised it (a native raises inside its caller's namespace):
     * remember its program's path; the program outlives the error (main: until execute returns, modules:
     * until destroy) */
    rt->error.path = (rt->ns != NULL && rt->ns->prog != NULL) ? rt->ns->prog->path : NULL;

    /* Format into the fixed buffer; vsnprintf always null-terminates and truncates if too long */
    va_list args;
    va_start(args, fmt);
    vsnprintf(rt->error.message, sizeof(rt->error.message), fmt, args);
    va_end(args);

    rt->status = TI_RT_ERROR;
}

/* Raise an out of memory error when an allocation returned NULL */
value_t *ti_check_alloc(ti_runtime_t *rt, const ast_t *node, value_t *value, const char *what)
{
    if (value == NULL) {
        /* Without a node (context or event code) the line is unknown */
        ti_raise(rt, TI_ERR_NO_MEMORY, node != NULL ? node->line : 0, "%s: out of memory", what);
    }
    return value;
}

/* Log the recorded runtime error */
void ti_runtime_report_error(ti_runtime_t *rt)
{
    if (rt == NULL || rt->status != TI_RT_ERROR) {
        return;
    }

    /* With a path: "<path>:<line>" names the file the line belongs to (main script or module) */
    if (rt->error.path != NULL && rt->error.line > 0) {
        ti_log("[Runtime Error] %s at %s:%d\n", rt->error.message, rt->error.path, rt->error.line);
    } else if (rt->error.path != NULL) {
        ti_log("[Runtime Error] %s in %s\n", rt->error.message, rt->error.path);
    } else if (rt->error.line > 0) {
        ti_log("[Runtime Error] %s at line %d\n", rt->error.message, rt->error.line);
    } else {
        ti_log("[Runtime Error] %s\n", rt->error.message);
    }
}

/* Run a compiled program in the main namespace of a runtime; a raised error is logged and returned */
ti_status_t ti_runtime_execute(ti_handle_t handle, ti_program_t *prog)
{
    if (!prog || !prog->root_ast) {
        return TI_ERR_INVALID_ARG;
    }

    /*
     * Resolve only: no pin is needed because create, execute and destroy run on the owner thread
     * one after another, so destroy can never run while this function uses rt.
     */
    ti_runtime_t *rt = ti_registry_lock(handle);
    if (rt == NULL) {
        return TI_ERR_STALE_HANDLE;
    }
    ti_registry_unlock();

    /* Hold the execution lock for the whole run: ti_call callers get in only at safe points */
    ti_runtime_exec_lock(rt, TI_PORT_WAIT_FOREVER);

    /* The main namespace borrows the program (the host owns it): its imports hand its path to the loader */
    rt->main_ns.prog = prog;

    /* Run the main script in the main namespace (rt->ns switching and top-level flow checks happen inside);
     * the outcome is read from the runtime state below, which tells an interruption from an error */
    (void)ti_namespace_run(rt, &rt->main_ns, prog->root_ast);

    /* Decide the outcome while the runtime is still locked: an interruption, or the raised error kind */
    ti_status_t status = ti_runtime_is_interrupted(rt) ? TI_ERR_INTERRUPTED : TI_OK;
    if (rt->status == TI_RT_ERROR) {
        ti_runtime_report_error(rt);
        status = rt->error.kind;
    }

    /* Run the on_exit hook while still locked; the returned status stays the script's own */
    runtime_run_exit_hook(rt);

    ti_runtime_exec_unlock(rt);
    return status;
}

/* -------------------- Module Instance Operations -------------------- */

/* Find the instance of an already imported native module */
ti_module_instance_t *ti_module_instance_find_native(ti_runtime_t *rt, const ti_module_t *module)
{
    /* A native module is one static table: its address is its identity */
    for (ti_module_instance_t *instance = rt->modules; instance != NULL; instance = instance->next) {
        if (instance->native == module) {
            return instance;
        }
    }
    return NULL;
}

/* Find the instance of a script module already loaded from a file */
ti_module_instance_t *ti_module_instance_find_script(ti_runtime_t *rt, const char *path)
{
    /* A script module is one file: the path its program was compiled from is its identity */
    for (ti_module_instance_t *instance = rt->modules; instance != NULL; instance = instance->next) {
        if (instance->ns != NULL && strcmp(instance->ns->prog->path, path) == 0) {
            return instance;
        }
    }
    return NULL;
}

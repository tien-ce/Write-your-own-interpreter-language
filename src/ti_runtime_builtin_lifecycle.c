#include "include/ti_runtime_builtin.h"
#include "include/ti_runtime.h"
#include "TienInterpreter.h"

/* -------------------- Static Function Prototypes -------------------- */

/* Built-ins */
static value_t *builtin_on_exit(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

static const param_t s_on_exit_params[] = { PARAM_FUNC("hook") };

static const ti_builtin_def_t s_defs[] = {
    { "on_exit", VAL_VOID, s_on_exit_params, 1, builtin_on_exit },
};

/* -------------------- Static Built-in Functions -------------------- */

/**
 * @brief on_exit(hook): set the function run once when the main script ends.
 * A later call replaces the hook; the empty function ('func f;') removes it.
 * @param handle Calling runtime handle.
 * @param argv argv[0] is the hook (a VAL_FUNC, checked by the parameter table).
 * @param argc Number of arguments (always 1).
 * @return A void value, or NULL on error.
 */
static value_t *builtin_on_exit(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* The native runs on this runtime, so it stays alive for this call */
    ti_runtime_t *rt = ti_runtime_resolve(handle);
    if (rt == NULL) {
        return NULL;
    }

    /* Keep only the pointer: the function lives in the runtime's function tables until ti_runtime_destroy */
    rt->on_exit = argv[0]->func_val;

    return ti_native_check_alloc(handle, val_new_void(), "on_exit");
}

/* -------------------- Public Functions -------------------- */

/* Register on_exit */
void ti_runtime_builtin_lifecycle_register(void)
{
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
}

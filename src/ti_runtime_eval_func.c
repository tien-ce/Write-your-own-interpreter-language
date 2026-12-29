#include "include/ti_runtime_context.h"
#include "include/ti_type.h"
#include "include/ti_type_value.h"
#include "include/ti_runtime_visitor.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "include/ti_runtime_builtin.h"
#include "TienInterpreter.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>

#include "chashmap.h"

/* -------------------- Function Registry Table -------------------- */

/* This is shared between multiple threads and registered at interpreter startup */
static chashmap_t *s_builtin_map = NULL;

/**
 * @brief Find a built-in native function by name.
 * @param name Function identifier name in Ti scripts.
 * @return Pointer to function_t if found, NULL otherwise.
 */
static function_t *builtin_find_function(const char *name)
{
    if (s_builtin_map == NULL) {
        return NULL;
    }
    return (function_t *)chashmap_get(s_builtin_map, name);
}

/**
 * @brief Find a user script-defined function by name in the namespace whose code is running.
 * @param rt Pointer to active runtime instance.
 * @param name Function identifier name in Ti scripts.
 * @return Pointer to function_t if found, NULL otherwise.
 */
static function_t *user_find_function(ti_runtime_t *rt, const char *name)
{
    if (!rt || !rt->ns->functions) {
        return NULL;
    }
    /* Search only the running namespace (main script or module): each one has its own function names */
    for (int i = 0; i < rt->ns->function_count; i++) {
        if (strcmp(name, rt->ns->functions[i]->name) == 0) {
            return rt->ns->functions[i];
        }
    }
    return NULL;
}

/**
 * @brief Register a native C function into the interpreter global functions table.
 * @param name Function name in Ti scripts.
 * @param return_type Declared return value type.
 * @param params Array of parameter metadata (or NULL); borrowed, normally a static const table.
 * @param param_count Number of parameters (-1 for variadic).
 * @param function Native C callback function.
 * @return true on success, false if name exists or out of memory.
 */
bool register_builtin_function(const char *name, val_type_t return_type, const param_t *params, int param_count, native_fn_t function)
{
    /* Lazy initialize the hashmap if it doesn't exist */
    if (s_builtin_map == NULL) {
        /* No payload destructor or context; NULL allocators: chashmap falls back to calloc/free */
        s_builtin_map = chashmap_create(32, NULL, NULL, NULL, NULL);
        if (s_builtin_map == NULL) {
            ti_log("Memory issue\n");
            return false;
        }
    }

    /* A fixed parameter count needs a parameter table to check against */
    if (param_count > 0 && params == NULL) {
        ti_log("Function '%s' declares %d parameter(s) but has no parameter table\n", name, param_count);
        return false;
    }

    /* O(1) Check for existing function */
    if (chashmap_get(s_builtin_map, name) != NULL) {
        ti_log("Function name already exists\n");
        return false;
    }

    /* Allocate an independent function_t object on the heap */
    function_t *func = tracked_calloc(NULL, 1, sizeof(function_t));
    if (func == NULL) {
        ti_log("Memory issue\n");
        return false;
    }

    func->name = name;
    func->type = FUNC_BUILTIN;
    func->return_type = return_type;
    func->params = params;
    func->param_count = param_count;
    func->native_fn = function;

    /* Insert the function pointer into the hashmap; on failure the map hands func back */
    if (!chashmap_set(s_builtin_map, name, (void *)func)) {
        tracked_free(NULL, func);
        ti_log("Memory issue\n");
        return false;
    }
    return true;
}

/* Register every row of a built-in table */
bool ti_register_builtin_table(const ti_builtin_def_t *defs, int count)
{
    bool all_ok = true;

    /* A failed row (duplicate name, bad table) must not stop the rows after it */
    for (int i = 0; defs != NULL && i < count; i++) {
        if (!register_builtin_function(defs[i].name, defs[i].return_type, defs[i].params,
                                       defs[i].param_count, defs[i].function)) {
            all_ok = false;
        }
    }
    return all_ok;
}

/* -------------------- Function Evaluators -------------------- */

/**
 * @brief Release the frame of a user function call that is being abandoned or has finished.
 * @param rt Pointer to active runtime instance.
 * @param func_ctx Context created for the call.
 */
static void function_frame_release(ti_runtime_t *rt, context_t *func_ctx)
{
    /* context_free also releases any return payload still held by the frame */
    context_free(&rt->alloc_list, func_ctx);
    rt->call_depth--;
}

/**
 * @brief Execute a user-defined Ti function.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param func Pointer to target function structure.
 * @param argv Array of evaluated argument values.
 * @param argc Number of arguments passed.
 * @param node Call AST node.
 * @return Evaluated return value_t (or NULL).
 */
value_t *run_ti_function(ti_runtime_t *rt, context_t *ctx, function_t *func, value_t **argv, int argc, ast_t *node)
{
    (void)ctx; // The caller's scope is never the frame parent: the body sees only its own namespace (lexical scoping)

    /* Cancelled or errored: do not start the call. Queued events are deliberately NOT run here:
     * a call can sit in the middle of an expression, and event callbacks run only at statement
     * boundaries and loop iterations (ti_runtime_safe_point), where nothing is half-evaluated. */
    if (ti_should_unwind(rt)) {
        return NULL;
    }

    /* Guard against maximum recursion depth to prevent stack overflow */
    if (rt->call_depth >= rt->max_call_depth) {
        ti_raise(rt, TI_ERR_LIMIT_EXCEEDED, node->line, "Maximum recursion depth exceeded (%d)", rt->max_call_depth);
        return NULL;
    }

    rt->call_depth++;

    context_t *func_ctx = NULL;
    value_t *ret_val = NULL;
    value_t *result = NULL;
    ti_namespace_t *saved_ns = rt->ns; /* Caller's namespace, restored at out on every path */

    /* Create isolated context for the call, linked to the globals of the namespace the function was defined in */
    func_ctx = context_init(&rt->alloc_list);
    if (func_ctx == NULL) {
        /* function_frame_release accepts a NULL frame and still restores call_depth */
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate call frame for function '%s'", func->name);
        goto out;
    }
    func_ctx->parent = func->ns->globals;

    /* Deep copy evaluated arguments and bind them to parameter variables in local context */
    for (int i = 0; i < argc; i++) {
        value_t *param_val = val_copy(argv[i]);
        char *param_name = tracked_strdup(&rt->alloc_list, func->params[i].name);
        ti_status_t status = (param_val != NULL && param_name != NULL)
                                 ? context_add_variable(&rt->alloc_list, func_ctx, param_name, param_val)
                                 : TI_ERR_NO_MEMORY;
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot bind parameter '%s' of function '%s': %s",
                     func->params[i].name, func->name,
                     status == TI_ERR_RUNTIME ? "duplicate parameter name" : ti_err_to_str(status));
            val_free(param_val);
            tracked_free(&rt->alloc_list, param_name);
            goto out;
        }
    }

    /* Execute the body inside its own namespace: plain calls and definitions in it resolve there */
    rt->ns = func->ns;
    ast_t *body = func->def->value.function_definition.body;
    value_t *body_result = visitor_visit(rt, func_ctx, body);

    /* Safe point on exit: NULL means the body failed; also catch an error raised by a callback
     * in the last statement. Skip the return-value checks below. */
    if (body_result == NULL || ti_should_unwind(rt)) {
        goto out;
    }

    /* Trap and report unhandled loop control signals escaping function body */
    if (func_ctx->flow_state == FLOW_BREAK) {
        ti_raise(rt, TI_ERR_RUNTIME, node->line, "'break' statement not within a loop inside function '%s'", func->name);
        goto out;
    } else if (func_ctx->flow_state == FLOW_CONTINUE) {
        ti_raise(rt, TI_ERR_RUNTIME, node->line, "'continue' statement not within a loop inside function '%s'", func->name);
        goto out;
    }

    /* Harvest return value from context if a return statement was executed */
    if (func_ctx->flow_state == FLOW_RETURN) {
        ret_val = func_ctx->return_value;
        func_ctx->return_value = NULL; // Hand over ownership of return value
        func_ctx->flow_state = FLOW_NORMAL; // Consume the flow flag
    } else if (func->return_type != VAL_VOID) {
        /* Implicit return is only valid for void functions */
        ti_raise(rt, TI_ERR_RUNTIME, node->line, "Non-void function '%s' reached end of body without returning a value", func->name);
        goto out;
    } else {
        ret_val = val_new_void();
    }

    /* An int may be returned as a long */
    val_widen_to(ret_val, func->return_type);

    /* Verify return value type matches declared function return type */
    if (ret_val != NULL && ret_val->type == VAL_LIST && func->return_type == VAL_LIST &&
        func->return_element_type != VAL_NULL && ret_val->list_val->elem_type != func->return_element_type) {
        /* Same container type, different element type (list int vs list string) */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Function '%s' declared to return list %s, but returned list %s",
                 func->name, val_type_to_str(func->return_element_type), val_type_to_str(ret_val->list_val->elem_type));
        goto out;
    }
    if (ret_val != NULL && ret_val->type != func->return_type) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Function '%s' declared to return %s, but returned %s",
                 func->name, val_type_to_str(func->return_type), val_type_to_str(ret_val->type));
        goto out;
    }

    /* Success: hand the return value to the caller */
    result = ret_val;
    ret_val = NULL;

out:
    /* Single cleanup point: back to the caller's namespace, then the unreturned value and the call frame */
    rt->ns = saved_ns;
    val_free(ret_val);
    function_frame_release(rt, func_ctx);
    return result;
}

/**
 * @brief Evaluate a function definition node and register it into the runtime function table.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Function definition AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_function_definition(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    (void)ctx;
    const char *name = node->value.function_definition.func_name;

    /* Prevent duplicate function registration across built-in and user-defined functions */
    if (builtin_find_function(name) != NULL || user_find_function(rt, name) != NULL) {
        ti_raise(rt, TI_ERR_RUNTIME, node->line, "Redefinition of function '%s'", name);
        return NULL;
    }

    /* Grow the pointer table of the namespace whose code is running (main script or module); only the
     * pointers move, the entries already registered stay where they are */
    function_t **temp = tracked_realloc(&rt->alloc_list, rt->ns->functions, sizeof(function_t *) * (rt->ns->function_count + 1));
    if (temp == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot grow the function table");
        return NULL;
    }
    rt->ns->functions = temp;

    /* Build the parameter table: types are copied, names are borrowed from the AST like name and def */
    int param_count = node->value.function_definition.param_count;
    param_t *params = NULL;
    if (param_count > 0) {
        params = tracked_calloc(&rt->alloc_list, param_count, sizeof(param_t));
        if (params == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate parameters of function '%s'", name);
            return NULL;
        }
        for (int i = 0; i < param_count; i++) {
            ast_t *param_node = node->value.function_definition.params[i];
            params[i].type = param_node->value.param.param_type;
            params[i].element_type = param_node->value.param.element_type;
            params[i].name = param_node->value.param.param_name;
        }
    }

    /* Allocate the entry in its own block, so a pointer to it survives later definitions */
    function_t *func = tracked_calloc(&rt->alloc_list, 1, sizeof(function_t));
    if (func == NULL) {
        tracked_free(&rt->alloc_list, params);
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate function '%s'", name);
        return NULL;
    }

    /* Fill and register the entry; the function remembers that namespace as its home (lexical scoping) */
    func->name = name;
    func->type = FUNC_TI;
    func->return_type = node->value.function_definition.return_type;
    func->return_element_type = node->value.function_definition.return_element_type;
    func->params = params;
    func->param_count = param_count;
    func->def = node;
    func->ns = rt->ns;
    rt->ns->functions[rt->ns->function_count] = func;
    rt->ns->function_count++;
    return TI_VAL_OK;
}

/**
 * @brief Dispatch and execute a function call with parameter count and type validation.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to active execution context scope.
 * @param func Pointer to target function structure.
 * @param argv Array of evaluated argument values.
 * @param argc Number of arguments passed.
 * @param node Function call AST node.
 * @return Evaluated return value_t (or NULL).
 */
value_t *run_function(ti_runtime_t *rt, context_t *ctx, function_t *func, value_t **argv, int argc, ast_t *node)
{
    /* Check argument count (if not variadic) */
    if (func->param_count >= 0 && argc != func->param_count) {
        ti_raise(rt, TI_ERR_INVALID_ARG, node->line, "Function '%s' expects %d argument(s), but received %d",
                 func->name, func->param_count, argc);
        return NULL;
    }

    /* Check argument types against declared parameter types */
    for (int i = 0; i < func->param_count; i++) {
        /* VAL_ANY accepts every type. Only native signatures use it (scripts cannot declare it), so
         * this check never changes the behavior of a script function. */
        if (func->params[i].type == VAL_ANY) {
            continue;
        }
        /* An int may be passed as a long */
        val_widen_to(argv[i], func->params[i].type);
        if (argv[i]->type != func->params[i].type) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Function '%s' parameter %d ('%s') expected type %s, but got %s",
                     func->name, i + 1,
                     func->params[i].name ? func->params[i].name : "unnamed",
                     val_type_to_str(func->params[i].type),
                     val_type_to_str(argv[i]->type));
            return NULL;
        }
        /* Same container type, different element type (list int vs list string) */
        if (argv[i]->type == VAL_LIST && func->params[i].element_type != VAL_NULL &&
            argv[i]->list_val->elem_type != func->params[i].element_type) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Function '%s' parameter %d ('%s') expected list %s, but got list %s",
                     func->name, i + 1, func->params[i].name ? func->params[i].name : "unnamed",
                     val_type_to_str(func->params[i].element_type), val_type_to_str(argv[i]->list_val->elem_type));
            return NULL;
        }
        /* Same handle type, different native object type (modbus_cfg vs uart_cfg). Only native signatures
         * set a handle type (scripts declare a bare 'handle'), so script functions accept any handle. */
        if (argv[i]->type == VAL_HANDLE && func->params[i].handle_type != NULL) {
            /* One descriptor per type: comparing addresses is exact. An empty handle ('handle h;') has no
             * type, so it can never satisfy a typed parameter */
            const ti_handle_type_t *arg_type = val_handle_type(argv[i]);
            if (arg_type != func->params[i].handle_type) {
                ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Function '%s' parameter %d ('%s') expected handle %s, but got %s%s",
                         func->name, i + 1, func->params[i].name ? func->params[i].name : "unnamed",
                         func->params[i].handle_type->name, arg_type != NULL ? "handle " : "an empty handle",
                         arg_type != NULL ? arg_type->name : "");
                return NULL;
            }
        }
    }

    /* Dispatch to implementation (natives only ever see the handle, never the runtime pointer) */
    if (func->type == FUNC_BUILTIN) {
        value_t *native_result = func->native_fn(rt->handle, argv, argc);

        /* A native that raised through ti_raise_error has no line of its own: use the call site */
        if (native_result == NULL && rt->status == TI_RT_ERROR && rt->error.line == 0) {
            rt->error.line = node->line;
        }
        return native_result;
    } else if (func->type == FUNC_TI) {
        return run_ti_function(rt, ctx, func, argv, argc, node);
    }

    return NULL;
}

/**
 * @brief Evaluate a function call node (native builtin or Ti function).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Function call AST node.
 * @return Returned value_t from function callback or execution.
 */
value_t *eval_function_call(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    const char *func_name = node->value.function_call.func_name;
    int argc = node->value.function_call.arg_count;
    value_t *result = NULL;
    function_t *func = NULL;

    value_t **argv = tracked_calloc(&rt->alloc_list, argc, sizeof(struct VALUE_STRUCT *));
    if (argv == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate arguments for call to '%s'", func_name);
        return NULL;
    }

    /* Evaluate all argument expressions before invocation; NULL means the argument already failed */
    for (int i = 0; i < argc; i++) {
        argv[i] = visitor_visit(rt, ctx, node->value.function_call.args[i]);
        if (argv[i] == NULL) {
            goto out;
        }
    }

    /* Look up function: user-defined script functions take precedence over built-ins */
    func = user_find_function(rt, func_name);
    if (func == NULL) {
        func = builtin_find_function(func_name);
    }

    /* Neither a script function nor a built-in: a variable holding a function value may be called */
    if (func == NULL) {
        variable_t *variable = context_find_variable(ctx, func_name);
        /* The value points straight to its function (no lookup); an empty one ('func f;', func_val NULL)
         * leaves func NULL and falls through to "undefined" */
        if (variable != NULL && variable->value != NULL && variable->value->type == VAL_FUNC) {
            func = variable->value->func_val;
        }
    }

    /* Handle call to undefined function */
    if (func == NULL) {
        ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Call to undefined function '%s'", func_name);
        goto out;
    }

    /* Execute the resolved function */
    result = run_function(rt, ctx, func, argv, argc, node);

out:
    /* Single cleanup point: free evaluated arguments (unset slots are NULL) and the array */
    for (int i = 0; i < argc; i++) {
        val_free(argv[i]);
    }
    tracked_free(&rt->alloc_list, argv);
    return result;
}

/**
 * @brief Evaluate a method call node: object.method(args) runs the method of the receiver's type
 * (handle or built-in value type) with the receiver as argument 0 (self), or a module's function.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Method call AST node.
 * @return Returned value_t from the method's native function, or NULL on error.
 */
value_t *eval_method_call(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    const char *method_name = node->value.method_call.method;
    int written_argc = node->value.method_call.arg_count;
    int argc = written_argc + 1; /* self + written arguments */
    value_t *result = NULL;

    value_t **argv = tracked_calloc(&rt->alloc_list, argc, sizeof(struct VALUE_STRUCT *));
    if (argv == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate arguments for method '%s'", method_name);
        return NULL;
    }

    /* Step 1: evaluate the receiver; a handle, list, dict or bytes copy shares its object, so it stays
     * alive during the call and a method writes into the original */
    argv[0] = visitor_visit(rt, ctx, node->value.method_call.object);
    if (argv[0] == NULL) {
        goto out;
    }

    /* Steps 2-3: find the function in the receiver's table: a module's functions or a type's methods */
    const ti_builtin_def_t *method = NULL; /* native function found (native module, handle or value type) */
    function_t builtin;                    /* storage for that native function, described as a function_t */
    function_t *func = NULL;               /* function to run: &builtin, or an entry of a script module namespace */
    bool with_self = true;                 /* methods receive the receiver as argument 0 (self) */
    switch ((int)argv[0]->type) {
    case VAL_MODULE: {
        /* The value already points at the module instance imported by this runtime */
        const ti_module_instance_t *instance = argv[0]->module_val;

        /* A native module looks in its static table, a script module in its namespace */
        if (instance->native != NULL) {
            method = ti_module_find_func(instance->native, method_name);
        } else {
            func = ti_namespace_find_function(instance->ns, method_name);
        }
        if (method == NULL && func == NULL) {
            ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Module %s has no function '%s'", instance->name, method_name);
            goto out;
        }

        /* A module is not an object: its functions receive only the written arguments */
        with_self = false;
        break;
    }

    case VAL_HANDLE: {
        /* An empty handle ('handle h;') has no type to look in */
        const ti_handle_type_t *htype = val_handle_type(argv[0]);
        if (htype == NULL) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot call method '%s' on an empty handle", method_name);
            goto out;
        }
        method = handle_type_find_method(htype, method_name);
        if (method == NULL) {
            ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Handle %s has no method '%s'", htype->name, method_name);
            goto out;
        }
        break;
    }

    case VAL_LIST:
        method = ti_runtime_builtin_list_find_method(method_name);
        break;

    case VAL_DICT:
        method = ti_runtime_builtin_dict_find_method(method_name);
        break;

    case VAL_STRING:
        method = ti_runtime_builtin_string_find_method(method_name);
        break;

    case VAL_BYTES:
        method = ti_runtime_builtin_bytes_find_method(method_name);
        break;

    default:
        break;
    }

    /* A value type without this method (module and handle raised their own error above) */
    if (method == NULL && func == NULL) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot call method '%s' on %s",
                 method_name, val_type_to_str(argv[0]->type));
        goto out;
    }

    /* A native function (module, handle or value type) is described as a function_t once, here; a method's params
     * include self at index 0, a module function's start at the first written argument */
    if (method != NULL) {
        builtin = (function_t){
            .name        = method->name,
            .type        = FUNC_BUILTIN,
            .return_type = method->return_type,
            .return_element_type = VAL_NULL,
            .params      = method->params,
            .param_count = method->param_count,
            .native_fn   = method->function,
        };
        func = &builtin;
    }

    /* Step 4: evaluate the written arguments after self; NULL means the argument already failed */
    for (int i = 0; i < written_argc; i++) {
        argv[i + 1] = visitor_visit(rt, ctx, node->value.method_call.args[i]);
        if (argv[i + 1] == NULL) {
            goto out;
        }
    }

    /* Step 5: one call for every kind: run_function checks count and types, then runs the native
     * or the script function (run_ti_function switches rt->ns to the module's namespace itself).
     * A module function skips argv[0] (the module); it is still freed below with the others */
    if (with_self) {
        result = run_function(rt, ctx, func, argv, argc, node);
    } else {
        result = run_function(rt, ctx, func, argv + 1, written_argc, node);
    }

out:
    /* Single cleanup point: free self and the evaluated arguments (unset slots are NULL) */
    for (int i = 0; i < argc; i++) {
        val_free(argv[i]);
    }
    tracked_free(&rt->alloc_list, argv);
    return result;
}

/* -------------------- Handle Attributes -------------------- */

/**
 * @brief Evaluate an attribute read: object.name runs the receiver type's get_attr.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Attribute AST node.
 * @return New value_t read from the native object, or NULL with an error raised.
 */
value_t *eval_attribute(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    const char *name = node->value.attribute.name;
    value_t *result = NULL;
    ti_status_t status = TI_ERR_UNDEFINED;

    /* Step 1: evaluate the receiver; it is a copy, so the handle stays alive during the call */
    value_t *object = visitor_visit(rt, ctx, node->value.attribute.object);
    if (object == NULL) {
        return NULL;
    }

    /* Module member: a native constant or a script module's top-level variable */
    if (object->type == VAL_MODULE) {
        /* The value already points at the module instance imported by this runtime */
        const ti_module_instance_t *instance = object->module_val;
        const value_t *member = NULL;

        /* A native module looks in its static constant table, a script module in its namespace */
        if (instance->native != NULL) {
            const ti_module_const_t *constant = ti_module_find_const(instance->native, name);
            if (constant == NULL) {
                ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Module %s has no constant '%s'", instance->name, name);
                goto out;
            }
            member = &constant->value;
        } else {
            variable_t *variable = ti_namespace_find_variable(instance->ns, name);
            if (variable == NULL) {
                ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Module %s has no variable '%s'", instance->name, name);
                goto out;
            }
            member = variable->value;
        }

        /* Return a copy (like reading a variable), so the script never holds the module's own value */
        result = val_copy(member);
        if (result == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot read '%s' of module %s: out of memory",
                     name, instance->name);
        }
        goto out;
    }

    /* Step 2: only handles have attributes, and an empty handle ('handle h;') has no type */
    if (object->type != VAL_HANDLE) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot access attribute '%s' on %s",
                 name, val_type_to_str(object->type));
        goto out;
    }
    const ti_handle_type_t *htype = val_handle_type(object);
    if (htype == NULL) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot access attribute '%s' on an empty handle", name);
        goto out;
    }

    /* Step 3: get_attr receives the native object, so a closed handle is rejected here */
    void *ptr = val_handle_get(object, htype);
    if (ptr == NULL) {
        ti_raise(rt, TI_ERR_INVALID_VALUE, node->line, "Cannot access attribute '%s': handle %s is closed",
                 name, htype->name);
        goto out;
    }

    /* Step 4: read the attribute; a type without get_attr has no readable attribute */
    if (htype->get_attr != NULL) {
        status = htype->get_attr(ptr, name, &result);
    }

    /* Step 5: get_attr never raises (layer 1), so its failure is reported here */
    if (status == TI_ERR_UNDEFINED) {
        ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Handle %s has no attribute '%s'", htype->name, name);
    } else if (status != TI_OK) {
        ti_raise(rt, status, node->line, "Cannot get attribute '%s' of handle %s: %s",
                 name, htype->name, ti_err_to_str(status));
    } else if (result == NULL) {
        /* A getter that reports TI_OK must set *out: otherwise the script would stop with no error */
        ti_raise(rt, TI_ERR_INTERNAL, node->line, "Attribute '%s' of handle %s returned no value", name, htype->name);
    }

out:
    /* Release the receiver copy only after the native object was used */
    val_free(object);
    return result;
}

/* -------------------- Event Dispatcher -------------------- */

/**
 * @brief Check that a function is an entry of one of the runtime's function tables, by address only.
 * A host may hold a function value of another (possibly destroyed) runtime, so func is never dereferenced.
 * @param rt Pointer to runtime instance.
 * @param func Function pointer to look for.
 * @return true if func is a script function of rt (main script or a loaded script module).
 */
static bool runtime_owns_function(ti_runtime_t *rt, const function_t *func)
{
    ti_namespace_t *ns = &rt->main_ns;
    ti_module_instance_t *instance = rt->modules;

    while (ns != NULL) {
        /* Compare addresses in this namespace's table */
        for (int i = 0; i < ns->function_count; i++) {
            if (ns->functions[i] == func) {
                return true;
            }
        }

        /* Move to the next script module (a native module has no namespace) */
        ns = NULL;
        while (instance != NULL && ns == NULL) {
            ns = instance->ns;
            instance = instance->next;
        }
    }
    return false;
}

/* Run a script-defined function as a callback, isolating any error it raises */
ti_status_t ti_runtime_invoke(ti_runtime_t *rt, function_t *func, value_t **args, int argc,
                              value_t **result, ti_error_t *err)
{
    if (result != NULL) {
        *result = NULL;
    }
    /* Start from a clean record so every return path leaves err well-defined */
    if (err != NULL) {
        err->kind = TI_OK;
        err->line = 0;
        err->message[0] = '\0';
    }
    if (rt == NULL || func == NULL) {
        return TI_ERR_INVALID_ARG;
    }

    /* Callbacks must be script functions of this runtime; the name cannot be printed, since a
     * foreign function may already be freed */
    if (!runtime_owns_function(rt, func)) {
        if (err != NULL) {
            err->kind = TI_ERR_UNDEFINED;
            err->line = 0;
            snprintf(err->message, sizeof(err->message), "Callback function is not defined in this runtime");
        }
        return TI_ERR_UNDEFINED;
    }

    /* Remember the caller's state: a callback may be nested in a running script */
    int saved_depth = rt->call_depth;
    bool saved_in_dispatch = rt->in_dispatch;

    /* Run to completion: blocks yields to other callers and nested event dispatch */
    rt->in_dispatch = true;

    /*
     * run_function validates argument count and types; run_ti_function executes the body in a
     * fresh context parented to the main namespace globals and consumes FLOW_RETURN. The definition node
     * stands in for the missing call node in error reports.
     */
    value_t *ret_val = run_function(rt, rt->main_ns.globals, func, args, argc, func->def);

    rt->in_dispatch = saved_in_dispatch;
    rt->call_depth = saved_depth;

    /* Cancellation wins and is never cleared: the script must still unwind */
    if (ti_runtime_is_interrupted(rt)) {
        val_free(ret_val);
        return TI_ERR_INTERRUPTED;
    }

    /* Treat a raised error like a caught exception: hand it out, then reset the runtime */
    if (rt->status == TI_RT_ERROR) {
        ti_status_t kind = rt->error.kind;
        if (err != NULL) {
            *err = rt->error;
        }
        rt->status = TI_RT_OK;
        rt->error.kind = TI_OK;
        rt->error.line = 0;
        rt->error.path = NULL;
        rt->error.message[0] = '\0';
        val_free(ret_val);
        return kind;
    }

    /* A failed call without a recorded error cannot happen; report it instead of hiding it */
    if (ret_val == NULL) {
        return TI_ERR_INTERNAL;
    }

    if (result != NULL) {
        *result = ret_val;
    } else {
        val_free(ret_val);
    }
    return TI_OK;
}

/* Execute up to TI_MAX_PENDING_EVENTS queued tasks on their TI callback functions */
void ti_runtime_dispatch_pending_events(ti_runtime_t *rt)
{
    /* Callbacks run to completion: never start a nested dispatch from inside one */
    if (rt == NULL || rt->in_dispatch) {
        return;
    }

    /* Bound one pass to the queue capacity so a sustained event flood cannot starve the script */
    for (int budget = TI_MAX_PENDING_EVENTS; budget > 0 && !ti_should_unwind(rt); budget--) {
        ti_task_t *task = ti_runtime_pop_task(rt);
        if (task == NULL) {
            break;
        }

        /* Keep the task reachable so ti_runtime_destroy reclaims it if the call is abandoned */
        rt->active_task = task;

        ti_error_t err;
        ti_status_t status = ti_runtime_invoke(rt, task->func, task->args, task->arg_count, NULL, &err);

        /* Arguments were deep-copied into the callback scope, so the task can be released */
        rt->active_task = NULL;
        ti_task_free(task);

        if (status == TI_ERR_INTERRUPTED) {
            break;
        }
        if (status == TI_ERR_UNDEFINED) {
            ti_log("[Event Error] %s, event dropped\n", err.message);
        } else if (status != TI_OK) {
            /* The error is consumed: log it and keep the script and the other events running */
            ti_log("[Event Error] %s at line %d\n", err.message, err.line);
        }
    }
}

/* Find a script function by name in the running namespace */
function_t *user_function_find(ti_runtime_t *rt, const char *name)
{
    return user_find_function(rt, name);
}

#include "include/ti_runtime_context.h"
#include "include/ti_runtime_visitor.h"
#include "include/ti_type.h"
#include "include/ti_type_value_dict.h"
#include "include/ti_type_value_list.h"
#include "include/ti_build_program.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "TienInterpreter.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static variable_t *eval_lookup_variable(ti_runtime_t *rt, context_t *ctx, const char *name, int line);
static value_t *eval_default_value(ti_runtime_t *rt, ast_t *node, val_type_t type, val_type_t element_type);
static value_t *eval_sized_list(ti_runtime_t *rt, context_t *ctx, ast_t *node);

/* -------------------- Static Functions -------------------- */

/**
 * @brief Create the default value of a type, for 'int x;' and for each element of 'list int l[n];'.
 * @param rt Pointer to active runtime instance.
 * @param node Variable definition AST node (name and line for error reports).
 * @param type Type of the value to create.
 * @param element_type Element type when type is VAL_LIST (VAL_NULL otherwise).
 * @return New value of the type, or NULL after ti_raise() (no default for the type, or out of memory).
 */
static value_t *eval_default_value(ti_runtime_t *rt, ast_t *node, val_type_t type, val_type_t element_type)
{
    value_t *value = NULL;

    switch (type) {
    case VAL_INT:    /* 0 */
    case VAL_LONG:   /* 0 */
    case VAL_FLOAT:  /* 0.0 */
    case VAL_BOOL:   /* false */
    case VAL_HANDLE: /* empty handle (handle_val NULL): natives see it as closed until the script assigns one */
    case VAL_FUNC:   /* no function (func_val NULL): the script must assign one before calling it */
        /* val_init zero-fills the payload, which is already the default for these types */
        value = val_init(type);
        break;

    case VAL_STRING:
        /* Empty string, never a NULL string_val, so string operations work on it */
        value = val_new_string("");
        break;

    case VAL_DICT:
        /* Empty dictionary */
        value = val_new_dict();
        break;

    case VAL_LIST:
        /* Empty list of the declared element type ('list int l;') */
        value = val_new_list(element_type);
        break;

    case VAL_BYTES:
        /* Empty buffer (length 0, no data block) */
        value = val_new_bytes(NULL, 0);
        break;

    default:
        /* 'void x;' and other non-value types have nothing to hold */
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot declare variable '%s' of type %s",
                 node->value.variable_definition.variable_name, val_type_to_str(type));
        return NULL;
    }

    if (value == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate default value of '%s'",
                 node->value.variable_definition.variable_name);
    }
    return value;
}

/**
 * @brief Create the list of 'list <type> name[size];': size elements, each the default value of the element type.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context (the size expression is evaluated in it).
 * @param node Variable definition AST node whose size is not NULL.
 * @return New list value, or NULL after ti_raise().
 */
static value_t *eval_sized_list(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    const char *name = node->value.variable_definition.variable_name;
    val_type_t element_type = node->value.variable_definition.element_type;
    value_t *result = NULL;
    value_t *list_val = NULL;
    ti_status_t status = TI_OK;

    /* Step 1: an inner list has no element type of its own, so it has no default value */
    if (element_type == VAL_LIST) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot declare '%s' with a size: list elements have no default value", name);
        return NULL;
    }

    /* Step 2: the size is an int in 0..TI_MAX_LIST_ITEMS; NULL means it already failed or was cancelled */
    value_t *size_val = visitor_visit(rt, ctx, node->value.variable_definition.size);
    if (size_val == NULL) {
        return NULL;
    }
    if (size_val->type != VAL_INT) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Size of list '%s' must be int, but got %s",
                 name, val_type_to_str(size_val->type));
        val_free(size_val);
        return NULL;
    }
    int size = size_val->int_val;
    val_free(size_val);
    if (size < 0 || size > TI_MAX_LIST_ITEMS) {
        ti_raise(rt, TI_ERR_VALUE_OUT_OF_RANGE, node->line, "Size of list '%s' must be 0..%d, but got %d",
                 name, TI_MAX_LIST_ITEMS, size);
        return NULL;
    }

    /* Step 3: one allocation for all element slots, so the pushes below never grow it */
    list_val = val_new_list(element_type);
    if (list_val == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot create list '%s'", name);
        goto out;
    }
    status = val_list_reserve(list_val->list_val, size);
    if (status != TI_OK) {
        ti_raise(rt, status, node->line, "Cannot allocate %d elements of list '%s': %s", size, name, ti_err_to_str(status));
        goto out;
    }

    /* Step 4: fill every slot with a fresh default value (push_raw: nothing to copy, the value is new) */
    for (int i = 0; i < size; i++) {
        value_t *elem_val = eval_default_value(rt, node, element_type, VAL_NULL);
        if (elem_val == NULL) {
            goto out;
        }
        /* val_list_push_raw takes ownership of elem_val even on failure */
        status = val_list_push_raw(list_val->list_val, elem_val);
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot append element %d of list '%s': %s", i, name, ti_err_to_str(status));
            goto out;
        }
    }

    result = list_val;
    list_val = NULL;

out:
    val_free(list_val);
    return result;
}

/**
 * @brief Find a variable that must exist and hold a value; raise a runtime error otherwise.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param name Variable identifier name.
 * @param line Source line used in the error report.
 * @return The variable, or NULL after ti_raise() (TI_ERR_UNDEFINED / TI_ERR_INTERNAL).
 */
static variable_t *eval_lookup_variable(ti_runtime_t *rt, context_t *ctx, const char *name, int line)
{
    /* Search for variable by name across active context hierarchy */
    variable_t *variable = context_find_variable(ctx, name);
    if (variable == NULL) {
        ti_raise(rt, TI_ERR_UNDEFINED, line, "Undefined variable '%s'", name);
        return NULL;
    }

    /* A registered variable always holds a value; anything else is an interpreter bug */
    if (variable->value == NULL) {
        ti_raise(rt, TI_ERR_INTERNAL, line, "Variable '%s' has no value", name);
        return NULL;
    }
    return variable;
}

/* -------------------- Variable & Identifier Evaluators -------------------- */

/**
 * @brief Evaluate a variable definition node and register into context.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Variable definition AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_variable_definition(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    value_t *result = NULL;
    value_t *value = NULL;
    ti_status_t status = TI_OK;

    /* Duplicate variable identifier name on runtime memory list */
    char *variable_name = tracked_strdup(&rt->alloc_list, node->value.variable_definition.variable_name);
    if (variable_name == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate variable name");
        return NULL;
    }

    if (node->value.variable_definition.size != NULL) {
        /* Sized list declaration ('list dict l[n];'): n default elements */
        value = eval_sized_list(rt, ctx, node);
    } else if (node->value.variable_definition.value == NULL) {
        /* Declaration without initializer ('int x;'): use the type's default value */
        value = eval_default_value(rt, node, node->value.variable_definition.variable_type,
                                   node->value.variable_definition.element_type);
    } else {
        /* Recursively evaluate initializer expression */
        value = visitor_visit(rt, ctx, node->value.variable_definition.value);
    }
    /* NULL means the default could not be created, or the expression failed or was cancelled */
    if (value == NULL) {
        goto out;
    }

    /* An int may initialize a long */
    val_widen_to(value, node->value.variable_definition.variable_type);

    /* Enforce declared type matches evaluated value type (null fits any declared type) */
    if (!val_can_replace(node->value.variable_definition.variable_type, value->type)) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                 "Type mismatch in definition of '%s'. Expected %s, but got %s",
                 variable_name,
                 val_type_to_str(node->value.variable_definition.variable_type),
                 val_type_to_str(value->type));
        goto out;
    }

    /* Lists must also agree on the element type (list int vs list string) */
    if (value->type == VAL_LIST && value->list_val->elem_type != node->value.variable_definition.element_type) {
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                 "Type mismatch in definition of '%s'. Expected list %s, but got list %s",
                 variable_name,
                 val_type_to_str(node->value.variable_definition.element_type),
                 val_type_to_str(value->list_val->elem_type));
        goto out;
    }

    /* Register new variable binding into the current scope context */
    status = context_add_variable(&rt->alloc_list, ctx, variable_name, value);
    if (status != TI_OK) {
        ti_raise(rt, status, node->line, "Cannot define variable '%s': %s",
                 variable_name, status == TI_ERR_RUNTIME ? "already defined in this scope" : ti_err_to_str(status));
        goto out;
    }

    /* The context now owns the name and the value: do not free them below */
    variable_name = NULL;
    value = NULL;
    result = TI_VAL_OK;

out:
    /* Single cleanup point for whatever the context did not take */
    val_free(value);
    tracked_free(&rt->alloc_list, variable_name);
    return result;
}

/**
 * @brief Evaluate an import statement: bind a variable to the runtime's instance of a native or script module
 * (created on the first import, reused afterwards).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context (the variable is defined in this scope).
 * @param node Import statement AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_import_statement(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    value_t *result = NULL;
    value_t *value = NULL;
    const char *module_name = node->value.import_statement.module_name;

    /* The variable is named after the alias ('import machine as m;') or the module itself */
    const char *bind_name = node->value.import_statement.alias != NULL ? node->value.import_statement.alias : module_name;

    /* Duplicate the variable name on the runtime memory list (the context takes it) */
    char *variable_name = tracked_strdup(&rt->alloc_list, bind_name);
    if (variable_name == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate variable name");
        return NULL;
    }

    /* A module this runtime imported before is reused (== stays true, a script's top level never runs twice).
     * Instances live on the runtime alloc list, so they never move; calloc leaves native, ns and next NULL */
    ti_module_instance_t *instance = NULL;
    const ti_module_t *module = ti_module_native_find(module_name);
    if (module != NULL) {
        /* Step 1: a native module registered by the host wins; its table's address identifies it */
        instance = ti_module_instance_find_native(rt, module);
        if (instance == NULL) {
            instance = tracked_calloc(&rt->alloc_list, 1, sizeof(ti_module_instance_t));
            if (instance == NULL) {
                ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot import '%s': out of memory", module_name);
                goto out;
            }
            instance->name = module->name;
            instance->native = module;
            instance->next = rt->modules;
            rt->modules = instance;
        }
    } else {
        /* Step 2: otherwise the host's loader provides a script; the path it returns identifies the file.
         * false: the error (unknown module, load failure) is already raised */
        char *text = NULL;
        char *path = NULL;
        if (!ti_namespace_read_source(rt, module_name, node->line, &text, &path)) {
            goto out;
        }

        instance = ti_module_instance_find_script(rt, path);
        if (instance != NULL) {
            /* Step 3a: already loaded from this file (maybe under another name): the source is not needed */
            ti_raw_free(text);
            ti_raw_free(path);
        } else {
            /* Step 3b: first load of this file: a new instance wrapping a new namespace */
            instance = tracked_calloc(&rt->alloc_list, 1, sizeof(ti_module_instance_t));
            if (instance == NULL) {
                ti_raw_free(text);
                ti_raw_free(path);
                ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot import '%s': out of memory", module_name);
                goto out;
            }

            /* Text and path are freed inside; NULL: the compile error is already raised */
            instance->ns = ti_namespace_load(rt, module_name, node->line, text, path);
            if (instance->ns == NULL) {
                tracked_free(&rt->alloc_list, instance);
                goto out;
            }
            instance->name = module_name;

            /* Link it at the head of rt->modules before anything runs, so a circular import finds it */
            instance->next = rt->modules;
            rt->modules = instance;

            /* Step 4: run its top level once, in its own namespace. On failure the error is already raised;
             * the instance stays listed and is released when the runtime is destroyed */
            if (!ti_namespace_run(rt, instance->ns, instance->ns->prog->root_ast)) {
                goto out;
            }
        }
    }

    /* Step 5: the value only holds the address of the instance (never owned by the value) */
    value = val_init(VAL_MODULE);
    if (value == NULL) {
        ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot import '%s': out of memory", module_name);
        goto out;
    }
    value->module_val = instance;

    /* Register the binding into the current scope, like a variable definition */
    ti_status_t status = context_add_variable(&rt->alloc_list, ctx, variable_name, value);
    if (status != TI_OK) {
        ti_raise(rt, status, node->line, "Cannot import '%s': %s",
                 variable_name, status == TI_ERR_RUNTIME ? "already defined in this scope" : ti_err_to_str(status));
        goto out;
    }

    /* The context now owns the name and the value: do not free them below */
    variable_name = NULL;
    value = NULL;
    result = TI_VAL_OK;

out:
    /* Single cleanup point for whatever the context did not take */
    val_free(value);
    tracked_free(&rt->alloc_list, variable_name);
    return result;
}

/**
 * @brief Evaluate an assignment statement node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Assignment AST node.
 * @return TI_VAL_OK on success, NULL on failure.
 */
value_t *eval_assignment(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    value_t *result = NULL;
    value_t *val = NULL;        /* right-hand side, owned until a container or variable takes it */
    value_t *key_val = NULL;    /* temporary dict key, list index or attribute receiver */
    value_t *container = NULL;  /* shared reference to the list, dict or bytes written by arr[i] = rhs */
    variable_t *variable = NULL;
    ti_status_t status = TI_OK;
    ast_t *target_node = node->value.assignment.target;

    /* Evaluate right-hand side; NULL means it already failed or was cancelled */
    val = visitor_visit(rt, ctx, node->value.assignment.value);
    if (val == NULL) {
        goto out;
    }

    switch ((int)target_node->type) {
    case AST_IDENTIFIER: /* variable = rhs */
        variable = eval_lookup_variable(rt, ctx, target_node->value.identifier, node->line);
        if (variable == NULL) {
            goto out;
        }

        /* An int may be assigned to a long */
        val_widen_to(val, variable->value->type);

        /* Verify type compatibility with existing variable: a null variable takes nothing, null replaces anything */
        if (!val_can_replace(variable->value->type, val->type)) {
            if (variable->value->type == VAL_NULL) {
                ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Variable '%s' is null and cannot be assigned",
                         target_node->value.identifier);
                goto out;
            }
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                     "Type mismatch in assignment to '%s'. Expected %s, but got %s",
                     target_node->value.identifier,
                     val_type_to_str(variable->value->type),
                     val_type_to_str(val->type));
            goto out;
        }

        /* Free previous value, then the variable takes ownership of val */
        val_free(variable->value);
        variable->value = val;
        val = NULL;
        break;

    case AST_ARRAY_ACCESS: { /* arr[0] = rhs, arr["key"] = rhs, s[0]["key"] = rhs */
        ast_t *object_node = target_node->value.array_access.object;
        /* Name used in error messages: the variable for 'l[i]', a generic word for 's[0][i]' or 'f()[i]' */
        const char *container_name = (object_node->type == AST_IDENTIFIER) ? object_node->value.identifier : "value";

        /* Evaluate the container like any expression. A list, dict or bytes value shares its object by
         * reference count (reading 'l' or 's[0]' never copies the container), so writing into this
         * reference writes into the variable's container, or into the element held by the outer one.
         * The reference also keeps the container alive while the key below runs script code. */
        container = visitor_visit(rt, ctx, object_node);
        if (container == NULL) {
            goto out;
        }

        /* Evaluate the key or index expression */
        key_val = visitor_visit(rt, ctx, target_node->value.array_access.index_expr);
        if (key_val == NULL) {
            goto out;
        }

        /* Only dict, list and bytes support subscript assignment */
        val_type_t container_type = container->type;
        if (container_type != VAL_DICT && container_type != VAL_LIST && container_type != VAL_BYTES) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                     "Type '%s' does not support subscript assignment", val_type_to_str(container_type));
            goto out;
        }

        if (container_type == VAL_DICT) {
            if (key_val->type != VAL_STRING) {
                ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                         "Dictionary keys must be strings for variable '%s'", container_name);
                goto out;
            }
            /* val_dict_set takes ownership of val even on failure (a list or dict val is deep-copied in) */
            status = val_dict_set(container->dict_val, key_val->string_val, val);
            val = NULL;
            if (status != TI_OK) {
                ti_raise(rt, status, node->line, "Cannot assign dictionary key '%s' of '%s': %s",
                         key_val->string_val, container_name, ti_err_to_str(status));
                goto out;
            }
        } else if (container_type == VAL_LIST) {
            if (key_val->type != VAL_INT) {
                ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                         "List index must be an integer for variable '%s'", container_name);
                goto out;
            }
            /* val_list_set takes ownership of val even on failure (a list or dict val is deep-copied in) */
            status = val_list_set(container->list_val, key_val->int_val, val);
            val = NULL;
            if (status != TI_OK) {
                ti_raise(rt, status, node->line, "Cannot assign list index %d of '%s': %s",
                         key_val->int_val, container_name, ti_err_to_str(status));
                goto out;
            }
        } else {
            /* bytes[i] = int: both index and new byte must be ints; val_bytes_set checks the ranges */
            if (key_val->type != VAL_INT || val->type != VAL_INT) {
                ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                         "Bytes index and value must be integers for variable '%s'", container_name);
                goto out;
            }
            status = val_bytes_set(container->bytes_val, key_val->int_val, val->int_val);
            if (status != TI_OK) {
                ti_raise(rt, status, node->line, "Cannot assign bytes index %d of '%s': %s",
                         key_val->int_val, container_name, ti_err_to_str(status));
                goto out;
            }
        }
        break;
    }

    case AST_ATTRIBUTE: { /* obj.name = rhs */
        const char *attr_name = target_node->value.attribute.name;

        /* Evaluate the receiver after the rhs (same order as arr[i] = rhs); the copy keeps the
         * handle alive during set_attr and is freed at out */
        key_val = visitor_visit(rt, ctx, target_node->value.attribute.object);
        if (key_val == NULL) {
            goto out;
        }

        /* Module constants are fixed by the native */
        if (key_val->type == VAL_MODULE) {
            ti_raise(rt, TI_ERR_READ_ONLY, node->line, "Cannot set '%s' of module %s: read-only",
                     attr_name, key_val->module_val->name);
            goto out;
        }

        /* Only handles have attributes, and an empty handle ('handle h;') has no type */
        if (key_val->type != VAL_HANDLE) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot access attribute '%s' on %s",
                     attr_name, val_type_to_str(key_val->type));
            goto out;
        }
        const ti_handle_type_t *htype = val_handle_type(key_val);
        if (htype == NULL) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line, "Cannot access attribute '%s' on an empty handle", attr_name);
            goto out;
        }

        /* set_attr receives the native object, so a closed handle is rejected here */
        void *ptr = val_handle_get(key_val, htype);
        if (ptr == NULL) {
            ti_raise(rt, TI_ERR_INVALID_VALUE, node->line, "Cannot access attribute '%s': handle %s is closed",
                     attr_name, htype->name);
            goto out;
        }

        /* Write the attribute; a type without set_attr has no writable attribute. val is borrowed:
         * set_attr copies what it keeps, and val is still freed at out */
        status = TI_ERR_UNDEFINED;
        if (htype->set_attr != NULL) {
            status = htype->set_attr(ptr, attr_name, val);
        }

        /* set_attr never raises (layer 1), so its failure is reported here */
        if (status == TI_ERR_UNDEFINED) {
            ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Handle %s has no attribute '%s'", htype->name, attr_name);
            goto out;
        }
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot set attribute '%s' of handle %s: %s",
                     attr_name, htype->name, ti_err_to_str(status));
            goto out;
        }
        break;
    }

    default:
        ti_raise(rt, TI_ERR_INTERNAL, node->line, "Invalid assignment target type");
        goto out;
    }

    result = TI_VAL_OK;

out:
    /* Single cleanup point: temporaries and an rhs that nobody took */
    val_free(key_val);
    val_free(container);
    val_free(val);
    return result;
}

/**
 * @brief Look up and evaluate an identifier node.
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Identifier AST node.
 * @return Evaluated value_t pointer (deep copy), or NULL after raising a runtime error.
 */
value_t *eval_identifier(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    const char *name = node->value.identifier;

    /* A variable always wins over a function of the same name */
    variable_t *variable = context_find_variable(ctx, name);
    if (variable != NULL) {
        if (variable->value == NULL) {
            ti_raise(rt, TI_ERR_INTERNAL, node->line, "Variable '%s' has no value", name);
            return NULL;
        }

        /* Return an independent deep copy of the variable's value */
        value_t *value = context_copy_value(ctx ? ctx->alloc_list : NULL, variable);
        if (value == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot copy value of '%s'", name);
        }
        return value;
    }

    /* No variable: a bare function name becomes a function value pointing to that script function */
    function_t *func = user_function_find(rt, name);
    if (func != NULL) {
        value_t *func_val = val_new_func(func);
        if (func_val == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot create function value '%s'", name);
        }
        return func_val;
    }

    ti_raise(rt, TI_ERR_UNDEFINED, node->line, "Undefined variable '%s'", name);
    return NULL;
}

/**
 * @brief Evaluate an array/dictionary access expression (R-Value).
 * @param rt Pointer to active runtime instance.
 * @param ctx Pointer to context.
 * @param node Array access AST node.
 * @return Evaluated value_t pointer (deep copy), or NULL after raising a runtime error.
 */
value_t *eval_array_access(ti_runtime_t *rt, context_t *ctx, ast_t *node)
{
    ast_t *object_node = node->value.array_access.object;
    /* Name used in error messages: the variable for 'l[i]', a generic word for 's[0][i]' or 'f()[i]' */
    const char *container_name = (object_node->type == AST_IDENTIFIER) ? object_node->value.identifier : "value";
    value_t *result_val = NULL;
    value_t *container = NULL;
    value_t *key_val = NULL;
    ti_status_t status = TI_OK;

    /* Evaluate the container first (left to right); NULL means it already failed or was cancelled.
     * A list, dict or bytes value shares its object by reference count, so it stays alive even if
     * the key expression below runs script code (a call, a delay) that reassigns the variable. */
    container = visitor_visit(rt, ctx, object_node);
    if (container == NULL) {
        goto out;
    }

    /* Evaluate the index/key expression */
    key_val = visitor_visit(rt, ctx, node->value.array_access.index_expr);
    if (key_val == NULL) {
        goto out;
    }

    /* Dispatch based on container type; result_val stays NULL unless a getter succeeds */
    switch ((int)container->type) {
    case VAL_DICT:
        if (key_val->type != VAL_STRING) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                     "Dictionary keys must be strings for variable '%s'", container_name);
            goto out;
        }
        status = val_dict_get(container->dict_val, key_val->string_val, &result_val);
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot read key '%s' of dictionary '%s': %s",
                     key_val->string_val, container_name, ti_err_to_str(status));
        }
        break;

    case VAL_LIST:
        if (key_val->type != VAL_INT) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                     "List index must be an integer for variable '%s'", container_name);
            goto out;
        }
        status = val_list_get(container->list_val, key_val->int_val, &result_val);
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot read list index %d of '%s' (size %d): %s",
                     key_val->int_val, container_name,
                     val_list_count(container->list_val), ti_err_to_str(status));
        }
        break;

    case VAL_BYTES: {
        if (key_val->type != VAL_INT) {
            ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                     "Bytes index must be an integer for variable '%s'", container_name);
            break;
        }

        /* Read the byte, then wrap it as an int value (scripts see 0..255) */
        int byte_val = 0;
        status = val_bytes_get(container->bytes_val, key_val->int_val, &byte_val);
        if (status != TI_OK) {
            ti_raise(rt, status, node->line, "Cannot read bytes index %d of '%s' (size %d): %s",
                     key_val->int_val, container_name,
                     container->bytes_val->length, ti_err_to_str(status));
            break;
        }
        result_val = val_new_int(byte_val);
        if (result_val == NULL) {
            ti_raise(rt, TI_ERR_NO_MEMORY, node->line, "Cannot allocate result of '%s'", container_name);
        }
        break;
    }

    default:
        ti_raise(rt, TI_ERR_TYPE_MISMATCH, node->line,
                 "Type '%s' does not support subscript access",
                 val_type_to_str(container->type));
        break;
    }

out:
    /* Single cleanup point for the temporary container reference and key */
    val_free(key_val);
    val_free(container);
    return result_val;
}


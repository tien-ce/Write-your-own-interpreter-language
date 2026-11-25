#include "include/debug.h"
#include "include/ti_runtime_builtin.h"
#include "include/ti_type_value_list.h"
#include "TienInterpreter.h"
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

static value_t *list_method_len(ti_handle_t handle, value_t **argv, int argc);
static value_t *list_method_push(ti_handle_t handle, value_t **argv, int argc);
static value_t *list_method_pop(ti_handle_t handle, value_t **argv, int argc);
static value_t *list_method_remove(ti_handle_t handle, value_t **argv, int argc);
static value_t *list_method_clear(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

/* Every method receives the list as argument 0 (self); VAL_NULL accepts any element type */
static const param_t s_self[]       = { PARAM_LIST("self", VAL_NULL) };
static const param_t s_self_item[]  = { PARAM_LIST("self", VAL_NULL), PARAM_ANY("item") };
static const param_t s_self_index[] = { PARAM_LIST("self", VAL_NULL), PARAM_INT("index") };

/* Methods called as l.name(...); param_count includes self */
static const ti_builtin_def_t s_list_methods[] = {
    { "len",    VAL_INT,  s_self,       1, list_method_len    },
    { "push",   VAL_VOID, s_self_item,  2, list_method_push   },
    { "pop",    VAL_ANY,  s_self,       1, list_method_pop    },
    { "remove", VAL_VOID, s_self_index, 2, list_method_remove },
    { "clear",  VAL_VOID, s_self,       1, list_method_clear  },
};

/* -------------------- Static Functions -------------------- */

/**
 * @brief Method l.len(): get the number of elements.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New int value, or NULL after raising an error.
 */
static value_t *list_method_len(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    return ti_native_check_alloc(handle, val_new_int(val_list_count(argv[0]->list_val)), "list.len");
}

/**
 * @brief Method l.push(item): append a copy of item to the list.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, item).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *list_method_push(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    list_t *list = argv[0]->list_val;

    /* item is VAL_ANY: reject a wrong type (void, null included) before copying anything */
    if (argv[1]->type != list->elem_type) {
        ti_raise_error(handle, TI_ERR_TYPE_MISMATCH, "list.push: expected %s, but got %s",
                       val_type_to_str(list->elem_type), val_type_to_str(argv[1]->type));
        return NULL;
    }

    /* Allocate the result and the copy first, so a failure leaves the list unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "list.push");
    if (result == NULL) {
        return NULL;
    }

    /* The type matches the element type, so a NULL copy can only mean out of memory */
    value_t *item = ti_native_check_alloc(handle, val_copy(argv[1]), "list.push");
    if (item == NULL) {
        val_free(result);
        return NULL;
    }

    /* val_list_push owns item from here, even when it fails 
     * The val_list_push will handle for the case the imtem is the container by deep copy it */
    ti_status_t status = val_list_push(list, item);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "list.push: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method l.pop(): remove the last element and return it.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return The removed element (caller owns it), or NULL after raising an error.
 */
static value_t *list_method_pop(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    list_t *list = argv[0]->list_val;
    value_t *result = NULL;

    /* The element's payload moves to result, so nothing is copied */
    ti_status_t status = val_list_pop(list, &result);
    if (status != TI_OK) {
        ti_raise_error(handle, status, "list.pop: cannot pop from list of size %d: %s",
                       val_list_count(list), ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method l.remove(index): remove the element at index and shift the following ones left.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, index).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *list_method_remove(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    list_t *list = argv[0]->list_val;
    int index = argv[1]->int_val;

    /* Allocate the result first, so a failure leaves the list unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "list.remove");
    if (result == NULL) {
        return NULL;
    }

    ti_status_t status = val_list_remove(list, index);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "list.remove: cannot remove index %d of list of size %d: %s",
                       index, val_list_count(list), ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method l.clear(): remove every element and keep the allocated slots.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *list_method_clear(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* Allocate the result first, so a failure leaves the list unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "list.clear");
    if (result == NULL) {
        return NULL;
    }

    ti_status_t status = val_list_clear(argv[0]->list_val);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "list.clear: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/* -------------------- Public Functions -------------------- */

/* Find a list method by name */
const ti_builtin_def_t *ti_runtime_builtin_list_find_method(const char *name)
{
    int count = (int)(sizeof(s_list_methods) / sizeof(s_list_methods[0]));

    /* Lists have only a few methods: a linear scan needs no RAM */
    for (int i = 0; i < count; i++) {
        if (strcmp(s_list_methods[i].name, name) == 0) {
            return &s_list_methods[i];
        }
    }
    return NULL;
}

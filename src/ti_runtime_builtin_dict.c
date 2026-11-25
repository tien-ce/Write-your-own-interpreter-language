#include "include/debug.h"
#include "include/ti_runtime_builtin.h"
#include "include/ti_type_value_dict.h"
#include "include/ti_type_value_list.h"
#include "TienInterpreter.h"
#include <string.h>

/* -------------------- Static Types -------------------- */

/**
 * @brief State of d.keys() while it walks the dictionary.
 */
typedef struct {
    list_t     *list;   /* List of string receiving the keys */
    ti_status_t status; /* TI_OK, or the first failure (the walk stops there) */
} dict_keys_ctx_t;

/* -------------------- Static Function Prototypes -------------------- */

static value_t *dict_method_len(ti_handle_t handle, value_t **argv, int argc);
static value_t *dict_method_has(ti_handle_t handle, value_t **argv, int argc);
static value_t *dict_method_keys(ti_handle_t handle, value_t **argv, int argc);
static value_t *dict_method_remove(ti_handle_t handle, value_t **argv, int argc);
static value_t *dict_method_clear(ti_handle_t handle, value_t **argv, int argc);
static bool dict_collect_key_cb(const char *key, value_t *value, void *user_context);

/* -------------------- Static Variables -------------------- */

/* Every method receives the dict as argument 0 (self) */
static const param_t s_self[]     = { PARAM_DICT("self") };
static const param_t s_self_key[] = { PARAM_DICT("self"), PARAM_STRING("key") };

/* Methods called as d.name(...); param_count includes self */
static const ti_builtin_def_t s_dict_methods[] = {
    { "len",    VAL_INT,  s_self,     1, dict_method_len    },
    { "has",    VAL_BOOL, s_self_key, 2, dict_method_has    },
    { "keys",   VAL_LIST, s_self,     1, dict_method_keys   },
    { "remove", VAL_VOID, s_self_key, 2, dict_method_remove },
    { "clear",  VAL_VOID, s_self,     1, dict_method_clear  },
};

/* -------------------- Static Functions -------------------- */

/**
 * @brief Method d.len(): get the number of entries.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New int value, or NULL after raising an error.
 */
static value_t *dict_method_len(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    return ti_native_check_alloc(handle, val_new_int(val_dict_count(argv[0]->dict_val)), "dict.len");
}

/**
 * @brief Method d.has(key): check whether the key exists (a key holding null exists).
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, key).
 * @param argc Number of arguments passed.
 * @return New bool value, or NULL after raising an error.
 */
static value_t *dict_method_has(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *key = argv[1]->string_val != NULL ? argv[1]->string_val : "";

    return ti_native_check_alloc(handle, val_new_bool(val_dict_has_key(argv[0]->dict_val, key)), "dict.has");
}

/**
 * @brief Append one key to the list of d.keys().
 * @param key Entry key (copied into a new string).
 * @param value Entry value (unused).
 * @param user_context Pointer to the dict_keys_ctx_t of the walk.
 * @return true to continue, false after a failure (recorded in the context).
 */
static bool dict_collect_key_cb(const char *key, value_t *value, void *user_context)
{
    (void)value;
    dict_keys_ctx_t *ctx = (dict_keys_ctx_t *)user_context;

    value_t *text = val_new_string(key);
    if (text == NULL) {
        ctx->status = TI_ERR_NO_MEMORY;
        return false;
    }

    /* val_list_push owns text from here, even when it fails */
    ctx->status = val_list_push(ctx->list, text);
    return ctx->status == TI_OK;
}

/**
 * @brief Method d.keys(): get every key as a list of string, in the hash map's order.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New list string value (caller owns it), or NULL after raising an error.
 */
static value_t *dict_method_keys(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    dict_t *dict = argv[0]->dict_val;

    /* VAL_STRING is a valid element type, so NULL can only mean out of memory */
    value_t *result = ti_native_check_alloc(handle, val_new_list(VAL_STRING), "dict.keys");
    if (result == NULL) {
        return NULL;
    }

    /* One allocation for every key; more keys than a list can hold is rejected here */
    ti_status_t status = val_list_reserve(result->list_val, val_dict_count(dict));

    /* Copy each key into the list; the walk stops at the first failure */
    if (status == TI_OK) {
        dict_keys_ctx_t ctx = { result->list_val, TI_OK };
        val_dict_foreach(dict, dict_collect_key_cb, &ctx);
        status = ctx.status;
    }

    /* A partial list is never returned */
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "dict.keys: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method d.remove(key): remove the entry and free its value.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self, key).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *dict_method_remove(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;
    const char *key = argv[1]->string_val != NULL ? argv[1]->string_val : "";

    /* Allocate the result first, so a failure leaves the dictionary unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "dict.remove");
    if (result == NULL) {
        return NULL;
    }

    /* A missing key is an error, like reading it with d["key"]; check with d.has(key) first */
    ti_status_t status = val_dict_remove(argv[0]->dict_val, key);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "dict.remove: cannot remove key '%s': %s", key, ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/**
 * @brief Method d.clear(): remove every entry.
 * @param handle Calling runtime handle, used to report errors.
 * @param argv Array of argument values (self).
 * @param argc Number of arguments passed.
 * @return New void value, or NULL after raising an error.
 */
static value_t *dict_method_clear(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* Allocate the result first, so a failure leaves the dictionary unchanged */
    value_t *result = ti_native_check_alloc(handle, val_new_void(), "dict.clear");
    if (result == NULL) {
        return NULL;
    }

    /* val_dict_clear allocates an empty map: out of memory leaves every entry in place */
    ti_status_t status = val_dict_clear(argv[0]->dict_val);
    if (status != TI_OK) {
        val_free(result);
        ti_raise_error(handle, status, "dict.clear: the dictionary was not cleared: %s", ti_err_to_str(status));
        return NULL;
    }
    return result;
}

/* -------------------- Public Functions -------------------- */

/* Find a dict method by name */
const ti_builtin_def_t *ti_runtime_builtin_dict_find_method(const char *name)
{
    int count = (int)(sizeof(s_dict_methods) / sizeof(s_dict_methods[0]));

    /* Dicts have only a few methods: a linear scan needs no RAM */
    for (int i = 0; i < count; i++) {
        if (strcmp(s_dict_methods[i].name, name) == 0) {
            return &s_dict_methods[i];
        }
    }
    return NULL;
}

#include "chashmap.h" /* Reference to the external generic hashmap */
#include "include/ti_type_value_dict.h"
#include "include/tracked_memory.h"
#include <stdlib.h>

/* Number of hash buckets of a new or cleared dictionary */
#define DICT_INITIAL_CAPACITY 16

/* Internal callback triggered by chashmap to safely free a dictionary payload. */
static void dict_payload_free_cb(void *payload, void *user_data)
{
    (void)user_data; /* Values free themselves; no context needed */
    if (payload != NULL) {
        value_t *val = (value_t *)payload;
        /* Delegate to the interpreter's native value destructor */
        val_free(val);
    }
}

/* Allocate and initialize a new dictionary reference object. */
dict_t *dict_create(void)
{
    dict_t *new_dict = tracked_calloc(NULL, 1, sizeof(dict_t));
    if (new_dict == NULL) {
        return NULL;
    }
    new_dict->refcount = 1;
    /* No free context; NULL allocators: chashmap falls back to calloc/free */
    new_dict->map = chashmap_create(DICT_INITIAL_CAPACITY, dict_payload_free_cb, NULL, NULL, NULL);
    if (new_dict->map == NULL) {
        tracked_free(NULL, new_dict);
        return NULL;
    }
    return new_dict;
}

/* Increment the reference counter for shared ownership. */
void dict_retain(dict_t *dict)
{
    if (dict != NULL) {
        dict->refcount++;
    }
}

/* Decrement the reference counter. Destroy the dictionary if it reaches zero. */
void dict_release(dict_t *dict)
{
    if (dict != NULL) {
        dict->refcount--;
        if (dict->refcount <= 0) {
            if (dict->map != NULL) {
                chashmap_destroy(dict->map);
            }
            tracked_free(NULL, dict);
        }
    }
}

/* Insert or update a key-value pair with strict typing; ownership of val is always taken */
ti_status_t val_dict_set(dict_t *dict, const char *key, value_t *val)
{
    if (val == NULL) {
        return TI_ERR_INVALID_ARG;
    }
    if (dict == NULL || key == NULL) {
        val_free(val);
        return TI_ERR_INVALID_ARG;
    }

    /* Overwriting an existing key must keep its type (val_can_replace: null rules included) */
    value_t *cur_val = (value_t *)chashmap_get(dict->map, key);
    if (cur_val != NULL) {
        /* An int may replace a long */
        val_widen_to(val, cur_val->type);
    }
    if (cur_val != NULL && !val_can_replace(cur_val->type, val->type)) {
        val_free(val);
        return TI_ERR_TYPE_MISMATCH;
    }

    // If the val is container, deep copy the value
    if (val->type == VAL_LIST || val->type == VAL_DICT)
    {
        /* The container that receives it is one level, so the copy may nest one container less */
        value_t *cloned = NULL;
        ti_status_t copy_status = val_deep_copy(val, TI_MAX_CONTAINER_DEPTH - 1, &cloned);
        val_free(val); // Free the input val
        if (copy_status != TI_OK) {
            return copy_status;
        }
        val = cloned;
    }

    /* Transfer ownership directly without val_copy; on failure the map hands val back */
    if (!chashmap_set(dict->map, key, val)) {
        val_free(val);
        return TI_ERR_NO_MEMORY;
    }
    return TI_OK;
}

/* Insert or update a key-value pair directly without cloning; intended for val_deep_copy */
ti_status_t val_dict_set_raw(dict_t *dict, const char *key, value_t *val)
{
    if (val == NULL) {
        return TI_ERR_INVALID_ARG;
    }
    if (dict == NULL || key == NULL) {
        val_free(val);
        return TI_ERR_INVALID_ARG;
    }

    /* Overwriting an existing key must keep its type (val_can_replace: null rules included) */
    value_t *cur_val = (value_t *)chashmap_get(dict->map, key);
    if (cur_val != NULL && !val_can_replace(cur_val->type, val->type)) {
        val_free(val);
        return TI_ERR_TYPE_MISMATCH;
    }

    /* On failure the map hands val back: free it to keep the always-take-ownership contract */
    if (!chashmap_set(dict->map, key, val)) {
        val_free(val);
        return TI_ERR_NO_MEMORY;
    }
    return TI_OK;
}

/* Retrieve a deep copy of the value associated with the key */
ti_status_t val_dict_get(dict_t *dict, const char *key, value_t **out)
{
    if (dict == NULL || key == NULL || out == NULL) {
        return TI_ERR_INVALID_ARG;
    }

    value_t *cur_val = (value_t *)chashmap_get(dict->map, key);
    if (cur_val == NULL) {
        return TI_ERR_KEY_NOT_FOUND;
    }

    /* The caller owns the returned value_t: scalars and strings are copied, a list, dict, bytes or
     * handle value is shared by reference count (writing through it changes the entry) */
    value_t *copy = val_copy(cur_val);
    if (copy == NULL) {
        return TI_ERR_NO_MEMORY;
    }
    *out = copy;
    return TI_OK;
}

/* Remove a key-value pair from the dictionary */
ti_status_t val_dict_remove(dict_t *dict, const char *key)
{
    if (dict == NULL || key == NULL) {
        return TI_ERR_INVALID_ARG;
    }
    return chashmap_remove(dict->map, key) ? TI_OK : TI_ERR_KEY_NOT_FOUND;
}

/* Check if a key exists in the dictionary. */
bool val_dict_has_key(dict_t *dict, const char *key)
{
    if (dict == NULL || key == NULL) {
        return false;
    }
    return chashmap_get(dict->map, key) != NULL;
}

/**
 * @brief Context payload used to propagate both the user callback and user context
 * through the single opaque parameter expected by the hashmap iteration API.
 */
struct dict_iter_context {
    dict_foreach_cb user_callback;
    void *user_context;
};

/**
 * @brief Internal adapter callback bridging generic hashmap payloads to interpreter values.
 * Performs type conversion from opaque void* payload to value_t* before invoking user callback.
 */
static bool dict_callback(const char *key, void *value, void *hashmap_context)
{
    /* Unpack traversal context */
    struct dict_iter_context *ctx = (struct dict_iter_context *)hashmap_context;

    /* Downcast opaque payload pointer to runtime value pointer */
    value_t *val = (value_t *)value;

    /* Dispatch to caller-defined callback with cast value and user context */
    return ctx->user_callback(key, val, ctx->user_context);
}

/* Traverse all key-value entries in the dictionary and invoke the user callback */
void val_dict_foreach(dict_t *dict, dict_foreach_cb user_callback, void *user_context)
{
    /* Validate input arguments */
    if (dict == NULL || dict->map == NULL || user_callback == NULL) {
        return;
    }

    /* Aggregate user callback and caller state into a stack-allocated context frame */
    struct dict_iter_context ctx = {
        .user_callback = user_callback,
        .user_context = user_context
    };

    /* Execute traversal via underlying hashmap iteration interface */
    chashmap_foreach(dict->map, dict_callback, &ctx);
}

/**
 * @brief Count one entry during val_dict_count.
 * @param key Entry key (unused).
 * @param value Entry value (unused).
 * @param user_context Pointer to the int counter.
 * @return true to continue the traversal.
 */
static bool dict_count_cb(const char *key, value_t *value, void *user_context)
{
    (void)key;
    (void)value;
    (*(int *)user_context)++;
    return true;
}

/* Get the number of entries in the dictionary */
int val_dict_count(dict_t *dict)
{
    int count = 0;

    /* The map exposes no size, so walk its entries (a NULL dict leaves count at 0) */
    val_dict_foreach(dict, dict_count_cb, &count);
    return count;
}

/* Remove every entry by replacing the map with an empty one */
ti_status_t val_dict_clear(dict_t *dict)
{
    if (dict == NULL || dict->map == NULL) {
        return TI_ERR_INVALID_ARG;
    }

    /* Create the empty map first, so a failure leaves the dictionary unchanged */
    chashmap_t *empty = chashmap_create(DICT_INITIAL_CAPACITY, dict_payload_free_cb, NULL, NULL, NULL);
    if (empty == NULL) {
        return TI_ERR_NO_MEMORY;
    }

    /* Swap before destroying, so the dictionary is already valid while the old values are freed */
    chashmap_t *old = dict->map;
    dict->map = empty;
    chashmap_destroy(old);
    return TI_OK;
}

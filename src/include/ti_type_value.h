#ifndef TI_TYPE_VALUE_H
#define TI_TYPE_VALUE_H

#include "ti_type.h"
#include "tracked_memory.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- Value Type -------------------- */

/* Forward declaration for the generic hash map struct from external library */
struct CHASHMAP_STRUCT;

typedef struct DICT_STRUCT dict_t;
typedef struct LIST_STRUCT list_t;
typedef struct BYTES_STRUCT bytes_t;
typedef struct HANDLE_STRUCT handle_t;

/* Handle type descriptor (name, destructor): defined in ti_type_value_handle.h */
typedef struct HANDLE_TYPE_STRUCT ti_handle_type_t;

/* Built-in module descriptor (functions, constants): defined in ti_type_module.h */
typedef struct MODULE_STRUCT ti_module_t;

/* Imported module of a runtime (opaque: defined inside the library) */
typedef struct TI_MODULE_INSTANCE_STRUCT ti_module_instance_t;

/* Function descriptor (script or native): defined in ti_type_func.h */
typedef struct FUNCTION_STRUCT function_t;

/**
 * @brief Encapsulates the state and structure of a hash table based dictionary.
 * Uses the external chashmap library for internal storage.
 */
struct DICT_STRUCT {
    struct CHASHMAP_STRUCT *map; /* Pointer to the core generic hashmap */
    int refcount;                /* Counter tracking active references to manage memory deallocation */
};

/**
 * @brief Reference-counted opaque wrapper around a native C object (config, driver handle, ...).
 * Scripts can only hold it and pass it to natives; only natives look inside, after checking the type.
 * Copies share the same handle (refcount), including inside containers: C objects cannot be deep copied.
 */
struct HANDLE_STRUCT {
    void                   *ptr;      /* Native object; NULL once closed by its owner, so stale use is detected */
    const ti_handle_type_t *type;     /* Type descriptor checked before a native casts ptr (static, not owned; kept after close) */
    int                     refcount; /* Counter tracking active references to manage memory deallocation */
};

typedef struct VALUE_STRUCT {
    val_type_t type;
    union {
        int int_val;
        ti_long_t long_val;
        float float_val;
        char *string_val;
        bool bool_val;
        dict_t *dict_val;
        list_t *list_val;
        bytes_t *bytes_val;
        handle_t *handle_val;      /* VAL_HANDLE: opaque native object */
        ti_module_instance_t *module_val; /* VAL_MODULE: module instance of the runtime (not owned; lives until
                                             the runtime is destroyed, so it must not leave the runtime) */
        function_t *func_val;     /* VAL_FUNC: script function (not owned; lives until the runtime is destroyed,
                                     so it must not leave the runtime). NULL: empty function ('func f;') */
    };
} value_t;

/* -------------------- Success Sentinel -------------------- */

/**
 * @brief Shared, statically allocated "evaluated successfully, no payload" value.
 * Statement evaluators return TI_VAL_OK on success so that NULL always means failure
 * (error raised or cancelled) for every node. It is never heap-allocated: val_free() ignores
 * it, and it must never be modified or copied.
 */
extern value_t g_val_ok;
#define TI_VAL_OK (&g_val_ok)

/**
 * @brief Reference-counted, homogeneous, dynamically growing list.
 * Elements are stored inline (contiguous value_t array) to avoid one heap block per element.
 */
struct LIST_STRUCT {
    value_t   *items;     /* Contiguous element storage, each item owns its payload (NULL while empty) */
    int        count;     /* Number of elements in use */
    int        capacity;  /* Number of allocated element slots */
    val_type_t elem_type; /* Element type shared by every item (int, float, string or bool) */
    int        refcount;  /* Counter tracking active references to manage memory deallocation */
};

/**
 * @brief Reference-counted raw byte buffer.
 * Elements are plain bytes (not value_t), so a buffer costs one byte per element. Scripts see
 * each element as an int in 0..255. The data is binary: it is not NUL-terminated and is not text.
 */
struct BYTES_STRUCT {
    uint8_t *data;     /* Raw storage allocated with ti_raw_* (NULL while length == 0 and unallocated) */
    int      length;   /* Number of bytes in use */
    int      capacity; /* Number of allocated bytes */
    int      refcount; /* Counter tracking active references to manage memory deallocation */
};

/* -------------------- Value Constructors & Destructors -------------------- */

/**
 * @brief Allocate a new value_t of the specified type using raw memory allocation.
 * @param type Value type enum value.
 * @return Pointer to newly allocated value_t.
 */
value_t *val_init(int type);

/**
 * @brief Create a null value_t.
 * @return Newly allocated VAL_NULL value_t.
 */
value_t *val_new_null(void);

/**
 * @brief Create an integer value_t.
 * @param v Integer value.
 * @return Newly allocated VAL_INT value_t.
 */
value_t *val_new_int(int v);

/**
 * @brief Create a long value_t.
 * @param v Long value (ti_long_t has 64 bits only when TI_ENABLE_LONG is 1).
 * @return Newly allocated VAL_LONG value_t, or NULL if the allocation fails.
 */
value_t *val_new_long(ti_long_t v);

/**
 * @brief Create a float value_t.
 * @param v Float value.
 * @return Newly allocated VAL_FLOAT value_t.
 */
value_t *val_new_float(float v);

/**
 * @brief Create a string value_t (duplicates string into raw memory).
 * @param s String content (or NULL).
 * @return Newly allocated VAL_STRING value_t.
 */
value_t *val_new_string(const char *s);

/**
 * @brief Create a boolean value_t.
 * @param b Boolean value.
 * @return Newly allocated VAL_BOOL value_t.
 */
value_t *val_new_bool(bool b);

value_t *val_new_dict(void);

/**
 * @brief Create an empty list value_t with the given element type.
 * @param elem_type Element type (VAL_INT, VAL_FLOAT, VAL_STRING or VAL_BOOL).
 * @return Newly allocated VAL_LIST value_t, or NULL on invalid type or out of memory.
 */
value_t *val_new_list(val_type_t elem_type);

/**
 * @brief Create a function value pointing to a script function.
 * The pointer is borrowed: a function_t of a namespace never moves and lives until the runtime is destroyed.
 * @param func Script function (an entry of a namespace's function table).
 * @return Newly allocated VAL_FUNC value_t, or NULL if func is NULL or out of memory.
 */
value_t *val_new_func(function_t *func);

/**
 * @brief Get the name of the function held by a VAL_FUNC value.
 * @param value A VAL_FUNC value.
 * @return The name (borrowed from the function definition, valid while the runtime lives), or NULL if
 *         value is not VAL_FUNC or is the empty function ('func f;').
 */
const char *val_func_name(const value_t *value);

/**
 * @brief Create a void value_t (used for void function returns).
 * @return Newly allocated VAL_VOID value_t.
 */
value_t *val_new_void(void);

/**
 * @brief Free dynamically allocated payload inside value_t (e.g. string_val).
 * @param value Pointer to value_t.
 */
void val_free_internal(value_t *value);

/**
 * @brief Free an entire value_t structure along with its dynamic payload.
 * @param value Pointer to value_t to deallocate.
 */
void val_free(value_t *value);

/**
 * @brief Create an independent deep copy of a value_t structure.
 * @param val Source value pointer to clone.
 * @return Newly allocated value_t clone, or NULL if source is NULL, has an unknown type, or allocation fails.
 */
value_t *val_copy(const value_t *val);

/**
 * Most lists and dicts nested in one another (a scalar at the bottom does not count).
 * A host may set it (1 to 255) with a build flag, the same for the library and the host code.
 */
#ifndef TI_MAX_CONTAINER_DEPTH
#define TI_MAX_CONTAINER_DEPTH 4
#endif

/**
 * @brief Create a deep copy: lists and dicts are rebuilt, every other value goes to val_copy.
 * Only lists and dicts use up a level, so max_depth is the most containers nested in the copy.
 * @param src Source value (not changed).
 * @param max_depth Containers allowed: the source itself counts as one when it is a list or dict.
 * @param out Receives the new copy on TI_OK, NULL on any failure (a partial copy is freed).
 * @return TI_OK; TI_ERR_INVALID_ARG if src or out is NULL; TI_ERR_LIMIT_EXCEEDED if the tree nests
 *         more than max_depth containers; TI_ERR_NO_MEMORY if an allocation fails; or the status of
 *         val_list_push_raw / val_dict_set_raw (e.g. TI_ERR_LIMIT_EXCEEDED for too many elements).
 */
ti_status_t val_deep_copy(const value_t *src, uint8_t max_depth, value_t **out);

/**
 * @brief Check whether a value of type incoming may replace one of type current.
 * Shared rule of variable definition and assignment, list element set and dict entry overwrite:
 * null replaces any value, a held null cannot be replaced, otherwise the types must be equal.
 * @param current Type held now (the declared type for a new variable, never VAL_NULL there).
 * @param incoming Type of the new value.
 * @return true when the replacement is allowed.
 */
bool val_can_replace(val_type_t current, val_type_t incoming);

/**
 * @brief Turn an int value into a long when the place that receives it holds a long.
 * Every other pair of types is left as it is, so the strict type check after it still applies.
 * @param val Value about to be stored, changed in place (NULL is ignored).
 * @param target Type of the variable, parameter, return value or element that receives it.
 */
void val_widen_to(value_t *val, val_type_t target);

/* -------------------- Dictionary Functions -------------------- */

/**
 * @brief Create a new dictionary value_t.
 * @return Newly allocated VAL_DICT value_t.
 */
value_t *val_new_dict(void);

/**
 * @brief Set a key-value pair in a dictionary.
 * @param dict Pointer to dictionary.
 * @param key Key string.
 * @param value Value to insert.
 */
void dict_set(dict_t *dict, const char *key, struct VALUE_STRUCT *value);

/**
 * @brief Get a value from a dictionary by key.
 * @param dict Pointer to dictionary.
 * @param key Key string.
 * @return Value associated with key, or NULL if not found.
 */
struct VALUE_STRUCT *dict_get(dict_t *dict, const char *key);

/**
 * @brief Remove a key-value pair from a dictionary.
 * @param dict Pointer to dictionary.
 * @param key Key string.
 */
void dict_remove(dict_t *dict, const char *key);
#ifdef __cplusplus
}
#endif

#endif /* !TI_TYPE_VALUE_H */

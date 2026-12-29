#ifndef TI_TYPE_H
#define TI_TYPE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- Build Options -------------------- */

/**
 * Set to 1 with a build flag to give scripts the 64-bit 'long' type. Off by default: it makes every
 * value_t larger on a 32-bit target. The library and the host code must be built with the same value.
 */
#ifndef TI_ENABLE_LONG
#define TI_ENABLE_LONG 0
#endif

/* -------------------- Canonical Type Definitions -------------------- */

/**
 * @brief C type of a VAL_LONG payload. It always exists, so code that handles VAL_LONG needs no #if;
 * without TI_ENABLE_LONG it is only as wide as an int and value_t keeps its size.
 */
#if TI_ENABLE_LONG
typedef int64_t ti_long_t;
#else
typedef int32_t ti_long_t;
#endif

/**
 * @brief Canonical data type enumeration for both AST syntax and runtime values.
 */
typedef enum {
    VAL_NULL,    // Null / uninitialized / empty return
    VAL_INT,     // Integer type
    VAL_LONG,    // 64-bit integer type (scripts can use it only when TI_ENABLE_LONG is 1)
    VAL_FLOAT,   // Floating-point type
    VAL_STRING,  // String type
    VAL_BOOL,    // Boolean type
    VAL_VOID,    // Void return type for functions
    VAL_FUNC,
    VAL_DICT,
    VAL_LIST,    // Homogeneous list type (list int, list string, ...)
    VAL_BYTES,   // Raw byte buffer (binary payloads, protocol frames)
    VAL_HANDLE,  // Opaque native object (config, driver handle): scripts only hold and pass it
    VAL_MODULE,  // Built-in module bound by 'import' (points to a static const ti_module_t, never freed)
    VAL_ANY,     // Parameter wildcard for native functions only: accepts a value of any type.
                 // Never the type of a real value, a variable, a return value or a script parameter.
} val_type_t;

/**
 * @brief Declared type of a variable, parameter or return value.
 * element_type is only meaningful when type is VAL_LIST (VAL_NULL otherwise).
 */
typedef struct {
    val_type_t type;
    val_type_t element_type;
} type_spec_t;

typedef enum {
    FUNC_BUILTIN,
    FUNC_TI,
} func_type_t;

/* -------------------- Runtime Handle & Status Types -------------------- */

/**
 * @brief Opaque generation-checked reference to a runtime instance.
 * Encoded as [generation:24 | slot:8]. A handle whose runtime has been destroyed
 * is rejected by every API instead of dereferencing freed memory.
 */
typedef uint32_t ti_handle_t;

/**
 * @brief Handle value that never refers to a live runtime.
 */
#define TI_INVALID_HANDLE ((ti_handle_t)0)

/**
 * @brief Result codes shared by handle-based APIs, value containers (list/dict) and the runtime
 * error record. Use ti_err_to_str() to render one.
 */
typedef enum {
    TI_OK = 0,           // Operation completed
    TI_ERR_INVALID_ARG,  // NULL or malformed argument
    TI_ERR_NO_MEMORY,    // Allocation failed
    TI_ERR_STALE_HANDLE, // Handle does not refer to a live runtime
    TI_ERR_QUEUE_FULL,   // Pending event queue reached its capacity
    TI_ERR_INTERRUPTED,  // Runtime has been stopped
    TI_ERR_TYPE_MISMATCH,       // Value type does not match the expected type
    TI_ERR_INDEX_OUT_OF_RANGE,  // List/bytes index outside [0, count)
    TI_ERR_VALUE_OUT_OF_RANGE,  // Value does not fit the target (e.g. a byte outside 0..255)
    TI_ERR_INVALID_VALUE,       // Right type but unusable content (e.g. to_int("abc"))
    TI_ERR_KEY_NOT_FOUND,       // Dictionary key does not exist
    TI_ERR_LIMIT_EXCEEDED,      // Configured capacity limit reached (e.g. TI_MAX_LIST_ITEMS)
    TI_ERR_UNDEFINED,           // Variable or function name is not defined
    TI_ERR_DIV_ZERO,            // Division or modulo by zero
    TI_ERR_INTERNAL,            // Interpreter invariant violated (unknown operator/AST node)
    TI_ERR_RUNTIME,             // Generic script runtime error
    TI_ERR_TIMEOUT,             // Timed out waiting for the runtime execution lock
    TI_ERR_READ_ONLY,           // Target can be read but not written (e.g. a read-only handle attribute)
    TI_ERR_SYNTAX,              // Source text does not compile (the build error is already logged)
} ti_status_t;

#ifdef __cplusplus
}
#endif

#endif /* !TI_TYPE_H */

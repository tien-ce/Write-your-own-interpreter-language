#ifndef TI_RUNTIME_ERROR_H
#define TI_RUNTIME_ERROR_H

#include "ti_runtime.h"
#include "ti_type_value_handle.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- Error Handle Types -------------------- */

/**
 * @brief Native object of an error handle: a self-contained copy of one runtime error.
 * It owns everything it points to, so it stays valid after rt->error is reset or the program is freed.
 */
typedef struct {
    ti_status_t kind;                           // Error category (TI_ERR_*), exposed as int to scripts
    int         line;                           // Source line where the error was raised (0 if unknown)
    char       *path;                           // Owned copy of the program path (ti_raw_malloc), NULL if none
    char        message[TI_ERROR_MESSAGE_SIZE]; // Null-terminated description (truncated to fit)
} ti_error_obj_t;

/**
 * @brief Handle type of error values (type name "error").
 * Read-only attributes: kind (int), message (string), line (int), file (string or null).
 * Any attribute write raises TI_ERR_READ_ONLY. No methods: scripts use the module error and throw.
 */
extern const ti_handle_type_t ti_error_handle_type;

/* -------------------- Error Handle Functions -------------------- */

/**
 * @brief Create an error handle value from the fields of an error (e.g. rt->error when a catch starts).
 * @param kind Error category (TI_ERR_*).
 * @param line Source line (0 if unknown).
 * @param path Program path (NULL if none); copied.
 * @param message Description (NULL is stored as ""); copied and truncated to TI_ERROR_MESSAGE_SIZE - 1.
 * @return New VAL_HANDLE value owned by the caller, or NULL when out of memory.
 */
value_t *ti_error_handle_new(ti_status_t kind, int line, const char *path, const char *message);

#ifdef __cplusplus
}
#endif

#endif /* !TI_RUNTIME_ERROR_H */

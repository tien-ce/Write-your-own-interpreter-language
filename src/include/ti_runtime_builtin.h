#ifndef TI_RUNTIME_BUILTIN_H
#define TI_RUNTIME_BUILTIN_H

#include "ti_type_func.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------- Core Built-in Functions -------------------- */

/**
 * @brief Register the built-in functions that belong to the language itself (not to a host).
 * Safe to call more than once: only the first call registers.
 * Called automatically by ti_create(), so every host gets these functions.
 */
void ti_register_core_builtins(void);

/* -------------------- Topic Registration (internal) -------------------- */

/** @brief Register to_string, to_int, to_float, to_bool. */
void ti_runtime_builtin_convert_register(void);

/** @brief Register bytes_to_string, string_to_bytes. */
void ti_runtime_builtin_bytes_register(void);

/** @brief Register pow, sqrt, exp, log, log10, sin, cos, tan, atan2, pi, floor, ceil, round, abs, min, max. */
void ti_runtime_builtin_math_register(void);

/** @brief Register on_exit. */
void ti_runtime_builtin_lifecycle_register(void);

/** @brief Register from_json. */
void ti_runtime_builtin_json_register(void);

/** @brief Register throw and the module error (new, to_str, format, kind constants); defined in ti_runtime_error.c. */
void ti_runtime_error_register(void);

/* -------------------- Value Type Methods -------------------- */

/**
 * @brief Find a list method by name, called from a script as l.name(...).
 * @param name Method name.
 * @return The method's row (static, receives the list as argument 0), or NULL if lists have no
 *         method with that name.
 */
const ti_builtin_def_t *ti_runtime_builtin_list_find_method(const char *name);

/**
 * @brief Find a dict method by name, called from a script as d.name(...).
 * @param name Method name.
 * @return The method's row (static, receives the dict as argument 0), or NULL if dicts have no
 *         method with that name.
 */
const ti_builtin_def_t *ti_runtime_builtin_dict_find_method(const char *name);

/**
 * @brief Find a string method by name, called from a script as s.name(...).
 * @param name Method name.
 * @return The method's row (static, receives the string as argument 0), or NULL if strings have
 *         no method with that name.
 */
const ti_builtin_def_t *ti_runtime_builtin_string_find_method(const char *name);

/**
 * @brief Find a bytes method by name, called from a script as b.name(...).
 * @param name Method name.
 * @return The method's row (static, receives the bytes as argument 0), or NULL if bytes have no
 *         method with that name.
 */
const ti_builtin_def_t *ti_runtime_builtin_bytes_find_method(const char *name);

#ifdef __cplusplus
}
#endif

#endif /* !TI_RUNTIME_BUILTIN_H */

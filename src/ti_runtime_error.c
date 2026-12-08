#include "include/ti_runtime_error.h"
#include "include/ti_runtime_builtin.h"
#include "include/ti_type_module.h"
#include "include/tracked_memory.h"
#include "include/debug.h"
#include "TienInterpreter.h"
#include <stdio.h>
#include <string.h>

/* -------------------- Static Function Prototypes -------------------- */

/* Static helpers */
static bool error_kind_is_valid(int kind);
static int error_format_text(const ti_error_obj_t *err, char *buf, size_t size);
static void error_destroy(void *ptr);
static ti_status_t error_get_attr(void *ptr, const char *name, value_t **out);
static ti_status_t error_set_attr(void *ptr, const char *name, const value_t *value);

/* Module 'error' functions */
static value_t *module_error_new(ti_handle_t handle, value_t **argv, int argc);
static value_t *module_error_to_str(ti_handle_t handle, value_t **argv, int argc);
static value_t *module_error_format(ti_handle_t handle, value_t **argv, int argc);

/* Built-ins */
static value_t *builtin_throw(ti_handle_t handle, value_t **argv, int argc);

/* -------------------- Static Variables -------------------- */

/* Attributes exposed by get_attr; set_attr rejects all of them as read-only */
static const char *const s_attr_names[] = { "kind", "message", "line", "file" };

static const param_t s_new_params[]    = { PARAM("kind", VAL_INT), PARAM("message", VAL_STRING) };
static const param_t s_to_str_params[] = { PARAM("kind", VAL_INT) };
static const param_t s_err_params[]    = { PARAM_HANDLE("err", &ti_error_handle_type) };

/* Global built-ins: throw needs no import, like return or break */
static const ti_builtin_def_t s_defs[] = {
    { "throw", VAL_VOID, s_err_params, 1, builtin_throw },
};

/* Functions of 'import error;', called as error.name(...) */
static const ti_builtin_def_t s_module_funcs[] = {
    { "new",    VAL_HANDLE, s_new_params,    2, module_error_new },
    { "to_str", VAL_STRING, s_to_str_params, 1, module_error_to_str },
    { "format", VAL_STRING, s_err_params,    1, module_error_format },
};

/* Constants of 'import error;' (error.DIV_ZERO), one per ti_status_t error kind; TI_OK is not an error */
static const ti_module_const_t s_module_consts[] = {
    TI_CONST_INT("INVALID_ARG",        TI_ERR_INVALID_ARG),
    TI_CONST_INT("NO_MEMORY",          TI_ERR_NO_MEMORY),
    TI_CONST_INT("STALE_HANDLE",       TI_ERR_STALE_HANDLE),
    TI_CONST_INT("QUEUE_FULL",         TI_ERR_QUEUE_FULL),
    TI_CONST_INT("INTERRUPTED",        TI_ERR_INTERRUPTED),
    TI_CONST_INT("TYPE_MISMATCH",      TI_ERR_TYPE_MISMATCH),
    TI_CONST_INT("INDEX_OUT_OF_RANGE", TI_ERR_INDEX_OUT_OF_RANGE),
    TI_CONST_INT("VALUE_OUT_OF_RANGE", TI_ERR_VALUE_OUT_OF_RANGE),
    TI_CONST_INT("INVALID_VALUE",      TI_ERR_INVALID_VALUE),
    TI_CONST_INT("KEY_NOT_FOUND",      TI_ERR_KEY_NOT_FOUND),
    TI_CONST_INT("LIMIT_EXCEEDED",     TI_ERR_LIMIT_EXCEEDED),
    TI_CONST_INT("UNDEFINED",          TI_ERR_UNDEFINED),
    TI_CONST_INT("DIV_ZERO",           TI_ERR_DIV_ZERO),
    TI_CONST_INT("INTERNAL",           TI_ERR_INTERNAL),
    TI_CONST_INT("RUNTIME",            TI_ERR_RUNTIME),
    TI_CONST_INT("TIMEOUT",            TI_ERR_TIMEOUT),
    TI_CONST_INT("READ_ONLY",          TI_ERR_READ_ONLY),
    TI_CONST_INT("SYNTAX",             TI_ERR_SYNTAX),
};

static const ti_module_t s_error_module = {
    .name        = "error",
    .funcs       = s_module_funcs,
    .func_count  = (int)(sizeof(s_module_funcs) / sizeof(s_module_funcs[0])),
    .consts      = s_module_consts,
    .const_count = (int)(sizeof(s_module_consts) / sizeof(s_module_consts[0])),
};

/* -------------------- Public Variables -------------------- */

/* No methods: error values are used through the 'error' module and throw */
const ti_handle_type_t ti_error_handle_type = {
    .name         = "error",
    .destroy      = error_destroy,
    .methods      = NULL,
    .method_count = 0,
    .get_attr     = error_get_attr,
    .set_attr     = error_set_attr,
};

/* -------------------- Static Helpers -------------------- */

/**
 * @brief Check that an int names an error category a script may use.
 * @param kind Value received from the script.
 * @return true for TI_ERR_INVALID_ARG..TI_ERR_SYNTAX (TI_OK is not an error).
 */
static bool error_kind_is_valid(int kind)
{
    /* TI_ERR_SYNTAX is the last entry of ti_status_t: update this bound when a kind is added */
    return kind >= (int)TI_ERR_INVALID_ARG && kind <= (int)TI_ERR_SYNTAX;
}

/**
 * @brief Format an error like the uncaught-error log line, without the "[Runtime Error] " prefix.
 * @param err Error object.
 * @param buf Output buffer (NULL with size 0 only measures).
 * @param size Size of buf.
 * @return Length of the full text (snprintf rules), negative on encoding error.
 */
static int error_format_text(const ti_error_obj_t *err, char *buf, size_t size)
{
    /* Same four shapes as ti_runtime_report_error, so a logged catch reads like an uncaught error */
    if (err->path != NULL && err->line > 0) {
        return snprintf(buf, size, "%s at %s:%d", err->message, err->path, err->line);
    }
    if (err->path != NULL) {
        return snprintf(buf, size, "%s in %s", err->message, err->path);
    }
    if (err->line > 0) {
        return snprintf(buf, size, "%s at line %d", err->message, err->line);
    }
    return snprintf(buf, size, "%s", err->message);
}

/**
 * @brief Destructor of the error handle type: frees the path copy and the object.
 * @param ptr ti_error_obj_t created by ti_error_handle_new.
 */
static void error_destroy(void *ptr)
{
    ti_error_obj_t *err = (ti_error_obj_t *)ptr;
    ti_raw_free(err->path);
    ti_raw_free(err);
}

/**
 * @brief Read err.kind, err.message, err.line or err.file.
 * @param ptr ti_error_obj_t of the handle.
 * @param name Attribute name.
 * @param out Receives the new value.
 * @return TI_OK, TI_ERR_UNDEFINED for an unknown name, or TI_ERR_NO_MEMORY.
 */
static ti_status_t error_get_attr(void *ptr, const char *name, value_t **out)
{
    const ti_error_obj_t *err = (const ti_error_obj_t *)ptr;
    value_t *value = NULL;

    /* Map the name to a fresh value of the matching field */
    if (strcmp(name, "kind") == 0) {
        value = val_new_int((int)err->kind);
    } else if (strcmp(name, "message") == 0) {
        value = val_new_string(err->message);
    } else if (strcmp(name, "line") == 0) {
        value = val_new_int(err->line);
    } else if (strcmp(name, "file") == 0) {
        /* No path (e.g. error.new, or a string program): null rather than an empty string */
        value = (err->path != NULL) ? val_new_string(err->path) : val_new_null();
    } else {
        return TI_ERR_UNDEFINED;
    }

    if (value == NULL) {
        return TI_ERR_NO_MEMORY;
    }
    *out = value;
    return TI_OK;
}

/**
 * @brief Reject every attribute write: an error describes what happened and never changes.
 * @param ptr ti_error_obj_t of the handle (unused).
 * @param name Attribute name.
 * @param value New value (unused).
 * @return TI_ERR_READ_ONLY for a known attribute, TI_ERR_UNDEFINED otherwise.
 */
static ti_status_t error_set_attr(void *ptr, const char *name, const value_t *value)
{
    (void)ptr;
    (void)value;

    /* A known name gets the precise reason; an unknown one is reported like a read of it */
    for (size_t i = 0; i < sizeof(s_attr_names) / sizeof(s_attr_names[0]); i++) {
        if (strcmp(name, s_attr_names[i]) == 0) {
            return TI_ERR_READ_ONLY;
        }
    }
    return TI_ERR_UNDEFINED;
}

/* -------------------- Static Module Functions -------------------- */

/**
 * @brief error.new(kind, message): create an error value from a script.
 * Natives do not know the calling line, so line is 0 and file is null.
 * @param handle Calling runtime handle.
 * @param argv argv[0] is the kind (int), argv[1] the message (string).
 * @param argc Number of arguments (always 2).
 * @return A new error handle, or NULL on error.
 */
static value_t *module_error_new(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* Only real categories: ti_err_to_str and future kind constants rely on it */
    int kind = argv[0]->int_val;
    if (!error_kind_is_valid(kind)) {
        ti_raise_error(handle, TI_ERR_VALUE_OUT_OF_RANGE, "error.new: kind %d is not an error kind", kind);
        return NULL;
    }

    return ti_native_check_alloc(handle, ti_error_handle_new((ti_status_t)kind, 0, NULL, argv[1]->string_val),
                                 "error.new");
}

/**
 * @brief error.to_str(kind): name of an error kind (e.g. "division by zero").
 * @param handle Calling runtime handle.
 * @param argv argv[0] is the kind (int).
 * @param argc Number of arguments (always 1).
 * @return A string value, or NULL on error.
 */
static value_t *module_error_to_str(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* An unknown int is a script bug, not "unknown error" */
    int kind = argv[0]->int_val;
    if (!error_kind_is_valid(kind)) {
        ti_raise_error(handle, TI_ERR_VALUE_OUT_OF_RANGE, "error.to_str: kind %d is not an error kind", kind);
        return NULL;
    }

    return ti_native_check_alloc(handle, val_new_string(ti_err_to_str((ti_status_t)kind)), "error.to_str");
}

/**
 * @brief error.format(err): one-line description "<message> at <file>:<line>", as an uncaught error is logged.
 * @param handle Calling runtime handle.
 * @param argv argv[0] is the error handle (type checked by the parameter table).
 * @param argc Number of arguments (always 1).
 * @return A string value, or NULL on error.
 */
static value_t *module_error_format(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* The parameter table checked the type; only a closed handle gives NULL here */
    const ti_error_obj_t *err = (const ti_error_obj_t *)val_handle_get(argv[0], &ti_error_handle_type);
    if (err == NULL) {
        ti_raise_error(handle, TI_ERR_INVALID_VALUE, "error.format: error handle is closed");
        return NULL;
    }

    /* Step 1: measure, since the path has no fixed length */
    int length = error_format_text(err, NULL, 0);
    if (length < 0) {
        ti_raise_error(handle, TI_ERR_INTERNAL, "error.format: cannot format the error");
        return NULL;
    }

    /* Step 2: format into a temporary buffer */
    char *text = (char *)ti_raw_malloc((size_t)length + 1);
    if (text == NULL) {
        ti_raise_error(handle, TI_ERR_NO_MEMORY, "error.format: out of memory");
        return NULL;
    }
    error_format_text(err, text, (size_t)length + 1);

    /* Step 3: val_new_string copies, so the buffer is freed either way */
    value_t *result = val_new_string(text);
    ti_raw_free(text);
    return ti_native_check_alloc(handle, result, "error.format");
}

/* -------------------- Static Built-in Functions -------------------- */

/**
 * @brief throw(err): raise a new runtime error with the kind and message of err.
 * The line and file are the throw call's, filled in by the runtime (not the ones stored in err).
 * @param handle Calling runtime handle.
 * @param argv argv[0] is the error handle (type checked by the parameter table).
 * @param argc Number of arguments (always 1).
 * @return Always NULL (the raised error unwinds the script).
 */
static value_t *builtin_throw(ti_handle_t handle, value_t **argv, int argc)
{
    (void)argc;

    /* The parameter table checked the type; only a closed handle gives NULL here */
    const ti_error_obj_t *err = (const ti_error_obj_t *)val_handle_get(argv[0], &ti_error_handle_type);
    if (err == NULL) {
        ti_raise_error(handle, TI_ERR_INVALID_VALUE, "throw: error handle is closed");
        return NULL;
    }

    /* ti_raise takes the file from the running namespace, and run_function sets the line of this call */
    ti_raise_error(handle, err->kind, "%s", err->message);
    return NULL;
}

/* -------------------- Public Functions -------------------- */

/* Create an error handle value holding a copy of the given error fields */
value_t *ti_error_handle_new(ti_status_t kind, int line, const char *path, const char *message)
{
    /* Step 1: the object, zeroed so path is NULL and message is empty by default */
    ti_error_obj_t *err = (ti_error_obj_t *)ti_raw_calloc(1, sizeof(ti_error_obj_t));
    if (err == NULL) {
        return NULL;
    }
    err->kind = kind;
    err->line = line;

    /* Step 2: copy the message, truncated to the fixed buffer like ti_raise does */
    if (message != NULL) {
        snprintf(err->message, sizeof(err->message), "%s", message);
    }

    /* Step 3: copy the path, since the program it came from may be freed before this value */
    if (path != NULL) {
        size_t size = strlen(path) + 1;
        err->path = (char *)ti_raw_malloc(size);
        if (err->path == NULL) {
            ti_raw_free(err);
            return NULL;
        }
        memcpy(err->path, path, size);
    }

    /* Step 4: wrap it; on failure the object still belongs to us */
    value_t *value = val_new_handle(err, &ti_error_handle_type);
    if (value == NULL) {
        error_destroy(err);
        return NULL;
    }
    return value;
}

/* Register throw and the error module */
void ti_runtime_error_register(void)
{
    /* throw is global; everything else is reached through 'import error;' */
    ti_register_builtin_table(s_defs, (int)(sizeof(s_defs) / sizeof(s_defs[0])));
    ti_register_module(&s_error_module);
}

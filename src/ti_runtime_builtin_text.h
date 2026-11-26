#ifndef TI_RUNTIME_BUILTIN_TEXT_H
#define TI_RUNTIME_BUILTIN_TEXT_H

/*
 * Internal helper for the core built-in topic files (not public API: kept beside the sources,
 * outside src/include, and not to be included by hosts).
 */

#include "include/ti_type.h"
#include "include/ti_type_value.h"
#include <stddef.h>

/**
 * @brief Growable text buffer. Start from { NULL, 0, 0 } and release data with ti_raw_free().
 */
typedef struct {
    char  *data;     /* NUL-terminated text (NULL until the first append) */
    size_t length;   /* Characters in use, not counting the terminator */
    size_t capacity; /* Allocated bytes */
} ti_text_buffer_t;

/**
 * @brief Append printf-style formatted text to the buffer, growing it as needed.
 * The text is measured first (vsnprintf with a NULL buffer), then written in one go, so it never
 * overflows. fmt must be a valid C format matching the arguments: it is passed to vsnprintf as is.
 * @param text Text buffer to append to.
 * @param fmt printf-style format.
 * @return TI_OK, TI_ERR_NO_MEMORY or TI_ERR_INTERNAL (vsnprintf reported a formatting failure).
 */
ti_status_t ti_text_append(ti_text_buffer_t *text, const char *fmt, ...);

/**
 * @brief Append raw characters to the buffer without any formatting, growing it as needed.
 * @param text Text buffer to append to.
 * @param chunk Characters to append (need not be NUL-terminated).
 * @param length Number of characters (0 appends nothing but still makes data non-NULL).
 * @return TI_OK or TI_ERR_NO_MEMORY.
 */
ti_status_t ti_text_append_raw(ti_text_buffer_t *text, const char *chunk, size_t length);

/**
 * @brief Append the text form of a value (what to_string shows).
 * @param text Text buffer to append to.
 * @param value Value to render.
 * @return TI_OK, TI_ERR_NO_MEMORY, TI_ERR_INVALID_VALUE or TI_ERR_TYPE_MISMATCH.
 */
ti_status_t ti_text_append_value(ti_text_buffer_t *text, const value_t *value);

#endif /* !TI_RUNTIME_BUILTIN_TEXT_H */

#ifndef TI_BUILD_TOKEN_H
#define TI_BUILD_TOKEN_H

#include "tracked_memory.h"

/* -------------------- Token Types & Structure -------------------- */

typedef enum token_type {
    /* IDENTIFIERS & LITERALS */
    TOKEN_ID,           // x, my_var, foo
    TOKEN_INT,          // 10, 42
    TOKEN_FLOAT,        // 3.14
    TOKEN_STRING,       // "hello"
    TOKEN_BOOL,         // true, false 
    TOKEN_BYTES,        // x"00 01"

    /* KEYWORDS */
    TOKEN_KW_VOID,
    TOKEN_KW_INT,       // int
    TOKEN_KW_LONG,      // long
    TOKEN_KW_FLOAT,     // float
    TOKEN_KW_STRING,    // string
    TOKEN_KW_BOOL,      // bool 
    TOKEN_KW_DICT,      // dict
    TOKEN_KW_LIST,      // list
    TOKEN_KW_BYTES,     // bytes
    TOKEN_KW_HANDLE,    // handle
    TOKEN_KW_FUNC,      // func
    TOKEN_KW_IF,        // if
    TOKEN_KW_ELSE,      // else
    TOKEN_KW_WHILE,     // while
    TOKEN_KW_FOR,       // for
    TOKEN_KW_RETURN,    // return
    TOKEN_KW_BREAK,     // break
    TOKEN_KW_CONTINUE,  // continue
    TOKEN_KW_IMPORT,    // import
    TOKEN_KW_TRY,       // try
    TOKEN_KW_CATCH,     // catch
    TOKEN_KW_NULL,      // null

    /* OPERATORS & DELIMITERS */
    TOKEN_EQUALS,       // =
    TOKEN_DEQUALS,      // ==
    TOKEN_NOT,          // !
    TOKEN_NOT_EQUALS,   // !=
    TOKEN_AND,          // &  (bitwise and)
    TOKEN_LOGIC_AND,    // &&
    TOKEN_OR,           // |  (bitwise or)
    TOKEN_LOGIC_OR,     // ||
    TOKEN_XOR,          // ^  (bitwise xor)
    TOKEN_TILDE,        // ~  (bitwise not)
    TOKEN_SHL,          // << (shift left)
    TOKEN_SHR,          // >> (shift right)
    TOKEN_PLUS,         // +
    TOKEN_MINUS,        // -
    TOKEN_STAR,         // *
    TOKEN_SLASH,        // /
    TOKEN_PERCENT,      // %
    TOKEN_PLUS_EQUALS,  // +=
    TOKEN_MINUS_EQUALS, // -=
    TOKEN_STAR_EQUALS,  // *=
    TOKEN_SLASH_EQUALS, // /=
    TOKEN_PERCENT_EQUALS, // %=
    TOKEN_PLUS_PLUS,    // ++
    TOKEN_MINUS_MINUS,  // --
    TOKEN_SEMI,         // ;
    TOKEN_COLON,        // :
    TOKEN_LPAREN,       // (
    TOKEN_RPAREN,       // )
    TOKEN_LBRACE,       // {
    TOKEN_RBRACE,       // }
    TOKEN_LBRACKET,     // [
    TOKEN_RBRACKET,     // ]
    TOKEN_COMMA,        // ,
    TOKEN_DOT,          // .  (method call: obj.name(...))
    TOKEN_LT,           // <
    TOKEN_LTE,          // <= 
    TOKEN_GT,           // >
    TOKEN_GTE,          // >=
    TOKEN_EOF           // End of file
} token_type_t;

typedef struct TOKEN_STRUCT {
    token_type_t type;
    char *value;
} token_t;

/* -------------------- Public Functions -------------------- */

/**
 * @brief Allocate and initialize a new token.
 * @param list Pointer to head of allocation list (can be NULL if unlinked).
 * @param type Token type enum.
 * @param value String payload of the token (or NULL).
 * @return Pointer to newly allocated token_t.
 */
token_t *token_init(alloc_hdr_t **list, int type, char *value);

/**
 * @brief Free a token and its value payload.
 * @param list Pointer to head of allocation list (can be NULL).
 * @param token Pointer to token to free.
 */
void token_free(alloc_hdr_t **list, token_t *token);

/**
 * @brief Convert token type enum to human-readable string.
 * @param token_type Token type enum value.
 * @return Static string name of the token type.
 */
const char *token_to_str(int token_type);

#endif /* !TI_BUILD_TOKEN_H */

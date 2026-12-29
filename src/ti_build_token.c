#include "include/ti_build_token.h"
#include "include/tracked_memory.h"
#include <stdlib.h>

/* -------------------- Public Functions -------------------- */

/* Allocate and initialize a new token */
token_t *token_init(alloc_hdr_t **list, int type, char *value)
{
    token_t *token = tracked_calloc(list, 1, sizeof(struct TOKEN_STRUCT));
    if (!token) {
        return NULL;
    }
    token->type = type;
    token->value = value;
    return token;
}

/* Free a token and its value payload */
void token_free(alloc_hdr_t **list, token_t *token)
{
    if (!token) {
        return;
    }
    if (token->value) {
        tracked_free(list, token->value);
        token->value = NULL;
    }
    tracked_free(list, token);
}

/* Convert token type to human-readable string */
const char *token_to_str(int token_type)
{
    switch (token_type) {
    case TOKEN_ID:          return "ID";
    case TOKEN_INT:         return "INT";
    case TOKEN_FLOAT:       return "FLOAT";
    case TOKEN_STRING:      return "STRING";
    case TOKEN_BOOL:        return "BOOL";
    case TOKEN_BYTES:       return "BYTES";
    case TOKEN_KW_VOID:     return "VOID";
    case TOKEN_KW_INT:      return "'int'";
    case TOKEN_KW_LONG:     return "'long'";
    case TOKEN_KW_FLOAT:    return "'float'";
    case TOKEN_KW_STRING:   return "'string'";
    case TOKEN_KW_BOOL:     return "'bool'";
    case TOKEN_KW_DICT:     return "'dict'";
    case TOKEN_KW_LIST:     return "'list'";
    case TOKEN_KW_BYTES:    return "bytes";
    case TOKEN_KW_HANDLE:   return "'handle'";
    case TOKEN_KW_FUNC:     return "'func'";
    case TOKEN_KW_IF:       return "'if'";
    case TOKEN_KW_ELSE:     return "'else'";
    case TOKEN_KW_WHILE:    return "'while'";
    case TOKEN_KW_FOR:      return "'for'";
    case TOKEN_KW_RETURN:   return "'return'";
    case TOKEN_KW_BREAK:    return "'break'";
    case TOKEN_KW_CONTINUE: return "'continue'";
    case TOKEN_KW_IMPORT:   return "'import'";
    case TOKEN_KW_TRY:      return "'try'";
    case TOKEN_KW_CATCH:    return "'catch'";
    case TOKEN_KW_NULL:     return "'null'";
    case TOKEN_EQUALS:      return "'='";
    case TOKEN_DEQUALS:     return "'=='";
    case TOKEN_NOT:         return "'!'";
    case TOKEN_NOT_EQUALS:  return "'!='";
    case TOKEN_AND:         return "'&'";
    case TOKEN_LOGIC_AND:   return "'&&'";
    case TOKEN_OR:          return "'|'";
    case TOKEN_LOGIC_OR:    return "'||'";
    case TOKEN_XOR:         return "'^'";
    case TOKEN_TILDE:       return "'~'";
    case TOKEN_SHL:         return "'<<'";
    case TOKEN_SHR:         return "'>>'";
    case TOKEN_PLUS:        return "'+'";
    case TOKEN_MINUS:       return "'-'";
    case TOKEN_STAR:        return "'*'";
    case TOKEN_PERCENT:     return "'%'";
    case TOKEN_SLASH:       return "'/'";
    case TOKEN_PLUS_EQUALS: return "'+='";
    case TOKEN_MINUS_EQUALS: return "'-='";
    case TOKEN_STAR_EQUALS: return "'*='";
    case TOKEN_SLASH_EQUALS: return "'/='";
    case TOKEN_PERCENT_EQUALS: return "'%='";
    case TOKEN_PLUS_PLUS:   return "'++'";
    case TOKEN_MINUS_MINUS: return "'--'";
    case TOKEN_SEMI:        return "';'";
    case TOKEN_COLON:       return "':'";
    case TOKEN_LPAREN:      return "'('";
    case TOKEN_RPAREN:      return "')'";
    case TOKEN_LBRACE:      return "'{'";
    case TOKEN_RBRACE:      return "'}'";
    case TOKEN_LBRACKET:    return "'['";
    case TOKEN_RBRACKET:    return "']'";
    case TOKEN_COMMA:       return "','";
    case TOKEN_DOT:         return "'.'";
    case TOKEN_LT:          return "'<'";
    case TOKEN_LTE:         return "'<='";
    case TOKEN_GT:          return "'>'";
    case TOKEN_GTE:         return "'>='";
    case TOKEN_EOF:         return "EOF";
    default:                return "UNKNOWN";
    }
}

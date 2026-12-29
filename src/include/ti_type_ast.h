#ifndef TI_TYPE_AST_H
#define TI_TYPE_AST_H
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "ti_type.h"
#include "tracked_memory.h"
/* -------------------- AST Structure & Definitions -------------------- */

typedef struct AST_STRUCT {
  enum {
    /* LITERALS & IDENTIFIERS */
    AST_INT_LITERAL,          // 10
    AST_LONG_LITERAL,         // 5000000000 (does not fit an int)
    AST_FLOAT_LITERAL,        // 3.14
    AST_STRING_LITERAL,       // "hello"
    AST_BOOLEAN,              // bool 
    AST_DICT_LITERAL,         // { "key": 1 }
    AST_LIST_LITERAL,         // [1, 2, 3]
    AST_IDENTIFIER,           // x, my_var (variable/function reference)
    AST_BYTES_LITERAL,        // x"0x10, 0x20"
    AST_NULL,                 // null (no payload)

    /* EXPRESSIONS */
    AST_BINARY_EXPR,          // x + y, a == b
    AST_UNARY_EXPR,           // -x, !flag
    AST_FUNCTION_CALL,        // mylove("van anh")
    AST_ARRAY_ACCESS,         // arr[0]
    AST_METHOD_CALL,          // dev.read(), get_dev().info()
    AST_ATTRIBUTE,            // dev.baud, get_dev().port

    /* STATEMENTS */
    AST_COMPOUND,             // Block statement { ... }
    AST_IF_STATEMENT,         // if (cond) { ... } else { ... }
    AST_WHILE_STATEMENT,      // while (cond) { ... }
    AST_FOR_STATEMENT,        // for (init; cond; post) { ... }
    AST_TRY_STATEMENT,        // try { ... } catch (dict e) { ... }
    AST_RETURN_STATEMENT,     // return expr;
    AST_BREAK_STATEMENT,      // break;
    AST_CONTINUE_STATEMENT,   // continue;
    AST_IMPORT_STATEMENT,     // import machine; / import machine as m;
    AST_VARIABLE_DEFINITION,  // int x = 5;
    AST_FUNCTION_DEFINITION,  // int f() { ... }
    AST_PARAM,                // Function parameter: type param_name
    AST_ASSIGNMENT,           // x = 10

    AST_NOOP,

    /* ROOT / PROGRAM */
    AST_PROGRAM, 
  } type;                     // Node type tag
  int line;                   // Source line number where node was created

  union {
    /* LITERALS and IDENTIFIERS */
    int int_value;
    ti_long_t long_value;
    double float_value;
    bool bool_value;
    char *string_value;
    char *identifier; // Name of variable

    /* EXPRESSIONS */ 
    struct {
        enum {
          OP_ADD,             // +
          OP_SUB,             // -
          OP_MUL,             // *
          OP_DIV,             // /
          OP_MOD,             // %
          OP_DEQ,             // ==
          OP_NEQ,             // !=
          OP_LT,              // <
          OP_GT,              // >
          OP_LTE,             // <=
          OP_GTE,             // >=
          OP_LOGICAL_AND,     // &&
          OP_LOGICAL_OR,      // ||
          OP_BIT_AND,         // &  (int only)
          OP_BIT_OR,          // |  (int only)
          OP_BIT_XOR,         // ^  (int only)
          OP_SHL,             // << (int only)
          OP_SHR,             // >> (int only, arithmetic)
         } op;
        struct AST_STRUCT *left; 
        struct AST_STRUCT *right;
    } binary_expr;

    struct {
      enum {
        OP_NOT,   // !
        OP_NEG,   // - (unary minus)
        OP_POS,   // + (unary plus)
        OP_BNOT   // ~ (bitwise not)
      } op;
      struct AST_STRUCT *operand;
    } unary_expr;

    /* Subscript access: object[index], read (expression) or written (assignment target) */
    struct {
      struct AST_STRUCT *object;     // Container expression: everything parsed left of the '[' (s, s[0], f())
      struct AST_STRUCT *index_expr; // Index (list, bytes) or key (dict) expression
    } array_access;

    /* Dictionary Literal */
    struct {
      char **keys;                  // Array of raw C-strings for keys
      struct AST_STRUCT **values;   // Array of AST nodes for values
      int pair_count;               // Number of key-value pairs
    } dict_literal;

    /* List Literal */
    struct {
      struct AST_STRUCT **elements; // Array of element expression AST nodes
      int element_count;            // Number of elements
      val_type_t element_type;      // Declared element type from the definition (VAL_NULL = infer at runtime)
    } list_literal;

    /* Bytes literal */
    struct {
        uint8_t *data;              // Decoded bytes (NULL when length = 0)
        int length;                 // Number of bytes
    } bytes_literal;
    /* Variable definition statement */
    struct {
      val_type_t variable_type;
      val_type_t element_type;      // Element type when variable_type is VAL_LIST (VAL_NULL otherwise)
      char *variable_name;
      struct AST_STRUCT *value;     // Value (right hand side) of definition statement
      struct AST_STRUCT *size;      // Element count of 'list <type> name[size];' (NULL otherwise)
    } variable_definition;

    /* Function call */
    struct {
      char *func_name;              // Target function identifier name
      struct AST_STRUCT **args;     // Array of argument expression AST nodes
      int arg_count;                // Number of arguments passed
    } function_call;

    /* Method call: object.method(args); the evaluated object is passed as argument 0 (self) */
    struct {
      struct AST_STRUCT *object;    // Receiver expression (identifier, call, array access or method call)
      char *method;                 // Method name looked up in the receiver's type
      struct AST_STRUCT **args;     // Argument expression AST nodes (self not included)
      int arg_count;                // Number of arguments written in the call (self not included)
    } method_call;

    /* Attribute access: object.name, read (expression) or written (assignment target) */
    struct {
      struct AST_STRUCT *object;    // Receiver expression: everything parsed left of the '.'
      char *name;                   // Attribute name passed to the type's get_attr / set_attr
    } attribute;

    struct {
      val_type_t return_type;       // Declared function return data type
      val_type_t return_element_type; // Element type when return_type is VAL_LIST (VAL_NULL otherwise)
      char *func_name;              // Function identifier name
      int param_count;              // Number of declared parameters
      struct AST_STRUCT **params;   // Array of parameter AST nodes
      struct AST_STRUCT *body;      // Function body compound AST node
    } function_definition;

    /* Parameter */
    struct {
      val_type_t param_type;        // Expected parameter type (VAL_INT, VAL_STRING, etc.)
      val_type_t element_type;      // Element type when param_type is VAL_LIST (VAL_NULL otherwise)
      char *param_name;             // Parameter identifier name
    } param;

    /* Compound */ 
    struct {
      struct AST_STRUCT **statements; // Array of statement AST nodes
      int statement_count;            // Number of statements in compound block
    } compound;
  
    /* While statement */
    struct {
      struct AST_STRUCT *condition; // Point to expression node
      struct AST_STRUCT *body;      // Point to compound node
    } while_statement;

    /* For statement: for (init; condition; step) body; any of the three header parts may be NULL */
    struct {
      struct AST_STRUCT *init;      // Variable definition or assignment (NULL if omitted)
      struct AST_STRUCT *condition; // Expression (NULL means always true)
      struct AST_STRUCT *step;      // Assignment executed after each iteration (NULL if omitted)
      struct AST_STRUCT *body;      // Compound node
    } for_statement;

    /* Try statement: try { body } catch (error as error_name) { catch_body } */
    struct {
      struct AST_STRUCT *body;       // Compound run first
      char *error_name;              // Name of the catch variable, bound to the error handle in catch_body
      struct AST_STRUCT *catch_body; // Compound run only when body raised a runtime error
    } try_statement;

    struct {
      struct AST_STRUCT *condition; // Point to expression node
      struct AST_STRUCT *body;      // Point to compound or statement
      struct AST_STRUCT *else_body; // Point to compound, statement, or nested if (else if) - NULL if no else
    } if_statement;

    struct {
      struct AST_STRUCT *target;    // Target AST node (identifier or array index)
      struct AST_STRUCT *value;     // Expression to assign
    } assignment;

    struct {
      struct AST_STRUCT *value;     // Expression node to return (NULL if void return)
    } return_statement;

    /* Import statement: import <module_name> [as <alias>]; */
    struct {
      char *module_name;            // Registered module to bind ("machine")
      char *alias;                  // Variable name after 'as' (NULL: the variable is named module_name)
    } import_statement;

  } value;
} ast_t;  // Abstract syntax tree

/* -------------------- Public Functions -------------------- */

/**
 * @brief Allocate and initialize an AST node with the given type and source line.
 * @param list Pointer to head of allocation list (can be NULL if unlinked).
 * @param type Node type enum.
 * @param line Source line number.
 * @return Pointer to newly allocated ast_t.
 */
ast_t *ast_init(alloc_hdr_t **list, int type, int line);

/**
 * @brief Recursively free an AST node and all its children.
 * @param ast Root AST node to free.
 */
void ast_free(ast_t *ast);

/**
 * @brief Deep-copy an expression AST node (used to reuse an assignment target as an operand).
 * Supports identifiers, int/float/string/bool literals, binary/unary expressions, array accesses,
 * function calls, method calls and attribute accesses; any other node kind is not cloneable.
 * @param list Pointer to head of allocation list (can be NULL if unlinked).
 * @param ast Node to copy.
 * @return Newly allocated copy owning all its children, or NULL if unsupported or out of memory.
 */
ast_t *ast_clone(alloc_hdr_t **list, const ast_t *ast);

#endif /* !TI_TYPE_AST_H */

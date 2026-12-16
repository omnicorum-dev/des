/* des - v0.2.0 - A small data format, with a parser and a writer in one header

   # Quick Example

      ```c
      // main.c
      #define DES_IMPLEMENTATION
      #include "des.h"

      int main(void) {
          const char *text = "name = \"John Doe\", window = { width = 1280 }";

          Des_Heap  heap = {0};
          Des_Error err  = {0};
          Des_Node *root = des_parse(text, des_heap_allocator(&heap), &err);

          int64_t width = 0;
          if (!root || !des_get_long(root, &width, "window.width", &err)) {
              printf("%d:%d: %s\n", err.line, err.column, err.message);
              des_heap_free(&heap);
              return 1;
          }
          printf("width: %lld\n", (long long)width);

          des_heap_free(&heap);
          return 0;
      }
      ```

   # The Format

      ```
      # This is a comment
      name  = "John Doe",     # string, with \" \\ \n \r \t escapes
      lives = 3,              # long, 64-bit signed
      color = 0xFF8800,       # also a long
      speed = 4.5,            # double, needs a digit on both sides of the dot
      alive = true,           # boolean
      window = { width = 1280, height = 720 },
      mixed  = [1, "two", { three = 3 }, [4, 5]],
      ```

      Commas are required between items, and allowed after the last one. If a
      key is repeated, lookups find the last one.

      ```
      object     := (assignment (',' assignment)* ','?)?
      assignment := 'const'? IDENTIFIER '=' value
      value      := expression | block | array
      block      := '{' object '}'
      array      := '[' (value (',' value)* ','?)? ']'

      expression := term (('+' | '-') term)*
      term       := operand (('*' | '/' | '%') operand)*
      operand    := STRING | LONG | DOUBLE | BOOLEAN | path
                  | '-' operand | '(' expression ')'
      path       := ('^' | '$' | IDENTIFIER) ('.' ('^' | KEY_OR_INDEX))*
      ```

   # Expressions

      ```
      const tile = 32,             # only visible inside this file
      difficulty = 2,
      player = {
          hp    = 100 / $.difficulty,      # $ is the root
          spawn = [$.tile * 4, hp + 1],    # hp is player.hp
          name  = "player" + suffix,       # order doesn't matter
          suffix = "_1",
      },
      boss = { hp = ^.player.hp * 10 },    # ^ goes up a level
      ```

      Names are paths, the same as in des_find(). They start from the object the
      expression is in. Inside an array, that's the object around the array, so
      hp above works without a ^. Outer objects aren't searched: use ^ or $.

      Everything is worked out before des_parse() returns. The tree you get back
      has only plain values in it, so a mistake in any expression is a parse
      error, with a line and column.

      - Paths must lead to a single value, not to an object or an array.
      - Two longs make a long, so 7 / 2 is 3. If either is a double, so is the
        result. % needs two longs. Overflow and dividing by 0 are errors.
      - + also joins strings, up to DES_MAX_JOINED_LEN bytes.
      - const entries are removed from the tree at the end, so C code can't see
        them. They can hold objects and arrays too. const is still allowed as an
        ordinary key.
      - Forward references can be chained up to DES_MAX_DEPTH deep.
      - [1 -2] is one item, -1. Don't forget the comma.

   # Reading

      Look things up by path. Array items are numbered from 0:

         const char *host;
         des_get_string(root, &host, "servers.0.host", &err);

      Paths start from the node you pass in, and ^ goes up to its parent. An
      array counts as a level, so from servers.0, this reads servers.1.host:

         des_get_string(server, &host, "^.1.host", &err);

      A path can also start with $, which is the root, whatever node you pass:

         des_get_long(server, &port, "$.default_port", &err);

      Or walk the tree using the links in each Des_Node:

         for (const Des_Node *n = node->first_child; n; n = n->next)

      des_get_double() also accepts longs. The others never convert.

   # Overrides

      des_parse_with() replaces values before expressions are worked out, so
      everything that depends on them changes too. Use it for command line
      options, or for a slider in a debug menu:

         Des_Override o = {"difficulty", DES_LONG, {.integer = 3}};
         root = des_parse_with(text, &o, 1, allocator, &err);

      The path has to lead to a single value that's already in the text. The new
      value can have a different type.

   # Memory

      All memory comes from the Des_Allocator you pass to des_parse(), and des
      never frees any of it. Des_Heap is a ready-made one that uses malloc. To
      use your own arena, wrap it in a function:

         void *my_alloc(void *ctx, size_t size, size_t alignment);
         Des_Allocator allocator = {my_alloc, &my_arena};

      Nodes and strings are valid until that memory is freed. The source text
      isn't needed after des_parse() returns.

   # Errors

      Functions that take a Des_Error * fill it in when they fail, and leave it
      alone when they succeed. So you can make several calls and then check
      err.type once, as long as err started as {0}. Pass NULL to ignore errors.

      err.line and err.column are 0 if the error has no place in the text.

   # Writing

      Output goes to a callback, so it can end up in a file, a buffer, or
      anywhere else. Keys are required in objects, and must be NULL in arrays.

      ```c
      bool write_file(void *ctx, const char *data, size_t len) {
          return fwrite(data, 1, len, (FILE *)ctx) == len;
      }

      bool save(FILE *file) {
          Des_Writer w = des_writer(write_file, file);
          des_push_string(&w, "name", "Ada");
          des_begin_array(&w, "scores");
              des_push_long(&w, NULL, 10);
              des_push_long(&w, NULL, 20);
          des_end_array(&w);
          return des_finish(&w); // if this is false, see w.error
      }
      ```

      des_write_node() writes out a parsed tree. It writes the results of
      expressions, not the expressions, and comments and consts aren't kept. So
      don't use it to save over a file that someone wrote by hand.

   # Macros

      Define these before including des.h:

      - DES_IMPLEMENTATION - Include the function bodies, not just the
        declarations. Do this in exactly one .c file, before anything else in
        that file includes des.h.
      - DES_STATIC - Make every function static, and include the bodies. Use
        this instead of DES_IMPLEMENTATION to keep des private to one file.
      - DESDEF - Replace what goes in front of each public function. If you
        define this, DES_STATIC does nothing.
*/

#ifndef DES_H
#define DES_H

#include <errno.h>
#include <math.h>
#include <stdalign.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef DESDEF
#ifdef DES_STATIC
#define DESDEF static inline
#define DES_IMPLEMENTATION
#else
#define DESDEF extern
#endif
#endif

#define DES_MAX_DEPTH 256

// Joining strings can double their length on every line of a file, so there has
// to be a limit. Strings that are written out in full can be any length.
#define DES_MAX_JOINED_LEN 65536

typedef enum {
    DES_TOK_ID,
    DES_TOK_PATH, // a name with a '.', '^' or '$' in it
    DES_TOK_STRING,
    DES_TOK_LONG, // never negative, the '-' is a separate token
    DES_TOK_DOUBLE,
    DES_TOK_BOOL,
    DES_TOK_EQUALS,
    DES_TOK_COMMA,
    DES_TOK_LBRACE,
    DES_TOK_RBRACE,
    DES_TOK_LBRACKET,
    DES_TOK_RBRACKET,
    DES_TOK_LPAREN,
    DES_TOK_RPAREN,
    DES_TOK_PLUS,
    DES_TOK_MINUS,
    DES_TOK_STAR,
    DES_TOK_SLASH,
    DES_TOK_PERCENT,
    DES_TOK_EOF,
    DES_TOK_ERROR,
    DES_Token_Kind_Count,
} Des_Token_Kind;

typedef struct {
    Des_Token_Kind kind;
    const char    *start;
    size_t         len;
} Des_Token;

typedef struct {
    const char *cur;
} Des_Lexer;

typedef struct {
    void *blocks;
} Des_Heap;

typedef struct {
    void *(*alloc)(void *ctx, size_t size, size_t alignment);
    void *ctx;
} Des_Allocator;

typedef enum {
    DES_ERROR_NONE = 0,
    DES_ERROR_INVALID_ARGUMENT, // a required pointer was NULL
    DES_ERROR_OUT_OF_MEMORY,    // the allocator returned NULL

    // Parsing
    DES_ERROR_INVALID_TOKEN,    // text that isn't a token, like @ or 12abc
    DES_ERROR_UNEXPECTED_TOKEN, // a valid token in the wrong place
    DES_ERROR_UNEXPECTED_EOF,   // the text ended too early
    DES_ERROR_OUT_OF_RANGE,     // a number or joined string that's too big
    DES_ERROR_DIVIDE_BY_ZERO,
    DES_ERROR_CYCLE, // an expression that depends on itself

    // Parsing and writing
    DES_ERROR_TOO_DEEP, // nested past DES_MAX_DEPTH

    // Lookups and expressions
    DES_ERROR_INVALID_PATH, // a malformed path, like "a..b"
    DES_ERROR_NOT_FOUND,    // no such key or index
    DES_ERROR_WRONG_TYPE,   // it exists, but has a type that can't be used here

    // Writing and overrides
    DES_ERROR_WRITE_FAILED,   // the write callback returned false
    DES_ERROR_INVALID_KEY,    // missing, malformed, or used inside an array
    DES_ERROR_INVALID_VALUE,  // a NULL string, infinity or NaN
    DES_ERROR_MISMATCHED_END, // begin and end calls don't line up
} Des_Error_Type;

// Every function that takes a Des_Error * fills it in on failure and leaves it
// alone on success. It can always be NULL.
typedef struct {
    Des_Error_Type type;
    int            line; // 1-based, or 0 if there's no place in the text
    int            column;
    char           message[256];
} Des_Error;

typedef struct Des_Node Des_Node;

typedef struct {
    Des_Lexer       l;
    Des_Token       t;
    const char     *t_pos; // where t starts, and its line and column
    int             line;
    int             column;
    int             depth;
    const Des_Node *scope; // where names start from, or NULL on the first pass
    Des_Allocator   allocator;
    Des_Error      *error;
} Des_Parser;

typedef enum {
    DES_STRING,
    DES_LONG,
    DES_DOUBLE,
    DES_BOOLEAN,
    DES_OBJECT,
    DES_ARRAY,
} Des_Value_Type;

typedef union {
    const char *string;
    int64_t     integer;
    double      real;
    bool        boolean;
} Des_Data;

struct Des_Node {
    Des_Value_Type type;
    int            line; // where the value starts, or 0 for the root
    int            column;
    bool           is_hex;   // a long that was written like 0xFF
    bool           is_const; // only used while parsing
    const char    *key;
    Des_Node      *parent;
    Des_Node      *prev;
    Des_Node      *next;
    Des_Node      *first_child;
    Des_Node      *last_child;
    size_t         child_count;
    Des_Data       as;
};

typedef struct {
    const char    *path; // from the root, like "player.speed"
    Des_Value_Type type; // anything but DES_OBJECT and DES_ARRAY
    Des_Data       as;
} Des_Override;

DESDEF Des_Token des_next_token(Des_Lexer *l);

DESDEF Des_Allocator des_heap_allocator(Des_Heap *heap);
DESDEF void          des_heap_free(Des_Heap *heap);

DESDEF Des_Node *des_parse(
    const char *src, Des_Allocator allocator, Des_Error *error);

// Like des_parse, but replaces some of the values before working out the
// expressions. The overrides aren't needed after this returns.
DESDEF Des_Node *des_parse_with(const char *src,
    const Des_Override                     *overrides,
    size_t                                  override_count,
    Des_Allocator                           allocator,
    Des_Error                              *error);

DESDEF const char *des_type_name(Des_Value_Type type);

DESDEF const Des_Node *des_find(
    const Des_Node *node, const char *path, Des_Error *error);

DESDEF bool des_get_string(
    const Des_Node *node, const char **out, const char *path, Des_Error *error);
DESDEF bool des_get_long(
    const Des_Node *node, int64_t *out, const char *path, Des_Error *error);
DESDEF bool des_get_double(
    const Des_Node *node, double *out, const char *path, Des_Error *error);
DESDEF bool des_get_bool(
    const Des_Node *node, bool *out, const char *path, Des_Error *error);

typedef bool (*Des_Write_Fn)(void *ctx, const char *data, size_t len);

typedef struct {
    Des_Write_Fn write;
    void        *ctx;
    Des_Error    error; // the first thing that went wrong
    int          depth;
    bool         in_array[DES_MAX_DEPTH + 1];
} Des_Writer;

DESDEF Des_Writer des_writer(Des_Write_Fn write, void *ctx);

// Keys are required inside objects, and must be NULL inside arrays.
DESDEF void des_begin_object(Des_Writer *w, const char *key);
DESDEF void des_end_object(Des_Writer *w);
DESDEF void des_begin_array(Des_Writer *w, const char *key);
DESDEF void des_end_array(Des_Writer *w);
DESDEF void des_push_string(Des_Writer *w, const char *key, const char *value);
DESDEF void des_push_long(Des_Writer *w, const char *key, int64_t value);
DESDEF void des_push_hex(Des_Writer *w, const char *key, int64_t value);
DESDEF void des_push_double(Des_Writer *w, const char *key, double value);
DESDEF void des_push_bool(Des_Writer *w, const char *key, bool value);

// Writes a parsed node, its key and everything inside it. For the root, writes
// just its contents.
DESDEF void des_write_node(Des_Writer *w, const Des_Node *node);

// Call this last. Returns false if anything failed; see w->error.
DESDEF bool des_finish(Des_Writer *w);

#ifdef DES_IMPLEMENTATION

// Always returns false, so callers can write: return des_set_error(...);
static bool des_set_error(
    Des_Error *error, Des_Error_Type type, const char *format, ...) {
    if (!error) return false;
    error->type   = type;
    error->line   = 0;
    error->column = 0;

    va_list args;
    va_start(args, format);
    vsnprintf(error->message, sizeof error->message, format, args);
    va_end(args);
    return false;
}

// Always returns false, like des_set_error.
static bool des_set_location(Des_Error *error, int line, int column) {
    if (!error) return false;
    error->line   = line;
    error->column = column;
    return false;
}

static bool des_is_digit(char c) { return c >= '0' && c <= '9'; }
static bool des_is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool des_is_ident_char(char c) {
    return des_is_ident_start(c) || des_is_digit(c);
}
static bool des_token_is(Des_Token t, const char *word) {
    return t.len == strlen(word) && memcmp(t.start, word, t.len) == 0;
}

static bool des_skip_digits(Des_Lexer *l) {
    const char *start = l->cur;
    while (des_is_digit(*l->cur)) l->cur++;
    return l->cur > start;
}

static bool des_is_hex_digit(char c) {
    return des_is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool des_is_hex_prefix(const char *text) {
    return text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
}

static bool des_is_escape(char c) {
    return c == '"' || c == '\\' || c == 'n' || c == 'r' || c == 't';
}

static void des_skip_space(Des_Lexer *l) {
    while (true) {
        while (*l->cur == ' ' || *l->cur == '\t' || *l->cur == '\r' ||
               *l->cur == '\n')
            l->cur++;
        if (*l->cur != '#') return;
        while (*l->cur != '\0' && *l->cur != '\n') l->cur++;
    }
}

// Scans an identifier, or a whole path. Doing it here is what makes m.0.1 work,
// since 0.1 would be a double if it was scanned separately.
static Des_Token des_scan_name(Des_Lexer *l) {
    Des_Token t  = {DES_TOK_ID, l->cur, 0};
    bool      ok = true;

    while (true) {
        const char *part = l->cur;
        while (des_is_ident_char(*l->cur)) l->cur++;

        if (l->cur == part) {
            ok     = *part == '^' || (*part == '$' && part == t.start);
            t.kind = DES_TOK_PATH;
            if (ok) l->cur++;
        }
        if (!ok || *l->cur != '.') break;
        t.kind = DES_TOK_PATH;
        l->cur++;
    }

    // Take in the rest of something like a..b or ^x, for the error message.
    while (des_is_ident_char(*l->cur) || *l->cur == '.' || *l->cur == '^' ||
           *l->cur == '$') {
        ok = false;
        l->cur++;
    }

    t.len = (size_t)(l->cur - t.start);
    if (!ok)
        t.kind = DES_TOK_ERROR;
    else if (des_token_is(t, "true") || des_token_is(t, "false"))
        t.kind = DES_TOK_BOOL;
    return t;
}

static Des_Token des_scan_number(Des_Lexer *l) {
    Des_Token t = {DES_TOK_LONG, l->cur, 0};

    if (*l->cur == '-') l->cur++;

    if (des_is_hex_prefix(l->cur)) {
        l->cur += 2;
        const char *digits = l->cur;
        while (des_is_hex_digit(*l->cur)) l->cur++;
        if (l->cur == digits || des_is_ident_char(*l->cur) || *l->cur == '.')
            t.kind = DES_TOK_ERROR;
        t.len = (size_t)(l->cur - t.start);
        return t;
    }

    bool ok = des_skip_digits(l);

    if (ok && *l->cur == '.') {
        t.kind = DES_TOK_DOUBLE;
        l->cur++;
        ok = des_skip_digits(l);
    }

    if (ok && (*l->cur == 'e' || *l->cur == 'E')) {
        t.kind = DES_TOK_DOUBLE;
        l->cur++;
        if (*l->cur == '+' || *l->cur == '-') l->cur++;
        ok = des_skip_digits(l);
    }

    if (!ok || des_is_ident_char(*l->cur) || *l->cur == '.')
        t.kind = DES_TOK_ERROR;

    t.len = (size_t)(l->cur - t.start);
    return t;
}

static Des_Token des_scan_string(Des_Lexer *l) {
    Des_Token t = {DES_TOK_ERROR, l->cur, 0};
    l->cur++;
    while (*l->cur != '"' && *l->cur != '\0' && *l->cur != '\n') {
        if (*l->cur == '\\') {
            l->cur++;
            if (!des_is_escape(*l->cur)) break;
        }
        l->cur++;
    }

    if (*l->cur == '"') {
        t.kind = DES_TOK_STRING;
        l->cur++;
    }
    t.len = (size_t)(l->cur - t.start);
    return t;
}

DESDEF Des_Token des_next_token(Des_Lexer *l) {
    des_skip_space(l);

    if (des_is_ident_start(*l->cur) || *l->cur == '^' || *l->cur == '$')
        return des_scan_name(l);

    if (des_is_digit(*l->cur)) return des_scan_number(l);

    if (*l->cur == '"') return des_scan_string(l);

    Des_Token t = {DES_TOK_ERROR, l->cur, 1};

    switch (*l->cur) {
    case '\0':
        t.kind = DES_TOK_EOF;
        t.len  = 0;
        return t;
    case '=': t.kind = DES_TOK_EQUALS; break;
    case ',': t.kind = DES_TOK_COMMA; break;
    case '{': t.kind = DES_TOK_LBRACE; break;
    case '}': t.kind = DES_TOK_RBRACE; break;
    case '[': t.kind = DES_TOK_LBRACKET; break;
    case ']': t.kind = DES_TOK_RBRACKET; break;
    case '(': t.kind = DES_TOK_LPAREN; break;
    case ')': t.kind = DES_TOK_RPAREN; break;
    case '+': t.kind = DES_TOK_PLUS; break;
    case '-': t.kind = DES_TOK_MINUS; break;
    case '*': t.kind = DES_TOK_STAR; break;
    case '/': t.kind = DES_TOK_SLASH; break;
    case '%': t.kind = DES_TOK_PERCENT; break;
    }

    l->cur++;
    return t;
}

// The type of an expression that hasn't been worked out yet. These are only in
// the tree while it's being parsed. as.string is where the expression starts in
// the text, or NULL while it's being worked out.
#define DES_UNKNOWN ((Des_Value_Type)(DES_ARRAY + 1))

DESDEF const char *des_type_name(Des_Value_Type type) {
    switch (type) {
    case DES_STRING:  return "string";
    case DES_LONG:    return "long";
    case DES_DOUBLE:  return "double";
    case DES_BOOLEAN: return "boolean";
    case DES_OBJECT:  return "object";
    case DES_ARRAY:   return "array";
    }
    return type == DES_UNKNOWN ? "expression" : "unknown";
}

static const Des_Node *des_find_key(
    const Des_Node *obj, const char *key, size_t len) {
    for (const Des_Node *n = obj->last_child; n; n = n->prev) {
        if (strlen(n->key) == len && memcmp(n->key, key, len) == 0) return n;
    }
    return NULL;
}

static bool des_is_index(const char *text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (!des_is_digit(text[i])) return false;
    }
    return len > 0;
}

static const Des_Node *des_find_index(
    const Des_Node *arr, const char *text, size_t len) {
    size_t index = 0;
    for (size_t i = 0; i < len; i++) {
        index = index * 10 + (size_t)(text[i] - '0');
        if (index >= arr->child_count) return NULL;
    }

    const Des_Node *n = arr->first_child;
    while (index-- > 0) n = n->next;
    return n;
}

static const Des_Node *des_find_path(
    const Des_Node *node, const char *path, size_t path_len, Des_Error *error) {
    const char *end = path + path_len;
    const char *key = path; // the part of the path we're looking up
    while (true) {
        size_t len = 0;
        while (key + len < end && key[len] != '.') len++;
        int so_far = (int)(key - path) + (int)len; // for error messages

        if (len == 0) {
            des_set_error(error,
                DES_ERROR_INVALID_PATH,
                "'%.*s' has an empty part",
                (int)path_len,
                path);
            return NULL;
        }

        if (len == 1 && key[0] == '$' && key == path) {
            while (node->parent) node = node->parent;
        } else if (len == 1 && key[0] == '^') {
            if (!node->parent) {
                des_set_error(error,
                    DES_ERROR_NOT_FOUND,
                    "'%.*s' goes above the root",
                    so_far,
                    path);
                return NULL;
            }
            node = node->parent;
        } else if (node->type == DES_OBJECT ||
                   (node->type == DES_ARRAY && des_is_index(key, len))) {
            const Des_Node *child = node->type == DES_OBJECT
                                        ? des_find_key(node, key, len)
                                        : des_find_index(node, key, len);
            if (!child) {
                des_set_error(error,
                    DES_ERROR_NOT_FOUND,
                    "'%.*s' was not found",
                    so_far,
                    path);
                des_set_location(error, node->line, node->column);
                return NULL;
            }
            node = child;
        } else {
            des_set_error(error,
                DES_ERROR_WRONG_TYPE,
                "can't look up '%.*s', because its parent has type %s",
                so_far,
                path,
                des_type_name(node->type));
            des_set_location(error, node->line, node->column);
            return NULL;
        }

        key += len;
        if (key == end) return node;
        key++; // skip the '.'
    }
}

DESDEF const Des_Node *des_find(
    const Des_Node *node, const char *path, Des_Error *error) {
    if (!node || !path) {
        des_set_error(error,
            DES_ERROR_INVALID_ARGUMENT,
            node ? "path is NULL" : "node is NULL");
        return NULL;
    }
    return des_find_path(node, path, strlen(path), error);
}

static void *des_alloc(Des_Parser *p, size_t size, size_t alignment) {
    void *ptr = p->allocator.alloc(p->allocator.ctx, size, alignment);
    if (!ptr) des_set_error(p->error, DES_ERROR_OUT_OF_MEMORY, "out of memory");
    return ptr;
}

static char *des_copy_text(Des_Parser *p, const char *start, size_t len) {
    char *s = (char *)des_alloc(p, len + 1, 1);
    if (!s) return NULL;
    memcpy(s, start, len);
    s[len] = '\0';
    return s;
}

static char *des_copy_string(Des_Parser *p, Des_Token t) {
    char *s = des_copy_text(p, t.start + 1, t.len - 2);
    if (!s) return NULL;
    char *out = s;
    for (const char *in = s; *in != '\0'; in++) {
        char c = *in;
        if (c == '\\') {
            c = *++in;
            if (c == 'n')
                c = '\n';
            else if (c == 'r')
                c = '\r';
            else if (c == 't')
                c = '\t';
        }
        *out++ = c;
    }
    *out = '\0';
    return s;
}

static Des_Node *des_add_node(Des_Parser *p, Des_Node *parent) {
    Des_Node *n = (Des_Node *)des_alloc(p, sizeof(*n), alignof(Des_Node));
    if (!n) return NULL;
    memset(n, 0, sizeof(*n));
    if (!parent) return n;

    n->parent = parent;
    n->prev   = parent->last_child;
    if (n->prev)
        n->prev->next = n;
    else
        parent->first_child = n;
    parent->last_child = n;
    parent->child_count++;
    return n;
}

static void des_advance(Des_Parser *p) {
    p->t = des_next_token(&p->l);
    for (; p->t_pos < p->t.start; p->t_pos++) {
        if (*p->t_pos == '\n') {
            p->line++;
            p->column = 1;
        } else {
            p->column++;
        }
    }
}

static bool des_fail_expected(const Des_Parser *p, const char *expected) {
    int         len  = (int)p->t.len;
    const char *text = p->t.start;

    if (p->t.kind == DES_TOK_ERROR)
        des_set_error(p->error,
            DES_ERROR_INVALID_TOKEN,
            "invalid token: %.*s",
            len,
            text);
    else if (p->t.kind == DES_TOK_EOF)
        des_set_error(p->error,
            DES_ERROR_UNEXPECTED_EOF,
            "expected %s, but got EOF",
            expected);
    else
        des_set_error(p->error,
            DES_ERROR_UNEXPECTED_TOKEN,
            "expected %s, but found %.*s",
            expected,
            len,
            text);
    return des_set_location(p->error, p->line, p->column);
}

static bool des_fail_too_deep(const Des_Parser *p) {
    des_set_error(p->error,
        DES_ERROR_TOO_DEEP,
        p->scope ? "expression needs more than %d steps to work out"
                 : "nested more than %d levels deep",
        DES_MAX_DEPTH);
    return des_set_location(p->error, p->line, p->column);
}

static bool des_fail_out_of_range(const Des_Parser *p) {
    des_set_error(p->error,
        DES_ERROR_OUT_OF_RANGE,
        "number is too big: %.*s",
        (int)p->t.len,
        p->t.start);
    return des_set_location(p->error, p->line, p->column);
}

typedef struct {
    Des_Value_Type type;
    bool           is_hex;
    Des_Data       as;
} Des_Value;

static void des_set_value(Des_Node *n, Des_Value v) {
    n->type   = v.type;
    n->is_hex = v.is_hex;
    n->as     = v.as;
}

static bool des_fail_result(const Des_Parser *p) {
    des_set_error(p->error,
        DES_ERROR_OUT_OF_RANGE,
        "the result of '%.*s' is too big",
        (int)p->t.len,
        p->t.start);
    return des_set_location(p->error, p->line, p->column);
}

static bool des_fail_divide_by_zero(const Des_Parser *p) {
    des_set_error(p->error, DES_ERROR_DIVIDE_BY_ZERO, "can't divide by zero");
    return des_set_location(p->error, p->line, p->column);
}

// In these, op is the parser as it was when the operator was the current token.
// The checks come first because signed overflow is undefined behavior.
static bool des_apply_long(const Des_Parser *op, int64_t *left, int64_t b) {
    int64_t a        = *left;
    bool    overflow = false;

    switch (op->t.kind) {
    case DES_TOK_PLUS:
        overflow = b > 0 ? a > INT64_MAX - b : a < INT64_MIN - b;
        if (!overflow) *left = a + b;
        break;
    case DES_TOK_MINUS:
        overflow = b > 0 ? a < INT64_MIN + b : a > INT64_MAX + b;
        if (!overflow) *left = a - b;
        break;
    case DES_TOK_STAR:
        if (a > 0)
            overflow = b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
        else if (b != 0)
            overflow = b > 0 ? a < INT64_MIN / b : a < INT64_MAX / b;
        if (!overflow) *left = a * b;
        break;
    default: // '/' or '%'
        if (b == 0) return des_fail_divide_by_zero(op);
        if (op->t.kind == DES_TOK_PERCENT) {
            *left = b == -1 ? 0 : a % b; // INT64_MIN % -1 can crash
        } else {
            overflow = a == INT64_MIN && b == -1;
            if (!overflow) *left = a / b;
        }
        break;
    }
    return overflow ? des_fail_result(op) : true;
}

static bool des_apply_double(const Des_Parser *op, double *left, double b) {
    switch (op->t.kind) {
    case DES_TOK_PLUS:  *left += b; break;
    case DES_TOK_MINUS: *left -= b; break;
    case DES_TOK_STAR:  *left *= b; break;
    default:
        if (b == 0) return des_fail_divide_by_zero(op);
        *left /= b;
        break;
    }
    return isfinite(*left) ? true : des_fail_result(op);
}

static bool des_join_strings(Des_Parser *op, const char **left, const char *b) {
    size_t a_len = strlen(*left);
    size_t b_len = strlen(b);
    if (a_len > DES_MAX_JOINED_LEN || b_len > DES_MAX_JOINED_LEN - a_len)
        return des_fail_result(op);

    char *s = (char *)des_alloc(op, a_len + b_len + 1, 1);
    if (!s) return false;
    memcpy(s, *left, a_len);
    memcpy(s + a_len, b, b_len + 1);
    *left = s;
    return true;
}

static double des_to_double(Des_Value v) {
    return v.type == DES_LONG ? (double)v.as.integer : v.as.real;
}

static bool des_apply(Des_Parser *op, Des_Value *left, Des_Value right) {
    Des_Token_Kind kind = op->t.kind;

    left->is_hex = false;
    if (left->type == DES_UNKNOWN || right.type == DES_UNKNOWN) {
        left->type = DES_UNKNOWN;
        return true;
    }

    if (left->type == DES_LONG && right.type == DES_LONG)
        return des_apply_long(op, &left->as.integer, right.as.integer);

    if (left->type == DES_STRING && right.type == DES_STRING &&
        kind == DES_TOK_PLUS)
        return des_join_strings(op, &left->as.string, right.as.string);

    bool are_numbers = (left->type == DES_LONG || left->type == DES_DOUBLE) &&
                       (right.type == DES_LONG || right.type == DES_DOUBLE);
    if (are_numbers && kind != DES_TOK_PERCENT) {
        left->as.real = des_to_double(*left);
        left->type    = DES_DOUBLE;
        return des_apply_double(op, &left->as.real, des_to_double(right));
    }

    des_set_error(op->error,
        DES_ERROR_WRONG_TYPE,
        "can't use '%.*s' on a %s and a %s",
        (int)op->t.len,
        op->t.start,
        des_type_name(left->type),
        des_type_name(right.type));
    return des_set_location(op->error, op->line, op->column);
}

static bool des_negate(const Des_Parser *op, Des_Value *v) {
    v->is_hex = false;
    if (v->type == DES_UNKNOWN) return true;
    if (v->type == DES_DOUBLE) {
        v->as.real = -v->as.real;
        return true;
    }
    if (v->type == DES_LONG) {
        if (v->as.integer == INT64_MIN) return des_fail_result(op);
        v->as.integer = -v->as.integer;
        return true;
    }
    des_set_error(op->error,
        DES_ERROR_WRONG_TYPE,
        "can't use '-' on a %s",
        des_type_name(v->type));
    return des_set_location(op->error, op->line, op->column);
}

static bool des_evaluate(const Des_Parser *p, Des_Node *n);

// Looks up the path in the current token.
static bool des_parse_reference(const Des_Parser *p, Des_Value *out) {
    if (!p->scope) { // not everything has been parsed yet
        out->type = DES_UNKNOWN;
        return true;
    }

    const char     *path = p->t.start;
    int             len  = (int)p->t.len;
    const Des_Node *n    = des_find_path(p->scope, path, p->t.len, p->error);
    if (!n) return des_set_location(p->error, p->line, p->column);

    if (n->type == DES_UNKNOWN) {
        if (!n->as.string) {
            des_set_error(p->error,
                DES_ERROR_CYCLE,
                "'%.*s' depends on itself",
                len,
                path);
            return des_set_location(p->error, p->line, p->column);
        }
        // The tree is still ours to change. Only lookups treat it as const.
        if (!des_evaluate(p, (Des_Node *)n)) return false;
    }

    if (n->type == DES_OBJECT || n->type == DES_ARRAY) {
        des_set_error(p->error,
            DES_ERROR_WRONG_TYPE,
            "'%.*s' is an %s, but expressions can only use single values",
            len,
            path,
            des_type_name(n->type));
        return des_set_location(p->error, p->line, p->column);
    }

    out->type   = n->type;
    out->is_hex = n->is_hex;
    out->as     = n->as;
    return true;
}

static bool des_parse_expression(
    Des_Parser *p, int min_precedence, Des_Value *out);

static bool des_parse_operand(Des_Parser *p, Des_Value *out) {
    memset(out, 0, sizeof *out);

    // Scan -5 as one number, since INT64_MIN doesn't fit without its '-'.
    if (p->t.kind == DES_TOK_MINUS && des_is_digit(p->t.start[1])) {
        p->l.cur = p->t.start;
        p->t     = des_scan_number(&p->l);
    }

    switch (p->t.kind) {
    case DES_TOK_STRING:
        out->type      = DES_STRING;
        out->as.string = des_copy_string(p, p->t);
        if (!out->as.string) return false;
        break;
    case DES_TOK_LONG:
        errno           = 0;
        out->type       = DES_LONG;
        out->is_hex     = des_is_hex_prefix(p->t.start + (*p->t.start == '-'));
        out->as.integer = strtoll(p->t.start, NULL, out->is_hex ? 16 : 10);
        if (errno == ERANGE) return des_fail_out_of_range(p);
        break;
    case DES_TOK_DOUBLE:
        out->type    = DES_DOUBLE;
        out->as.real = strtod(p->t.start, NULL);
        if (isinf(out->as.real)) return des_fail_out_of_range(p);
        break;
    case DES_TOK_BOOL:
        out->type       = DES_BOOLEAN;
        out->as.boolean = des_token_is(p->t, "true");
        break;
    case DES_TOK_ID:
    case DES_TOK_PATH:
        if (!des_parse_reference(p, out)) return false;
        break;
    case DES_TOK_MINUS: {
        if (p->depth == DES_MAX_DEPTH) return des_fail_too_deep(p);
        Des_Parser op = *p;
        p->depth++;
        des_advance(p);
        if (!des_parse_operand(p, out)) return false;
        p->depth--;
        return des_negate(&op, out);
    }
    case DES_TOK_LPAREN:
        if (p->depth == DES_MAX_DEPTH) return des_fail_too_deep(p);
        p->depth++;
        des_advance(p);
        if (!des_parse_expression(p, 1, out)) return false;
        if (p->t.kind != DES_TOK_RPAREN)
            return des_fail_expected(p, "an operator or ')'");
        p->depth--;
        break;
    default: return des_fail_expected(p, "a value");
    }
    des_advance(p);
    return true;
}

// Higher goes first. 0 means it isn't an operator.
static int des_precedence(Des_Token_Kind kind) {
    switch (kind) {
    case DES_TOK_PLUS:
    case DES_TOK_MINUS:   return 1;
    case DES_TOK_STAR:
    case DES_TOK_SLASH:
    case DES_TOK_PERCENT: return 2;
    default:              return 0;
    }
}

// Every expression goes through here twice if it has names in it. The first
// pass has no scope. It checks the syntax and finds the end, but the result is
// DES_UNKNOWN. The second pass is in des_evaluate.
static bool des_parse_expression(
    Des_Parser *p, int min_precedence, Des_Value *out) {
    if (!des_parse_operand(p, out)) return false;

    while (true) {
        int precedence = des_precedence(p->t.kind);
        if (precedence == 0 || precedence < min_precedence) return true;

        Des_Parser op = *p;
        Des_Value  right;
        des_advance(p);
        if (!des_parse_expression(p, precedence + 1, &right)) return false;
        if (!des_apply(&op, out, right)) return false;
    }
}

// Works out an expression that the first pass left as DES_UNKNOWN, by parsing
// its text again now that everything it could refer to is in the tree.
static bool des_evaluate(const Des_Parser *p, Des_Node *n) {
    if (p->depth == DES_MAX_DEPTH) return des_fail_too_deep(p);

    Des_Parser at = *p;
    at.l.cur      = n->as.string;
    at.t_pos      = n->as.string;
    at.line       = n->line;
    at.column     = n->column;
    at.depth++;
    at.scope = n->parent;
    while (at.scope->type != DES_OBJECT) at.scope = at.scope->parent;

    n->as.string = NULL; // so we notice if it depends on itself

    Des_Value v;
    des_advance(&at);
    if (!des_parse_expression(&at, 1, &v)) return false;
    des_set_value(n, v);
    return true;
}

static bool des_parse_object(
    Des_Parser *p, Des_Token_Kind close, Des_Node *obj);

static bool des_parse_block(Des_Parser *p, Des_Node *out) {
    if (p->depth == DES_MAX_DEPTH) return des_fail_too_deep(p);

    out->type = DES_OBJECT;
    p->depth++;
    des_advance(p);
    if (!des_parse_object(p, DES_TOK_RBRACE, out)) return false;
    des_advance(p);
    p->depth--;
    return true;
}

static bool des_parse_value(Des_Parser *p, Des_Node *out);

static bool des_parse_array(Des_Parser *p, Des_Node *out) {
    if (p->depth == DES_MAX_DEPTH) return des_fail_too_deep(p);

    out->type = DES_ARRAY;
    p->depth++;
    des_advance(p);
    while (p->t.kind != DES_TOK_RBRACKET) {
        Des_Node *item = des_add_node(p, out);
        if (!item || !des_parse_value(p, item)) return false;
        if (p->t.kind == DES_TOK_RBRACKET) break;
        if (p->t.kind != DES_TOK_COMMA)
            return des_fail_expected(p, "',' or ']'");
        des_advance(p);
    }
    des_advance(p);
    p->depth--;
    return true;
}

static bool des_parse_value(Des_Parser *p, Des_Node *out) {
    const char *source = p->t.start;
    out->line          = p->line;
    out->column        = p->column;

    if (p->t.kind == DES_TOK_LBRACE) return des_parse_block(p, out);
    if (p->t.kind == DES_TOK_LBRACKET) return des_parse_array(p, out);

    Des_Value v;
    if (!des_parse_expression(p, 1, &v)) return false;
    if (v.type == DES_UNKNOWN) v.as.string = source; // come back to it later
    des_set_value(out, v);
    return true;
}

static bool des_parse_assignment(Des_Parser *p, Des_Node *obj) {
    bool is_const = false;
    if (p->t.kind == DES_TOK_ID && des_token_is(p->t, "const")) {
        Des_Parser next = *p;
        des_advance(&next);
        is_const = next.t.kind != DES_TOK_EQUALS; // const = 5 is just a key
        if (is_const) *p = next;
    }
    if (p->t.kind != DES_TOK_ID) return des_fail_expected(p, "an identifier");

    Des_Node *n = des_add_node(p, obj);
    if (!n) return false;
    n->is_const = is_const;
    n->key      = des_copy_text(p, p->t.start, p->t.len);
    if (!n->key) return false;
    des_advance(p);

    if (p->t.kind != DES_TOK_EQUALS) return des_fail_expected(p, "'='");
    des_advance(p);

    return des_parse_value(p, n);
}

static bool des_parse_object(
    Des_Parser *p, Des_Token_Kind close, Des_Node *obj) {
    while (p->t.kind != close) {
        if (!des_parse_assignment(p, obj)) return false;
        if (p->t.kind == close) break;
        if (p->t.kind != DES_TOK_COMMA)
            return des_fail_expected(
                p, close == DES_TOK_RBRACE ? "',' or '}'" : "','");
        des_advance(p);
    }
    return true;
}

static bool des_apply_override(
    Des_Parser *p, Des_Node *root, const Des_Override *o) {
    if (!o->path)
        return des_set_error(
            p->error, DES_ERROR_INVALID_ARGUMENT, "override has no path");

    Des_Node *n =
        (Des_Node *)des_find_path(root, o->path, strlen(o->path), p->error);
    if (!n) return false;

    if (n->type == DES_OBJECT || n->type == DES_ARRAY) {
        des_set_error(p->error,
            DES_ERROR_WRONG_TYPE,
            "can't override '%s', because it has type %s",
            o->path,
            des_type_name(n->type));
        return des_set_location(p->error, n->line, n->column);
    }

    Des_Value v = {o->type, n->is_hex && o->type == DES_LONG, o->as};
    bool      ok;
    switch (o->type) {
    case DES_STRING:  ok = o->as.string != NULL; break;
    case DES_DOUBLE:  ok = isfinite(o->as.real); break;
    case DES_LONG:
    case DES_BOOLEAN: ok = true; break;
    default:          ok = false; break;
    }
    if (!ok)
        return des_set_error(p->error,
            DES_ERROR_INVALID_VALUE,
            "the override for '%s' is not a valid %s",
            o->path,
            o->type == DES_STRING || o->type == DES_DOUBLE
                ? des_type_name(o->type)
                : "single value");

    if (o->type == DES_STRING) {
        v.as.string = des_copy_text(p, o->as.string, strlen(o->as.string));
        if (!v.as.string) return false;
    }
    des_set_value(n, v);
    return true;
}

static bool des_evaluate_children(const Des_Parser *p, Des_Node *node) {
    for (Des_Node *n = node->first_child; n; n = n->next) {
        if (n->type == DES_UNKNOWN && !des_evaluate(p, n)) return false;
        if (!des_evaluate_children(p, n)) return false;
    }
    return true;
}

static void des_remove_consts(Des_Node *node) {
    for (Des_Node *n = node->first_child; n; n = n->next) {
        if (!n->is_const) {
            des_remove_consts(n);
            continue;
        }
        if (n->prev)
            n->prev->next = n->next;
        else
            node->first_child = n->next;
        if (n->next)
            n->next->prev = n->prev;
        else
            node->last_child = n->prev;
        node->child_count--;
    }
}

DESDEF Des_Node *des_parse_with(const char *src,
    const Des_Override                     *overrides,
    size_t                                  override_count,
    Des_Allocator                           allocator,
    Des_Error                              *error) {
    const char *missing = NULL;
    if (!src) missing = "src is NULL";
    if (!allocator.alloc) missing = "the allocator has no alloc function";
    if (!overrides && override_count > 0) missing = "overrides is NULL";
    if (missing) {
        des_set_error(error, DES_ERROR_INVALID_ARGUMENT, "%s", missing);
        return NULL;
    }

    Des_Parser p    = {.l = {src},
        .t_pos         = src,
        .line          = 1,
        .column        = 1,
        .allocator     = allocator,
        .error         = error};
    Des_Node  *root = des_add_node(&p, NULL);
    if (!root) return NULL;

    root->type = DES_OBJECT;
    des_advance(&p);
    if (!des_parse_object(&p, DES_TOK_EOF, root)) return NULL;

    for (size_t i = 0; i < override_count; i++) {
        if (!des_apply_override(&p, root, &overrides[i])) return NULL;
    }
    if (!des_evaluate_children(&p, root)) return NULL;
    des_remove_consts(root);
    return root;
}

DESDEF Des_Node *des_parse(
    const char *src, Des_Allocator allocator, Des_Error *error) {
    return des_parse_with(src, NULL, 0, allocator, error);
}

static bool des_fail_wrong_type(Des_Error *error,
    const Des_Node                        *node,
    const char                            *path,
    Des_Value_Type                         expected) {
    des_set_error(error,
        DES_ERROR_WRONG_TYPE,
        "expected '%s' to have type %s, but it has type %s",
        path,
        des_type_name(expected),
        des_type_name(node->type));
    return des_set_location(error, node->line, node->column);
}

DESDEF bool des_get_string(const Des_Node *node,
    const char                           **out,
    const char                            *path,
    Des_Error                             *error) {
    const Des_Node *n = des_find(node, path, error);
    if (!n) return false;
    if (n->type != DES_STRING)
        return des_fail_wrong_type(error, n, path, DES_STRING);
    *out = n->as.string;
    return true;
}

DESDEF bool des_get_long(
    const Des_Node *node, int64_t *out, const char *path, Des_Error *error) {
    const Des_Node *n = des_find(node, path, error);
    if (!n) return false;
    if (n->type != DES_LONG)
        return des_fail_wrong_type(error, n, path, DES_LONG);
    *out = n->as.integer;
    return true;
}

DESDEF bool des_get_double(
    const Des_Node *node, double *out, const char *path, Des_Error *error) {
    const Des_Node *n = des_find(node, path, error);
    if (!n) return false;
    if (n->type == DES_DOUBLE)
        *out = n->as.real;
    else if (n->type == DES_LONG)
        *out = (double)n->as.integer;
    else
        return des_fail_wrong_type(error, n, path, DES_DOUBLE);
    return true;
}

DESDEF bool des_get_bool(
    const Des_Node *node, bool *out, const char *path, Des_Error *error) {
    const Des_Node *n = des_find(node, path, error);
    if (!n) return false;
    if (n->type != DES_BOOLEAN)
        return des_fail_wrong_type(error, n, path, DES_BOOLEAN);
    *out = n->as.boolean;
    return true;
}

typedef union Des_Heap_Block Des_Heap_Block;
union Des_Heap_Block {
    Des_Heap_Block *next;
    max_align_t     align;
};

static void *des_heap_alloc(void *ctx, size_t size, size_t alignment) {
    (void)alignment; // malloc's alignment is enough for everything we store
    Des_Heap       *heap  = (Des_Heap *)ctx;
    Des_Heap_Block *block = (Des_Heap_Block *)malloc(sizeof *block + size);
    if (!block) return NULL;
    block->next  = (Des_Heap_Block *)heap->blocks;
    heap->blocks = block;
    return block + 1;
}

DESDEF Des_Allocator des_heap_allocator(Des_Heap *heap) {
    Des_Allocator a = {des_heap_alloc, heap};
    return a;
}

DESDEF void des_heap_free(Des_Heap *heap) {
    Des_Heap_Block *block = (Des_Heap_Block *)heap->blocks;
    while (block) {
        Des_Heap_Block *next = block->next;
        free(block);
        block = next;
    }
    heap->blocks = NULL;
}

// Keeps the first error, since later ones are usually caused by it.
static bool des_writer_fail(
    Des_Writer *w, Des_Error_Type type, const char *message) {
    if (!w->error.type) des_set_error(&w->error, type, "%s", message);
    return false;
}

static void des_put(Des_Writer *w, const char *data, size_t len) {
    if (!w->error.type && !w->write(w->ctx, data, len))
        des_writer_fail(w, DES_ERROR_WRITE_FAILED, "write callback failed");
}

static void des_put_text(Des_Writer *w, const char *text) {
    des_put(w, text, strlen(text));
}

static void des_put_indent(Des_Writer *w) {
    for (int i = 0; i < w->depth; i++) des_put_text(w, "    ");
}

static bool des_is_valid_key(const char *key) {
    if (!des_is_ident_start(*key)) return false;
    Des_Lexer l = {key};
    Des_Token t = des_scan_name(&l);
    return t.kind == DES_TOK_ID && *l.cur == '\0';
}

static bool des_begin_value(Des_Writer *w, const char *key) {
    if (w->error.type) return false;

    if (w->in_array[w->depth]) {
        if (key)
            return des_set_error(&w->error,
                DES_ERROR_INVALID_KEY,
                "array items can't have a key, but got '%s'",
                key);
    } else {
        if (!key)
            return des_writer_fail(
                w, DES_ERROR_INVALID_KEY, "object entries need a key");
        if (!des_is_valid_key(key))
            return des_set_error(&w->error,
                DES_ERROR_INVALID_KEY,
                "'%s' is not a valid key",
                key);
    }

    des_put_indent(w);
    if (key) {
        des_put_text(w, key);
        des_put_text(w, " = ");
    }
    return !w->error.type;
}

static void des_begin_container(Des_Writer *w, const char *key, bool is_array) {
    if (w->depth == DES_MAX_DEPTH)
        des_writer_fail(w, DES_ERROR_TOO_DEEP, "nested too deeply");
    if (!des_begin_value(w, key)) return;
    des_put_text(w, is_array ? "[\n" : "{\n");
    w->in_array[++w->depth] = is_array;
}

static void des_end_container(Des_Writer *w, bool is_array) {
    if (w->error.type) return;
    if (w->depth == 0 || w->in_array[w->depth] != is_array) {
        des_writer_fail(
            w, DES_ERROR_MISMATCHED_END, "end doesn't match the last begin");
        return;
    }
    w->depth--;
    des_put_indent(w);
    des_put_text(w, is_array ? "],\n" : "},\n");
}

DESDEF Des_Writer des_writer(Des_Write_Fn write, void *ctx) {
    Des_Writer w;
    memset(&w, 0, sizeof w);
    w.write = write;
    w.ctx   = ctx;
    if (!write)
        des_writer_fail(&w, DES_ERROR_INVALID_ARGUMENT, "write is NULL");
    return w;
}

DESDEF void des_begin_object(Des_Writer *w, const char *key) {
    des_begin_container(w, key, false);
}

DESDEF void des_end_object(Des_Writer *w) { des_end_container(w, false); }

DESDEF void des_begin_array(Des_Writer *w, const char *key) {
    des_begin_container(w, key, true);
}

DESDEF void des_end_array(Des_Writer *w) { des_end_container(w, true); }

DESDEF void des_push_string(Des_Writer *w, const char *key, const char *value) {
    if (!value) des_writer_fail(w, DES_ERROR_INVALID_VALUE, "string is NULL");
    if (!des_begin_value(w, key)) return;

    des_put_text(w, "\"");
    while (*value) {
        size_t len = strcspn(value, "\"\\\n\r\t");
        if (len > 0) des_put(w, value, len);
        value += len;

        switch (*value) {
        case '"':  des_put_text(w, "\\\""); break;
        case '\\': des_put_text(w, "\\\\"); break;
        case '\n': des_put_text(w, "\\n"); break;
        case '\r': des_put_text(w, "\\r"); break;
        case '\t': des_put_text(w, "\\t"); break;
        case '\0': continue;
        }
        value++;
    }
    des_put_text(w, "\",\n");
}

DESDEF void des_push_long(Des_Writer *w, const char *key, int64_t value) {
    if (!des_begin_value(w, key)) return;
    char text[32];
    snprintf(text, sizeof text, "%lld,\n", (long long)value);
    des_put_text(w, text);
}

DESDEF void des_push_hex(Des_Writer *w, const char *key, int64_t value) {
    if (!des_begin_value(w, key)) return;
    // Unsigned, because -INT64_MIN doesn't fit in an int64_t.
    uint64_t size = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
    char     text[32];
    snprintf(text,
        sizeof text,
        "%s0x%llX,\n",
        value < 0 ? "-" : "",
        (unsigned long long)size);
    des_put_text(w, text);
}

DESDEF void des_push_double(Des_Writer *w, const char *key, double value) {
    if (!isfinite(value))
        des_writer_fail(
            w, DES_ERROR_INVALID_VALUE, "double is infinite or NaN");
    if (!des_begin_value(w, key)) return;

    // Use the fewest digits that read back as exactly the same number.
    char text[40];
    for (int digits = 15; digits <= 17; digits++) {
        snprintf(text, sizeof text, "%.*g", digits, value);
        if (strtod(text, NULL) == value) break;
    }
    des_put_text(w, text);
    if (!strpbrk(text, ".e")) des_put_text(w, ".0"); // keep 1.0 from becoming 1
    des_put_text(w, ",\n");
}

DESDEF void des_push_bool(Des_Writer *w, const char *key, bool value) {
    if (!des_begin_value(w, key)) return;
    des_put_text(w, value ? "true,\n" : "false,\n");
}

static void des_write_children(Des_Writer *w, const Des_Node *node) {
    for (const Des_Node *n = node->first_child; n; n = n->next)
        des_write_node(w, n);
}

DESDEF void des_write_node(Des_Writer *w, const Des_Node *node) {
    if (!node) {
        des_writer_fail(w, DES_ERROR_INVALID_ARGUMENT, "node is NULL");
        return;
    }
    if (!node->parent) {
        des_write_children(w, node);
        return;
    }

    switch (node->type) {
    case DES_STRING: des_push_string(w, node->key, node->as.string); break;
    case DES_LONG:
        if (node->is_hex)
            des_push_hex(w, node->key, node->as.integer);
        else
            des_push_long(w, node->key, node->as.integer);
        break;
    case DES_DOUBLE:  des_push_double(w, node->key, node->as.real); break;
    case DES_BOOLEAN: des_push_bool(w, node->key, node->as.boolean); break;
    case DES_OBJECT:
        des_begin_object(w, node->key);
        des_write_children(w, node);
        des_end_object(w);
        break;
    case DES_ARRAY:
        des_begin_array(w, node->key);
        des_write_children(w, node);
        des_end_array(w);
        break;
    }
}

DESDEF bool des_finish(Des_Writer *w) {
    if (w->depth != 0)
        des_writer_fail(w, DES_ERROR_MISMATCHED_END, "missing an end call");
    return !w->error.type;
}

#endif // DES_IMPLEMENTATION
#endif // DES_H

/*
   ------------------------------------------------------------------------------
   This software is available under 2 licenses -- choose whichever you prefer.
   ------------------------------------------------------------------------------
   ALTERNATIVE A - MIT License
   Copyright (c) 2026 Nicolas Russo

   Permission is hereby granted, free of charge, to any person obtaining a copy
   of this software and associated documentation files (the "Software"), to deal
   in the Software without restriction, including without limitation the rights
   to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
   copies of the Software, and to permit persons to whom the Software is
   furnished to do so, subject to the following conditions: The above copyright
   notice and this permission notice shall be included in all copies or
   substantial portions of the Software. THE SOFTWARE IS PROVIDED "AS IS",
   WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
   TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
   NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
   FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
   TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
   THE USE OR OTHER DEALINGS IN THE SOFTWARE.
   ------------------------------------------------------------------------------
   ALTERNATIVE B - Public Domain (www.unlicense.org)

   This is free and unencumbered software released into the public domain.
   Anyone is free to copy, modify, publish, use, compile, sell, or distribute
   this software, either in source code form or as a compiled binary, for any
   purpose, commercial or non-commercial, and by any means. In jurisdictions
   that recognize copyright laws, the author or authors of this software
   dedicate any and all copyright interest in the software to the public domain.
   We make this dedication for the benefit of the public at large and to the
   detriment of our heirs and successors. We intend this dedication to be an
   overt act of relinquishment in perpetuity of all present and future rights to
   this software under copyright law.
   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
   IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
   AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
   ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
   WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
   ------------------------------------------------------------------------------
*/

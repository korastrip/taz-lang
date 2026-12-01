/*
 * External scanner for tree-sitter-taz.
 *
 * Tokens:
 *   NEWLINE         statement terminator. Only emitted where the parser can
 *                   accept one, so newlines after a binary operator or comma,
 *                   or inside ( ) and [ ], stay plain whitespace. Consecutive
 *                   blank lines collapse into one token. A newline followed by
 *                   `else` is not a terminator (`}\nelse {` keeps the if).
 *   BLOCK_COMMENT   nestable C-style comment.
 *   STRING_CONTENT  literal text inside "…", up to `"`, `\` or `{`.
 *   ERROR_SENTINEL  never emitted; valid only during error recovery.
 */

#include "tree_sitter/parser.h"

#include <stdbool.h>
#include <stdint.h>

enum TokenType {
  NEWLINE,
  BLOCK_COMMENT,
  STRING_CONTENT,
  ERROR_SENTINEL,
};

void *tree_sitter_taz_external_scanner_create(void) { return NULL; }
void tree_sitter_taz_external_scanner_destroy(void *payload) { (void)payload; }
unsigned tree_sitter_taz_external_scanner_serialize(void *payload, char *buffer) {
  (void)payload;
  (void)buffer;
  return 0;
}
void tree_sitter_taz_external_scanner_deserialize(void *payload, const char *buffer,
                                                  unsigned length) {
  (void)payload;
  (void)buffer;
  (void)length;
}

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }
static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

static bool is_ident_char(int32_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
         c == '_';
}

static bool scan_string_content(TSLexer *lexer) {
  bool has_content = false;
  for (;;) {
    int32_t c = lexer->lookahead;
    if (c == '"' || c == '\\' || c == '{' || lexer->eof(lexer)) break;
    /* An unterminated string stops at the end of the line, so the rest of
       the file is not swallowed while typing. */
    if (c == '\n') break;
    advance(lexer);
    has_content = true;
  }
  lexer->mark_end(lexer);
  if (has_content) {
    lexer->result_symbol = STRING_CONTENT;
    return true;
  }
  return false;
}

/* Called with lookahead on the '*' after '/'. */
static bool scan_block_comment_body(TSLexer *lexer) {
  advance(lexer); /* '*' */
  unsigned depth = 1;
  while (!lexer->eof(lexer)) {
    int32_t c = lexer->lookahead;
    if (c == '*') {
      advance(lexer);
      if (lexer->lookahead == '/') {
        advance(lexer);
        if (--depth == 0) break;
      }
    } else if (c == '/') {
      advance(lexer);
      if (lexer->lookahead == '*') {
        advance(lexer);
        depth++;
      }
    } else {
      advance(lexer);
    }
  }
  /* Unterminated comments run to end of file, like in the compiler. */
  lexer->mark_end(lexer);
  lexer->result_symbol = BLOCK_COMMENT;
  return true;
}

bool tree_sitter_taz_external_scanner_scan(void *payload, TSLexer *lexer,
                                           const bool *valid_symbols) {
  (void)payload;
  bool error_recovery = valid_symbols[ERROR_SENTINEL];

  if (valid_symbols[STRING_CONTENT] && !error_recovery) {
    return scan_string_content(lexer);
  }

  /* Skip horizontal whitespace; newlines are handled below. */
  while (lexer->lookahead == ' ' || lexer->lookahead == '\t' || lexer->lookahead == '\r' ||
         lexer->lookahead == '\f' || lexer->lookahead == '\v') {
    skip(lexer);
  }

  if (valid_symbols[NEWLINE] && lexer->lookahead == '\n') {
    advance(lexer);
    lexer->mark_end(lexer);
    /* Swallow following blank lines; peek at the first word of the next
       non-blank line. */
    for (;;) {
      int32_t c = lexer->lookahead;
      if (c == '\n') {
        advance(lexer);
        lexer->mark_end(lexer);
      } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
        advance(lexer);
      } else {
        break;
      }
    }
    if (lexer->lookahead == 'e') {
      const char *kw = "else";
      int i = 0;
      while (kw[i] && lexer->lookahead == kw[i]) {
        advance(lexer);
        i++;
      }
      if (kw[i] == '\0' && !is_ident_char(lexer->lookahead)) {
        /* `}` newline `else`: not a terminator, let the newline be skipped. */
        return false;
      }
    }
    lexer->result_symbol = NEWLINE;
    return true;
  }

  if (valid_symbols[BLOCK_COMMENT] && lexer->lookahead == '/') {
    advance(lexer);
    if (lexer->lookahead == '*') {
      return scan_block_comment_body(lexer);
    }
    return false;
  }

  return false;
}

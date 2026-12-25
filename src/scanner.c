#include "tree_sitter/alloc.h"
#include "tree_sitter/parser.h"
#include <stdint.h>
#include <string.h>

// Open sections beyond this depth give a parse error. The state below must fit
// TREE_SITTER_SERIALIZATION_BUFFER_SIZE. ~keep
#define MAX_DEPTH 500

_Static_assert(3 + (MAX_DEPTH - 1) * sizeof(uint16_t) <=
                   TREE_SITTER_SERIALIZATION_BUFFER_SIZE,
               "scanner state too large");

enum TokenType {
  VIRTUAL_END_DECL,
  VIRTUAL_OPEN_SECTION,
  VIRTUAL_END_SECTION,
  MINUS_WITHOUT_TRAILING_WHITESPACE,
  BLOCK_COMMENT_CONTENT,
};

// indents[0] is the top level, column 0, and is never popped. After a newline
// that closes several levels, the pending tokens are handed out one per call:
// first end_sections section ends, then the declaration end. ~keep
typedef struct {
  uint16_t depth;
  uint16_t indents[MAX_DEPTH];
  uint16_t end_sections;
  bool end_decl;
} Scanner;

static uint16_t column_of(TSLexer *lexer) {
  uint32_t column = lexer->get_column(lexer);
  return column > UINT16_MAX ? UINT16_MAX : (uint16_t)column;
}

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

// > You can detect error recovery in the external scanner by the fact that
// > _all_ tokens are considered valid at once.
// https://github.com/tree-sitter/tree-sitter/pull/1783#issuecomment-1181011411
static bool in_error_recovery(const bool *valid_symbols) {
  return (valid_symbols[VIRTUAL_END_DECL] &&
          valid_symbols[VIRTUAL_OPEN_SECTION] &&
          valid_symbols[VIRTUAL_END_SECTION] &&
          valid_symbols[MINUS_WITHOUT_TRAILING_WHITESPACE] &&
          valid_symbols[BLOCK_COMMENT_CONTENT]);
}

static bool is_gren_space(TSLexer *lexer) {
  return lexer->lookahead == ' ' || lexer->lookahead == '\r' ||
         lexer->lookahead == '\n';
}

static int checkForIn(TSLexer *lexer, const bool *valid_symbols) {
  // Are we at the end of a let (in) declaration
  if (valid_symbols[VIRTUAL_END_SECTION] && lexer->lookahead == 'i') {
    skip(lexer);

    if (lexer->lookahead == 'n') {
      skip(lexer);
      if (is_gren_space(lexer) || lexer->eof(lexer)) {
        return 2; // Success
      }
      return 1; // Partial
    }
    return 1; // Partial
  }
  return 0;
}

// Consumes the content of a block comment up to its closing "-}", which is left
// for the grammar. Nested comments are counted, not recursed into. ~keep
static void scan_block_comment_content(TSLexer *lexer) {
  uint32_t depth = 0;
  lexer->mark_end(lexer);
  while (!lexer->eof(lexer)) {
    if (lexer->lookahead == '-') {
      lexer->mark_end(lexer);
      advance(lexer);
      if (lexer->lookahead == '}') {
        if (depth == 0) {
          return;
        }
        depth--;
        advance(lexer);
      }
    } else if (lexer->lookahead == '{') {
      advance(lexer);
      if (lexer->lookahead == '-') {
        depth++;
        advance(lexer);
      }
    } else {
      advance(lexer);
    }
  }
  lexer->mark_end(lexer);
}

static bool emit_pending(Scanner *scanner, TSLexer *lexer,
                         const bool *valid_symbols) {
  if (scanner->end_sections > 0) {
    if (valid_symbols[VIRTUAL_END_SECTION]) {
      scanner->end_sections--;
      lexer->result_symbol = VIRTUAL_END_SECTION;
      return true;
    }
  } else if (scanner->end_decl && valid_symbols[VIRTUAL_END_DECL]) {
    scanner->end_decl = false;
    lexer->result_symbol = VIRTUAL_END_DECL;
    return true;
  }
  return false;
}

static void advance_to_line_end(TSLexer *lexer) {
  while (true) {
    if (lexer->lookahead == '\n' || lexer->eof(lexer)) {
      break;
    }
    advance(lexer);
  }
}

static bool scan(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
  if (in_error_recovery(valid_symbols)) {
    return false;
  }

  // First hand out the tokens left over from an earlier scan
  if (emit_pending(scanner, lexer, valid_symbols)) {
    return true;
  }
  scanner->end_sections = 0;
  scanner->end_decl = false;

  // Check if we have newlines and how much indentation
  bool has_newline = false;
  uint16_t indent_length = 0;
  bool found_in = false;
  bool can_call_mark_end = true;
  lexer->mark_end(lexer);
  while (true) {
    if (lexer->lookahead == ' ' || lexer->lookahead == '\r') {
      skip(lexer);
    } else if (lexer->lookahead == '\n') {
      skip(lexer);
      has_newline = true;
      while (true) {
        if (lexer->lookahead == ' ') {
          skip(lexer);
        } else {
          indent_length = column_of(lexer);
          break;
        }
      }
    } else if (!valid_symbols[BLOCK_COMMENT_CONTENT] &&
               lexer->lookahead == '-') {
      advance(lexer);
      int32_t lookahead = lexer->lookahead;

      // Handle minus without a whitespace for negate
      if (valid_symbols[MINUS_WITHOUT_TRAILING_WHITESPACE] &&
          ((lookahead >= 'a' && lookahead <= 'z') ||
           (lookahead >= 'A' && lookahead <= 'Z') || lookahead == '(')) {
        if (can_call_mark_end) {
          lexer->result_symbol = MINUS_WITHOUT_TRAILING_WHITESPACE;
          lexer->mark_end(lexer);
          return true;
        }
        return false;
      }
      // Scan past line comments. As far as the special token
      // types we're scanning for here are concerned line comments
      // are like whitespace. There is nothing useful to be
      // learned from, say, their indentation. So we advance past
      // them here.
      //
      // The one thing we need to keep in mind is that we should
      // not call `lexer->mark_end(lexer)` after this point, or
      // the comment will be lost.
      if (lookahead == '-' && has_newline) {
        can_call_mark_end = false;
        advance(lexer);
        advance_to_line_end(lexer);
      } else if (valid_symbols[BLOCK_COMMENT_CONTENT] &&
                 lexer->lookahead == '}') {
        lexer->result_symbol = BLOCK_COMMENT_CONTENT;
        return true;
      } else {
        return false;
      }
    } else if (lexer->eof(lexer)) {
      if (valid_symbols[VIRTUAL_END_SECTION]) {
        lexer->result_symbol = VIRTUAL_END_SECTION;
        return true;
      }
      if (valid_symbols[VIRTUAL_END_DECL]) {
        lexer->result_symbol = VIRTUAL_END_DECL;
        return true;
      }

      break;
    } else {
      break;
    }
  }

  if (checkForIn(lexer, valid_symbols) == 2) {
    if (has_newline) {
      found_in = true;
    } else if (scanner->depth > 1) {
      lexer->result_symbol = VIRTUAL_END_SECTION;
      scanner->depth--;
      return true;
    } else {
      return false;
    }
  }

  // Open section if the grammar lets us but only push to indent stack if
  // we go further down in the stack
  if (valid_symbols[VIRTUAL_OPEN_SECTION] && !lexer->eof(lexer)) {
    if (scanner->depth == MAX_DEPTH) {
      return false;
    }
    scanner->indents[scanner->depth++] = column_of(lexer);
    lexer->result_symbol = VIRTUAL_OPEN_SECTION;
    return true;
  }
  if (valid_symbols[BLOCK_COMMENT_CONTENT]) {
    if (!can_call_mark_end) {
      return false;
    }
    scan_block_comment_content(lexer);

    lexer->result_symbol = BLOCK_COMMENT_CONTENT;
    return true;
  }
  if (has_newline) {
    // We had a newline now it's time to check if we need to add
    // multiple tokens to get back up to the right level. The top level is at
    // column 0, so the loop stops there at the latest.
    while (indent_length <= scanner->indents[scanner->depth - 1]) {
      if (indent_length == scanner->indents[scanner->depth - 1]) {
        if (found_in) {
          scanner->end_sections++;
          found_in = false;
          break;
        }
        // Don't insert VIRTUAL_END_DECL when there is a line
        // comment incoming

        if (lexer->lookahead == '-') {
          skip(lexer);
          if (lexer->lookahead == '-') {
            break;
          }
        }
        // Don't insert VIRTUAL_END_DECL when there is a block
        // comment incoming
        if (lexer->lookahead == '{') {
          skip(lexer);
          if (lexer->lookahead == '-') {
            break;
          }
        }
        scanner->end_decl = true;
        break;
      }
      scanner->depth--;
      scanner->end_sections++;
      found_in = false;
    }

    // Needed for some of the more weird cases where let is in the same
    // line as everything before the in in the next line
    if (found_in) {
      scanner->end_sections++;
    }

    // Hand out the first pending token, the others follow on the next scans
    if (emit_pending(scanner, lexer, valid_symbols)) {
      return true;
    }
    if (lexer->eof(lexer) && valid_symbols[VIRTUAL_END_SECTION]) {
      lexer->result_symbol = VIRTUAL_END_SECTION;
      return true;
    }
  }

  return false;
}

// --------------------------------------------------------------------------------------------------------
// API
// --------------------------------------------------------------------------------------------------------

void *tree_sitter_gren_external_scanner_create(void) {
  Scanner *scanner = (Scanner *)ts_calloc(1, sizeof(Scanner));
  scanner->depth = 1;
  return scanner;
}

bool tree_sitter_gren_external_scanner_scan(void *payload, TSLexer *lexer,
                                            const bool *valid_symbols) {
  return scan((Scanner *)payload, lexer, valid_symbols);
}

unsigned tree_sitter_gren_external_scanner_serialize(void *payload,
                                                     char *buffer) {
  Scanner *scanner = (Scanner *)payload;
  unsigned size = 0;

  buffer[size++] = (char)scanner->end_decl;
  memcpy(&buffer[size], &scanner->end_sections, sizeof(scanner->end_sections));
  size += sizeof(scanner->end_sections);

  size_t indents_size = (scanner->depth - 1) * sizeof(scanner->indents[0]);
  memcpy(&buffer[size], &scanner->indents[1], indents_size);
  return size + (unsigned)indents_size;
}

void tree_sitter_gren_external_scanner_deserialize(void *payload,
                                                   const char *buffer,
                                                   unsigned length) {
  Scanner *scanner = (Scanner *)payload;
  scanner->depth = 1;
  scanner->indents[0] = 0;
  scanner->end_sections = 0;
  scanner->end_decl = false;

  if (length == 0) {
    return;
  }

  unsigned size = 0;
  scanner->end_decl = buffer[size++] != 0;
  memcpy(&scanner->end_sections, &buffer[size], sizeof(scanner->end_sections));
  size += sizeof(scanner->end_sections);

  unsigned indents_size = length - size;
  memcpy(&scanner->indents[1], &buffer[size], indents_size);
  scanner->depth += indents_size / sizeof(scanner->indents[0]);
}

void tree_sitter_gren_external_scanner_destroy(void *payload) {
  ts_free(payload);
}

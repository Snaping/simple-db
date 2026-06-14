#pragma once
// Token types produced by the lexer and consumed by the recursive-descent
// parser. Type-name keywords (INT/FLOAT/VARCHAR/TIMESTAMP) are intentionally
// NOT tokenized as keywords -- they arrive as Ident and are interpreted by
// parseColumnType() inside CREATE TABLE, which keeps the reserved-word set
// focused on SQL structure.

#include <cstddef>
#include <string>

#include "common/value.hpp"

namespace simpledb {

enum class Tok {
    // Literals and names
    Ident,
    Int,
    Float,
    Str,

    // Keywords
    Kw_Select,
    Kw_From,
    Kw_Where,
    Kw_And,
    Kw_Or,
    Kw_Not,
    Kw_Join,
    Kw_Inner,
    Kw_On,
    Kw_Group,
    Kw_By,
    Kw_As,
    Kw_Insert,
    Kw_Into,
    Kw_Values,
    Kw_Update,
    Kw_Set,
    Kw_Delete,
    Kw_Create,
    Kw_Table,
    Kw_Drop,
    Kw_Index,
    Kw_Count,
    Kw_Sum,
    Kw_Avg,
    Kw_Null,

    // Operators
    Eq,    // =
    Ne,    // <> or !=
    Lt,    // <
    Le,    // <=
    Gt,    // >
    Ge,    // >=
    Plus,  // +
    Minus, // -
    Star,  // *  (multiply, and SELECT *)
    Slash, // /

    // Punctuation
    LParen,
    RParen,
    Comma,
    Dot,
    Semi,

    End, // end of input
};

struct Token {
    Tok type = Tok::End;
    std::string text;   // original lexeme (identifiers keep their source case)
    Value literal;      // populated for Int / Float / Str tokens
    size_t pos = 0;     // byte offset in the source, for error messages
};

// Human-readable token name, used when building syntax-error messages.
const char* tokName(Tok t);

} // namespace simpledb

#pragma once
// Recursive-descent SQL parser. Produces one Statement from a SQL string,
// throwing DBError on any lexical or syntactic error. The Parser class itself
// lives in parser.cpp; callers only need parseSQL().

#include <string>

#include "parser/ast.hpp"

namespace simpledb {

// Lex and parse a single SQL statement (an optional trailing ';' is allowed).
Statement parseSQL(const std::string& sql);

} // namespace simpledb

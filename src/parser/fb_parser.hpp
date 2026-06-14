#pragma once
// Flex/Bison SQL parser wrapper. Provides the parseSQL() API compatible with
// the rest of the engine.

#include <string>
#include "parser/ast.hpp"

namespace simpledb {

// Lex and parse a single SQL statement (an optional trailing ';' is allowed).
// Throws DBError on any lexical or syntactic error.
Statement parseSQL(const std::string& sql);

} // namespace simpledb

#pragma once
// Hand-written lexer: turns a SQL string into a flat token vector. Throws
// DBError on an unexpected character or an unterminated string literal.

#include <string>
#include <vector>

#include "parser/token.hpp"

namespace simpledb {

class Lexer {
public:
    explicit Lexer(std::string src) : s_(std::move(src)) {}

    // Tokenize the whole input; the returned vector always ends with Tok::End.
    std::vector<Token> tokenize();

private:
    std::string s_;
    size_t i_ = 0;

    bool eof() const { return i_ >= s_.size(); }
    char peek(size_t ahead = 0) const {
        return (i_ + ahead < s_.size()) ? s_[i_ + ahead] : '\0';
    }

    Token lexNumber();
    Token lexString();
    Token lexIdentOrKeyword();
};

} // namespace simpledb

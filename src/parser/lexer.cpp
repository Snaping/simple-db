#include "parser/lexer.hpp"

#include <cctype>
#include <stdexcept>
#include <unordered_map>

namespace simpledb {

const char* tokName(Tok t) {
    switch (t) {
        case Tok::Ident: return "identifier";
        case Tok::Int: return "integer";
        case Tok::Float: return "float";
        case Tok::Str: return "string";
        case Tok::Kw_Select: return "SELECT";
        case Tok::Kw_From: return "FROM";
        case Tok::Kw_Where: return "WHERE";
        case Tok::Kw_And: return "AND";
        case Tok::Kw_Or: return "OR";
        case Tok::Kw_Not: return "NOT";
        case Tok::Kw_Join: return "JOIN";
        case Tok::Kw_Inner: return "INNER";
        case Tok::Kw_On: return "ON";
        case Tok::Kw_Group: return "GROUP";
        case Tok::Kw_By: return "BY";
        case Tok::Kw_As: return "AS";
        case Tok::Kw_Insert: return "INSERT";
        case Tok::Kw_Into: return "INTO";
        case Tok::Kw_Values: return "VALUES";
        case Tok::Kw_Update: return "UPDATE";
        case Tok::Kw_Set: return "SET";
        case Tok::Kw_Delete: return "DELETE";
        case Tok::Kw_Create: return "CREATE";
        case Tok::Kw_Table: return "TABLE";
        case Tok::Kw_Drop: return "DROP";
        case Tok::Kw_Index: return "INDEX";
        case Tok::Kw_Count: return "COUNT";
        case Tok::Kw_Sum: return "SUM";
        case Tok::Kw_Avg: return "AVG";
        case Tok::Kw_Null: return "NULL";
        case Tok::Eq: return "=";
        case Tok::Ne: return "<>";
        case Tok::Lt: return "<";
        case Tok::Le: return "<=";
        case Tok::Gt: return ">";
        case Tok::Ge: return ">=";
        case Tok::Plus: return "+";
        case Tok::Minus: return "-";
        case Tok::Star: return "*";
        case Tok::Slash: return "/";
        case Tok::LParen: return "(";
        case Tok::RParen: return ")";
        case Tok::Comma: return ",";
        case Tok::Dot: return ".";
        case Tok::Semi: return ";";
        case Tok::End: return "end of input";
    }
    return "?";
}

namespace {

// Structural reserved words, keyed by their UPPER-CASE spelling. Type names are
// deliberately absent (see token.hpp).
const std::unordered_map<std::string, Tok>& keywords() {
    static const std::unordered_map<std::string, Tok> kw = {
        {"SELECT", Tok::Kw_Select}, {"FROM", Tok::Kw_From},
        {"WHERE", Tok::Kw_Where},   {"AND", Tok::Kw_And},
        {"OR", Tok::Kw_Or},         {"NOT", Tok::Kw_Not},
        {"JOIN", Tok::Kw_Join},     {"INNER", Tok::Kw_Inner},
        {"ON", Tok::Kw_On},         {"GROUP", Tok::Kw_Group},
        {"BY", Tok::Kw_By},         {"AS", Tok::Kw_As},
        {"INSERT", Tok::Kw_Insert}, {"INTO", Tok::Kw_Into},
        {"VALUES", Tok::Kw_Values}, {"UPDATE", Tok::Kw_Update},
        {"SET", Tok::Kw_Set},       {"DELETE", Tok::Kw_Delete},
        {"CREATE", Tok::Kw_Create}, {"TABLE", Tok::Kw_Table},
        {"DROP", Tok::Kw_Drop},     {"INDEX", Tok::Kw_Index},
        {"COUNT", Tok::Kw_Count},   {"SUM", Tok::Kw_Sum},
        {"AVG", Tok::Kw_Avg},       {"NULL", Tok::Kw_Null},
    };
    return kw;
}

std::string upper(const std::string& s) {
    std::string r = s;
    for (char& c : r) c = static_cast<char>(::toupper(static_cast<unsigned char>(c)));
    return r;
}

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentPart(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

} // namespace

Token Lexer::lexNumber() {
    size_t start = i_;
    bool isFloat = false;
    while (std::isdigit(static_cast<unsigned char>(peek()))) ++i_;
    if (peek() == '.') {
        isFloat = true;
        ++i_;
        while (std::isdigit(static_cast<unsigned char>(peek()))) ++i_;
    }
    std::string lexeme = s_.substr(start, i_ - start);
    Token t;
    t.text = lexeme;
    t.pos = start;
    if (isFloat) {
        t.type = Tok::Float;
        t.literal = Value(std::stod(lexeme));
    } else {
        t.type = Tok::Int;
        t.literal = Value(static_cast<int64_t>(std::stoll(lexeme)));
    }
    return t;
}

Token Lexer::lexString() {
    size_t start = i_;
    ++i_; // consume opening quote
    std::string out;
    for (;;) {
        if (eof()) throw DBError("unterminated string literal");
        char c = s_[i_];
        if (c == '\'') {
            if (peek(1) == '\'') { // doubled quote -> literal quote
                out.push_back('\'');
                i_ += 2;
            } else {
                ++i_; // consume closing quote
                break;
            }
        } else {
            out.push_back(c);
            ++i_;
        }
    }
    Token t;
    t.type = Tok::Str;
    t.literal = Value(out);
    t.text = out;
    t.pos = start;
    return t;
}

Token Lexer::lexIdentOrKeyword() {
    size_t start = i_;
    while (isIdentPart(peek())) ++i_;
    std::string lexeme = s_.substr(start, i_ - start);
    Token t;
    t.text = lexeme;
    t.pos = start;
    auto it = keywords().find(upper(lexeme));
    t.type = (it != keywords().end()) ? it->second : Tok::Ident;
    return t;
}

std::vector<Token> Lexer::tokenize() {
    std::vector<Token> out;
    while (!eof()) {
        char c = s_[i_];

        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i_;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            out.push_back(lexNumber());
            continue;
        }
        if (c == '\'') {
            out.push_back(lexString());
            continue;
        }
        if (isIdentStart(c)) {
            out.push_back(lexIdentOrKeyword());
            continue;
        }

        size_t pos = i_;
        Token t;
        t.pos = pos;
        switch (c) {
            case '=': t.type = Tok::Eq; ++i_; break;
            case '<':
                if (peek(1) == '=') { t.type = Tok::Le; i_ += 2; }
                else if (peek(1) == '>') { t.type = Tok::Ne; i_ += 2; }
                else { t.type = Tok::Lt; ++i_; }
                break;
            case '>':
                if (peek(1) == '=') { t.type = Tok::Ge; i_ += 2; }
                else { t.type = Tok::Gt; ++i_; }
                break;
            case '!':
                if (peek(1) == '=') { t.type = Tok::Ne; i_ += 2; }
                else throw DBError(std::string("unexpected character '!' at ") + std::to_string(pos));
                break;
            case '+': t.type = Tok::Plus; ++i_; break;
            case '-': t.type = Tok::Minus; ++i_; break;
            case '*': t.type = Tok::Star; ++i_; break;
            case '/': t.type = Tok::Slash; ++i_; break;
            case '(': t.type = Tok::LParen; ++i_; break;
            case ')': t.type = Tok::RParen; ++i_; break;
            case ',': t.type = Tok::Comma; ++i_; break;
            case '.': t.type = Tok::Dot; ++i_; break;
            case ';': t.type = Tok::Semi; ++i_; break;
            default:
                throw DBError(std::string("unexpected character '") + c + "' at " +
                              std::to_string(pos));
        }
        t.text = tokName(t.type);
        out.push_back(t);
    }
    Token end;
    end.type = Tok::End;
    end.pos = s_.size();
    out.push_back(end);
    return out;
}

} // namespace simpledb

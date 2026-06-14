#include "parser/fb_parser.hpp"

#include <sstream>
#include <FlexLexer.h>

// Include the generated Bison parser header.
// With the C interface, bison generates sql.tab.hh (or sql.tab.h).
extern "C" {
    typedef void* yyscan_t;
    int yylex_init(yyscan_t* scanner);
    int yylex_destroy(yyscan_t scanner);
    void yy_scan_string(const char* str, yyscan_t scanner);
    void yy_delete_buffer(struct yy_buffer_state* buf, yyscan_t scanner);
    struct yy_buffer_state* yy_scan_string(const char* str, yyscan_t scanner);
}

#include "sql.tab.hh"

// Thread-local storage for parse error (defined in sql.y).
extern thread_local std::string g_parse_error;

namespace simpledb {

Statement parseSQL(const std::string& sql) {
    if (sql.empty())
        throw DBError("empty SQL statement");

    g_parse_error.clear();
    Statement result;

    yyscan_t scanner;
    yylex_init(&scanner);

    // Set up the scanner to read from the SQL string.
    yy_scan_string(sql.c_str(), scanner);

    // Parse.
    int rc = yyparse(scanner, &result);

    yylex_destroy(scanner);

    if (rc != 0 || !g_parse_error.empty()) {
        std::string err = g_parse_error.empty() ? "parse error" : g_parse_error;
        throw DBError(err);
    }

    return result;
}

} // namespace simpledb

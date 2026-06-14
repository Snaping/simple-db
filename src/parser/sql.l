/* Flex lexer for SimpleDB SQL parser.
 * Uses C reentrant interface for compatibility with Bison C++ parser.
 * Build: flex -o lex.yy.c sql.l
 */

%{
#include <cstdint>
#include <string>
#include "parser/ast.hpp"

/* The Bison-generated header provides token types and YYSTYPE. */
#include "sql.tab.hh"

/* Track position for error messages. */
#define YY_USER_ACTION yylloc->step(); yylloc->columns(yyleng);

/* Helper to store string in yylval. */
#define SET_STR(s) do { yylval->str = new std::string(s); } while(0)

%}

%option reentrant
%option bison-bridge
%option bison-locations
%option noyywrap
%option nounput
%option noinput
%option case-insensitive

%%

[ \t\r\n]+          { /* skip whitespace */ }

"--"[^\n]*          { /* single-line comment */ }

"SELECT"            { return TOK_SELECT; }
"FROM"              { return TOK_FROM; }
"WHERE"             { return TOK_WHERE; }
"AND"               { return TOK_AND; }
"OR"                { return TOK_OR; }
"NOT"               { return TOK_NOT; }
"JOIN"              { return TOK_JOIN; }
"INNER"             { return TOK_INNER; }
"ON"                { return TOK_ON; }
"GROUP"             { return TOK_GROUP; }
"BY"                { return TOK_BY; }
"AS"                { return TOK_AS; }
"INSERT"            { return TOK_INSERT; }
"INTO"              { return TOK_INTO; }
"VALUES"            { return TOK_VALUES; }
"UPDATE"            { return TOK_UPDATE; }
"SET"               { return TOK_SET; }
"DELETE"            { return TOK_DELETE; }
"CREATE"            { return TOK_CREATE; }
"TABLE"             { return TOK_TABLE; }
"DROP"              { return TOK_DROP; }
"INDEX"             { return TOK_INDEX; }
"COUNT"             { return TOK_COUNT; }
"SUM"               { return TOK_SUM; }
"AVG"               { return TOK_AVG; }
"NULL"              { return TOK_NULL; }
"BEGIN"             { return TOK_BEGIN; }
"COMMIT"            { return TOK_COMMIT; }
"ROLLBACK"          { return TOK_ROLLBACK; }
"TRANSACTION"       { return TOK_TRANSACTION; }

"<="                { return TOK_LE; }
">="                { return TOK_GE; }
"<>"                { return TOK_NE; }
"!="                { return TOK_NE; }
"="                 { return TOK_EQ; }
"<"                 { return TOK_LT; }
">"                 { return TOK_GT; }
"+"                 { return TOK_PLUS; }
"-"                 { return TOK_MINUS; }
"*"                 { return TOK_STAR; }
"/"                 { return TOK_SLASH; }
"("                 { return TOK_LPAREN; }
")"                 { return TOK_RPAREN; }
","                 { return TOK_COMMA; }
"."                 { return TOK_DOT; }
";"                 { return TOK_SEMI; }

[0-9]+"."[0-9]+     {
    yylval->fval = std::stod(yytext);
    return TOK_FLOAT_LIT;
}

[0-9]+              {
    yylval->ival = static_cast<int64_t>(std::stoll(yytext));
    return TOK_INT_LIT;
}

'([^']|'')*'        {
    std::string s(yytext + 1, yyleng - 2);
    /* Unescape doubled quotes. */
    size_t pos = 0;
    while ((pos = s.find("''", pos)) != std::string::npos) {
        s.replace(pos, 2, "'");
        ++pos;
    }
    SET_STR(s);
    return TOK_STR_LIT;
}

[a-zA-Z_][a-zA-Z0-9_]*  {
    SET_STR(yytext);
    return TOK_IDENT;
}

.                   {
    throw simpledb::DBError(std::string("unexpected character '") + yytext[0] + "'");
}

%%

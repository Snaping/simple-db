/* Bison grammar for SimpleDB SQL parser.
 * Uses C interface with C++ types in the semantic value union.
 * Build: bison -d -o sql.tab.cc sql.y
 */

%{
#include <iostream>
#include <string>
#include <memory>
#include <vector>
#include <stdexcept>
#include <cstdio>
#include <cstring>

#include "parser/ast.hpp"
#include "common/schema.hpp"

/* Flex reentrant scanner type. */
typedef void* yyscan_t;

/* Forward-declare the Flex functions we need. */
extern int yylex(YYSTYPE* yylval, YYLTYPE* yylloc, yyscan_t scanner);

/* Error reporting function required by Bison. */
void yyerror(YYLTYPE* yylloc, yyscan_t scanner, simpledb::Statement* result,
             const char* msg);

/* Thread-local storage for the parse error message. */
thread_local std::string g_parse_error;

%}

%define api.pure full
%locations
%lex-param   { yyscan_t scanner }
%parse-param { yyscan_t scanner }
%parse-param { simpledb::Statement* result }

/* Token declarations. */
%token TOK_SELECT TOK_FROM TOK_WHERE TOK_AND TOK_OR TOK_NOT
%token TOK_JOIN TOK_INNER TOK_ON TOK_GROUP TOK_BY TOK_AS
%token TOK_INSERT TOK_INTO TOK_VALUES TOK_UPDATE TOK_SET TOK_DELETE
%token TOK_CREATE TOK_TABLE TOK_DROP TOK_INDEX
%token TOK_COUNT TOK_SUM TOK_AVG TOK_NULL
%token TOK_BEGIN TOK_COMMIT TOK_ROLLBACK TOK_TRANSACTION

/* Tokens with semantic values. */
%token <str>   TOK_IDENT
%token <ival>  TOK_INT_LIT
%token <fval>  TOK_FLOAT_LIT
%token <str>   TOK_STR_LIT

/* Operator and punctuation tokens. */
%token TOK_EQ TOK_NE TOK_LT TOK_LE TOK_GT TOK_GE
%token TOK_PLUS TOK_MINUS TOK_STAR TOK_SLASH
%token TOK_LPAREN TOK_RPAREN TOK_COMMA TOK_DOT TOK_SEMI

/* Union for semantic values. Uses raw pointers for heap-allocated objects. */
%union {
    std::string*                                  str;
    int64_t                                       ival;
    double                                        fval;
    simpledb::Statement*                          stmt;
    simpledb::SelectStmt*                         select_stmt;
    simpledb::CreateTableStmt*                    create_table_stmt;
    simpledb::CreateIndexStmt*                    create_index_stmt;
    simpledb::DropIndexStmt*                      drop_index_stmt;
    simpledb::InsertStmt*                         insert_stmt;
    simpledb::UpdateStmt*                         update_stmt;
    simpledb::DeleteStmt*                         delete_stmt;
    simpledb::Expr*                               expr;
    std::vector<simpledb::SelectItem>*            select_items;
    simpledb::SelectItem*                         select_item;
    std::vector<simpledb::JoinClause>*            join_list;
    simpledb::JoinClause*                         join_clause;
    std::vector<simpledb::ColumnRef>*             column_refs;
    simpledb::ColumnRef*                          column_ref;
    std::vector<simpledb::Column>*                columns;
    simpledb::Column*                             column;
    std::vector<std::string>*                     string_list;
    std::vector<simpledb::Value>*                 value_list;
    simpledb::Value*                              value;
    std::vector<std::pair<std::string, simpledb::Value>>* assignments;
}

/* Non-terminal types. */
%type <stmt>         statement
%type <select_stmt>  select_stmt
%type <create_table_stmt>  create_table_stmt
%type <create_index_stmt>  create_index_stmt
%type <drop_index_stmt>    drop_index_stmt
%type <insert_stmt>  insert_stmt
%type <update_stmt>  update_stmt
%type <delete_stmt>  delete_stmt

%type <expr>         expr or_expr and_expr not_expr
%type <expr>         cmp_expr add_expr mul_expr
%type <expr>         unary_expr primary_expr
%type <expr>         aggregate_expr

%type <select_items> select_items
%type <select_item>  select_item

%type <join_list>    join_list
%type <join_clause>  join_clause

%type <column_refs>  group_by_list
%type <column_ref>   column_ref

%type <columns>      column_defs
%type <column>       column_def

%type <string_list>  ident_list
%type <value_list>   value_list
%type <value>        literal_value
%type <assignments>  assignment_list

%type <expr>         opt_where
%type <column_refs>  opt_group_by

%type <str>          type_name

/* Precedence and associativity (lowest to highest). */
%left TOK_OR
%left TOK_AND
%right TOK_NOT
%nonassoc TOK_EQ TOK_NE TOK_LT TOK_LE TOK_GT TOK_GE
%left TOK_PLUS TOK_MINUS
%left TOK_STAR TOK_SLASH
%right UMINUS

/* Destructor for heap-allocated values (cleanup on error). */
%destructor { delete $$; } <str>
%destructor { delete $$; } <stmt>
%destructor { delete $$; } <select_stmt>
%destructor { delete $$; } <create_table_stmt>
%destructor { delete $$; } <create_index_stmt>
%destructor { delete $$; } <drop_index_stmt>
%destructor { delete $$; } <insert_stmt>
%destructor { delete $$; } <update_stmt>
%destructor { delete $$; } <delete_stmt>
%destructor { delete $$; } <expr>
%destructor { delete $$; } <select_items>
%destructor { delete $$; } <select_item>
%destructor { delete $$; } <join_list>
%destructor { delete $$; } <join_clause>
%destructor { delete $$; } <column_refs>
%destructor { delete $$; } <column_ref>
%destructor { delete $$; } <columns>
%destructor { delete $$; } <column>
%destructor { delete $$; } <string_list>
%destructor { delete $$; } <value_list>
%destructor { delete $$; } <value>
%destructor { delete $$; } <assignments>

%%

input:
    statement opt_semi  {
        if ($1) {
            *result = std::move(*$1);
            delete $1;
        }
    }
    ;

opt_semi:
    %empty
    | TOK_SEMI
    ;

statement:
    select_stmt         { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | create_table_stmt { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | create_index_stmt { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | drop_index_stmt   { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | insert_stmt       { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | update_stmt       { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | delete_stmt       { $$ = new simpledb::Statement(std::move(*$1)); delete $1; }
    | TOK_BEGIN         { $$ = new simpledb::Statement(simpledb::BeginStmt{}); }
    | TOK_BEGIN TOK_TRANSACTION { $$ = new simpledb::Statement(simpledb::BeginStmt{}); }
    | TOK_COMMIT        { $$ = new simpledb::Statement(simpledb::CommitStmt{}); }
    | TOK_ROLLBACK      { $$ = new simpledb::Statement(simpledb::RollbackStmt{}); }
    ;

/* ---- SELECT ---- */

select_stmt:
    TOK_SELECT select_items TOK_FROM TOK_IDENT join_list opt_where opt_group_by {
        $$ = new simpledb::SelectStmt();
        $$->items = std::move(*$2); delete $2;
        $$->table = *$4; delete $4;
        $$->joins = $5 ? std::move(*$5) : std::vector<simpledb::JoinClause>{}; delete $5;
        $$->where.reset($6);
        $$->groupBy = $7 ? std::move(*$7) : std::vector<simpledb::ColumnRef>{}; delete $7;
    }
    ;

select_items:
    TOK_STAR                    {
        $$ = new std::vector<simpledb::SelectItem>();
        simpledb::SelectItem item; item.star = true;
        $$->push_back(std::move(item));
    }
    | select_item               {
        $$ = new std::vector<simpledb::SelectItem>();
        $$->push_back(std::move(*$1)); delete $1;
    }
    | select_items TOK_COMMA select_item {
        $$ = $1;
        $$->push_back(std::move(*$3)); delete $3;
    }
    ;

select_item:
    expr                        {
        $$ = new simpledb::SelectItem();
        $$->expr.reset($1);
    }
    | expr TOK_AS TOK_IDENT    {
        $$ = new simpledb::SelectItem();
        $$->expr.reset($1);
        $$->alias = *$3; delete $3;
    }
    ;

join_list:
    %empty                      { $$ = nullptr; }
    | join_list join_clause     {
        $$ = $1 ? $1 : new std::vector<simpledb::JoinClause>();
        $$->push_back(std::move(*$2)); delete $2;
    }
    ;

join_clause:
    TOK_JOIN TOK_IDENT TOK_ON expr          {
        $$ = new simpledb::JoinClause();
        $$->table = *$2; delete $2;
        $$->on.reset($4);
    }
    | TOK_INNER TOK_JOIN TOK_IDENT TOK_ON expr {
        $$ = new simpledb::JoinClause();
        $$->table = *$3; delete $3;
        $$->on.reset($5);
    }
    ;

opt_where:
    %empty                      { $$ = nullptr; }
    | TOK_WHERE expr            { $$ = $2; }
    ;

opt_group_by:
    %empty                      { $$ = nullptr; }
    | TOK_GROUP TOK_BY group_by_list { $$ = $3; }
    ;

group_by_list:
    column_ref                  {
        $$ = new std::vector<simpledb::ColumnRef>();
        $$->push_back(std::move(*$1)); delete $1;
    }
    | group_by_list TOK_COMMA column_ref {
        $$ = $1;
        $$->push_back(std::move(*$3)); delete $3;
    }
    ;

column_ref:
    TOK_IDENT                   {
        $$ = new simpledb::ColumnRef();
        $$->column = *$1; delete $1;
    }
    | TOK_IDENT TOK_DOT TOK_IDENT {
        $$ = new simpledb::ColumnRef();
        $$->table = *$1; delete $1;
        $$->column = *$3; delete $3;
    }
    ;

/* ---- CREATE TABLE ---- */

create_table_stmt:
    TOK_CREATE TOK_TABLE TOK_IDENT TOK_LPAREN column_defs TOK_RPAREN {
        $$ = new simpledb::CreateTableStmt();
        $$->table = *$3; delete $3;
        $$->columns = std::move(*$5); delete $5;
    }
    ;

column_defs:
    column_def                  {
        $$ = new std::vector<simpledb::Column>();
        $$->push_back(std::move(*$1)); delete $1;
    }
    | column_defs TOK_COMMA column_def {
        $$ = $1;
        $$->push_back(std::move(*$3)); delete $3;
    }
    ;

column_def:
    TOK_IDENT type_name                     {
        $$ = new simpledb::Column();
        $$->name = *$1; delete $1;
        $$->type = simpledb::parseColumnType(*$2); delete $2;
    }
    | TOK_IDENT type_name TOK_LPAREN TOK_INT_LIT TOK_RPAREN {
        $$ = new simpledb::Column();
        $$->name = *$1; delete $1;
        $$->type = simpledb::parseColumnType(*$2); delete $2;
        $$->size = static_cast<uint32_t>($4);
    }
    ;

type_name:
    TOK_IDENT                   { $$ = $1; /* pass through, caller deletes */ }
    ;

/* ---- CREATE INDEX / DROP INDEX ---- */

create_index_stmt:
    TOK_CREATE TOK_INDEX TOK_IDENT TOK_ON TOK_IDENT TOK_LPAREN TOK_IDENT TOK_RPAREN {
        $$ = new simpledb::CreateIndexStmt();
        $$->name = *$3; delete $3;
        $$->table = *$5; delete $5;
        $$->column = *$7; delete $7;
    }
    ;

drop_index_stmt:
    TOK_DROP TOK_INDEX TOK_IDENT {
        $$ = new simpledb::DropIndexStmt();
        $$->name = *$3; delete $3;
    }
    ;

/* ---- INSERT ---- */

insert_stmt:
    TOK_INSERT TOK_INTO TOK_IDENT TOK_LPAREN ident_list TOK_RPAREN TOK_VALUES TOK_LPAREN value_list TOK_RPAREN {
        $$ = new simpledb::InsertStmt();
        $$->table = *$3; delete $3;
        $$->columns = std::move(*$5); delete $5;
        $$->values = std::move(*$9); delete $9;
    }
    | TOK_INSERT TOK_INTO TOK_IDENT TOK_VALUES TOK_LPAREN value_list TOK_RPAREN {
        $$ = new simpledb::InsertStmt();
        $$->table = *$3; delete $3;
        $$->values = std::move(*$6); delete $6;
    }
    ;

ident_list:
    TOK_IDENT                   {
        $$ = new std::vector<std::string>();
        $$->push_back(*$1); delete $1;
    }
    | ident_list TOK_COMMA TOK_IDENT {
        $$ = $1;
        $$->push_back(*$3); delete $3;
    }
    ;

value_list:
    literal_value               {
        $$ = new std::vector<simpledb::Value>();
        $$->push_back(std::move(*$1)); delete $1;
    }
    | value_list TOK_COMMA literal_value {
        $$ = $1;
        $$->push_back(std::move(*$3)); delete $3;
    }
    ;

literal_value:
    TOK_NULL                    { $$ = new simpledb::Value(); }
    | TOK_INT_LIT               { $$ = new simpledb::Value($1); }
    | TOK_FLOAT_LIT             { $$ = new simpledb::Value($1); }
    | TOK_STR_LIT               { $$ = new simpledb::Value(std::move(*$1)); delete $1; }
    | TOK_MINUS TOK_INT_LIT     { $$ = new simpledb::Value(-$2); }
    | TOK_MINUS TOK_FLOAT_LIT   { $$ = new simpledb::Value(-$2); }
    | TOK_PLUS TOK_INT_LIT      { $$ = new simpledb::Value($2); }
    | TOK_PLUS TOK_FLOAT_LIT    { $$ = new simpledb::Value($2); }
    ;

/* ---- UPDATE ---- */

update_stmt:
    TOK_UPDATE TOK_IDENT TOK_SET assignment_list opt_where {
        $$ = new simpledb::UpdateStmt();
        $$->table = *$2; delete $2;
        $$->assignments = std::move(*$4); delete $4;
        $$->where.reset($5);
    }
    ;

assignment_list:
    TOK_IDENT TOK_EQ literal_value {
        $$ = new std::vector<std::pair<std::string, simpledb::Value>>();
        $$->emplace_back(*$1, std::move(*$3)); delete $1; delete $3;
    }
    | assignment_list TOK_COMMA TOK_IDENT TOK_EQ literal_value {
        $$ = $1;
        $$->emplace_back(*$3, std::move(*$5)); delete $3; delete $5;
    }
    ;

/* ---- DELETE ---- */

delete_stmt:
    TOK_DELETE TOK_FROM TOK_IDENT opt_where {
        $$ = new simpledb::DeleteStmt();
        $$->table = *$3; delete $3;
        $$->where.reset($4);
    }
    ;

/* ---- Expressions ---- */

expr:
    or_expr                     { $$ = $1; }
    ;

or_expr:
    and_expr                    { $$ = $1; }
    | or_expr TOK_OR and_expr   {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary;
        e->binop = simpledb::BinOp::Or;
        e->lhs.reset($1); e->rhs.reset($3);
        $$ = e;
    }
    ;

and_expr:
    not_expr                    { $$ = $1; }
    | and_expr TOK_AND not_expr {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary;
        e->binop = simpledb::BinOp::And;
        e->lhs.reset($1); e->rhs.reset($3);
        $$ = e;
    }
    ;

not_expr:
    cmp_expr                    { $$ = $1; }
    | TOK_NOT not_expr          {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Unary;
        e->unop = simpledb::UnOp::Not;
        e->operand.reset($2);
        $$ = e;
    }
    ;

cmp_expr:
    add_expr                    { $$ = $1; }
    | add_expr TOK_EQ add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Eq;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_NE add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Ne;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_LT add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Lt;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_LE add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Le;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_GT add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Gt;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_GE add_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Ge;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    ;

add_expr:
    mul_expr                    { $$ = $1; }
    | add_expr TOK_PLUS mul_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Add;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | add_expr TOK_MINUS mul_expr {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Sub;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    ;

mul_expr:
    unary_expr                  { $$ = $1; }
    | mul_expr TOK_STAR unary_expr  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Mul;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    | mul_expr TOK_SLASH unary_expr {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Binary; e->binop = simpledb::BinOp::Div;
        e->lhs.reset($1); e->rhs.reset($3); $$ = e;
    }
    ;

unary_expr:
    primary_expr                { $$ = $1; }
    | TOK_MINUS unary_expr %prec UMINUS {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Unary;
        e->unop = simpledb::UnOp::Neg;
        e->operand.reset($2);
        $$ = e;
    }
    | TOK_PLUS unary_expr       { $$ = $2; }
    ;

primary_expr:
    TOK_LPAREN expr TOK_RPAREN  { $$ = $2; }
    | TOK_NULL                  {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Literal;
        e->literal = simpledb::Value();
        $$ = e;
    }
    | TOK_INT_LIT               {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Literal;
        e->literal = simpledb::Value($1);
        $$ = e;
    }
    | TOK_FLOAT_LIT             {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Literal;
        e->literal = simpledb::Value($1);
        $$ = e;
    }
    | TOK_STR_LIT               {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Literal;
        e->literal = simpledb::Value(std::move(*$1)); delete $1;
        $$ = e;
    }
    | TOK_IDENT                 {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Column;
        e->column = *$1; delete $1;
        $$ = e;
    }
    | TOK_IDENT TOK_DOT TOK_IDENT {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Column;
        e->table = *$1; delete $1;
        e->column = *$3; delete $3;
        $$ = e;
    }
    | aggregate_expr            { $$ = $1; }
    ;

aggregate_expr:
    TOK_COUNT TOK_LPAREN TOK_STAR TOK_RPAREN {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Aggregate;
        e->agg = simpledb::AggFunc::Count;
        e->star = true;
        $$ = e;
    }
    | TOK_COUNT TOK_LPAREN expr TOK_RPAREN {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Aggregate;
        e->agg = simpledb::AggFunc::Count;
        e->operand.reset($3);
        $$ = e;
    }
    | TOK_SUM TOK_LPAREN expr TOK_RPAREN {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Aggregate;
        e->agg = simpledb::AggFunc::Sum;
        e->operand.reset($3);
        $$ = e;
    }
    | TOK_AVG TOK_LPAREN expr TOK_RPAREN {
        auto e = new simpledb::Expr();
        e->kind = simpledb::ExprKind::Aggregate;
        e->agg = simpledb::AggFunc::Avg;
        e->operand.reset($3);
        $$ = e;
    }
    ;

%%

void yyerror(YYLTYPE* yylloc, yyscan_t /*scanner*/, simpledb::Statement* /*result*/,
             const char* msg) {
    g_parse_error = "syntax error at line " + std::to_string(yylloc->first_line) +
                    ", column " + std::to_string(yylloc->first_column) + ": " + msg;
}

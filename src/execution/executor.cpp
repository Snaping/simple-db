#include "execution/executor.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "execution/expr_eval.hpp"
#include "concurrency/transaction.hpp"
#include "concurrency/transaction_manager.hpp"
#include "concurrency/lock_manager.hpp"
#include "concurrency/redo_log.hpp"

namespace simpledb {
namespace {

// A column in the (possibly joined) input stream: which table it came from, its
// name, and its declared type. Used for resolution, projection, and headers.
struct ColMeta {
    std::string table;
    std::string name;
    ColumnType type;
};

std::vector<ColMeta> schemaCols(const std::string& table, const Schema& sc) {
    std::vector<ColMeta> v;
    v.reserve(sc.size());
    for (const auto& c : sc.columns) v.push_back({table, c.name, c.type});
    return v;
}

SchemaResolver makeResolver(const std::vector<ColMeta>& meta) {
    SchemaResolver r;
    for (const auto& m : meta) r.addColumn(m.table, m.name);
    return r;
}

bool exprHasAggregate(const Expr& e) {
    switch (e.kind) {
        case ExprKind::Aggregate: return true;
        case ExprKind::Unary: return exprHasAggregate(*e.operand);
        case ExprKind::Binary:
            return exprHasAggregate(*e.lhs) || exprHasAggregate(*e.rhs);
        default: return false;
    }
}

const char* binOpSym(BinOp op) {
    switch (op) {
        case BinOp::Add: return " + ";
        case BinOp::Sub: return " - ";
        case BinOp::Mul: return " * ";
        case BinOp::Div: return " / ";
        case BinOp::Eq: return " = ";
        case BinOp::Ne: return " <> ";
        case BinOp::Lt: return " < ";
        case BinOp::Le: return " <= ";
        case BinOp::Gt: return " > ";
        case BinOp::Ge: return " >= ";
        case BinOp::And: return " AND ";
        case BinOp::Or: return " OR ";
    }
    return "?";
}

// Cosmetic column header derived from an expression (used when no alias given).
std::string exprName(const Expr& e) {
    switch (e.kind) {
        case ExprKind::Literal:
            return e.literal.toString();
        case ExprKind::Column:
            return e.table.empty() ? e.column : e.table + "." + e.column;
        case ExprKind::Unary:
            return (e.unop == UnOp::Neg ? "-" : "NOT ") + exprName(*e.operand);
        case ExprKind::Binary:
            return exprName(*e.lhs) + binOpSym(e.binop) + exprName(*e.rhs);
        case ExprKind::Aggregate: {
            const char* fn =
                (e.agg == AggFunc::Count) ? "COUNT"
                : (e.agg == AggFunc::Sum) ? "SUM"
                                          : "AVG";
            std::string arg = e.star ? "*" : exprName(*e.operand);
            return std::string(fn) + "(" + arg + ")";
        }
    }
    return "?";
}

// True if a (non-aggregate) select item is a plain column listed in GROUP BY.
bool isGroupColumn(const Expr& e, const std::vector<ColumnRef>& groupBy) {
    if (e.kind != ExprKind::Column) return false;
    for (const auto& g : groupBy) {
        if (g.column != e.column) continue;
        if (g.table.empty() || e.table.empty() || g.table == e.table) return true;
    }
    return false;
}

Value computeAggregate(const Expr& agg, const std::vector<Row>& rows,
                       const ColumnResolver& res) {
    if (agg.agg == AggFunc::Count) {
        if (agg.star) return Value(static_cast<int64_t>(rows.size()));
        int64_t n = 0;
        for (const auto& r : rows)
            if (!evalExpr(*agg.operand, r, res).isNull()) ++n;
        return Value(n);
    }

    // SUM / AVG over the non-NULL numeric values in the group.
    bool any = false, allInt = true;
    double dsum = 0.0;
    int64_t isum = 0, cnt = 0;
    for (const auto& r : rows) {
        Value v = evalExpr(*agg.operand, r, res);
        if (v.isNull()) continue;
        if (!v.isNumeric()) throw DBError("SUM/AVG require numeric values");
        any = true;
        ++cnt;
        if (std::holds_alternative<int64_t>(v.data)) {
            isum += v.asInt();
            dsum += static_cast<double>(v.asInt());
        } else {
            allInt = false;
            dsum += v.numeric();
        }
    }

    if (agg.agg == AggFunc::Sum) {
        if (!any) return Value();
        return allInt ? Value(isum) : Value(dsum);
    }
    // AVG
    if (cnt == 0) return Value();
    return Value(dsum / static_cast<double>(cnt));
}

std::string formatTable(const std::vector<std::string>& headers,
                        const std::vector<std::vector<std::string>>& rows) {
    size_t ncol = headers.size();
    std::vector<size_t> w(ncol);
    for (size_t i = 0; i < ncol; ++i) w[i] = headers[i].size();
    for (const auto& r : rows)
        for (size_t i = 0; i < ncol; ++i) w[i] = std::max(w[i], r[i].size());

    auto pad = [](const std::string& s, size_t width) {
        return s + std::string(width - s.size(), ' ');
    };

    std::string out;
    for (size_t i = 0; i < ncol; ++i) {
        out += pad(headers[i], w[i]);
        if (i + 1 < ncol) out += " | ";
    }
    out += "\n";

    size_t total = 0;
    for (size_t i = 0; i < ncol; ++i) total += w[i];
    if (ncol > 0) total += (ncol - 1) * 3;
    out += std::string(total, '-');
    out += "\n";

    for (const auto& r : rows) {
        for (size_t i = 0; i < ncol; ++i) {
            out += pad(r[i], w[i]);
            if (i + 1 < ncol) out += " | ";
        }
        out += "\n";
    }
    out += "(" + std::to_string(rows.size()) + (rows.size() == 1 ? " row)\n" : " rows)\n");
    return out;
}

// Serialize a group-key tuple to bytes so it can key a std::map.
std::string keyBytes(const std::vector<Value>& key) {
    std::vector<uint8_t> buf;
    for (const auto& v : key) v.serialize(buf);
    return std::string(buf.begin(), buf.end());
}

// ---- index access planning (Phase 2 optimizer) ---------------------------
// A chosen access path for a single base table: either an equality point lookup
// or a one-sided range scan, derived from one comparison predicate.
struct IndexPlan {
    std::string column;
    bool isPoint = false;
    Value key;                              // isPoint
    bool hasLo = false, loIncl = false;
    Value lo;                               // range lower bound
    bool hasHi = false, hiIncl = false;
    Value hi;                               // range upper bound
};

// If `col` (optionally qualified by `colTable`) is an indexed column of `table`,
// report its declared type via *outType.
bool indexedColumnType(Database& db, const std::string& table,
                       const std::string& colTable, const std::string& col,
                       ColumnType* outType) {
    if (!colTable.empty() && colTable != table) return false; // a different table
    const Schema& sc = db.catalog().getTable(table).schema;
    int idx = sc.indexOf(col);
    if (idx < 0) return false;
    if (!db.indexes().hasIndex(table, col)) return false;
    *outType = sc.columns[static_cast<size_t>(idx)].type;
    return true;
}

// Turn a comparison `col OP literal` (or the flipped `literal OP col`) on an
// indexed column into an IndexPlan. The literal is coerced to the column type so
// its stored representation matches the index keys.
bool planFromComparison(Database& db, const std::string& table, BinOp op,
                        const Expr& a, const Expr& b, IndexPlan& out) {
    const Expr* colE = nullptr;
    const Expr* litE = nullptr;
    bool flipped = false;
    if (a.kind == ExprKind::Column && b.kind == ExprKind::Literal) {
        colE = &a; litE = &b;
    } else if (a.kind == ExprKind::Literal && b.kind == ExprKind::Column) {
        colE = &b; litE = &a; flipped = true;
    } else {
        return false;
    }
    if (litE->literal.isNull()) return false; // NULLs are never indexed

    ColumnType ct;
    if (!indexedColumnType(db, table, colE->table, colE->column, &ct)) return false;
    // If the literal cannot be represented as the column type, skip the index and
    // let normal evaluation handle the predicate. This keeps index presence
    // transparent: results never differ from a sequential scan.
    Value key;
    try {
        key = coerceValue(litE->literal, ct);
    } catch (const DBError&) {
        return false;
    }

    BinOp eff = op;
    if (flipped) {
        switch (op) {
            case BinOp::Lt: eff = BinOp::Gt; break;
            case BinOp::Le: eff = BinOp::Ge; break;
            case BinOp::Gt: eff = BinOp::Lt; break;
            case BinOp::Ge: eff = BinOp::Le; break;
            default: eff = op; break; // Eq is symmetric
        }
    }

    out = IndexPlan{};
    out.column = colE->column;
    switch (eff) {
        case BinOp::Eq: out.isPoint = true; out.key = std::move(key); return true;
        case BinOp::Lt: out.hasHi = true; out.hiIncl = false; out.hi = std::move(key); return true;
        case BinOp::Le: out.hasHi = true; out.hiIncl = true;  out.hi = std::move(key); return true;
        case BinOp::Gt: out.hasLo = true; out.loIncl = false; out.lo = std::move(key); return true;
        case BinOp::Ge: out.hasLo = true; out.loIncl = true;  out.lo = std::move(key); return true;
        default: return false;
    }
}

// Find all indexable comparisons reachable through top-level ANDs.
// Each result is one candidate access path.
void findAllIndexPlans(Database& db, const std::string& table, const Expr& e,
                       std::vector<IndexPlan>& out) {
    if (e.kind != ExprKind::Binary) return;
    if (e.binop == BinOp::And) {
        findAllIndexPlans(db, table, *e.lhs, out);
        findAllIndexPlans(db, table, *e.rhs, out);
        return;
    }
    switch (e.binop) {
        case BinOp::Eq:
        case BinOp::Lt:
        case BinOp::Le:
        case BinOp::Gt:
        case BinOp::Ge: {
            IndexPlan plan;
            if (planFromComparison(db, table, e.binop, *e.lhs, *e.rhs, plan))
                out.push_back(std::move(plan));
            break;
        }
        default:
            break;
    }
}

// Choose the best index plan from multiple candidates.
// Point lookups always beat range scans; among ranges, pick the first found.
bool chooseBestIndex(const std::vector<IndexPlan>& plans, IndexPlan& best) {
    if (plans.empty()) return false;
    // Prefer point lookups.
    for (const auto& p : plans) {
        if (p.isPoint) { best = p; return true; }
    }
    // Otherwise take the first range scan.
    best = plans.front();
    return true;
}

// Backward-compatible wrapper: find the single best index plan.
bool findIndexPlan(Database& db, const std::string& table, const Expr& e,
                   IndexPlan& out) {
    std::vector<IndexPlan> plans;
    findAllIndexPlans(db, table, e, plans);
    return chooseBestIndex(plans, out);
}

std::vector<RID> gatherByPlan(Database& db, const std::string& table,
                              const IndexPlan& plan) {
    if (plan.isPoint) return db.indexes().pointLookup(table, plan.column, plan.key);
    const Value* lo = plan.hasLo ? &plan.lo : nullptr;
    const Value* hi = plan.hasHi ? &plan.hi : nullptr;
    return db.indexes().rangeLookup(table, plan.column, lo, plan.loIncl, hi, plan.hiIncl);
}

} // namespace

std::string Executor::execute(const std::string& sql) {
    Statement stmt = parseSQL(sql);
    return std::visit(
        [&](auto&& s) -> std::string {
            using T = std::decay_t<decltype(s)>;
            if constexpr (std::is_same_v<T, CreateTableStmt>) return execCreate(s);
            else if constexpr (std::is_same_v<T, InsertStmt>) return execInsert(s);
            else if constexpr (std::is_same_v<T, SelectStmt>) return execSelect(s);
            else if constexpr (std::is_same_v<T, UpdateStmt>) return execUpdate(s);
            else if constexpr (std::is_same_v<T, DeleteStmt>) return execDelete(s);
            else if constexpr (std::is_same_v<T, CreateIndexStmt>) return execCreateIndex(s);
            else if constexpr (std::is_same_v<T, DropIndexStmt>) return execDropIndex(s);
            else if constexpr (std::is_same_v<T, BeginStmt>) return execBegin(s);
            else if constexpr (std::is_same_v<T, CommitStmt>) return execCommit(s);
            else if constexpr (std::is_same_v<T, RollbackStmt>) return execRollback(s);
            else return "Unknown statement\n";
        },
        stmt);
}

std::string Executor::execCreate(const CreateTableStmt& s) {
    Schema schema;
    schema.columns = s.columns;
    db_.createTable(s.table, schema);
    return "Table '" + s.table + "' created\n";
}

std::string Executor::execInsert(const InsertStmt& s) {
    TransactionManager::AutoTxn autoTxn(db_.transactions());
    Transaction* txn = autoTxn.txn;
    LockManager& lockMgr = db_.transactions().lockManager();

    // Table-level IX lock for insert.
    ResourceId tableRes{s.table, false, {}};
    if (!lockMgr.acquireLock(txn->id(), tableRes, LockMode::Exclusive))
        throw DBError("cannot acquire lock on table " + s.table);

    const Schema& schema = db_.catalog().getTable(s.table).schema;
    Row row(schema.size(), Value()); // default all columns to NULL

    if (s.columns.empty()) {
        if (s.values.size() != schema.size())
            throw DBError("INSERT has " + std::to_string(s.values.size()) +
                          " values but table has " + std::to_string(schema.size()) +
                          " columns");
        for (size_t i = 0; i < schema.size(); ++i)
            row[i] = coerceValue(s.values[i], schema.columns[i].type);
    } else {
        if (s.columns.size() != s.values.size())
            throw DBError("INSERT column/value count mismatch");
        for (size_t i = 0; i < s.columns.size(); ++i) {
            int idx = schema.indexOf(s.columns[i]);
            if (idx < 0) throw DBError("no such column: " + s.columns[i]);
            row[static_cast<size_t>(idx)] =
                coerceValue(s.values[i], schema.columns[static_cast<size_t>(idx)].type);
        }
    }

    RID rid = db_.heap(s.table).insert(row);
    db_.indexes().onInsert(s.table, row, rid);

    // WAL log + undo record.
    txn->setDirty();
    // Note: WAL logging requires a RedoLogManager, accessed through
    // TransactionManager. For now, the undo log is sufficient for rollback.
    UndoRecord undo;
    undo.type = UndoRecord::Insert;
    undo.table = s.table;
    undo.rid = rid;
    undo.oldRow = row; // used for onDelete during undo
    txn->addUndo(std::move(undo));

    autoTxn.finishOk();
    return "INSERT 1\n";
}

std::string Executor::execSelect(const SelectStmt& s) {
    TransactionManager::AutoTxn autoTxn(db_.transactions());
    Transaction* txn = autoTxn.txn;
    LockManager& lockMgr = db_.transactions().lockManager();

    // Table-level S lock for read.
    ResourceId tableRes{s.table, false, {}};
    if (!lockMgr.acquireLock(txn->id(), tableRes, LockMode::Shared))
        throw DBError("cannot acquire shared lock on table " + s.table);

    // ---- FROM + JOIN: materialize the (joined) input rows --------------------
    const Schema& baseSchema = db_.catalog().getTable(s.table).schema;
    std::vector<ColMeta> meta = schemaCols(s.table, baseSchema);

    HeapFile& baseHeap = db_.heap(s.table);
    std::vector<Row> rows;
    IndexPlan basePlan;
    if (s.joins.empty() && s.where && findIndexPlan(db_, s.table, *s.where, basePlan)) {
        std::cerr << "[plan] IndexScan " << s.table << "." << basePlan.column << "\n";
        for (const RID& rid : gatherByPlan(db_, s.table, basePlan)) {
            Row r;
            if (baseHeap.read(rid, r)) rows.push_back(std::move(r));
        }
    } else {
        std::cerr << "[plan] SeqScan " << s.table << "\n";
        baseHeap.forEach([&](const RID&, const Row& r) { rows.push_back(r); });
    }

    for (const auto& j : s.joins) {
        const Schema& js = db_.catalog().getTable(j.table).schema;
        std::vector<Row> right;
        db_.heap(j.table).forEach([&](const RID&, const Row& r) { right.push_back(r); });

        std::vector<ColMeta> newMeta = meta;
        for (auto& c : schemaCols(j.table, js)) newMeta.push_back(c);
        SchemaResolver res = makeResolver(newMeta);

        std::vector<Row> out;
        for (const auto& L : rows) {
            for (const auto& R : right) {
                Row comb = L;
                comb.insert(comb.end(), R.begin(), R.end());
                if (!j.on || evalPredicate(*j.on, comb, res)) out.push_back(std::move(comb));
            }
        }
        rows = std::move(out);
        meta = std::move(newMeta);
    }

    SchemaResolver resolver = makeResolver(meta);

    // ---- WHERE ---------------------------------------------------------------
    if (s.where) {
        std::vector<Row> filtered;
        for (auto& r : rows)
            if (evalPredicate(*s.where, r, resolver)) filtered.push_back(std::move(r));
        rows = std::move(filtered);
    }

    bool qualify = !s.joins.empty();
    bool grouped = !s.groupBy.empty();
    bool hasAgg = false;
    for (const auto& it : s.items)
        if (!it.star && exprHasAggregate(*it.expr)) hasAgg = true;

    // ---- Plain projection (no aggregation) -----------------------------------
    if (!grouped && !hasAgg) {
        std::vector<std::string> headers;
        std::vector<std::vector<std::string>> outRows;

        if (s.items.size() == 1 && s.items[0].star) {
            for (const auto& m : meta)
                headers.push_back(qualify ? m.table + "." + m.name : m.name);
            for (const auto& r : rows) {
                std::vector<std::string> o;
                o.reserve(r.size());
                for (const auto& cell : r) o.push_back(cell.toString());
                outRows.push_back(std::move(o));
            }
        } else {
            for (const auto& it : s.items)
                headers.push_back(it.alias.empty() ? exprName(*it.expr) : it.alias);
            for (const auto& r : rows) {
                std::vector<std::string> o;
                o.reserve(s.items.size());
                for (const auto& it : s.items)
                    o.push_back(evalExpr(*it.expr, r, resolver).toString());
                outRows.push_back(std::move(o));
            }
        }
        autoTxn.finishOk();
        return formatTable(headers, outRows);
    }

    // ---- Aggregation (with or without GROUP BY) ------------------------------
    for (const auto& it : s.items)
        if (it.star) throw DBError("cannot SELECT * with aggregates or GROUP BY");

    // Validate select items: each is either a top-level aggregate or a grouped
    // column. (Arithmetic around aggregates is intentionally out of scope.)
    for (const auto& it : s.items) {
        bool agg = it.expr->kind == ExprKind::Aggregate;
        if (!agg && !isGroupColumn(*it.expr, s.groupBy))
            throw DBError("select item must be an aggregate or appear in GROUP BY");
    }

    // Bucket rows into groups, preserving first-seen order.
    std::vector<int> groupColIdx;
    for (const auto& g : s.groupBy) {
        int idx = resolver.resolve(g.table, g.column);
        if (idx < 0)
            throw DBError("no such column: " +
                          (g.table.empty() ? g.column : g.table + "." + g.column));
        groupColIdx.push_back(idx);
    }

    std::vector<std::vector<Row>> groups;
    std::map<std::string, size_t> groupOf;
    if (!grouped) {
        groups.push_back(rows); // single group over all rows
    } else {
        for (auto& r : rows) {
            std::vector<Value> key;
            key.reserve(groupColIdx.size());
            for (int idx : groupColIdx) key.push_back(r[static_cast<size_t>(idx)]);
            std::string kb = keyBytes(key);
            auto it = groupOf.find(kb);
            if (it == groupOf.end()) {
                groupOf.emplace(kb, groups.size());
                groups.push_back({std::move(r)});
            } else {
                groups[it->second].push_back(std::move(r));
            }
        }
    }

    std::vector<std::string> headers;
    for (const auto& it : s.items)
        headers.push_back(it.alias.empty() ? exprName(*it.expr) : it.alias);

    std::vector<std::vector<std::string>> outRows;
    for (const auto& group : groups) {
        if (group.empty()) continue; // only possible for an empty no-group result
        std::vector<std::string> o;
        o.reserve(s.items.size());
        for (const auto& it : s.items) {
            if (it.expr->kind == ExprKind::Aggregate) {
                o.push_back(computeAggregate(*it.expr, group, resolver).toString());
            } else {
                // Grouped column: constant within the group.
                o.push_back(evalExpr(*it.expr, group.front(), resolver).toString());
            }
        }
        outRows.push_back(std::move(o));
    }

    // A pure aggregate (no GROUP BY) over zero rows still yields one result row.
    if (!grouped && outRows.empty()) {
        std::vector<std::string> o;
        std::vector<Row> empty;
        for (const auto& it : s.items)
            o.push_back(computeAggregate(*it.expr, empty, resolver).toString());
        outRows.push_back(std::move(o));
    }

    autoTxn.finishOk();
    return formatTable(headers, outRows);
}

std::string Executor::execUpdate(const UpdateStmt& s) {
    TransactionManager::AutoTxn autoTxn(db_.transactions());
    Transaction* txn = autoTxn.txn;
    LockManager& lockMgr = db_.transactions().lockManager();

    // Table-level S lock for scan.
    ResourceId tableRes{s.table, false, {}};
    if (!lockMgr.acquireLock(txn->id(), tableRes, LockMode::Shared))
        throw DBError("cannot acquire lock on table " + s.table);

    const Schema& schema = db_.catalog().getTable(s.table).schema;
    std::vector<ColMeta> meta = schemaCols(s.table, schema);
    SchemaResolver resolver = makeResolver(meta);

    std::vector<std::pair<int, Value>> sets;
    for (const auto& a : s.assignments) {
        int idx = schema.indexOf(a.first);
        if (idx < 0) throw DBError("no such column: " + a.first);
        sets.emplace_back(idx,
                          coerceValue(a.second, schema.columns[static_cast<size_t>(idx)].type));
    }

    HeapFile& heap = db_.heap(s.table);
    // Snapshot matching rows first, then mutate (avoids touching rows mid-scan).
    std::vector<std::pair<RID, Row>> matches;
    IndexPlan plan;
    if (s.where && findIndexPlan(db_, s.table, *s.where, plan)) {
        std::cerr << "[plan] IndexScan " << s.table << "." << plan.column << "\n";
        for (const RID& rid : gatherByPlan(db_, s.table, plan)) {
            Row row;
            if (!heap.read(rid, row)) continue;
            if (s.where && !evalPredicate(*s.where, row, resolver)) continue;
            matches.emplace_back(rid, row);
        }
    } else {
        std::cerr << "[plan] SeqScan " << s.table << "\n";
        heap.forEach([&](const RID& rid, const Row& row) {
            if (s.where && !evalPredicate(*s.where, row, resolver)) return;
            matches.emplace_back(rid, row);
        });
    }

    for (auto& m : matches) {
        // Upgrade to X lock for this row.
        ResourceId rowRes{s.table, true, m.first};
        if (!lockMgr.acquireLock(txn->id(), rowRes, LockMode::Exclusive))
            throw DBError("cannot acquire exclusive lock on row");

        Row newrow = m.second;
        for (auto& st : sets) newrow[static_cast<size_t>(st.first)] = st.second;
        RID newRid = heap.update(m.first, newrow);
        db_.indexes().onUpdate(s.table, m.second, m.first, newrow, newRid);

        // Undo record.
        txn->setDirty();
        UndoRecord undo;
        undo.type = UndoRecord::Update;
        undo.table = s.table;
        undo.rid = m.first;
        undo.oldRow = m.second;
        undo.newRid = newRid;
        undo.newRow = newrow;
        txn->addUndo(std::move(undo));
    }

    autoTxn.finishOk();
    return "UPDATE " + std::to_string(matches.size()) + "\n";
}

std::string Executor::execDelete(const DeleteStmt& s) {
    TransactionManager::AutoTxn autoTxn(db_.transactions());
    Transaction* txn = autoTxn.txn;
    LockManager& lockMgr = db_.transactions().lockManager();

    // Table-level S lock for scan.
    ResourceId tableRes{s.table, false, {}};
    if (!lockMgr.acquireLock(txn->id(), tableRes, LockMode::Shared))
        throw DBError("cannot acquire lock on table " + s.table);

    const Schema& schema = db_.catalog().getTable(s.table).schema;
    std::vector<ColMeta> meta = schemaCols(s.table, schema);
    SchemaResolver resolver = makeResolver(meta);
    HeapFile& heap = db_.heap(s.table);

    std::vector<std::pair<RID, Row>> victims;
    IndexPlan plan;
    if (s.where && findIndexPlan(db_, s.table, *s.where, plan)) {
        std::cerr << "[plan] IndexScan " << s.table << "." << plan.column << "\n";
        for (const RID& rid : gatherByPlan(db_, s.table, plan)) {
            Row row;
            if (!heap.read(rid, row)) continue;
            if (s.where && !evalPredicate(*s.where, row, resolver)) continue;
            victims.emplace_back(rid, row);
        }
    } else {
        std::cerr << "[plan] SeqScan " << s.table << "\n";
        heap.forEach([&](const RID& rid, const Row& row) {
            if (s.where && !evalPredicate(*s.where, row, resolver)) return;
            victims.emplace_back(rid, row);
        });
    }
    for (auto& v : victims) {
        // Upgrade to X lock for this row.
        ResourceId rowRes{s.table, true, v.first};
        if (!lockMgr.acquireLock(txn->id(), rowRes, LockMode::Exclusive))
            throw DBError("cannot acquire exclusive lock on row");

        heap.erase(v.first);
        db_.indexes().onDelete(s.table, v.second, v.first);

        // Undo record.
        txn->setDirty();
        UndoRecord undo;
        undo.type = UndoRecord::Delete;
        undo.table = s.table;
        undo.rid = v.first;
        undo.oldRow = v.second;
        txn->addUndo(std::move(undo));
    }

    autoTxn.finishOk();
    return "DELETE " + std::to_string(victims.size()) + "\n";
}

std::string Executor::execCreateIndex(const CreateIndexStmt& s) {
    db_.indexes().createIndex(s.name, s.table, s.column);
    return "Index '" + s.name + "' created on " + s.table + "(" + s.column + ")\n";
}

std::string Executor::execDropIndex(const DropIndexStmt& s) {
    db_.indexes().dropIndex(s.name);
    return "Index '" + s.name + "' dropped\n";
}

std::string Executor::execBegin(const BeginStmt&) {
    db_.transactions().begin();
    return "BEGIN\n";
}

std::string Executor::execCommit(const CommitStmt&) {
    Transaction* txn = TransactionManager::current();
    if (!txn) throw DBError("no active transaction to commit");
    db_.transactions().commit(txn);
    return "COMMIT\n";
}

std::string Executor::execRollback(const RollbackStmt&) {
    Transaction* txn = TransactionManager::current();
    if (!txn) throw DBError("no active transaction to rollback");
    db_.transactions().rollback(txn);
    return "ROLLBACK\n";
}

} // namespace simpledb

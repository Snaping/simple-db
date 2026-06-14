#pragma once
// A B+ tree mapping a Value key to the list of RIDs carrying that key.
//
// Design (teaching-grade but a real B+ tree, not a std::map wrapper):
//   * Internal nodes hold separator keys and child pointers.
//   * Leaf nodes hold keys with a parallel list of RID buckets (so a key may
//     map to many rows) and are singly linked left-to-right for range scans.
//   * Insertion splits full nodes bottom-up, copying the first key of a split
//     leaf up as a separator (classic B+ tree) and pushing the middle key up
//     when splitting an internal node.
//   * Deletion is lazy: the (key, rid) pair is removed and an emptied key is
//     dropped, but nodes are NOT merged/rebalanced. Lookups and range scans
//     stay correct; only space efficiency suffers. This keeps the trickiest
//     part of B+ trees (borrow/merge) out of scope.
//
// Keys must be non-NULL and mutually comparable (callers index a single typed
// column, so this holds). Value::compare provides the ordering.

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

#include "common/value.hpp"

namespace simpledb {

class BPlusTree {
public:
    explicit BPlusTree(int order = 64) : order_(order < 3 ? 3 : order) {
        root_ = std::make_unique<Node>();
        root_->leaf = true;
    }

    // Insert a (key, rid) association. Duplicate keys accumulate RIDs.
    void insert(const Value& key, const RID& rid) {
        InsertResult res = insertRec(root_.get(), key, rid);
        if (res.split) {
            auto newRoot = std::make_unique<Node>();
            newRoot->leaf = false;
            newRoot->keys.push_back(std::move(res.sepKey));
            newRoot->children.push_back(std::move(root_));
            newRoot->children.push_back(std::move(res.right));
            root_ = std::move(newRoot);
        }
    }

    // Remove one (key, rid) pair if present (lazy: no rebalancing).
    void erase(const Value& key, const RID& rid) {
        Node* leaf = findLeaf(key);
        int idx = lowerBound(leaf->keys, key);
        if (idx < static_cast<int>(leaf->keys.size()) &&
            leaf->keys[idx].compare(key) == 0) {
            auto& bucket = leaf->vals[idx];
            bucket.erase(std::remove(bucket.begin(), bucket.end(), rid), bucket.end());
            if (bucket.empty()) {
                leaf->keys.erase(leaf->keys.begin() + idx);
                leaf->vals.erase(leaf->vals.begin() + idx);
            }
        }
    }

    // All RIDs for an exact key (empty if absent).
    std::vector<RID> find(const Value& key) const {
        Node* leaf = findLeaf(key);
        int idx = lowerBound(leaf->keys, key);
        if (idx < static_cast<int>(leaf->keys.size()) &&
            leaf->keys[idx].compare(key) == 0) {
            return leaf->vals[idx];
        }
        return {};
    }

    // RIDs whose key falls in the (optionally open) interval. A null bound is
    // unbounded on that side.
    std::vector<RID> range(const Value* lo, bool loIncl, const Value* hi,
                           bool hiIncl) const {
        std::vector<RID> out;
        Node* leaf = lo ? findLeaf(*lo) : leftmostLeaf();
        while (leaf) {
            for (size_t i = 0; i < leaf->keys.size(); ++i) {
                const Value& k = leaf->keys[i];
                if (lo) {
                    int c = k.compare(*lo);
                    if (c < 0 || (c == 0 && !loIncl)) continue;
                }
                if (hi) {
                    int c = k.compare(*hi);
                    if (c > 0 || (c == 0 && !hiIncl)) return out; // past the top
                }
                out.insert(out.end(), leaf->vals[i].begin(), leaf->vals[i].end());
            }
            leaf = leaf->next;
        }
        return out;
    }

    // Number of distinct keys currently stored.
    size_t keyCount() const {
        size_t n = 0;
        for (Node* leaf = leftmostLeaf(); leaf; leaf = leaf->next)
            n += leaf->keys.size();
        return n;
    }

    bool empty() const { return keyCount() == 0; }

    // Clear the tree (used for transaction rollback index rebuild).
    void clear() {
        root_ = std::make_unique<Node>();
        root_->leaf = true;
    }

private:
    struct Node {
        bool leaf = false;
        std::vector<Value> keys;
        std::vector<std::unique_ptr<Node>> children;  // internal: keys.size()+1
        std::vector<std::vector<RID>> vals;           // leaf: parallel to keys
        Node* next = nullptr;                          // leaf chain
    };

    struct InsertResult {
        bool split = false;
        Value sepKey;
        std::unique_ptr<Node> right;
    };

    int order_;
    std::unique_ptr<Node> root_;

    int maxKeys() const { return order_ - 1; }

    // First index i with keys[i] >= k.
    static int lowerBound(const std::vector<Value>& keys, const Value& k) {
        int lo = 0, hi = static_cast<int>(keys.size());
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (keys[mid].compare(k) < 0) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    // First index i with keys[i] > k (also the child index to descend into).
    static int upperBound(const std::vector<Value>& keys, const Value& k) {
        int lo = 0, hi = static_cast<int>(keys.size());
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (keys[mid].compare(k) <= 0) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    }

    Node* findLeaf(const Value& k) const {
        Node* node = root_.get();
        while (!node->leaf) node = node->children[upperBound(node->keys, k)].get();
        return node;
    }

    Node* leftmostLeaf() const {
        Node* node = root_.get();
        while (!node->leaf) node = node->children[0].get();
        return node;
    }

    InsertResult insertRec(Node* node, const Value& key, const RID& rid) {
        if (node->leaf) {
            int idx = lowerBound(node->keys, key);
            if (idx < static_cast<int>(node->keys.size()) &&
                node->keys[idx].compare(key) == 0) {
                node->vals[idx].push_back(rid); // duplicate key
                return {};
            }
            node->keys.insert(node->keys.begin() + idx, key);
            node->vals.insert(node->vals.begin() + idx, std::vector<RID>{rid});
            if (static_cast<int>(node->keys.size()) <= maxKeys()) return {};

            // Split leaf: right half moves out; its first key copies up.
            int n = static_cast<int>(node->keys.size());
            int mid = n / 2;
            auto right = std::make_unique<Node>();
            right->leaf = true;
            for (int i = mid; i < n; ++i) {
                right->keys.push_back(std::move(node->keys[i]));
                right->vals.push_back(std::move(node->vals[i]));
            }
            node->keys.resize(mid);
            node->vals.resize(mid);
            right->next = node->next;
            node->next = right.get();
            InsertResult res;
            res.split = true;
            res.sepKey = right->keys.front();
            res.right = std::move(right);
            return res;
        }

        int childIdx = upperBound(node->keys, key);
        InsertResult sub = insertRec(node->children[childIdx].get(), key, rid);
        if (!sub.split) return {};

        node->keys.insert(node->keys.begin() + childIdx, std::move(sub.sepKey));
        node->children.insert(node->children.begin() + childIdx + 1, std::move(sub.right));
        if (static_cast<int>(node->keys.size()) <= maxKeys()) return {};

        // Split internal: middle key pushes up and leaves both halves.
        int n = static_cast<int>(node->keys.size());
        int mid = n / 2;
        InsertResult res;
        res.split = true;
        res.sepKey = std::move(node->keys[mid]);
        auto right = std::make_unique<Node>();
        right->leaf = false;
        for (int i = mid + 1; i < n; ++i) right->keys.push_back(std::move(node->keys[i]));
        for (int i = mid + 1; i <= n; ++i)
            right->children.push_back(std::move(node->children[i]));
        node->keys.resize(mid);
        node->children.resize(mid + 1);
        res.right = std::move(right);
        return res;
    }
};

} // namespace simpledb

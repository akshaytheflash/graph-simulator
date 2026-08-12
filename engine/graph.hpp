// Graph data structure: adjacency-list based, supports directed/undirected,
// weighted edges, per-edge/per-node fail state, and in-place dynamic mutation
// (add/delete node, add/delete edge, change metrics, fail/restore).
#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "json.hpp"

namespace dsa {

struct Node {
    std::string id;
    double x = 0, y = 0;
    bool failed = false;
};

struct Edge {
    int64_t id = 0;
    std::string from, to;
    double weight = 1.0;
    double latency = 1.0;
    double bandwidth = 1.0;  // capacity; 0 means no bandwidth constraint
    double cost = 1.0;
    double congestion = 0.0;  // transient traffic-derived load factor (>= 0)
    bool failed = false;
    bool directed = false;
};

// The core graph. Nodes stored in a vector; id -> vector index map.
// Adjacency lists reference edge ids; caller resolves edge metadata via edgeMap.
class Graph {
public:
    // ---- queries -----------------------------------------------------------
    int nodeCount() const { return (int)nodes_.size(); }
    int edgeCount() const { return (int)edges_.size(); }
    bool directed() const { return directed_; }
    void setDirected(bool d) { directed_ = d; }

    int nodeIndex(const std::string& id) const {
        auto it = index_.find(id);
        return it == index_.end() ? -1 : it->second;
    }
    bool hasNode(const std::string& id) const { return index_.find(id) != index_.end(); }
    const Node& node(int idx) const { return nodes_[idx]; }
    const Node& node(const std::string& id) const { return nodes_[index_.at(id)]; }
    Node& nodeMut(int idx) { return nodes_[idx]; }

    const Edge* edgeById(int64_t id) const {
        auto it = edgeMap_.find(id);
        return it == edgeMap_.end() ? nullptr : &edges_[it->second];
    }
    Edge* edgeByIdMut(int64_t id) {
        auto it = edgeMap_.find(id);
        return it == edgeMap_.end() ? nullptr : &edges_[it->second];
    }

    // Number of edge ids incident to a node index.
    const std::vector<int64_t>& adj(int idx) const { return adj_[idx]; }

    // Active edge test: edge not failed and both endpoints present/not failed.
    bool edgeActive(const Edge& e) const {
        if (e.failed) return false;
        int a = nodeIndex(e.from);
        int b = nodeIndex(e.to);
        if (a < 0 || b < 0) return false;
        if (nodes_[a].failed || nodes_[b].failed) return false;
        return true;
    }

    // ---- mutations ---------------------------------------------------------
    void clear() {
        nodes_.clear();
        edges_.clear();
        index_.clear();
        adj_.clear();
        edgeMap_.clear();
        nextEdgeId_ = 1;
    }

    bool addNode(const std::string& id, double x, double y) {
        if (hasNode(id)) return false;
        index_[id] = (int)nodes_.size();
        nodes_.push_back(Node{id, x, y, false});
        adj_.emplace_back();
        return true;
    }

    // Adds an edge. Returns its id, or 0 on failure (missing nodes or
    // duplicate single directed edge disabled; duplicates allowed generally).
    int64_t addEdge(const std::string& from, const std::string& to, double weight,
                    double latency, double bandwidth, double cost,
                    bool directed) {
        if (!hasNode(from) || !hasNode(to)) return 0;
        Edge e;
        e.id = nextEdgeId_++;
        e.from = from;
        e.to = to;
        e.weight = weight;
        e.latency = latency;
        e.bandwidth = bandwidth;
        e.cost = cost;
        e.failed = false;
        e.directed = directed;
        int64_t id = e.id;
        edges_.push_back(std::move(e));
        edgeMap_[id] = (int)edges_.size() - 1;
        int fi = nodeIndex(from), ti = nodeIndex(to);
        adj_[fi].push_back(id);
        if (!directed && ti != fi) adj_[ti].push_back(id);
        return id;
    }

    bool deleteNode(const std::string& id) {
        int idx = nodeIndex(id);
        if (idx < 0) return false;
        // Remove edges touching the node.
        std::vector<int64_t> remove;
        for (auto& e : edges_)
            if (e.from == id || e.to == id) remove.push_back(e.id);
        for (int64_t eid : remove) deleteEdgeId(eid);
        // Swap-remove node vector.
        int last = (int)nodes_.size() - 1;
        index_.erase(id);
        if (idx != last) {
            nodes_[idx] = nodes_[last];
            index_[nodes_[idx].id] = idx;
            adj_[idx] = std::move(adj_[last]);
        }
        nodes_.pop_back();
        adj_.pop_back();
        return true;
    }

    bool deleteEdgeId(int64_t id) {
        auto it = edgeMap_.find(id);
        if (it == edgeMap_.end()) return false;
        int pos = it->second;
        Edge& e = edges_[pos];
        int fi = nodeIndex(e.from), ti = nodeIndex(e.to);
        if (fi >= 0) removeFromAdj(fi, id);
        if (ti >= 0 && !e.directed && ti != fi) removeFromAdj(ti, id);
        // swap-remove edges_
        int last = (int)edges_.size() - 1;
        if (pos != last) {
            edges_[pos] = edges_[last];
            edgeMap_[edges_[pos].id] = pos;
        }
        edges_.pop_back();
        edgeMap_.erase(id);
        return true;
    }

    bool deleteEdgePair(const std::string& from, const std::string& to) {
        std::vector<int64_t> ids;
        for (auto& e : edges_)
            if (e.from == from && e.to == to) ids.push_back(e.id);
        if (ids.empty()) return false;
        for (int64_t id : ids) deleteEdgeId(id);
        return true;
    }

    // Modify an edge in place. Returns false if not found.
    bool updateEdge(int64_t id, const double* weight = nullptr,
                    const double* latency = nullptr,
                    const double* bandwidth = nullptr,
                    const double* cost = nullptr, bool* failed = nullptr) {
        auto it = edgeMap_.find(id);
        if (it == edgeMap_.end()) return false;
        Edge& e = edges_[it->second];
        if (weight) e.weight = *weight;
        if (latency) e.latency = *latency;
        if (bandwidth) e.bandwidth = *bandwidth;
        if (cost) e.cost = *cost;
        if (failed) e.failed = *failed;
        return true;
    }

    bool setEdgeFailed(int64_t id, bool f) {
        auto it = edgeMap_.find(id);
        if (it == edgeMap_.end()) return false;
        edges_[it->second].failed = f;
        return true;
    }
    bool setNodeFailed(const std::string& id, bool f) {
        int idx = nodeIndex(id);
        if (idx < 0) return false;
        nodes_[idx].failed = f;
        return true;
    }

    // Reposition a node (used by the visual editor / A* geometry).
    bool setNodePos(const std::string& id, double x, double y) {
        int idx = nodeIndex(id);
        if (idx < 0) return false;
        nodes_[idx].x = x;
        nodes_[idx].y = y;
        return true;
    }

    // ---- iteration ---------------------------------------------------------
    const std::vector<Node>& nodes() const { return nodes_; }
    const std::vector<Edge>& edges() const { return edges_; }
    std::vector<Node>& nodesMutAll() { return nodes_; }
    std::vector<Edge>& edgesMutAll() { return edges_; }
    const std::vector<Node>& nodesExport() const { return nodes_; }

    // Linear position of an edge id in the edges vector (for load arrays).
    bool edgePos(int64_t id, size_t& pos) const {
        auto it = edgeMap_.find(id);
        if (it == edgeMap_.end()) return false;
        pos = (size_t)it->second;
        return true;
    }
    Edge& edgeRef(size_t pos) { return edges_[pos]; }
    const Edge& edgeRef(size_t pos) const { return edges_[pos]; }
    void setEdgeCongestion(int64_t id, double v) {
        auto it = edgeMap_.find(id);
        if (it != edgeMap_.end()) edges_[it->second].congestion = v;
    }

    // Weighted degree using active edges.
    int degree(int idx, bool activeOnly = true) const {
        int d = 0;
        for (int64_t eid : adj_[idx]) {
            const Edge* e = edgeById(eid);
            if (!e) continue;
            if (activeOnly && !edgeActive(*e)) continue;
            ++d;
        }
        return d;
    }

    // Neighbor node indices of idx (deduped).
    std::vector<int> neighbors(int idx) const {
        std::vector<int> out;
        std::vector<char> seen(nodes_.size(), 0);
        for (int64_t eid : adj_[idx]) {
            const Edge* e = edgeById(eid);
            if (!e || !edgeActive(*e)) continue;
            int o = nodeIndex(e->from);
            if (o == idx) o = nodeIndex(e->to);
            if (o >= 0 && !seen[o]) { seen[o] = 1; out.push_back(o); }
        }
        return out;
    }

    // Reset transient congestion to zero (call before a fresh traffic run).
    void resetCongestion() {
        for (auto& e : edges_) e.congestion = 0.0;
    }

    // Serialize the full graph for the frontend.
    jsn::Value toJson() const {
        jsn::Array nodes;
        for (const auto& n : nodes_) {
            nodes.push_back(jsn::obj({
                {"id", n.id}, {"x", n.x}, {"y", n.y}, {"failed", n.failed},
            }));
        }
        jsn::Array edges;
        for (const auto& e : edges_) {
            edges.push_back(jsn::obj({
                {"id", e.id},
                {"from", e.from},
                {"to", e.to},
                {"weight", e.weight},
                {"latency", e.latency},
                {"bandwidth", e.bandwidth},
                {"cost", e.cost},
                {"congestion", e.congestion},
                {"failed", e.failed},
                {"directed", e.directed},
            }));
        }
        int activeNodes = 0, activeEdges = 0;
        for (const auto& n : nodes_) if (!n.failed) ++activeNodes;
        for (const auto& e : edges_) if (edgeActive(e)) ++activeEdges;
        return jsn::obj({
            {"directed", directed_},
            {"nodes", std::move(nodes)},
            {"edges", std::move(edges)},
            {"summary", jsn::obj({
                {"nodes", (long long)nodes_.size()},
                {"edges", (long long)edges_.size()},
                {"activeNodes", (long long)activeNodes},
                {"activeEdges", (long long)activeEdges},
            })},
        });
    }

private:
    void removeFromAdj(int idx, int64_t id) {
        auto& v = adj_[idx];
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] == id) {
                v.erase(v.begin() + i);
                return;
            }
        }
    }

    std::vector<Node> nodes_;
    std::vector<Edge> edges_;
    std::unordered_map<std::string, int> index_;
    std::vector<std::vector<int64_t>> adj_;      // node idx -> edge ids
    std::unordered_map<int64_t, int> edgeMap_;   // edge id -> position in edges_
    int64_t nextEdgeId_ = 1;
    bool directed_ = false;
};

}  // namespace dsa
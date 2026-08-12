// Service layer: binds the Graph and algorithm modules to the NDJSON API.
// Implements graph generators, presets, failure/traffic simulations, dynamic
// rerouting, robustness analysis and benchmarking on top of the core engine.
#pragma once

#include <random>
#include <string>

#include "algorithms.hpp"
#include "graph.hpp"
#include "json.hpp"

namespace dsa::svc {

Metric parseMetric(const std::string& s);
std::string metricName(Metric m);

// Persistent engine session (graph + last-computed route for rerouting).
class Session {
public:
    Graph& graph() { return g_; }
    const Graph& graph() const { return g_; }

    // ==== dispatcher ====
    jsn::Value handle(const jsn::Value& req);

private:
    // ---- graph mutation ----------------------------------------------------
    jsn::Value evAddNode(const jsn::Value& q);
    jsn::Value evAddEdge(const jsn::Value& q);
    jsn::Value evDeleteNode(const jsn::Value& q);
    jsn::Value evDeleteEdge(const jsn::Value& q);
    jsn::Value evUpdateEdge(const jsn::Value& q);
    jsn::Value evSetFailed(const jsn::Value& q);
    jsn::Value evMoveNode(const jsn::Value& q);
    jsn::Value evSetDirected(const jsn::Value& q);

    // ---- input modes -------------------------------------------------------
    jsn::Value evLoadText(const jsn::Value& q);
    jsn::Value evRandom(const jsn::Value& q);
    jsn::Value evPreset(const jsn::Value& q);

    // ---- algorithms --------------------------------------------------------
    jsn::Value evRoute(const jsn::Value& q);          // dijkstra / astar / bellman / multi
    jsn::Value evKsp(const jsn::Value& q);
    jsn::Value evMst(const jsn::Value& q);
    jsn::Value evTarjan(const jsn::Value& q);
    jsn::Value evComponents(const jsn::Value& q);
    jsn::Value evBfsDfs(const jsn::Value& q);
    jsn::Value evScc(const jsn::Value& q);
    jsn::Value evDsu(const jsn::Value& q);

    // ---- simulation --------------------------------------------------------
    jsn::Value evFailureSim(const jsn::Value& q);
    jsn::Value evTraffic(const jsn::Value& q);
    jsn::Value evReroute(const jsn::Value& q);
    jsn::Value evRestoreAll(const jsn::Value& q);

    // ---- analysis / benchmarks --------------------------------------------
    jsn::Value evRobustness(const jsn::Value& q);
    jsn::Value evCompare(const jsn::Value& q);
    jsn::Value evStress(const jsn::Value& q);
    jsn::Value evDynamicBench(const jsn::Value& q);
    jsn::Value evAnimate(const jsn::Value& q);

    // helpers
    std::vector<int64_t> resolveEdgeIds(const jsn::Value& q);
    Metric metricOfQuery(const jsn::Value& q, Metric def = Metric::Weight) const;

    Graph g_;
};

}  // namespace dsa::svc
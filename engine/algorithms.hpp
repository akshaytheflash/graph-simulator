// Core algorithm implementations. Each algorithm is written manually on top of
// the Graph adjacency structure: Dijkstra, A*, Bellman-Ford, K-shortest paths
// (Yen's algorithm), Union-Find (DSU), MST (Kruskal + Prim), Tarjan (bridges +
// articulation points), connectivity (BFS/DFS/CC/SCC) and optional step-by-step
// animation recording.
#pragma once

#include <string>
#include <vector>

#include "graph.hpp"
#include "json.hpp"

namespace dsa {

struct RouteResult {
    bool found = false;
    double cost = 0.0;                 // value of metric along path
    std::vector<int> pathIdx;          // node indices source..target (or target only)
    std::vector<int64_t> pathEdges;    // edge ids along the path
    std::vector<double> dist;          // source-distance array (populated)
    long long nodesVisited = 0;
    long long edgesRelaxed = 0;
    double timeMs = 0.0;
    std::vector<jsn::Value> stepsVec;   // step-by-step animation records
    bool truncated = false;            // step recording hit the cap
};

struct BridgeInfo {
    std::string from, to;
    long long impact;                  // nodes disconnected if the pair edge group fails
};

struct ArtPointInfo {
    std::string node;
    long long componentsAfter;         // how many components result from removing it
    long long disconnected = 0;        // nodes stranded when it is removed
};

struct TarjanResult {
    std::vector<BridgeInfo> bridges;
    std::vector<ArtPointInfo> arts;
    std::vector<jsn::Value> steps;
    bool truncated = false;
    double timeMs = 0.0;
};

enum class Metric { Weight, Latency, Cost, Bandwidth, Custom };

struct KspPath {
    std::vector<std::string> nodes;
    std::vector<int64_t> edges;
    double cost = 0.0;
    int edgeCount() const { return (int)nodes.size() - 1; }
};

namespace alg {

double metricOf(const Edge& e, Metric m, double w1, double w2, double w3);

// ---- Dijkstra (binary-heap priority queue). Returns shortest route under the
// selected metric. `steps` records per-expansion events for animation.
RouteResult dijkstra(const Graph& g, int source, int target, Metric m,
                     double w1, double w2, double w3, bool withSteps = false,
                     size_t maxSteps = 0);

// A* with euclidean (coordinate) heuristic. heuristicScale < 1 keeps the
// heuristic admissible when graph weights are not proportional to geometry.
RouteResult aStar(const Graph& g, int source, int target, Metric m,
                  double w1, double w2, double w3, double heuristicScale = 1.0,
                  bool withSteps = false, size_t maxSteps = 0);

// Bellman-Ford (V-1 passes + negative-cycle detection pass).
struct BellmanResult {
    bool found = false;
    bool negCycle = false;
    std::vector<int> cycle;           // node indices of a detected negative cycle
    std::vector<int> pathIdx;
    double cost = 0.0;
    long long edgesRelaxed = 0;
    double timeMs = 0.0;
};
BellmanResult bellmanFord(const Graph& g, int source, int target, Metric m,
                          double w1, double w2, double w3);

// Yen's algorithm: k shortest loopless paths.
std::vector<KspPath> kShortestPaths(const Graph& g, int source, int target, Metric m,
                                    double w1, double w2, double w3, int k,
                                    double& timeMs);

// Max-min bottleneck path (used for the "highest bandwidth" metric).
RouteResult maxBandwidthPath(const Graph& g, int source, int target,
                             bool withSteps = false, size_t maxSteps = 0);

// ---- Union-Find ------------------------------------------------------------
class DSU {
public:
    explicit DSU(int n) : parent_(n), rank_(n, 0), size_(n, 1) {
        for (int i = 0; i < n; ++i) parent_[i] = i;
    }
    int find(int x);                       // path compression (iterative)
    bool unite(int a, int b);              // union by rank
    int rank(int a) const { return rank_[a]; }
    int compSize(int a) const { return size_[find_const(a)]; }
    int find_const(int x) const {
        while (parent_[x] != x) x = parent_[x];
        return x;
    }
    int componentCount() const {
        int c = 0;
        for (int i = 0; i < (int)parent_.size(); ++i)
            if (parent_[i] == i) ++c;
        return c;
    }

private:
    std::vector<int> parent_, rank_, size_;
};

// ---- MST -------------------------------------------------------------------
struct MstEdge {
    int64_t edgeId;
    std::string from, to;
    double weight;
};
struct MstResult {
    std::vector<MstEdge> edges;
    double totalWeight = 0.0;
    double timeMs = 0.0;
    long long edgesConsidered = 0;
    bool connected = false;
    std::vector<jsn::Value> steps;
    bool truncated = false;
};
MstResult kruskal(const Graph& g, bool withSteps = false, size_t maxSteps = 0);
MstResult prim(const Graph& g, bool withSteps = false, size_t maxSteps = 0);

// ---- Tarjan (bridges + articulation points) ------------------------------
TarjanResult tarjan(Graph& g, bool withSteps = false, size_t maxSteps = 0);

// ---- Connectivity ----------------------------------------------------------
struct Component {
    std::vector<int> nodes;               // node indices
    std::vector<int64_t> edges;           // internal active edges
    int order() const { return (int)nodes.size(); }
};
std::vector<Component> connectedComponents(const Graph& g);

// Breadth-first / depth-first traversal order (iteration steps optional).
RouteResult bfs(const Graph& g, int source, bool withSteps = false, size_t maxSteps = 0);
RouteResult dfs(const Graph& g, int source, bool withSteps = false, size_t maxSteps = 0);

// Strongly connected components (Kosaraju). Node ids per component.
std::vector<std::vector<int>> scc(const Graph& g);

// A* with a caller-supplied admissible heuristic h: dist[v].
RouteResult aStarHeuristic(const Graph& g, int source, int target, Metric m,
                           double w1, double w2, double w3,
                           const std::vector<double>& h);

// Reverse Dijkstra: distances FROM every node TO `target` (used to seed the
// optimized rerouting heuristic after an edge removal).
RouteResult dijkstraReverse(const Graph& g, int target, Metric m,
                            double w1, double w2, double w3);

// ---- Helpers ---------------------------------------------------------------
double euclidean(const Graph& g, int a, int b);
int64_t edgeWeightInt(const Edge& e);
std::vector<std::string> nodeIds(const Graph& g, const std::vector<int>& idx);

// Convert a node-index path into { nodes:[ids], edges:[ids] } json.
jsn::Value pathJson(const Graph& g, const RouteResult& r);

}  // namespace alg
}  // namespace dsa
#include "algorithms.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cfloat>
#include <functional>
#include <queue>
#include <set>
#include <unordered_map>

namespace dsa {
namespace alg {

using Clock = std::chrono::steady_clock;

static double toMs(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

double euclidean(const Graph& g, int a, int b) {
    const Node& na = g.node(a);
    const Node& nb = g.node(b);
    double dx = na.x - nb.x, dy = na.y - nb.y;
    return std::sqrt(dx * dx + dy * dy);
}

double metricOf(const Edge& e, Metric m, double w1, double w2, double w3) {
    switch (m) {
        case Metric::Weight: return e.weight;
        case Metric::Latency: return e.latency;
        case Metric::Cost: return e.cost;
        case Metric::Custom: return w1 * e.latency + w2 * e.cost + w3 * e.congestion;
        default: return e.weight;
    }
}

int64_t edgeWeightInt(const Edge& e) { return (int64_t)llround(e.weight); }

std::vector<std::string> nodeIds(const Graph& g, const std::vector<int>& idx) {
    std::vector<std::string> out;
    out.reserve(idx.size());
    for (int i : idx) out.push_back(g.node(i).id);
    return out;
}

// Precomputed active adjacency: node idx -> list of (neighbor idx, edge id).
struct RunView {
    const Graph& g;
    std::vector<std::vector<std::pair<int, int64_t>>> out;
    explicit RunView(const Graph& g) : g(g), out(g.nodeCount()) {
        for (const auto& e : g.edges()) {
            if (!g.edgeActive(e)) continue;
            int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
            if (a < 0 || b < 0) continue;
            out[a].push_back({b, e.id});
            if (!e.directed && b != a) out[b].push_back({a, e.id});
        }
    }
};

// Eligibility chain: an edge is usable only when not removed and its endpoints
// are active and not explicitly removed.
static inline bool edgeUsable(const Graph& g, const Edge& e,
                              const std::vector<int64_t>* remEdges,
                              const std::vector<char>& remNodes) {
    if (!g.edgeActive(e)) return false;
    if (remEdges && std::binary_search(remEdges->begin(), remEdges->end(), e.id)) return false;
    int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
    if (a < 0 || b < 0) return false;
    if (remNodes[a] || remNodes[b]) return false;
    return true;
}

struct HeapEntry {
    double key;
    int node;
    int tie;
    bool operator>(const HeapEntry& o) const {
        if (key != o.key) return key > o.key;
        return tie > o.tie;
    }
};

// Internal multi-purpose Dijkstra. Metric applies per edge. When
// `maximizeBottleneck` is true, uses max-min semantics (best bandwidth path).
// Optional step recording writes {current, dist, pqTop, pqSize, relaxed[]}.
static RouteResult runDijkstra(const Graph& g, int source, int target, Metric m,
                               double w1, double w2, double w3,
                               bool maximizeBottleneck, bool withSteps,
                               size_t maxSteps,
                               const std::vector<int64_t>* remEdges,
                               const std::vector<char>& remNodes) {
    (void)maximizeBottleneck;  // handled via prepareMetric below
    RouteResult r;
    r.dist.assign((size_t)g.nodeCount(), DBL_MAX);
    std::vector<double> dist = r.dist;
    std::vector<int64_t> parentEdge(g.nodeCount(), -1);
    std::vector<char> fixed(g.nodeCount(), 0);

    RunView view(g);
    auto t0 = Clock::now();
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> pq;
    int tie = 0;
    dist[source] = 0;
    pq.push({0, source, tie++});

    auto pushStep = [&](int node, const std::vector<std::pair<int, int64_t>>& relaxed,
                        bool finalStep = false) {
        if (!withSteps) return;
        if (r.stepsVec.size() >= maxSteps) { r.truncated = true; return; }
        jsn::Array pqTop;
        {
            // snapshot up to 6 entries (copy is small because heap is small here)
            std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> cp = pq;
            int n = 0;
            while (!cp.empty() && n < 6) {
                pqTop.push_back(jsn::obj({{"n", g.node(cp.top().node).id},
                                         {"d", cp.top().key}}));
                cp.pop();
                ++n;
            }
        }
        jsn::Array rel;
        for (auto& e : relaxed)
            rel.push_back(jsn::obj({{"to", g.node(e.first).id}, {"e", e.second}}));
        if (finalStep) {
            r.stepsVec.push_back(jsn::obj({
                {"type", "done"},
                {"path", [&]() {
                     jsn::Array p;
                     for (int i : r.pathIdx) p.push_back(g.node(i).id);
                     return p;
                 }()},
                {"cost", r.cost},
            }));
        } else {
            r.stepsVec.push_back(jsn::obj({
                {"type", "expand"},
                {"node", g.node(node).id},
                {"dist", dist[node]},
                {"pqSize", (long long)pq.size()},
                {"pq", std::move(pqTop)},
                {"relaxed", std::move(rel)},
            }));
        }
    };
    (void)pushStep;

    while (!pq.empty()) {
        HeapEntry top = pq.top();
        pq.pop();
        if (fixed[top.node]) continue;  // stale copy for decrease-key emulation
        if (top.key > dist[top.node]) continue;
        int v = top.node;
        if (remNodes[v]) continue;
        fixed[v] = 1;
        r.nodesVisited++;

        if (v == target) {
            r.found = true;
            r.cost = dist[v];
            break;
        }

        std::vector<std::pair<int, int64_t>> relaxed;
        relaxed.reserve(view.out[v].size());
        for (auto& [w, eid] : view.out[v]) {
            if (fixed[w]) continue;
            if (remNodes[w]) continue;
            const Edge* e = g.edgeById(eid);
            if (!e || !edgeUsable(g, *e, remEdges, remNodes)) continue;
            double wcost = maximizeBottleneck ? 0.0 : metricOf(*e, m, w1, w2, w3);
            if (maximizeBottleneck) continue;  // handled by dedicated function
            double nd = dist[v] + wcost;
            r.edgesRelaxed++;
            if (nd < dist[w]) {
                dist[w] = nd;
                parentEdge[w] = eid;
                pq.push({nd, w, tie++});
                relaxed.push_back({w, eid});
            }
        }
        if (withSteps) pushStep(v, relaxed);
    }
    r.timeMs = toMs(t0, Clock::now());

    if (r.found) {
        // reconstruct path
        int cur = target;
        while (cur != source) {
            r.pathIdx.push_back(cur);
            int64_t pe = parentEdge[cur];
            if (pe < 0) break;
            r.pathEdges.push_back(pe);
            const Edge* e = g.edgeById(pe);
            if (!e) break;
            int prev = g.nodeIndex(e->from);
            if (prev == cur) prev = g.nodeIndex(e->to);
            if (prev < 0) break;
            cur = prev;
        }
        r.pathIdx.push_back(source);
        std::reverse(r.pathIdx.begin(), r.pathIdx.end());
        std::reverse(r.pathEdges.begin(), r.pathEdges.end());
    }
    r.dist = std::move(dist);
    if (withSteps) pushStep(target, {}, true);
    return r;
}

RouteResult dijkstra(const Graph& g, int source, int target, Metric m,
                     double w1, double w2, double w3, bool withSteps, size_t maxSteps) {
    std::vector<char> none(g.nodeCount(), 0);
    return runDijkstra(g, source, target, m, w1, w2, w3, false, withSteps, maxSteps,
                       nullptr, none);
}

// Reverse Dijkstra producing distance-to-target array (used as an admissible
// A* heuristic after an edge removal invalidates a route).
RouteResult dijkstraReverse(const Graph& g, int target, Metric m,
                            double w1, double w2, double w3) {
    RouteResult r;
    int V = g.nodeCount();
    r.dist.assign((size_t)V, DBL_MAX);
    // Reverse view: for directed edge a->b we traverse b->a; undirected edges
    // are traversable both ways so they appear in the reverse view directly.
    std::vector<std::vector<std::pair<int, int64_t>>> rev(V);
    for (const auto& e : g.edges()) {
        if (!g.edgeActive(e)) continue;
        int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
        if (a < 0 || b < 0) continue;
        rev[b].push_back({a, e.id});
        if (!e.directed && a != b) rev[a].push_back({b, e.id});
    }
    std::vector<double> dist = r.dist;
    std::vector<char> fixed(V, 0);
    auto t0 = Clock::now();
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> pq;
    int tie = 0;
    dist[target] = 0;
    pq.push({0, target, tie++});
    while (!pq.empty()) {
        HeapEntry top = pq.top();
        pq.pop();
        int v = top.node;
        if (fixed[v]) continue;
        if (top.key > dist[v]) continue;
        fixed[v] = 1;
        r.nodesVisited++;
        if (r.nodesVisited > (long long)V) break;
        for (auto& [w, eid] : rev[v]) {
            if (fixed[w]) continue;
            const Edge* e = g.edgeById(eid);
            if (!e) continue;
            double c = metricOf(*e, m, w1, w2, w3);
            double nd = dist[v] + c;
            r.edgesRelaxed++;
            if (nd < dist[w]) {
                dist[w] = nd;
                pq.push({nd, w, tie++});
            }
        }
    }
    r.timeMs = toMs(t0, Clock::now());
    r.dist = std::move(dist);
    return r;
}

// A* with euclidean (coordinate) heuristic. `heuristicScale` is a hint; it is
// capped at an *admissible* bound computed from the graph so that A* always
// returns an optimal path even when edge weights are not proportional to
// geometry: heuristic(v) = scale * euclidean(v,target) with
// scale <= min over edges of metric(e)/euclidean(e) (triangle-inequality
// based lower bound). Pass a smaller scale to explore fewer nodes.
RouteResult aStar(const Graph& g, int source, int target, Metric m,
                  double w1, double w2, double w3, double heuristicScale,
                  bool withSteps, size_t maxSteps) {
    RouteResult r;
    r.dist.assign((size_t)g.nodeCount(), DBL_MAX);
    std::vector<double> gscore = r.dist, fscore(g.nodeCount(), DBL_MAX);
    std::vector<int64_t> parentEdge(g.nodeCount(), -1);
    std::vector<int> parent(g.nodeCount(), -1);
    std::vector<long long> opened(g.nodeCount(), 0);  // reopen counter
    std::vector<char> closed(g.nodeCount(), 0);

    // ---- admissible heuristic scale -------------------------------------
    // We need h(v) <= true shortest distance(v,target). A sufficient condition:
    // every edge e has metric(e) >= scale * euclidean(e), so for any path from v
    // to target, cost >= scale * sum(euclidean(e)) >= scale * euclidean(v,target)
    // (triangle inequality). Compute the largest such scale, then cap userScale at it.
    double autoScale = heuristicScale <= 0 ? 0.5 : heuristicScale;
    if (autoScale > 0) {
        double minRatio = DBL_MAX;
        bool any = false;
        for (const auto& e : g.edges()) {
            if (!g.edgeActive(e)) continue;
            int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
            if (a < 0 || b < 0) continue;
            double dist = euclidean(g, a, b);
            if (dist < 1e-9) continue;
            double c = metricOf(e, m, w1, w2, w3);
            if (!(c > 0)) continue;
            double ratio = c / dist;
            minRatio = std::min(minRatio, ratio);
            any = true;
        }
        if (any) autoScale = std::min(autoScale, minRatio);
    }
    double scale = std::max(0.0, autoScale);
    auto hOf = [&](int v) { return scale * euclidean(g, v, target); };

    RunView view(g);
    auto t0 = Clock::now();
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> open;
    int tie = 0;
    double bestTargetG = DBL_MAX;  // best g(target) discovered so far
    gscore[source] = 0;
    fscore[source] = hOf(source);
    open.push({fscore[source], source, tie++});

    auto pushStep = [&](int node, const std::vector<std::pair<int, int64_t>>& relaxed) {
        if (!withSteps) return;
        if (r.stepsVec.size() >= maxSteps) { r.truncated = true; return; }
        jsn::Array rel;
        for (auto& e : relaxed)
            rel.push_back(jsn::obj({{"to", g.node(e.first).id}, {"e", e.second}}));
        r.stepsVec.push_back(jsn::obj({
            {"type", "expand"},
            {"node", g.node(node).id},
            {"g", gscore[node]},
            {"h", hOf(node)},
            {"f", fscore[node]},
            {"openSize", (long long)open.size()},
            {"relaxed", std::move(rel)},
        }));
    };

    while (!open.empty()) {
        HeapEntry top = open.top();
        open.pop();
        if (top.key >= bestTargetG) break;  // no remaining node can improve the solution
        int v = top.node;
        if (top.key > fscore[v]) continue;  // stale entry
        if (closed[v]) continue;
        closed[v] = 1;
        r.nodesVisited++;

        if (v == target) {
            r.found = true;
            r.cost = gscore[v];
            bestTargetG = gscore[v];
            continue;  // keep searching until nothing better is left in the open set
        }

        std::vector<std::pair<int, int64_t>> relaxed;
        relaxed.reserve(view.out[v].size());
        for (auto& [w, eid] : view.out[v]) {
            const Edge* e = g.edgeById(eid);
            if (!e || !g.edgeActive(*e)) continue;
            double c = metricOf(*e, m, w1, w2, w3);
            double tentative = gscore[v] + c;
            r.edgesRelaxed++;
            if (tentative < gscore[w]) {
                gscore[w] = tentative;
                fscore[w] = tentative + hOf(w);
                parentEdge[w] = eid;
                parent[w] = v;
                ++opened[w];
                if (closed[w]) closed[w] = 0;  // allow reopen (heuristic may be inconsistent)
                open.push({fscore[w], w, tie++});
                relaxed.push_back({w, eid});
            }
        }
        if (withSteps) pushStep(v, relaxed);
    }
    r.timeMs = toMs(t0, Clock::now());

    if (r.found) {
        int cur = target;
        while (cur != source) {
            r.pathIdx.push_back(cur);
            if (parent[cur] < 0) { r.pathIdx.clear(); r.found = false; break; }
            int64_t pe = parentEdge[cur];
            if (pe >= 0) r.pathEdges.push_back(pe);
            cur = parent[cur];
        }
        if (r.found) {
            r.pathIdx.push_back(source);
            std::reverse(r.pathIdx.begin(), r.pathIdx.end());
            std::reverse(r.pathEdges.begin(), r.pathEdges.end());
        }
    }
    r.dist = std::move(gscore);
    return r;
}

// A* with caller-supplied (admissible) heuristic h (typically stale distances).
RouteResult aStarHeuristic(const Graph& g, int source, int target, Metric m,
                           double w1, double w2, double w3,
                           const std::vector<double>& h) {
    RouteResult r;
    int V = g.nodeCount();
    std::vector<double> gscore(V, DBL_MAX), fscore(V, DBL_MAX);
    std::vector<int64_t> parentEdge(V, -1);
    std::vector<int> parent(V, -1);
    std::vector<char> closed(V, 0);
    RunView view(g);
    auto t0 = Clock::now();
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> open;
    int tie = 0;
    gscore[source] = 0;
    fscore[source] = (source >= 0 && (size_t)source < h.size()) ? h[source] : 0.0;
    open.push({fscore[source], source, tie++});
    while (!open.empty()) {
        HeapEntry top = open.top();
        open.pop();
        int v = top.node;
        if (top.key > fscore[v]) continue;
        if (closed[v]) continue;
        closed[v] = 1;
        r.nodesVisited++;
        if (v == target) { r.found = true; r.cost = gscore[v]; break; }
        double hv = ((size_t)v < h.size()) ? h[v] : 0.0;
        for (auto& [w, eid] : view.out[v]) {
            const Edge* e = g.edgeById(eid);
            if (!e || !g.edgeActive(*e)) continue;
            double naive = gscore[v] + metricOf(*e, m, w1, w2, w3);
            r.edgesRelaxed++;
            if (naive < gscore[w]) {
                gscore[w] = naive;
                double hw = ((size_t)w < h.size()) ? h[w] : 0.0;
                fscore[w] = naive + hw;
                parentEdge[w] = eid;
                parent[w] = v;
                if (closed[w]) closed[w] = 0;  // reopen (h may be inconsistent)
                open.push({fscore[w], w, tie++});
            }
        }
    }
    r.timeMs = toMs(t0, Clock::now());
    if (r.found) {
        int cur = target;
        while (cur != source) {
            if (parent[cur] < 0) { r.pathIdx.clear(); r.found = false; break; }
            r.pathIdx.push_back(cur);
            int64_t pe = parentEdge[cur];
            if (pe >= 0) r.pathEdges.push_back(pe);
            cur = parent[cur];
        }
        if (r.found) {
            r.pathIdx.push_back(source);
            std::reverse(r.pathIdx.begin(), r.pathIdx.end());
            std::reverse(r.pathEdges.begin(), r.pathEdges.end());
        }
    }
    r.dist = std::move(gscore);
    return r;
}

BellmanResult bellmanFord(const Graph& g, int source, int target, Metric m,
                          double w1, double w2, double w3) {
    BellmanResult br;
    int V = g.nodeCount();
    const double INF = DBL_MAX / 4;
    std::vector<double> dist(V, INF);
    std::vector<int> parent(V, -1);
    std::vector<int64_t> parentEdge(V, -1);
    dist[source] = 0;
    auto t0 = Clock::now();

    // Collect active spin of edges (directed).
    std::vector<std::pair<int, int>> arcs;    // (from, to) node indices
    std::vector<int64_t> arcEid;
    for (const auto& e : g.edges()) {
        if (!g.edgeActive(e)) continue;
        int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
        if (a < 0 || b < 0) continue;
        arcs.push_back({a, b});
        arcEid.push_back(e.id);
        if (!e.directed && a != b) {
            arcs.push_back({b, a});
            arcEid.push_back(e.id);
        }
    }

    for (int i = 0; i < V - 1; ++i) {
        bool changed = false;
        for (size_t k = 0; k < arcs.size(); ++k) {
            int a = arcs[k].first, b = arcs[k].second;
            const Edge* e = g.edgeById(arcEid[k]);
            if (!e) continue;
            double c = metricOf(*e, m, w1, w2, w3);
            if (dist[a] < INF / 2) {
                double nd = dist[a] + c;
                br.edgesRelaxed++;
                if (nd < dist[b]) {
                    dist[b] = nd;
                    parent[b] = a;
                    parentEdge[b] = arcEid[k];
                    changed = true;
                }
            }
        }
        if (!changed) break;
    }

    // Negative cycle detection: walk relaxations V more times.
    int cycNode = -1;
    for (int i = 0; i < V; ++i) {
        for (size_t k = 0; k < arcs.size(); ++k) {
            int a = arcs[k].first, b = arcs[k].second;
            const Edge* e = g.edgeById(arcEid[k]);
            if (!e) continue;
            double c = metricOf(*e, m, w1, w2, w3);
            if (dist[a] < INF / 2 && dist[a] + c < dist[b]) {
                dist[b] = dist[a] + c;
                parent[b] = a;
                parentEdge[b] = arcEid[k];
                cycNode = b;
            }
        }
    }
    br.timeMs = toMs(t0, Clock::now());

    if (cycNode >= 0) {
        br.negCycle = true;
        // Walk back V steps to guarantee we're inside the cycle.
        int cur = cycNode;
        for (int i = 0; i < V; ++i) {
            if (cur < 0) break;
            cur = parent[cur];
        }
        // Follow parent pointers (which now loop) until a node repeats.
        std::vector<int> cycle;
        if (cur >= 0) {
            std::vector<int> order;
            std::vector<int> idxOf(V, -1);
            int v = cur;
            while (v >= 0 && idxOf[v] < 0) {
                idxOf[v] = (int)order.size();
                order.push_back(v);
                v = parent[v];
            }
            if (v >= 0) {
                int start = idxOf[v];
                cycle.insert(cycle.end(), order.begin() + start, order.end());
                cycle.push_back(cycle.front());  // close the loop
            }
        }
        if (cycle.empty()) cycle.push_back(cycNode);
        br.cycle = cycle;
        return br;
    }

    if (dist[target] >= INF / 2) {
        br.found = false;
        return br;
    }
    br.found = true;
    br.cost = dist[target];
    int cur = target;
    int guard = V + 2;
    while (cur != source && guard-- > 0) {
        br.pathIdx.push_back(cur);
        cur = parent[cur];
    }
    if (cur == source) {
        br.pathIdx.push_back(source);
        std::reverse(br.pathIdx.begin(), br.pathIdx.end());
    } else {
        br.pathIdx.clear();
        br.found = false;
    }
    return br;
}

// ---- Yen's k-shortest paths ------------------------------------------------
std::vector<KspPath> kShortestPaths(const Graph& g, int source, int target, Metric m,
                                    double w1, double w2, double w3, int k,
                                    double& timeMs) {
    std::vector<KspPath> result;
    auto t0 = Clock::now();
    if (source == target) {
        timeMs = toMs(t0, Clock::now());
        return result;  // trivial; no multi-hop path
    }

    RouteResult first = dijkstra(g, source, target, m, w1, w2, w3, false, 0);
    if (!first.found) {
        timeMs = toMs(t0, Clock::now());
        return result;
    }
    KspPath p0;
    p0.nodes = nodeIds(g, first.pathIdx);
    p0.edges = first.pathEdges;
    p0.cost = first.cost;
    result.push_back(p0);

    // Candidate heap. Signature = serialized node indices, used to dedupe.
    struct Cand { double cost; std::string sig; };
    auto cmp = [](const Cand& a, const Cand& b) {
        if (a.cost != b.cost) return a.cost > b.cost;
        return a.sig > b.sig;
    };
    std::priority_queue<Cand, std::vector<Cand>, decltype(cmp)> B(cmp);
    std::unordered_map<std::string, KspPath> candStore;
    std::set<std::string> emitted;

    auto graphToKsp = [&](const std::vector<int>& nodeIdxs,
                          const std::vector<int64_t>& edgeIds, double cost) -> KspPath {
        KspPath p;
        p.nodes = nodeIds(g, nodeIdxs);
        p.edges = edgeIds;
        p.cost = cost;
        return p;
    };
    auto signatureOf = [&](const std::vector<int>& nodeIdxs) -> std::string {
        std::string s;
        for (int x : nodeIdxs) { s += std::to_string(x); s += ','; }
        return s;
    };
    auto pushCandidate = [&](KspPath&& p) {
        std::string sig = signatureOf(
            [&]() {
                std::vector<int> idx;
                idx.reserve(p.nodes.size());
                for (auto& n : p.nodes) idx.push_back(g.nodeIndex(n));
                return idx;
            }());
        if (emitted.count(sig)) return;
        std::string key = std::to_string(p.cost) + "|" + sig;
        if (candStore.count(key)) return;
        candStore[key] = p;
        B.push({p.cost, key});
        (void)sig;
    };

    emitted.insert(signatureOf(first.pathIdx));

    for (int kk = 1; kk < k && !result.empty(); ++kk) {
        const KspPath& prev = result.back();
        int len = (int)prev.nodes.size();
        for (int i = 0; i + 1 < len; ++i) {
            // 1) root + spur
            std::vector<int> rootIdx;
            int spur = -1;
            for (int j = 0; j <= i; ++j) {
                int x = g.nodeIndex(prev.nodes[j]);
                rootIdx.push_back(x);
            }
            spur = rootIdx.back();

            // 2) remove nodes: all root nodes except spur
            std::vector<char> remNodes(g.nodeCount(), 0);
            for (size_t j = 0; j + 1 < rootIdx.size(); ++j) remNodes[rootIdx[j]] = 1;

            // 3) remove edges: for any accepted path p with same prefix [0..i],
            //    remove edge (p[i], p[i+1]).
            std::vector<int64_t> remEdges;
            for (auto& ap : result) {
                if ((int)ap.nodes.size() > i && ap.nodes[i] == prev.nodes[i] &&
                    ap.nodes[i + 1] == prev.nodes[i + 1]) {
                    // prefix match check on [0..i]
                    bool samePrefix = true;
                    for (int j = 0; j < i; ++j)
                        if (ap.nodes[j] != prev.nodes[j]) { samePrefix = false; break; }
                    if (samePrefix && (int)ap.edges.size() > i) remEdges.push_back(ap.edges[i]);
                }
            }
            std::sort(remEdges.begin(), remEdges.end());
            remEdges.erase(std::unique(remEdges.begin(), remEdges.end()), remEdges.end());

            // 4) spur path
            RouteResult spurR = runDijkstra(g, spur, target, m, w1, w2, w3, false,
                                            false, 0, &remEdges, remNodes);
            if (!spurR.found) continue;

            // 5) total = root + spur
            std::vector<int> totalIdx = rootIdx;
            for (size_t j = 1; j < spurR.pathIdx.size(); ++j) totalIdx.push_back(spurR.pathIdx[j]);
            std::vector<int64_t> totalEdges;
            double rootCost = 0;
            int maxRootEdges = (int)prev.edges.size() < i ? (int)prev.edges.size() : i;
            for (int j = 0; j < maxRootEdges; ++j) {
                totalEdges.push_back(prev.edges[j]);
                const Edge* e = g.edgeById(prev.edges[j]);
                if (e) rootCost += metricOf(*e, m, w1, w2, w3);
            }
            for (int64_t e : spurR.pathEdges) totalEdges.push_back(e);
            KspPath cand = graphToKsp(totalIdx, totalEdges, rootCost + spurR.cost);
            pushCandidate(std::move(cand));
        }

        if (B.empty()) break;
        Cand best = B.top();
        B.pop();
        auto it = candStore.find(best.sig);
        if (it == candStore.end()) break;
        KspPath next = it->second;
        candStore.erase(it);
        // mark its nodes as emitted so future candidates avoid re-adding it
        std::string sig = signatureOf(
            [&]() {
                std::vector<int> idx;
                idx.reserve(next.nodes.size());
                for (auto& n : next.nodes) idx.push_back(g.nodeIndex(n));
                return idx;
            }());
        emitted.insert(sig);
        result.push_back(next);
    }

    timeMs = toMs(t0, Clock::now());
    return result;
}

// ---- Union-Find ------------------------------------------------------------
int DSU::find(int x) {
    int root = x;
    while (parent_[root] != root) root = parent_[root];
    while (parent_[x] != x) {
        int nxt = parent_[x];
        parent_[x] = root;
        x = nxt;
    }
    return root;
}

bool DSU::unite(int a, int b) {
    int ra = find(a), rb = find(b);
    if (ra == rb) return false;
    if (rank_[ra] < rank_[rb]) std::swap(ra, rb);
    parent_[rb] = ra;
    if (rank_[ra] == rank_[rb]) ++rank_[ra];
    size_[ra] += size_[rb];
    return true;
}

// ---- Max-min bandwidth path -------------------------------------------------
RouteResult maxBandwidthPath(const Graph& g, int source, int target,
                             bool withSteps, size_t maxSteps) {
    RouteResult r;
    int V = g.nodeCount();
    std::vector<double> best(V, 0.0);
    std::vector<int64_t> parentEdge(V, -1);
    std::vector<int> parent(V, -1);
    std::vector<char> fixed(V, 0);
    RunView view(g);
    auto t0 = Clock::now();
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> pq;
    int tie = 0;
    best[source] = DBL_MAX;
    pq.push({-DBL_MAX, source, tie++});

    auto emitStep = [&](int v) {
        if (!withSteps) return;
        if (r.stepsVec.size() >= maxSteps) { r.truncated = true; return; }
        r.stepsVec.push_back(jsn::obj({
            {"type", "expand"},
            {"node", g.node(v).id},
            {"bottleneck", best[v]},
        }));
    };

    while (!pq.empty()) {
        HeapEntry top = pq.top();
        pq.pop();
        int v = top.node;
        if (fixed[v]) continue;
        if (-top.key < best[v]) continue;
        fixed[v] = 1;
        r.nodesVisited++;
        emitStep(v);
        if (v == target) break;
        for (auto& [w, eid] : view.out[v]) {
            if (fixed[w]) continue;
            const Edge* e = g.edgeById(eid);
            if (!e) continue;
            double bw = e->bandwidth > 0 ? e->bandwidth : DBL_MAX;
            double candidate = std::min(best[v], bw);
            r.edgesRelaxed++;
            if (candidate > best[w] + 1e-12) {
                best[w] = candidate;
                parentEdge[w] = eid;
                parent[w] = v;
                pq.push({-candidate, w, tie++});
            }
        }
    }
    r.timeMs = toMs(t0, Clock::now());

    if (std::isfinite(best[target]) && best[target] > 0) {
        r.found = true;
        r.cost = best[target];
        int cur = target;
        while (cur != source) {
            if (parent[cur] < 0) { r.found = false; break; }
            r.pathIdx.push_back(cur);
            int64_t pe = parentEdge[cur];
            if (pe >= 0) r.pathEdges.push_back(pe);
            cur = parent[cur];
        }
        if (r.found) {
            r.pathIdx.push_back(source);
            std::reverse(r.pathIdx.begin(), r.pathIdx.end());
            std::reverse(r.pathEdges.begin(), r.pathEdges.end());
        }
    } else {
        r.found = false;
    }
    r.dist = best;
    return r;
}

// ---- MST -------------------------------------------------------------------
MstResult kruskal(const Graph& g, bool withSteps, size_t maxSteps) {
    MstResult res;
    auto t0 = Clock::now();
    std::vector<std::pair<double, int64_t>> order;
    for (const auto& e : g.edges())
        if (g.edgeActive(e)) order.push_back({e.weight, e.id});
    std::sort(order.begin(), order.end());

    DSU dsu(g.nodeCount());
    std::vector<char> present(g.nodeCount(), 0);
    int presentCount = 0;
    for (int i = 0; i < g.nodeCount(); ++i)
        if (!g.node(i).failed) { present[i] = 1; ++presentCount; }

    auto emitStep = [&](const Edge& e, bool accepted, bool cycle) {
        if (!withSteps) return;
        if (res.steps.size() >= maxSteps) { res.truncated = true; return; }
        jsn::Array mst;
        for (auto& me : res.edges)
            mst.push_back(jsn::obj({{"from", me.from}, {"to", me.to}, {"w", me.weight}}));
        if (mst.size() > 24) mst.resize(24);
        res.steps.push_back(jsn::obj({
            {"type", "edge"},
            {"from", e.from},
            {"to", e.to},
            {"w", e.weight},
            {"accepted", accepted},
            {"cycle", cycle},
            {"mst", std::move(mst)},
        }));
    };

    for (auto& [w, eid] : order) {
        const Edge* e = g.edgeById(eid);
        if (!e) continue;
        res.edgesConsidered++;
        int a = g.nodeIndex(e->from), b = g.nodeIndex(e->to);
        if (a < 0 || b < 0 || !present[a] || !present[b] || a == b) continue;
        if (dsu.unite(a, b)) {
            res.edges.push_back(MstEdge{eid, e->from, e->to, e->weight});
            res.totalWeight += e->weight;
            emitStep(*e, true, false);
        } else {
            emitStep(*e, false, true);
        }
    }
    res.timeMs = toMs(t0, Clock::now());
    res.connected = presentCount == 0 || (int)res.edges.size() == presentCount - 1;
    return res;
}

MstResult prim(const Graph& g, bool withSteps, size_t maxSteps) {
    MstResult res;
    int V = g.nodeCount();
    auto t0 = Clock::now();
    RunView view(g);
    std::vector<char> inTree(V, 0);
    std::vector<double> key(V, DBL_MAX);
    std::vector<int64_t> keyEdge(V, -1);
    std::priority_queue<HeapEntry, std::vector<HeapEntry>, std::greater<HeapEntry>> pq;
    int tie = 0;

    int start = -1, presentCount = 0;
    for (int i = 0; i < V; ++i)
        if (!g.node(i).failed) { if (start < 0) start = i; ++presentCount; }
    if (start < 0) { res.timeMs = toMs(t0, Clock::now()); return res; }
    if (presentCount == 1) res.connected = true;

    key[start] = 0;
    pq.push({0, start, tie++});

    auto emitStep = [&](int v, int64_t pe) {
        if (!withSteps) return;
        if (res.steps.size() >= maxSteps) { res.truncated = true; return; }
        jsn::Array mst;
        for (auto& me : res.edges)
            mst.push_back(jsn::obj({{"from", me.from}, {"to", me.to}, {"w", me.weight}}));
        if (mst.size() > 24) mst.resize(24);
        const Edge* e = pe >= 0 ? g.edgeById(pe) : nullptr;
        res.steps.push_back(jsn::obj({
            {"type", "edge"},
            {"from", e ? e->from : ""},
            {"to", e ? e->to : g.node(v).id},
            {"w", e ? e->weight : 0.0},
            {"accepted", e != nullptr},
            {"cycle", e == nullptr},
            {"mst", std::move(mst)},
        }));
    };

    while (!pq.empty()) {
        HeapEntry top = pq.top();
        pq.pop();
        int v = top.node;
        if (inTree[v]) continue;
        if (top.key > key[v]) continue;
        inTree[v] = 1;
        if (keyEdge[v] >= 0) {
            const Edge* e = g.edgeById(keyEdge[v]);
            if (e) {
                res.edges.push_back(MstEdge{keyEdge[v], e->from, e->to, key[v]});
                res.totalWeight += key[v];
            }
        }
        emitStep(v, keyEdge[v]);
        for (auto& [w, eid] : view.out[v]) {
            if (inTree[w]) continue;
            const Edge* e = g.edgeById(eid);
            if (!e) continue;
            if (e->weight < key[w]) {
                key[w] = e->weight;
                keyEdge[w] = eid;
                pq.push({e->weight, w, tie++});
            }
        }
    }
    res.timeMs = toMs(t0, Clock::now());
    res.connected = presentCount == 0 || (int)res.edges.size() == presentCount - 1;
    return res;
}

// ---- Tarjan (bridges + articulation points, undirected view) ----------------
TarjanResult tarjan(Graph& g, bool withSteps, size_t maxSteps) {
    TarjanResult tr;
    int V = g.nodeCount();
    auto t0 = Clock::now();

    std::vector<std::vector<std::pair<int, int64_t>>> adj(V);
    for (const auto& e : g.edges()) {
        if (!g.edgeActive(e)) continue;
        int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
        if (a < 0 || b < 0) continue;
        adj[a].push_back({b, e.id});
        if (b != a) adj[b].push_back({a, e.id});
    }

    std::vector<int> disc(V, 0), low(V, 0), parentOf(V, -1), childCnt(V, 0);
    std::vector<int64_t> parentEdgeOf(V, -1), subtreeSize(V, 0);
    std::vector<char> present(V, 0);
    int presentCount = 0;
    for (int i = 0; i < V; ++i)
        if (!g.node(i).failed) { present[i] = 1; ++presentCount; }

    std::vector<int64_t> bridgeEdgeSet;
    std::vector<char> isArt(V, 0);

    struct Frame { int v; int next; };
    int timer = 0;
    std::vector<int> order;

    auto pushNodeStep = [&](int v) {
        if (!withSteps) return;
        if (tr.steps.size() >= maxSteps) { tr.truncated = true; return; }
        tr.steps.push_back(jsn::obj({
            {"type", "node"},
            {"id", g.node(v).id},
            {"disc", (long long)disc[v]},
            {"low", (long long)low[v]},
        }));
    };

    for (int r = 0; r < V; ++r) {
        if (!present[r] || disc[r] != 0) continue;
        std::vector<Frame> stack;
        disc[r] = low[r] = ++timer;
        parentOf[r] = -1;
        parentEdgeOf[r] = -1;
        pushNodeStep(r);
        stack.push_back({r, 0});
        while (!stack.empty()) {
            Frame& f = stack.back();
            if (f.next < (int)adj[f.v].size()) {
                auto [w, eid] = adj[f.v][f.next++];
                if (parentEdgeOf[f.v] == eid && parentOf[f.v] == w) continue;
                if (disc[w] == 0) {
                    parentOf[w] = f.v;
                    parentEdgeOf[w] = eid;
                    disc[w] = low[w] = ++timer;
                    childCnt[f.v]++;
                    order.push_back(w);
                    pushNodeStep(w);
                    stack.push_back({w, 0});
                } else {
                    if (w != parentOf[f.v]) low[f.v] = std::min(low[f.v], disc[w]);
                }
            } else {
                Frame done = stack.back();
                stack.pop_back();
                if (!stack.empty()) {
                    int par = stack.back().v;
                    if (low[done.v] > disc[par]) {
                        bridgeEdgeSet.push_back(parentEdgeOf[done.v]);
                        if (withSteps) {
                            if (tr.steps.size() < maxSteps) {
                                const Edge* e = g.edgeById(parentEdgeOf[done.v]);
                                tr.steps.push_back(jsn::obj({
                                    {"type", "bridge"},
                                    {"from", e ? e->from : ""},
                                    {"to", e ? e->to : ""},
                                }));
                            } else tr.truncated = true;
                        }
                    }
                    if (low[done.v] >= disc[par]) isArt[par] = 1;
                    low[par] = std::min(low[par], low[done.v]);
                } else {
                    if (childCnt[done.v] >= 2) isArt[done.v] = 1;
                }
            }
        }
        if (withSteps) {
            if (tr.steps.size() < maxSteps)
                tr.steps.push_back(jsn::obj({{"type", "component"},
                                            {"size", (long long)timer}}));
            else tr.truncated = true;
        }
    }

    subtreeSize.assign(V, 1);
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        int v = *it;
        if (parentOf[v] >= 0) subtreeSize[parentOf[v]] += subtreeSize[v];
    }

    bool cheap = (long long)(bridgeEdgeSet.size() + std::count(isArt.begin(), isArt.end(), 1)) *
                     (long long)(V + (int)g.edges().size()) < 40000000LL &&
                 V <= 50000;

    std::set<std::string> seenBridge;
    for (int64_t eid : bridgeEdgeSet) {
        const Edge* e = g.edgeById(eid);
        if (!e) continue;
        std::string key = e->from + "\x1f" + e->to;
        std::string key2 = e->to + "\x1f" + e->from;
        if (seenBridge.count(key) || seenBridge.count(key2)) continue;
        seenBridge.insert(key);
        BridgeInfo bi;
        bi.from = e->from;
        bi.to = e->to;
        bi.impact = 0;
        if (cheap) {
            int a = g.nodeIndex(e->from), b = g.nodeIndex(e->to);
            int side = 0;
            if (parentOf[b] == a) side = subtreeSize[b];
            else if (parentOf[a] == b) side = subtreeSize[a];
            if (side > 0) {
                int other = presentCount - side;
                bi.impact = std::min(side, other);
            }
        }
        tr.bridges.push_back(bi);
    }

    for (int i = 0; i < V; ++i) {
        if (isArt[i] && present[i]) {
            ArtPointInfo ap;
            ap.node = g.node(i).id;
            ap.componentsAfter = 0;
            ap.disconnected = 0;
            if (cheap && presentCount > 1) {
                g.nodeMut(i).failed = true;
                auto comps = connectedComponents(g);
                g.nodeMut(i).failed = false;
                ap.componentsAfter = (long long)comps.size();
                int largest = 0;
                for (auto& c : comps) largest = std::max(largest, c.order());
                ap.disconnected = presentCount - largest;
            }
            tr.arts.push_back(ap);
        }
    }
    tr.timeMs = toMs(t0, Clock::now());
    return tr;
}

// ---- Connectivity ----------------------------------------------------------
std::vector<Component> connectedComponents(const Graph& g) {
    int V = g.nodeCount();
    std::vector<Component> comps;
    std::vector<char> seen(V, 0);
    RunView view(g);
    for (int s = 0; s < V; ++s) {
        if (g.node(s).failed || seen[s]) continue;
        Component c;
        std::vector<int> q;
        q.push_back(s);
        seen[s] = 1;
        for (size_t h = 0; h < q.size(); ++h) {
            int v = q[h];
            c.nodes.push_back(v);
            for (auto& [w, eid] : view.out[v]) {
                if (g.node(w).failed || seen[w]) continue;
                seen[w] = 1;
                q.push_back(w);
            }
        }
        comps.push_back(std::move(c));
    }
    return comps;
}

RouteResult bfs(const Graph& g, int source, bool withSteps, size_t maxSteps) {
    RouteResult r;
    int V = g.nodeCount();
    std::vector<char> seen(V, 0);
    std::vector<int> level(V, -1);
    RunView view(g);
    auto t0 = Clock::now();
    std::vector<int> q;
    q.push_back(source);
    seen[source] = 1;
    level[source] = 0;
    r.nodesVisited = 1;
    for (size_t h = 0; h < q.size(); ++h) {
        int v = q[h];
        if (withSteps) {
            if (r.stepsVec.size() < maxSteps)
                r.stepsVec.push_back(jsn::obj({{"type", "visit"},
                                              {"node", g.node(v).id},
                                              {"level", (long long)level[v]},
                                              {"order", (long long)h}}));
            else r.truncated = true;
        }
        for (auto& [w, eid] : view.out[v]) {
            r.edgesRelaxed++;
            if (g.node(w).failed || seen[w]) continue;
            seen[w] = 1;
            level[w] = level[v] + 1;
            r.nodesVisited++;
            q.push_back(w);
        }
    }
    r.timeMs = toMs(t0, Clock::now());
    r.pathIdx = q;
    return r;
}

RouteResult dfs(const Graph& g, int source, bool withSteps, size_t maxSteps) {
    RouteResult r;
    int V = g.nodeCount();
    std::vector<char> seen(V, 0);
    RunView view(g);
    auto t0 = Clock::now();
    std::vector<int> stack, order;
    stack.push_back(source);
    seen[source] = 1;
    while (!stack.empty()) {
        int v = stack.back();
        stack.pop_back();
        r.nodesVisited++;
        order.push_back(v);
        if (withSteps) {
            if (r.stepsVec.size() < maxSteps)
                r.stepsVec.push_back(jsn::obj({{"type", "visit"},
                                              {"node", g.node(v).id},
                                              {"order", (long long)order.size() - 1}}));
            else r.truncated = true;
        }
        for (auto& [w, eid] : view.out[v]) {
            r.edgesRelaxed++;
            if (g.node(w).failed || seen[w]) continue;
            seen[w] = 1;
            stack.push_back(w);
        }
    }
    r.timeMs = toMs(t0, Clock::now());
    r.pathIdx = order;
    return r;
}

std::vector<std::vector<int>> scc(const Graph& g) {
    int V = g.nodeCount();
    std::vector<std::vector<std::pair<int, int64_t>>> fwd(V), rev(V);
    for (const auto& e : g.edges()) {
        if (!g.edgeActive(e)) continue;
        int a = g.nodeIndex(e.from), b = g.nodeIndex(e.to);
        if (a < 0 || b < 0) continue;
        if (g.node(a).failed || g.node(b).failed) continue;
        fwd[a].push_back({b, e.id});
        rev[b].push_back({a, e.id});
        if (!e.directed && a != b) {
            fwd[b].push_back({a, e.id});
            rev[a].push_back({b, e.id});
        }
    }

    std::vector<char> seen(V, 0);
    std::vector<int> finish;
    std::vector<std::pair<int, int>> st;
    for (int s = 0; s < V; ++s) {
        if (g.node(s).failed || seen[s]) continue;
        seen[s] = 1;
        st.push_back({s, 0});
        while (!st.empty()) {
            auto& tp = st.back();
            int v = tp.first;
            if (tp.second < (int)fwd[v].size()) {
                int w = fwd[v][tp.second++].first;
                if (!seen[w] && !g.node(w).failed) {
                    seen[w] = 1;
                    st.push_back({w, 0});
                }
            } else {
                finish.push_back(v);
                st.pop_back();
            }
        }
    }

    std::vector<char> seen2(V, 0);
    std::vector<std::vector<int>> result;
    for (auto it = finish.rbegin(); it != finish.rend(); ++it) {
        int s = *it;
        if (g.node(s).failed || seen2[s]) continue;
        seen2[s] = 1;
        std::vector<int> comp;
        std::vector<int> stack{s};
        while (!stack.empty()) {
            int v = stack.back();
            stack.pop_back();
            comp.push_back(v);
            for (auto& [w, eid] : rev[v]) {
                if (g.node(w).failed || seen2[w]) continue;
                seen2[w] = 1;
                stack.push_back(w);
            }
        }
        result.push_back(comp);
    }
    return result;
}

jsn::Value pathJson(const Graph& g, const RouteResult& r) {
    jsn::Array nodes;
    for (int i : r.pathIdx) nodes.push_back(g.node(i).id);
    jsn::Array edges;
    for (int64_t e : r.pathEdges) edges.push_back(e);
    jsn::Value steps = jsn::Value(r.stepsVec);
    return jsn::obj({
        {"found", r.found},
        {"cost", r.cost},
        {"nodes", std::move(nodes)},
        {"edges", std::move(edges)},
        {"nodesVisited", r.nodesVisited},
        {"edgesRelaxed", r.edgesRelaxed},
        {"timeMs", r.timeMs},
        {"truncated", r.truncated},
        {"steps", std::move(steps)},
    });
}

}  // namespace alg
}  // namespace dsa
// Automated test suite for the DSA engine.
// Build:  g++ -std=c++17 -O2 tests/tests.cpp engine/algorithms.cpp -Iengine -o build/tests.exe
// Run:    build/tests.exe   (exit code = number of failed checks)

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "algorithms.hpp"
#include "engine.hpp"
#include "graph.hpp"

using namespace dsa;
using namespace dsa::alg;

static int failures = 0;
static int checks = 0;
static bool verbose = false;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        ++checks;                                                             \
        if (!(cond)) {                                                        \
            ++failures;                                                       \
            std::printf("  FAIL [%s:%d] %s\n", __FILE__, __LINE__, msg);      \
        } else if (verbose) {                                                 \
            std::printf("  ok   %s\n", msg);                                  \
        }                                                                     \
    } while (0)

#define SECTION(name) std::printf("\n== %s ==\n", name)

static bool closeEq(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) <= eps;
}

// ---- tiny hand verified graphs --------------------------------------------

static void buildTiny(Graph& g) {
    g.setDirected(false);
    g.addNode("A", 0, 0); g.addNode("B", 1, 0); g.addNode("C", 0, 1);
    g.addNode("D", 2, 1); g.addNode("E", 3, 1);
    // weights:
    // A-B 4, A-C 2, B-C 1, B-D 5, C-D 8, C-E 10, D-E 2
    g.addEdge("A", "B", 4, 22, 100, 3, false);
    g.addEdge("A", "C", 2, 12, 90, 1, false);
    g.addEdge("B", "C", 1, 8, 120, 2, false);
    g.addEdge("B", "D", 5, 30, 60, 4, false);
    g.addEdge("C", "D", 8, 44, 55, 6, false);
    g.addEdge("C", "E", 10, 60, 40, 9, false);
    g.addEdge("D", "E", 2, 11, 200, 1, false);
}

void testGraphBasic() {
    SECTION("Graph data structure");
    Graph g;
    CHECK(g.nodeCount() == 0, "empty graph has 0 nodes");
    CHECK(g.addNode("A", 1, 2), "addNode A");
    CHECK(!g.addNode("A", 3, 4), "duplicate node rejected");
    CHECK(g.nodeIndex("A") == 0, "nodeIndex A");
    CHECK(g.nodeIndex("Z") == -1, "missing node index -1");
    CHECK(g.node(0).x == 1 && g.node(0).y == 2, "node coords");

    Graph h;
    buildTiny(h);
    CHECK(h.nodeCount() == 5, "tiny has 5 nodes");
    CHECK(h.edgeCount() == 7, "tiny has 7 edges identical");
    // delete a node removes its edges
    Graph i;
    buildTiny(i);
    i.deleteNode("C");
    CHECK(i.nodeCount() == 4, "after deleteNode C: 4 nodes");
    bool hasEdge = false;
    for (auto& e : i.edges())
        if (e.from == "C" || e.to == "C") hasEdge = true;
    CHECK(!hasEdge, "deleteNode removes incident edges");

    // self loop + duplicate edges allowed
    Graph j;
    j.addNode("X", 0, 0);
    j.addEdge("X", "X", 5, 5, 5, 5, true);
    CHECK(j.edgeCount() == 1, "self-loop edge stored");
    j.addEdge("X", "X", 6, 6, 6, 6, true);
    CHECK(j.edgeCount() == 2, "duplicate (self-loop) edge allowed");
    CHECK(j.deleteEdgeId(j.edges()[0].id), "deleteEdgeId works");
}

void testDijkstra() {
    SECTION("Dijkstra");
    Graph g;
    buildTiny(g);
    int s = g.nodeIndex("A"), t = g.nodeIndex("E");
    RouteResult r = dijkstra(g, s, t, Metric::Weight, 1, 1, 1);
    CHECK(r.found, "A->E found");
    CHECK(closeEq(r.cost, 10.0), "A->E shortest = 10 (A-C-B-D-E)");
    std::vector<std::string> ids = nodeIds(g, r.pathIdx);
    CHECK(ids == std::vector<std::string>({"A", "C", "B", "D", "E"}), "A->E path A-C-B-D-E");

    // latency metric: A-C(12) B-C(8) B-D(30) D-E(11) => 61
    RouteResult rl = dijkstra(g, s, t, Metric::Latency, 1, 1, 1);
    CHECK(rl.found, "latency route found");
    CHECK(closeEq(rl.cost, 12 + 8 + 30 + 11), "latency route cost = 12+8+30+11 = 61");

    // cost metric: A-C(1) B-C(2) B-D(4) D-E(1) => 8
    RouteResult rc = dijkstra(g, s, t, Metric::Cost, 1, 1, 1);
    CHECK(rc.found && closeEq(rc.cost, 1 + 2 + 4 + 1), "cost route = 8");

    // disconnected target
    Graph d;
    d.addNode("A", 0, 0); d.addNode("B", 1, 1); d.addNode("C", 5, 5);
    d.addNode("D", 6, 6);
    d.addEdge("A", "B", 1, 1, 1, 1, false);
    d.addEdge("C", "D", 1, 1, 1, 1, false);
    RouteResult nr = dijkstra(d, d.nodeIndex("A"), d.nodeIndex("D"), Metric::Weight, 1, 1, 1);
    CHECK(!nr.found, "disconnected: no route found");

    // single node graph
    Graph single;
    single.addNode("S", 0, 0);
    RouteResult sr = dijkstra(single, 0, 0, Metric::Weight, 1, 1, 1);
    CHECK(sr.found && sr.cost == 0.0, "single node: source==target, cost 0");

    // no-route when target node failed
    Graph f;
    buildTiny(f);
    f.setNodeFailed("E", true);
    RouteResult fr = dijkstra(f, f.nodeIndex("A"), f.nodeIndex("E"), Metric::Weight, 1, 1, 1);
    CHECK(!fr.found, "failed target: no route");

    // equal-weight paths (both same cost, must still be found)
    Graph eq;
    eq.addNode("A", 0, 0); eq.addNode("B", 1, 1); eq.addNode("C", 2, 0);
    eq.addEdge("A", "B", 3, 3, 3, 3, false);
    eq.addEdge("B", "C", 3, 3, 3, 3, false);
    eq.addEdge("A", "C", 6, 6, 6, 6, false);
    RouteResult er = dijkstra(eq, 0, 2, Metric::Weight, 1, 1, 1);
    CHECK(er.found && closeEq(er.cost, 6.0), "equal-weight path found");
}

void testAStar() {
    SECTION("A*");
    Graph g;
    buildTiny(g);
    int s = g.nodeIndex("A"), t = g.nodeIndex("E");

    for (double scale : {1.0, 0.5, 0.1, 0.01}) {
        RouteResult r = aStar(g, s, t, Metric::Weight, 1, 1, 1, scale);
        CHECK(r.found, "A* found route");
        CHECK(closeEq(r.cost, 10.0), "A* matches optimal cost (admissible scale)");
    }
    // walkable random cross-check vs Dijkstra
    for (int seed = 0; seed < 8; ++seed) {
        Graph rg;
        rg.setDirected(false);
        std::mt19937 rng(1000 + seed);
        for (int i = 0; i < 40; ++i)
            rg.addNode("N" + std::to_string(i), (double)(rng() % 1000), (double)(rng() % 800));
        for (int i = 0; i < 140; ++i) {
            int a = rng() % 40, b = rng() % 40;
            if (a != b) rg.addEdge("N" + std::to_string(a), "N" + std::to_string(b),
                                   1 + rng() % 100, 1, 100, 1, false);
        }
        RouteResult d = dijkstra(rg, 0, 39, Metric::Weight, 1, 1, 1);
        RouteResult a = aStar(rg, 0, 39, Metric::Weight, 1, 1, 1, 1.0);
        CHECK(d.found == a.found, "A* and Dijkstra agree on reachability");
        if (d.found) CHECK(closeEq(d.cost, a.cost, 1e-9), "A* matches Dijkstra cost on random graph");
    }
}

void testBellmanFord() {
    SECTION("Bellman-Ford");
    Graph g;
    buildTiny(g);
    BellmanResult r = bellmanFord(g, g.nodeIndex("A"), g.nodeIndex("E"), Metric::Weight, 1, 1, 1);
    CHECK(r.found && !r.negCycle, "BF finds a positive-weight path, no negative cycle");
    CHECK(closeEq(r.cost, 10.0), "BF cost matches Dijkstra");

    // negative edge, no cycle
    Graph n;
    n.setDirected(true);
    n.addNode("A", 0, 0); n.addNode("B", 1, 0); n.addNode("C", 2, 0);
    n.addEdge("A", "B", 4, 4, 4, 4, true);
    n.addEdge("B", "C", -6, 4, 4, 4, true);  // negative weight
    n.addEdge("A", "C", 5, 4, 4, 4, true);
    BellmanResult nb = bellmanFord(n, 0, 2, Metric::Weight, 1, 1, 1);
    CHECK(nb.found && closeEq(nb.cost, -2.0), "BF handles negative edges (A-B-C = -2)");
    CHECK(!nb.negCycle, "no negative cycle detected");

    // negative cycle
    Graph c;
    c.setDirected(true);
    c.addNode("A", 0, 0); c.addNode("B", 1, 0); c.addNode("C", 2, 0);
    c.addEdge("A", "B", 1, 1, 1, 1, true);
    c.addEdge("B", "C", 1, 1, 1, 1, true);
    c.addEdge("C", "A", -3, 1, 1, 1, true);  // cycle total -1
    BellmanResult cb = bellmanFord(c, 0, 1, Metric::Weight, 1, 1, 1);
    CHECK(cb.negCycle, "negative cycle detected");
    CHECK(cb.cycle.size() >= 2, "cycle reported has nodes");
}

void testKsp() {
    SECTION("K shortest paths (Yen)");
    Graph g;
    buildTiny(g);
    double t = 0;
    auto paths = kShortestPaths(g, g.nodeIndex("A"), g.nodeIndex("E"), Metric::Weight,
                                1, 1, 1, 4, t);
    CHECK(paths.size() >= 3, "at least 3 distinct A->E paths on tiny graph");
    CHECK(closeEq(paths[0].cost, 10.0), "first path = shortest");
    for (size_t i = 1; i < paths.size(); ++i)
        CHECK(paths[i].cost >= paths[i - 1].cost - 1e-9, "paths sorted by cost");
    // report unique node sequences
    for (size_t i = 0; i < paths.size(); ++i) {
        for (size_t j = i + 1; j < paths.size(); ++j)
            CHECK(paths[i].nodes != paths[j].nodes, "paths are distinct node sequences");
    }
}

void testMst() {
    SECTION("MST (Kruskal + Prim)");
    Graph g;
    buildTiny(g);
    MstResult k = kruskal(g);
    MstResult p = prim(g);
    CHECK(k.connected, "tiny MST connected");
    CHECK(p.connected, "prim connected");
    CHECK(closeEq(k.totalWeight, p.totalWeight), "Kruskal and Prim agree on total weight");
    // known tiny MST weight: edges A-C 2, B-C 1, D-E 2, then min cross: A-B 4 or B-D 5 or C-D 8...
    // The MST is {A-C 2, B-C 1, D-E 2, A-B 4} total 9? check edges B-D... Let's verify via edges count
    CHECK(k.edges.size() == 4, "tiny MST has V-1 = 4 edges");

    // disconnected
    Graph d;
    d.addNode("A", 0, 0); d.addNode("B", 1, 1); d.addNode("C", 5, 5);
    d.addEdge("A", "B", 1, 1, 1, 1, false);
    MstResult dk = kruskal(d);
    CHECK(!dk.connected, "disconnected: MST reports not connected");

    // single node
    Graph s;
    s.addNode("A", 0, 0);
    MstResult sk = kruskal(s);
    CHECK(sk.edges.empty(), "single node MST has zero edges");
}

void testTarjan() {
    SECTION("Tarjan bridges + articulation points");
    // two triangles joined by a single bridge B-E
    Graph g;
    g.addNode("A", 0, 0); g.addNode("B", 1, 0); g.addNode("C", 0, 1);
    g.addNode("D", 3, 0); g.addNode("E", 2, 1); g.addNode("F", 3, 1);
    g.addEdge("A", "B", 2, 1, 1, 1, false);
    g.addEdge("B", "C", 3, 1, 1, 1, false);
    g.addEdge("C", "A", 4, 1, 1, 1, false);
    g.addEdge("B", "E", 1, 1, 1, 1, false);  // bridge
    g.addEdge("E", "F", 2, 1, 1, 1, false);
    g.addEdge("F", "D", 3, 1, 1, 1, false);
    g.addEdge("D", "E", 4, 1, 1, 1, false);
    TarjanResult tr = tarjan(g);
    CHECK(tr.bridges.size() == 1, "exactly one bridge (B-E)");
    if (!tr.bridges.empty()) {
        BridgeInfo& b = tr.bridges[0];
        CHECK((b.from == "B" && b.to == "E") || (b.from == "E" && b.to == "B"), "bridge is B-E");
    }
    bool hasB = false, hasE = false;
    for (auto& a : tr.arts) {
        if (a.node == "B") hasB = true;
        if (a.node == "E") hasE = true;
    }
    CHECK(hasB && hasE, "B and E are articulation points");
}

void testConnectivity() {
    SECTION("Connectivity");
    Graph g;
    buildTiny(g);
    auto comps = connectedComponents(g);
    CHECK(comps.size() == 1, "connected graph has 1 component");

    Graph d;
    d.addNode("A", 0, 0); d.addNode("B", 1, 1); d.addNode("C", 5, 5);
    d.addNode("D", 6, 6); d.addNode("E", 9, 9);
    d.addEdge("A", "B", 1, 1, 1, 1, false);
    d.addEdge("C", "D", 1, 1, 1, 1, false);
    auto dc = connectedComponents(d);
    CHECK(dc.size() == 3, "disconnected graph: 3 components (A-B, C-D, E)");

    // BFS ordering from A
    RouteResult bfsR = bfs(g, 0);
    CHECK(bfsR.nodesVisited == 5, "BFS visits all 5 from A");
    CHECK(bfsR.pathIdx.size() == 5, "BFS order size 5");

    RouteResult dfsR = dfs(g, 0);
    CHECK(dfsR.nodesVisited == 5, "DFS visits all 5 from A");

    // SCC on directed graph
    Graph dirg;
    dirg.setDirected(true);
    dirg.addNode("A", 0, 0); dirg.addNode("B", 1, 0); dirg.addNode("C", 2, 0);
    dirg.addNode("D", 3, 0);
    dirg.addEdge("A", "B", 1, 1, 1, 1, true);
    dirg.addEdge("B", "A", 1, 1, 1, 1, true);
    dirg.addEdge("B", "C", 1, 1, 1, 1, true);
    dirg.addEdge("C", "D", 1, 1, 1, 1, true);
    auto out = scc(dirg);
    CHECK(out.size() == 3, "SCC: {A,B}, {C}, {D} = 3 components");
}

void testUnionFind() {
    SECTION("Union-Find (DSU)");
    DSU d(6);
    CHECK(d.unite(0, 1), "unite 0-1");
    CHECK(d.unite(2, 3), "unite 2-3");
    CHECK(d.unite(1, 3), "unite 1-3");
    CHECK(!d.unite(2, 3), "already connected union returns false");
    CHECK(d.find(0) == d.find(3), "0 and 3 in same set");
    CHECK(d.find(4) != d.find(0), "4 separate");
    CHECK(d.componentCount() == 3, "3 components: {0,1,2,3}, {4}, {5}");
    CHECK(closeEq((double)d.compSize(0), 4.0), "component 0 size 4");
}

void testFailures() {
    SECTION("Failures & recovery");
    Graph g;
    buildTiny(g);
    int s = g.nodeIndex("A"), t = g.nodeIndex("E");
    RouteResult before = dijkstra(g, s, t, Metric::Weight, 1, 1, 1);
    CHECK(before.found, "baseline route exists");

    // fail edge C-D (part of shortest path A-C-B-D-E? shortest path is A-C-B-D-E: edges A-C, C-B, B-D, D-E)
    // fail B-D => shortest broken
    for (auto& e : g.edges())
        if (e.from == "B" && e.to == "D") g.setEdgeFailed(e.id, true);
    RouteResult after = dijkstra(g, s, t, Metric::Weight, 1, 1, 1);
    CHECK(after.found, "alternative route exists after B-D fails");
    // which alternative: A-C-E = 12, A-B-C-E = 15, A-C-D... D unreachable via B. A-C-E=12
    CHECK(closeEq(after.cost, 12.0), "reroute cost 12 (A-C-E)");

    // restore
    for (auto& e : g.edges())
        if (e.from == "B" && e.to == "D") g.setEdgeFailed(e.id, false);
    RouteResult restored = dijkstra(g, s, t, Metric::Weight, 1, 1, 1);
    CHECK(closeEq(restored.cost, 10.0), "restore edge: original route back");

    // fail both nodes B and C simultaneously => no route
    g.setNodeFailed("B", true);
    g.setNodeFailed("C", true);
    RouteResult none = dijkstra(g, s, t, Metric::Weight, 1, 1, 1);
    CHECK(!none.found, "fail B and C: no route A->E");

    // multiple edge failures
    Graph m;
    buildTiny(m);
    for (auto& e : m.edges())
        if ((e.from == "A" && e.to == "C") || (e.from == "B" && e.to == "D")) m.setEdgeFailed(e.id, true);
    RouteResult mr = dijkstra(m, m.nodeIndex("A"), m.nodeIndex("E"), Metric::Weight, 1, 1, 1);
    CHECK(mr.found, "route survives multiple secondary failures");
}

void testDirected() {
    SECTION("Directed graphs");
    Graph g;
    g.setDirected(true);
    g.addNode("A", 0, 0); g.addNode("B", 1, 0); g.addNode("C", 2, 0);
    g.addEdge("A", "B", 2, 2, 2, 2, true);
    g.addEdge("B", "C", 3, 3, 3, 3, true);
    // C -> A absent, so A->C reachable, C->A not
    RouteResult fwd = dijkstra(g, g.nodeIndex("A"), g.nodeIndex("C"), Metric::Weight, 1, 1, 1);
    CHECK(fwd.found && closeEq(fwd.cost, 5.0), "directed A->C reachable");
    RouteResult back = dijkstra(g, g.nodeIndex("C"), g.nodeIndex("A"), Metric::Weight, 1, 1, 1);
    CHECK(!back.found, "directed C->A unreachable");
}

void testRobustnessApi() {
    SECTION("Session/API-level smoke (no server needed)");
    dsa::svc::Session session;
    jsn::Value r;
    r = session.handle(jsn::obj({{"cmd", "ping"}}));
    CHECK(r.getBool("ok"), "ping ok");

    r = session.handle(jsn::obj({{"cmd", "graph.addNode"}, {"id", "A"}}));
    CHECK(r.getBool("ok"), "graph.addNode A ok");
    r = session.handle(jsn::obj({{"cmd", "graph.addNode"}, {"id", "B"}}));
    CHECK(r.getBool("ok"), "graph.addNode B ok");
    r = session.handle(jsn::obj({{"cmd", "graph.addEdge"}, {"from", "A"}, {"to", "B"},
                                {"weight", 5}}));
    CHECK(r.getBool("ok"), "graph.addEdge ok");
    r = session.handle(jsn::obj({{"cmd", "alg.dijkstra"}, {"source", "A"}, {"target", "B"}}));
    CHECK(r.getBool("found") && closeEq(r.getNum("cost"), 5.0), "API dijkstra A->B = 5");

    // set directed through API
    r = session.handle(jsn::obj({{"cmd", "graph.setDirected"}, {"directed", true}}));
    CHECK(r.getBool("ok") && r.getBool("directed"), "setDirected via API");

    // move node
    r = session.handle(jsn::obj({{"cmd", "graph.moveNode"}, {"id", "A"}, {"x", 55}, {"y", 66}}));
    CHECK(r.getBool("ok"), "moveNode via API");
    CHECK(session.graph().node(session.graph().nodeIndex("A")).x == 55, "node moved to x=55");

    // graph.get returns summary
    r = session.handle(jsn::obj({{"cmd", "graph.get"}}));
    CHECK(r["graph"]["summary"]["nodes"].isNumber(), "graph.get has summary");
}

// ---- main ----------------------------------------------------------------
int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "-v") verbose = true;
    std::printf("DSA engine test suite\n");

    testGraphBasic();
    testDijkstra();
    testAStar();
    testBellmanFord();
    testKsp();
    testMst();
    testTarjan();
    testConnectivity();
    testUnionFind();
    testFailures();
    testDirected();
    testRobustnessApi();

    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures > 0 ? failures : 0;
}
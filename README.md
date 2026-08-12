# Network Routing & Failure Lab

A hands-on graph algorithm playground. You build a network by hand, from text,
from a preset, or from a seeded random generator, then let a C++ engine run
shortest path algorithms, MST, Tarjan, connectivity, k-shortest paths, failure
and traffic simulations, dynamic rerouting and benchmarks. Every change you make
takes effect immediately and the results are drawn on the canvas in your browser.

The whole point of this project is the data structures and algorithms. The core
engine implements every important algorithm by hand on top of a custom
adjacency-list graph. No graph or network libraries do the heavy lifting for
you. The browser is only a thin layer that talks to the engine and draws things.

## What it does

- Run Dijkstra, A*, Bellman-Ford (with negative cycle detection), Yen's
  k-shortest paths, max bandwidth path, Kruskal and Prim MST, Tarjan bridges
  and articulation points, and BFS/DFS/connected components/SCC.
- Fail nodes or edges one at a time or in bulk with random failure
  simulations, then watch a route get invalidated and rerouted.
- Compare algorithms head to head with real measured wall-clock times, and
  stress test on throwaway graphs up to tens of thousands of nodes.
- Reroute smart: after a failure, a full recompute and an optimized reroute
  (A* seeded with the stale distances as a lower bound) are both run and
  compared, including an exactness check.
- Animate step by step so you can actually watch the algorithms work.

Every algorithm reports things like nodes visited, edges relaxed, path cost and
truly measured execution time. Nothing is faked.

## Architecture

Two small pieces:

- `engine/` is a dependency-free C++17 engine. It holds the graph data
  structure, all the algorithms, and a service layer that turns JSON commands
  into JSON responses.
- `web/` is a small browser UI with no framework. It sends requests to the
  engine and renders the graph on an SVG canvas.

The engine runs in two modes:

- HTTP mode (`engine.exe --port 8080`): serves the web UI and answers
  `POST /api` with JSON. This is what the browser uses.
- CLI mode (`engine.exe --cli`): reads one JSON request per line and writes one
  response per line. Handy for scripting and what the test suite uses.

The HTTP server is a minimal hand-rolled server (WinSock on Windows, BSD
sockets on Linux) so the whole thing stays self contained.

## The graph

- Adjacency-list representation with an edge id to edge map, so memory stays
  near O(V + E) even with 100k nodes.
- Nodes and edges can each carry a failed flag. A failed element is skipped by
  every algorithm but can come back with one restore command.
- Directed or undirected, weighted, self loops and parallel edges are all fine.

### Algorithms and complexity

| Algorithm | Time | Space |
|---|---|---|
| Dijkstra (binary heap, any metric) | O((V+E) log V) | O(V+E) |
| A* (euclidean heuristic) | O((V+E) log V) worst | O(V+E) |
| Bellman-Ford | O(V·E) | O(V+E) |
| Yen k-shortest paths | O(K·V·(V+E) log V) worst | O(K·V + E) |
| DSU (path compression + rank) | near O(α(n)) | O(V) |
| Kruskal / Prim MST | O(E log E) / O((V+E) log V) | O(V+E) |
| Tarjan (bridges + articulation) | O(V+E) | O(V+E) |
| BFS / DFS / CC / SCC | O(V+E) | O(V+E) |
| Max bandwidth path | O((V+E) log V) | O(V+E) |

Only STL containers (vector, priority_queue, unordered_map, set) are used as
building blocks. The algorithms themselves are written manually.

## How rerouting works

When you fail something on a live route, the engine notices the route is no
longer valid, records why, and then computes:

1. A full Dijkstra recompute on the modified graph.
2. An optimized reroute. A* is seeded with the previous distances to the target
   as an admissible heuristic. Removing an edge can only push shortest
   distances up, so those stale distances are still a safe lower bound. That
   means the result is exact while usually visiting only the affected region.

This is a sensible affected-region optimization, not a general fully dynamic
shortest path engine. The benchmark panel says so explicitly.

## Benchmarks

Timing is done inside the engine with a steady clock on the machine that runs
it. The compare panel runs Dijkstra, A* and Bellman-Ford on the same graph and
shows time, nodes visited, relaxations and cost. The stress panel generates a
throwaway graph (10k nodes by default) and times the main algorithms. The
dynamic panel fails an edge on a route and compares full recompute against the
optimized reroute.

## Sample experiments

1. Reroute demo. Load the weighted preset, route A to L, fail the middle edge
   on the route, reroute, and compare the new path and the extra cost.
2. Bridge demo. Load the bridges preset, run Tarjan, fail B-E, then look at
   connectivity. The graph splits, then you restore everything.
3. Articulation demo. Load the articulation preset, fail node E, run
   components and watch the network fragment.
4. A* vs Dijkstra. Run the stress benchmark with 10k+ nodes; A* usually
   explores less.
5. Prim vs Kruskal. Load the dense preset and run both from the MST panel.
6. K-shortest failover. Ask for the 5 shortest paths, then disable the edges of
   the top ranked one and reroute to the next best.

The CLI mode makes these scriptable too:

```bat
echo {"cmd":"graph.preset","name":"weighted"} | build\engine.exe --cli
echo {"cmd":"alg.dijkstra","source":"A","target":"L","metric":"weight"} | build\engine.exe --cli
```

## Running it locally

You need a C++17 compiler. On Windows, MinGW g++ is what the build scripts
assume.

```bat
build.cmd      :: compiles, builds the test suite, and runs the tests
run.cmd        :: starts the web UI at http://127.0.0.1:8080
```

`run.cmd` rebuilds the engine if it is missing and then serves the UI and the
API. Open http://127.0.0.1:8080 and start playing. The test suite
(`build/tests.exe`) runs 104 asserted checks covering empty and single node
graphs, disconnected graphs, cycles, parallel edges, self loops, directed and
undirected graphs, repeated and recovered failures, unavailable routes, ties,
negative edges and cycles, bridges, articulation points and an API smoke pass.

## Running it with Docker (and deploying to Render)

There is a Dockerfile that builds a static engine binary, runs the test suite
inside the image during the build, and ships a small image with just the binary
and the web files.

```sh
docker build -t graph-sim .
docker run -p 8080:8080 graph-sim
```

To deploy on Render, point a Web Service at this repo. It will use the
Dockerfile. Render sets a PORT environment variable, which the engine reads (it
falls back to 8080) and the server binds to 0.0.0.0 so the service is reachable
from inside the cloud. No other config needed.

## Project layout

```
dsa-proj/
  engine/          C++17 engine (graph, algorithms, service layer, HTTP server)
  web/             no-framework browser UI
  tests/           automated test suite
  build.cmd        Windows one-shot build + test
  run.cmd          Windows local server launcher
  Dockerfile       multi-stage image for Render / generic container hosting
```

The engine headers are split by concern: `graph.hpp` for the data structure,
`algorithms.hpp` for the algorithms, `engine.hpp` for the request service, and
`json.hpp` for the tiny JSON parser/writer. `main.cpp` wires it together into
the HTTP server and the CLI bridge.
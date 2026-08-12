Build a complete, polished, **DSA-focused Dynamic Network Failure & Routing Engine**.

The project must primarily demonstrate advanced **Data Structures and Algorithms**, not networking, AI, or generic dashboard development.

## Core Objective

Create an interactive graph engine where I can practically construct a network, modify it while the application is running, simulate failures, run different graph algorithms, and immediately observe how the algorithms respond.

The underlying implementation must be algorithmically meaningful. Do NOT simply use existing graph/network libraries to perform the important operations.

The application should make it obvious that the core project is about:

* Graph algorithms
* Dynamic graphs
* Shortest paths
* Connectivity
* Graph resilience
* Algorithm benchmarking
* Data structures
* Algorithmic optimization

## Tech Stack

Use:

* C++ for the core DSA/algorithm engine
* A lightweight web UI for interaction and visualization
* A clean API/bridge between the C++ engine and frontend

Keep the architecture simple enough to run locally.

Do NOT require:

* Supabase
* Firebase
* Cloud databases
* External authentication
* Paid APIs
* External services
* Complicated deployment infrastructure

Everything should work locally.

Use local/in-memory data by default.

## MOST IMPORTANT REQUIREMENT: PRACTICAL GRAPH INPUT

The graph must NOT be hardcoded.

I need to be able to construct and modify the graph interactively.

Provide several ways to create a graph.

### 1. Manual Node Creation

Allow me to add nodes individually.

Example:

Node ID:
A

Optional:
X coordinate
Y coordinate

The coordinates can be used by A*.

### 2. Manual Edge Creation

Allow me to create edges using a form:

Source:
A

Destination:
B

Weight:
15

Latency:
20

Bandwidth:
100

Cost:
5

The important part is that I can easily create my own graph and experiment with it.

### 3. Delete / Modify Graph Elements

I must be able to:

* Delete a node
* Delete an edge
* Modify edge weight
* Modify latency
* Modify bandwidth
* Modify cost
* Disable an edge
* Re-enable an edge

Changes must immediately affect future algorithm executions.

### 4. Visual Graph Editor

Display the graph visually.

Allow me to:

* Click a node
* Drag a node
* Create an edge
* Select an edge
* Delete an edge
* Disable an edge
* Enable an edge

Use visual states for:

* Normal nodes
* Failed nodes
* Normal edges
* Failed edges
* Selected path
* Alternative paths
* Critical nodes
* Critical edges
* Congested edges

The graph visualization should remain usable even for moderately large graphs.

## GRAPH INPUT MODES

Provide:

### Manual Mode

Build the graph through the UI.

### Text Mode

Allow me to paste something like:

NODES
A
B
C
D
E

EDGES
A B 4
A C 2
B C 1
B D 5
C D 8
C E 10
D E 2

Then import it directly.

### Random Graph Generator

Allow:

Number of nodes:
1000

Number of edges:
5000

Weight range:
1–100

Directed:
Yes/No

Connected:
Yes/No

Seed:
12345

Generate the graph.

The seed must make generation reproducible.

### Preset Graphs

Include several examples:

* Tiny graph for learning
* Weighted graph
* Disconnected graph
* Graph containing bridges
* Graph containing articulation points
* Dense graph
* Sparse graph
* Large stress-test graph

But presets must only be examples. The user must be able to modify them.

## ROUTING ALGORITHMS

Implement the important algorithms yourself.

### Dijkstra

Support configurable edge metric:

* Weight
* Latency
* Cost
* Custom weighted score

Show:

* Shortest distance
* Actual path
* Nodes visited
* Edges relaxed
* Execution time

### A*

Use node coordinates.

Show:

* Path
* Nodes explored
* Execution time
* Comparison against Dijkstra

### Bellman-Ford

Implement it independently.

Detect negative cycles.

Show the detected cycle if one exists.

## K SHORTEST PATHS

Implement K-shortest paths.

Allow:

K = 5

Return:

1. Shortest path
2. Second shortest
3. Third shortest
4. etc.

Display their costs and lengths.

Use this for route redundancy/failover demonstrations.

## CONNECTIVITY

Implement:

* BFS
* DFS
* Connected components
* Strongly connected components for directed graphs

Display components clearly.

Example:

Component 1:
A B C D

Component 2:
E F G

## BRIDGES AND ARTICULATION POINTS

Implement Tarjan's algorithm.

Find:

* Bridges
* Articulation points

For each bridge show:

Edge:
A → B

Impact:
Failure disconnects 127 nodes

For articulation points show:

Node:
C

Impact:
Removing C produces 3 components

Do not merely call a graph library for this.

## UNION-FIND

Implement your own Disjoint Set Union structure.

Use:

* Path compression
* Union by rank/size

Provide a small visualization or statistics panel showing component membership.

## MINIMUM SPANNING TREE

Implement:

* Kruskal
* Prim

Display:

* MST edges
* Total weight
* Number of edges
* Execution time

Allow comparison between Prim and Kruskal.

## NETWORK FAILURE SIMULATION

This is one of the major features.

I must be able to manually fail:

* Individual node
* Individual edge

Example:

Click:

FAIL EDGE A-B

Immediately show:

Previous route:
A → B → D → G

A-B FAILED

New route:
A → C → D → G

Also allow recovery:

RESTORE EDGE A-B

## RANDOM FAILURE SIMULATION

Provide controls:

Number of failures:
10

Failure type:

* Random edges
* Random nodes
* Highest-degree nodes
* Random critical edges
* Random critical nodes

Run simulation.

Display:

Before:
Connected components = 1

After:
Connected components = 4

Routes affected:
127

Routes recovered:
119

## NETWORK ROBUSTNESS

Implement an analysis mode.

Calculate:

* Number of connected components
* Number of bridges
* Number of articulation points
* Average degree
* Maximum degree
* Graph density
* Reachability
* Path redundancy where practical

Identify critical parts of the network.

## TRAFFIC SIMULATION

Keep this secondary to the DSA component.

Allow me to create traffic requests:

Source:
A

Destination:
G

Number of packets:
1000

The engine should route them through the graph.

Edges have bandwidth limits.

If an edge becomes overloaded, show congestion.

The traffic simulation should demonstrate why choosing only the shortest path is not always optimal.

Do NOT turn this into a realistic TCP/IP simulator.

This is still a graph-algorithm project.

## MULTI-METRIC ROUTING

Allow the user to choose:

Shortest distance

Lowest latency

Lowest cost

Highest bandwidth

Custom score

For custom score:

score =
w1 * latency +
w2 * cost +
w3 * congestion

Provide sliders for the weights.

Changing the weights should change the resulting route.

## DYNAMIC REROUTING

This is a critical feature.

Example:

Initial:

A → B → C → D

Then disable:

B → C

The engine should detect that the existing route is invalid and calculate an alternative.

Display:

ROUTE INVALIDATED

Old:
A → B → C → D

Failure:
B → C

New:
A → E → F → D

Also record:

Old cost
New cost
Additional cost
Rerouting time

## ALGORITHM COMPARISON

Provide a dedicated comparison panel.

For the same graph and source/destination, compare:

Dijkstra
A*
Bellman-Ford

Display:

Algorithm | Time | Nodes visited | Path cost

Do not fake benchmark numbers.

Actually measure execution time.

## STRESS TESTING

Allow the user to generate:

100 nodes
1,000 nodes
10,000 nodes
50,000 nodes
100,000 nodes

and benchmark the algorithms.

Show:

* Execution time
* Memory usage where practical
* Nodes processed
* Edges processed

Do not automatically render every node for huge graphs.

For large graphs, provide a simplified visualization/statistics mode.

## DYNAMIC GRAPH BENCHMARK

One of the strongest features should compare:

FULL RECOMPUTATION

versus

INCREMENTAL/OPTIMIZED UPDATE

Example:

Edge failure:

Full Dijkstra:
42 ms

Optimized rerouting:
9 ms

Clearly explain that the optimization is only valid for appropriate graph changes and do not fabricate theoretical guarantees.

If implementing a truly advanced dynamic shortest-path algorithm is too complex, implement a sensible affected-region optimization and clearly document what it does rather than pretending it is a formal fully dynamic shortest-path algorithm.

## ALGORITHM ANIMATION

Provide optional step-by-step visualization.

For Dijkstra show:

1. Current priority queue
2. Current node
3. Relaxed edges
4. Updated distances
5. Final path

For BFS/DFS show traversal order.

For Kruskal show:

* Current edge
* Whether it is accepted
* Whether it creates a cycle
* Current MST

For Tarjan show:

* Discovery time
* Low-link values
* Bridges
* Articulation points

Allow:

PLAY
PAUSE
NEXT STEP
RESET

The animation should be optional because large graphs should not attempt to animate thousands of operations.

## DATA STRUCTURES PANEL

Show which data structures each algorithm is using.

For example:

Dijkstra:

Priority Queue
Adjacency List
Distance Array
Parent Array

Kruskal:

Edge List
Disjoint Set Union

Tarjan:

Adjacency List
Discovery Array
Low-Link Array
Parent Array

This reinforces the DSA focus.

## COMPLEXITY PANEL

For every algorithm, show:

Time Complexity
Space Complexity

Example:

Dijkstra:
Time: O((V + E) log V)
Space: O(V + E)

Kruskal:
Time: O(E log E)
Space: O(V + E)

Do not hardcode incorrect complexities.

## GRAPH DATA STRUCTURE

Use an efficient adjacency-list representation.

Support:

* Directed graph
* Undirected graph
* Weighted edges

Do not use an adjacency matrix as the primary representation.

For large graphs, memory efficiency matters.

## C++ ENGINE

The C++ code should contain the actual implementations.

Create clean modules such as:

Graph
Node
Edge
Dijkstra
AStar
BellmanFord
KShortestPaths
DSU
MST
Tarjan
Connectivity
Benchmark
Simulation

Do not hide the algorithms behind external libraries.

Use STL only for basic containers/utilities where appropriate:

vector
unordered_map
priority_queue
queue
stack
set
etc.

The important graph algorithms and data structures must be implemented manually.

## API

Expose the C++ engine through a simple local interface.

The frontend should be able to:

* Create graph
* Modify graph
* Run algorithm
* Fail node
* Fail edge
* Restore node
* Restore edge
* Generate graph
* Benchmark algorithm
* Run simulation

Keep the API local and simple.

## UI REQUIREMENTS

The interface should prioritize experimentation.

Main sections:

GRAPH EDITOR
ALGORITHMS
FAILURES
SIMULATION
BENCHMARKS
ANALYSIS

Have a persistent graph visualization.

A user should be able to:

1. Create a graph
2. Run Dijkstra
3. Fail an edge
4. Run Dijkstra again
5. Compare the routes
6. Restore the edge
7. Run Tarjan
8. Identify critical edges
9. Fail one of them
10. Observe the network split

without restarting the application.

## IMPORTANT: DO NOT OVERBUILD THE UI

This is a DSA project.

Do NOT spend most of the implementation on:

* Authentication
* User accounts
* Databases
* Social features
* Chat
* Cloud infrastructure
* Fancy analytics
* Generic CRUD
* Fake network monitoring
* AI features

The majority of development effort should go into:

* Algorithms
* Data structures
* Dynamic graph operations
* Correctness
* Performance
* Benchmarking
* Visualization of algorithm behavior

## DOCUMENTATION

Create a README explaining:

1. Project objective
2. Architecture
3. Graph representation
4. Every implemented algorithm
5. Data structures used
6. Time complexity
7. Space complexity
8. How dynamic failures work
9. How rerouting works
10. Benchmark methodology
11. Example experiments
12. How to run locally

Include diagrams where useful.

## TESTING

Create extensive automated tests.

Test:

* Empty graph
* Single node
* Disconnected graph
* Cycles
* Duplicate edges
* Self loops
* Directed graphs
* Undirected graphs
* Large graphs
* Failed edges
* Failed nodes
* Multiple failures
* Recovery
* No available route
* Equal-weight paths
* Negative edges for Bellman-Ford
* Negative cycles
* Bridges
* Articulation points

For shortest paths, verify results against known expected answers.

## DEMONSTRATION SCENARIOS

Include ready-made experiments that demonstrate the DSA.

### Experiment 1

Create a graph with two possible routes.

Run Dijkstra.

Disable the shortest route.

Observe automatic rerouting.

### Experiment 2

Create a graph with a bridge.

Run Tarjan.

Fail the bridge.

Observe connected components increase.

### Experiment 3

Create a graph with articulation points.

Remove the critical node.

Observe network fragmentation.

### Experiment 4

Generate a 10,000-node graph.

Compare:

Dijkstra vs A*

### Experiment 5

Generate a dense graph.

Compare:

Prim vs Kruskal

### Experiment 6

Generate a graph with multiple paths.

Run K-shortest paths.

Fail the first route.

Switch to the next available route.

## FINAL QUALITY BAR

The finished application should feel like:

"An interactive laboratory for advanced graph algorithms and dynamic graph problems."

It should NOT feel like:

"Another network monitoring dashboard."

The user must be able to directly manipulate the graph and immediately test algorithmic behavior.

Prioritize correctness, algorithmic depth, practical experimentation, performance, and clear visualization over unnecessary UI features.

Before finishing, verify that the project runs completely locally from a fresh clone with a clear one-command or minimal-command startup process.

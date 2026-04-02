# DESIGN.md — Building an LSDB Engine from Scratch

A comprehensive guide covering the architecture, design decisions, low-level design considerations, module build order, and inter-module interactions of the LSDB Engine.

---

## Table of Contents

1. [Design Philosophy](#1-design-philosophy)
2. [High-Level Architecture](#2-high-level-architecture)
3. [Module Build Order](#3-module-build-order)
4. [Module Deep-Dives](#4-module-deep-dives)
   - [4.1 Red-Black Tree (rbtree)](#41-red-black-tree-rbtree)
   - [4.2 Priority Queue (pqueue)](#42-priority-queue-pqueue)
   - [4.3 LSA Types and Operations (lsa)](#43-lsa-types-and-operations-lsa)
   - [4.4 Link-State Database (lsdb)](#44-link-state-database-lsdb)
   - [4.5 SPF Algorithm (spf)](#45-spf-algorithm-spf)
   - [4.6 Routing Table (route_table)](#46-routing-table-route_table)
   - [4.7 Route Policy Engine (route_policy)](#47-route-policy-engine-route_policy)
   - [4.8 Engine Core (engine)](#48-engine-core-engine)
   - [4.9 CLI and Main (main)](#49-cli-and-main-main)
5. [Inter-Module Interactions](#5-inter-module-interactions)
6. [Threading Model](#6-threading-model)
7. [Memory Management](#7-memory-management)
8. [Performance Considerations](#8-performance-considerations)
9. [Testing Strategy](#9-testing-strategy)
10. [Extending the Engine](#10-extending-the-engine)

---

## 1. Design Philosophy

### Principles

1. **Correctness over cleverness** — Use well-established algorithms (CLRS Red-Black tree, textbook Dijkstra) implemented correctly, rather than exotic optimizations that are hard to verify.

2. **Separation of concerns** — Each module has a single responsibility with a clean API boundary. The LSDB doesn't know about SPF. The SPF doesn't know about threads. The engine orchestrates everything.

3. **Thread safety at the right layer** — Locking is done in the LSDB and routing table modules that own the data, not scattered throughout the code. Upper layers (engine, CLI) don't manage locks directly.

4. **Real protocol behavior** — Follow OSPF RFC 2328 conventions for LSA versioning, aging, and comparison. Use actual OSPF constants (MaxAge=3600s, link types, router flags).

5. **Testability** — Each module is independently testable. The SPF algorithm can run against any LSDB without needing threads. The RB-tree can be tested without any networking code.

### Why C?

- Cisco IOS and most production routing protocol stacks are written in C
- Demonstrates systems programming skills (manual memory management, pointer manipulation)
- Shows understanding of low-level data structures without relying on STL containers
- Natural fit for POSIX threading, signals, and socket APIs

---

## 2. High-Level Architecture

### Data Flow

```
                        Topology Config
                             │
                             ▼
                    ┌─────────────────┐
                    │  Config Parser   │
                    │  (engine.c)      │
                    └────────┬────────┘
                             │ LSA objects
                             ▼
                    ┌─────────────────┐
                    │  Event Queue     │  ◄── Bounded ring buffer
                    │  (engine.c)      │      pthread_cond wait/signal
                    └────────┬────────┘
                             │
                    ┌────────┴────────┐
                    │ Receiver Thread  │  ◄── Dequeues events
                    │ (Producer side)  │      Installs LSAs into LSDB
                    └────────┬────────┘
                             │ lsdb_install()
                             ▼
                    ┌─────────────────┐
        ┌──────────│      LSDB        │──────────┐
        │          │  (Red-Black Tree) │          │
        │          │  [rwlock]         │          │
        │          └────────┬─────────┘          │
        │                   │                     │
        │          on_change callback              │ age_out()
        │                   │                     │
        ▼                   ▼                     ▼
  ┌───────────┐    ┌──────────────┐    ┌──────────────┐
  │  Aging    │    │  SPF Thread   │    │  SPF Thread  │
  │  Thread   │    │  (triggered)  │    │  hold-down   │
  └───────────┘    └──────┬───────┘    │  delay       │
                          │             └──────────────┘
                          │ route_table_add()
                          ▼
                 ┌─────────────────┐
                 │  Routing Table   │
                 │  [mutex]         │
                 └────────┬────────┘
                          │
                          ▼
                 ┌─────────────────┐
                 │  Route Policy    │  ◄── Filter/modify during
                 │  (prefix-lists,  │      redistribution
                 │   route-maps)    │
                 └─────────────────┘
```

### Key Interfaces Between Modules

| Producer | Consumer | Interface | Sync Mechanism |
|----------|----------|-----------|----------------|
| Config Parser → Event Queue | engine_submit_lsa() | Bounded queue | cond_wait/signal |
| Event Queue → LSDB | lsdb_install() | RB-tree insert | rwlock (write) |
| LSDB → SPF Thread | on_change callback | Function pointer | cond_signal |
| SPF → Routing Table | route_table_add() | Array insert | mutex |
| CLI → LSDB | lsdb_dump() | RB-tree traversal | rwlock (read) |
| CLI → Routing Table | route_table_dump() | Array scan | mutex |

---

## 3. Module Build Order

Build modules bottom-up, starting with zero-dependency utilities and working toward the orchestration layer. Each step produces a testable unit.

### Phase 1: Foundation Data Structures

```
Step 1: common.h          ← IP conversion utilities, return codes
Step 2: log.h / log.c     ← Logging (needed by everything)
Step 3: rbtree.h / rbtree.c  ← Generic Red-Black tree
Step 4: pqueue.h / pqueue.c  ← Priority queue for Dijkstra
```

**Why this order?**
- `common.h` is header-only; no compilation needed
- `log` is trivial and enables debugging everything that follows
- `rbtree` and `pqueue` are independent of each other; they're pure data structures with no domain knowledge
- Test both immediately: insert/delete/search thousands of elements

### Phase 2: Domain Types

```
Step 5: lsa.h / lsa.c     ← LSA structures, creation, comparison, checksum
```

**Why here?**
- LSA types are the domain vocabulary — everything else speaks in terms of LSAs
- The comparison function (`lsa_key_compare`) is needed by the LSDB's RB-tree
- Testing is straightforward: create LSAs, verify fields, test versioning logic

### Phase 3: Core Storage

```
Step 6: lsdb.h / lsdb.c   ← Thread-safe LSDB wrapping RB-tree
Step 7: route_table.h / route_table.c  ← IP routing table
```

**Why here?**
- LSDB depends on `rbtree` and `lsa`
- Route table is independent of LSDB but needed by SPF
- Both add threading primitives (rwlock, mutex) — validate thread safety

### Phase 4: Algorithms

```
Step 8: spf.h / spf.c     ← Dijkstra's SPF algorithm
Step 9: route_policy.h / route_policy.c  ← Prefix-lists, route-maps
```

**Why here?**
- SPF reads from LSDB and writes to route table — both must exist
- Route policy is independent; it operates on route entries
- Test SPF: build a known topology, verify shortest paths

### Phase 5: Orchestration

```
Step 10: engine.h / engine.c  ← Thread management, event queue
Step 11: main.c               ← CLI, demo topology, entry point
```

**Why last?**
- Engine binds everything together with threads
- main.c provides the user interface
- Both depend on all prior modules

---

## 4. Module Deep-Dives

### 4.1 Red-Black Tree (rbtree)

#### Design Decisions

**Sentinel node vs. NULL pointers:** We use a dedicated sentinel (`tree->nil`) instead of NULL pointers for leaf nodes. This simplifies rotation and fixup code by eliminating NULL checks — every node always has valid `left`, `right`, and `parent` fields.

**Generic keys:** The tree accepts `void *` keys with a comparator function. This allows one tree implementation to serve multiple purposes (LSA keys, IP prefixes, etc.).

**Ownership model:** The tree takes ownership of keys and values. Destructor functions (`free_key`, `free_value`) are called automatically on delete and destroy. This prevents memory leaks and avoids dangling pointers.

#### Key Implementation Details

```c
/* Sentinel: a single black node representing all NIL leaves */
tree->nil = calloc(1, sizeof(rb_node_t));
tree->nil->color = RB_BLACK;
tree->nil->parent = tree->nil;  /* Self-referencing */
tree->nil->left = tree->nil;
tree->nil->right = tree->nil;
tree->root = tree->nil;  /* Empty tree */
```

**Insert fixup** handles 6 cases (3 + 3 mirror). The key insight is that only the red-red violation needs fixing, and it propagates upward at most O(log n) times.

**Delete** is the most complex operation. When a black node is removed, the tree may violate property 5 (equal black-height). The fixup transfers the "extra blackness" up the tree via rotations and recoloring.

**Duplicate key handling:** On insert, if a key already exists, the value is updated in-place (old value freed via destructor). This is essential for LSDB operation where newer LSAs replace older ones.

#### Complexity

| Operation | Time | Space |
|-----------|------|-------|
| Insert | O(log n) | O(1) |
| Delete | O(log n) | O(1) |
| Search | O(log n) | O(1) |
| Min/Max | O(log n) | O(1) |
| In-order traversal | O(n) | O(log n) stack |

### 4.2 Priority Queue (pqueue)

#### Design Decisions

**Indexed heap:** A standard binary min-heap is O(log n) for insert and extract-min, but Dijkstra also needs decrease-key. Without an index, finding a node in the heap is O(n). The index map (`node_id → heap position`) makes decrease-key O(log n).

```c
typedef struct pqueue {
    pqueue_entry_t *heap;       /* Array-based binary heap */
    int            *index_map;  /* node_id → position in heap (-1 if absent) */
    size_t          size;
    size_t          capacity;
} pqueue_t;
```

**Index map maintenance:** Every swap in sift-up/sift-down must update the index map for both swapped elements. Forgetting this is a common bug.

```c
static void pq_swap(pqueue_t *pq, size_t i, size_t j) {
    /* Swap entries */
    pqueue_entry_t tmp = pq->heap[i];
    pq->heap[i] = pq->heap[j];
    pq->heap[j] = tmp;
    /* CRITICAL: update index map */
    pq->index_map[pq->heap[i].node_id] = (int)i;
    pq->index_map[pq->heap[j].node_id] = (int)j;
}
```

**Fixed capacity:** Allocated once based on the number of routers. No dynamic resizing needed — the maximum number of vertices in a Dijkstra run is bounded.

### 4.3 LSA Types and Operations (lsa)

#### OSPF LSA Model

The LSA structure mirrors real OSPF LSA headers (RFC 2328 §12.1):

| Field | Purpose |
|-------|---------|
| `type` | Distinguishes Router, Network, Summary, External LSAs |
| `adv_router` | Router ID of the originator |
| `link_state_id` | Identifies the specific piece of network being described |
| `seq_number` | Versioning — higher sequence = newer |
| `age` | Time since origination; MaxAge (3600s) triggers purge |
| `checksum` | Fletcher-16 for integrity validation |

#### LSA Comparison (Version Resolution)

Per RFC 2328 §13.1, when two instances of the same LSA exist:

```
1. Higher sequence number wins
2. If equal, higher checksum wins  
3. If equal, MaxAge wins
4. If equal, significantly younger age wins (>900s difference)
```

This logic is critical for preventing routing loops during convergence.

#### Router LSA Links

Each Router LSA describes the advertising router's interfaces:

- **Point-to-Point (P2P):** Direct connection to a neighbor router. `link_id` = neighbor's Router ID.
- **Transit:** Connection to a multi-access network. `link_id` = DR's interface IP.
- **Stub:** Connection to a network with no other OSPF routers. `link_id` = network address.

The link type determines how SPF builds its adjacency graph.

### 4.4 Link-State Database (lsdb)

#### Thread Safety Model

```
                    ┌──────────────┐
                    │   LSDB       │
                    │              │
   Write path:     │  rwlock      │     Read path:
   lsdb_install()  │  (exclusive) │     lsdb_lookup()
   lsdb_remove()   │              │     lsdb_foreach()
   lsdb_age_out()  │   RB-tree    │     lsdb_dump()
                    │              │
                    └──────────────┘
```

**Read-write lock rationale:** In a running router, the LSDB is read far more often than written (SPF reads, CLI show commands) compared to writes (new LSA installs). A rwlock allows concurrent readers while serializing writers.

#### Change Notification

When the LSDB changes (install or delete), it invokes a callback:

```c
if (changed && db->on_change)
    db->on_change(db->change_ctx);
```

The callback is invoked **outside** the write lock to prevent deadlocks. The engine's callback signals the SPF thread's condition variable.

#### LSA Aging

Aging is a two-phase operation to minimize lock contention:

1. **Phase 1 (read lock):** Scan all LSAs, collect keys of MaxAge entries
2. **Phase 2 (write lock):** Delete the identified entries

This avoids holding a write lock during the full traversal.

### 4.5 SPF Algorithm (spf)

#### Dijkstra Implementation

The SPF computation has three stages:

**Stage 1: Build adjacency graph**
- Iterate over all Router LSAs in the LSDB
- For each P2P link, create a directed edge (router → neighbor, cost = metric)
- Record stub networks for later route installation

**Stage 2: Run Dijkstra**
```
Initialize: dist[root] = 0, dist[v] = ∞ for all other v
Insert root into priority queue

While PQ not empty:
    u = extract_min(PQ)
    Mark u as visited
    For each neighbor v of u:
        alt = dist[u] + cost(u, v)
        If alt < dist[v]:
            dist[v] = alt
            parent[v] = u
            decrease_key(PQ, v, alt)  // or insert if not in PQ
```

**Stage 3: Install routes**
- For each visited vertex, trace back through parent chain to find first-hop
- Install stub networks as routes with accumulated cost
- Mark local networks as CONNECTED, remote as INTRA_AREA

#### Next-Hop Computation

The next-hop is determined by tracing the parent chain from destination back to root:

```
dest → ... → first_hop_neighbor → root
                    ↑
              This is the next-hop
```

This is essential — routers don't forward packets along the full path; they only need to know the first hop.

### 4.6 Routing Table (route_table)

#### Design

Uses a simple dynamically-resizable array. For a portfolio project, this is intentional:

- **Why not a trie?** A trie (radix tree) would be more efficient for longest-prefix-match in production routers, but adds complexity without demonstrating new concepts. The array implementation still supports LPM.
- **Growth strategy:** Doubles capacity when full, amortizing reallocation cost.

#### Longest Prefix Match

```c
for each route entry:
    mask = prefixlen_to_mask(entry.prefix_len)
    if (dest_ip & mask) == (entry.dest_prefix & mask):
        if entry.prefix_len >= best_match_length:
            best = entry
```

### 4.7 Route Policy Engine (route_policy)

#### Prefix-Lists

Model IOS-XR prefix-lists with ge/le modifiers:

```
ip prefix-list EXAMPLE permit 10.0.0.0/8 ge 16 le 24
```

This matches any prefix within 10.0.0.0/8 whose prefix length is between /16 and /24.

**Evaluation:** Entries are ordered by sequence number. First match wins. Implicit deny at the end.

#### Route-Maps

Ordered sequence of (match, set, action) tuples:

```
route-map REDISTRIBUTE permit 10
  match ip address prefix-list CONNECTED-NETS
  set metric 500
```

**Match types:** prefix-list, metric value, route type
**Set actions:** set metric, add to metric, set tag

### 4.8 Engine Core (engine)

#### Event Queue

Bounded ring buffer with mutex + two condition variables:

```c
typedef struct event_queue {
    engine_event_t  events[4096];  /* Fixed-size ring buffer */
    size_t          head, tail, count;
    pthread_mutex_t lock;
    pthread_cond_t  not_empty;     /* Consumer waits here */
    pthread_cond_t  not_full;      /* Producer waits here (back-pressure) */
} event_queue_t;
```

**Back-pressure:** If the queue is full, producers block. This prevents unbounded memory growth during topology storms.

**Timed wait:** The receiver uses `pthread_cond_timedwait` with 500ms timeout to periodically check the `running` flag for graceful shutdown.

#### SPF Scheduling

```
LSDB change → callback sets spf_scheduled=true → signals spf_cond
SPF thread wakes → clears flag → sleeps for hold-down delay → runs SPF
```

The hold-down delay (configurable, default 200ms) coalesces multiple rapid changes into a single SPF run. In real OSPF, this prevents CPU exhaustion during flapping.

#### Thread Lifecycle

```
engine_start():
    spawn receiver_thread   (event processing)
    spawn spf_thread         (SPF computation)
    spawn aging_thread       (LSA expiration)

engine_stop():
    set running = false
    signal all condition variables
    push SHUTDOWN event to event queue
    join all threads
```

### 4.9 CLI and Main (main)

The CLI is a simple read-eval-print loop on the main thread. It uses the same LSDB and routing table APIs that the engine threads use, demonstrating the thread safety of the design.

The demo topology is hardcoded to provide an immediately usable experience without requiring external files.

---

## 5. Inter-Module Interactions

### Module Dependency Graph

```
              main.c
                │
                ▼
             engine ──────────────┐
            ╱   │   ╲             │
           ╱    │    ╲            │
          ▼     ▼     ▼           ▼
        lsdb   spf   route_policy
          │     │ ╲
          │     │  ╲
          ▼     ▼   ▼
        rbtree pqueue route_table
                        │
                        ▼
                      common
                        │
                        ▼
                       log
```

### Data Ownership Rules

| Data | Created By | Owned By | Freed By |
|------|-----------|----------|----------|
| LSA (pre-install) | Caller / parser | Caller until install | LSDB on install, or caller on reject |
| LSA (in LSDB) | Caller | LSDB (via RB-tree) | RB-tree destructor on delete/destroy |
| LSA (from lookup) | LSDB (clone) | Caller | Caller must free |
| RB-tree key | LSDB | RB-tree | RB-tree destructor |
| Route entries | SPF | Route table (copied) | Route table on clear/destroy |
| Event queue events | Caller | Queue | Receiver thread after dequeue |

---

## 6. Threading Model

### Thread Responsibilities

| Thread | Role | Blocking On | Writes To | Reads From |
|--------|------|-------------|-----------|------------|
| Main | CLI input | `fgets()` | — | LSDB, Route Table |
| Receiver | Event processing | Event queue (cond_wait) | LSDB | Event queue |
| SPF | Path computation | SPF condition (cond_wait) | Route Table | LSDB |
| Aging | LSA expiration | `sleep()` | LSDB | LSDB |

### Lock Ordering (Deadlock Prevention)

To prevent deadlocks, locks are always acquired in this order:

```
1. Event queue lock (eq.lock)
2. SPF mutex (spf_mutex)
3. LSDB rwlock (lsdb.rwlock)
4. Route table mutex (rtable.lock)
```

No thread ever holds a lower-numbered lock and then acquires a higher-numbered one in reverse order.

### Critical Section Minimization

- LSDB change callback is invoked **after** releasing the write lock
- SPF hold-down sleep happens **after** releasing the SPF mutex
- Aging uses two-phase scan (read lock for identification, write lock for deletion)

---

## 7. Memory Management

### Allocation Strategy

- **One malloc per LSA:** Fixed-size struct, no internal pointers to manage
- **One malloc per RB-tree node:** Contains key/value pointers
- **One malloc per RB-tree key:** Small fixed-size `lsa_key_t`
- **Routing table:** Growable array, realloc on expansion

### Ownership Transfers

The most subtle memory management aspect is LSA ownership:

```c
/* Caller creates LSA */
lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, rid, rid);

/* Caller submits to engine (transfers ownership to event queue) */
engine_submit_lsa(eng, lsa);
/* Caller must NOT free lsa after this point */

/* Receiver thread dequeues and installs */
rc = lsdb_install(db, lsa);
if (rc != LSDB_OK) {
    lsa_free(lsa);  /* LSDB rejected it; receiver frees */
}
/* On success, LSDB/RB-tree now owns the LSA */

/* Lookup returns a CLONE */
lsa_t *found = lsdb_lookup(db, &key);
/* Caller must free the clone */
lsa_free(found);
```

### Leak Prevention

- RB-tree `destroy` recursively frees all nodes, keys, and values
- Event queue `destroy` frees any remaining LSAs in the queue
- Engine `destroy` stops threads first, then destroys all subsystems

---

## 8. Performance Considerations

### Time Complexity

| Operation | Complexity | Notes |
|-----------|-----------|-------|
| LSA install | O(log n) | RB-tree insert + version check |
| LSA lookup | O(log n) | RB-tree search |
| SPF computation | O((V + E) log V) | Dijkstra with indexed heap |
| Route lookup (LPM) | O(n) | Linear scan; trie would be O(prefix_len) |
| Prefix-list eval | O(k) | k = number of entries (first-match) |
| Age-out scan | O(n) | Full LSDB traversal |

### Scalability Characteristics

For a topology with V routers and E links:
- LSDB holds V Router LSAs → RB-tree with V nodes
- SPF processes V vertices and E edges
- Routing table holds O(V + S) entries where S = total stub networks

The engine comfortably handles 1000+ routers on modern hardware (SPF runs in <1ms for ~100 routers).

### SPF Optimization: Hold-Down Timer

Without hold-down, a flapping link generates:
```
Link down → SPF run → Link up → SPF run → Link down → SPF run → ...
```

With a 200ms hold-down:
```
Link down → [200ms wait, more changes arrive] → Single SPF run
```

This reduces CPU usage from O(n * changes) to O(n * batches).

---

## 9. Testing Strategy

### Test Pyramid

```
        ┌──────┐
        │ Demo │   ← Full system with demo topology
       ╱│ Test │╲
      ╱ └──────┘ ╲
     ╱             ╲
    ┌───────────────┐
    │ Integration   │  ← test_spf.c: LSDB → SPF → Route Table
    │ Tests         │
    └───────────────┘
    ┌───────────────┐
    │ Unit Tests    │  ← test_rbtree.c, test_lsdb.c, test_route_policy.c
    └───────────────┘
```

### What Each Test Suite Validates

**test_rbtree.c:**
- Insert and search correctness
- Delete with tree rebalancing
- Min/max finding
- In-order traversal produces sorted output
- Large-scale (1000 elements) insert/delete stress
- Duplicate key update semantics

**test_lsdb.c:**
- LSA creation and field validation
- LSA key comparison ordering
- Router link attachment
- LSA versioning (newer replaces older, older rejected)
- LSDB install, lookup (returns clone), remove
- Multiple LSA types coexisting
- Foreach traversal

**test_spf.c:**
- Linear topology: costs accumulate correctly
- Triangle topology: shortest path chosen over longer direct path
- Empty LSDB: graceful handling
- Connected vs. intra-area route type classification

**test_route_policy.c:**
- Exact prefix matching
- ge/le modifier matching
- Sequence-based first-match semantics
- Route-map match+set application
- RFC 1918 filtering scenario
- Hit counter accuracy

### Running Tests

```bash
make test    # Build and run all tests
```

Each test uses `assert()` for validation. Any failure immediately aborts with a stack trace showing the exact failing condition.

---

## 10. Extending the Engine

### Adding IS-IS Support

IS-IS uses a different LSP (Link-State PDU) format, but the same algorithmic core:

1. Define `isis_lsp_t` in a new `isis_lsa.h`
2. The LSDB and RB-tree work unchanged — just define a different key comparator
3. SPF algorithm is identical (both protocols use Dijkstra)
4. Add IS-IS-specific TLV parsing

### Adding ECMP (Equal-Cost Multi-Path)

Currently, SPF installs one next-hop per destination. To add ECMP:

1. Change `route_entry_t` to support multiple next-hops
2. In SPF relaxation, when `alt == dist[v]`, add the path instead of replacing
3. Modify route_table_lookup to return all equal-cost paths

### Adding BGP-LS Export

BGP-LS (RFC 7752) distributes link-state information to external controllers:

1. Add a BGP-LS serializer that walks the LSDB
2. Encode Router/Link/Prefix NLRI TLVs
3. Use the LSDB change callback to trigger incremental updates

### Adding a Trie-Based Routing Table

For production-scale LPM:

1. Implement a Patricia trie (radix tree)
2. Replace the array in `route_table_t` with the trie
3. LPM lookup drops from O(n) to O(prefix_length)

### Adding Adjacency Formation

Currently, the engine doesn't simulate OSPF Hello protocol. To add it:

1. Implement a neighbor state machine (Down → Init → 2-Way → Full)
2. Use timers for Hello/Dead intervals
3. Exchange Database Description packets (simulated)
4. Trigger LSA origination on adjacency state changes

---

## Summary

Building this engine demonstrates:

- **Data structures:** Red-Black tree, indexed binary heap
- **Algorithms:** Dijkstra's shortest-path algorithm
- **Systems programming:** POSIX threads, mutexes, rwlocks, condition variables
- **Networking:** OSPF LSA types, SPF computation, LPM routing, route policies
- **Software design:** Module separation, ownership semantics, lock ordering
- **Testing:** Unit, integration, and property-based validation

Each piece is individually simple. The engineering challenge is making them work together correctly under concurrent access.

# LSDB Engine — High-Performance Link-State Database

A production-quality C implementation of an OSPF-like Link-State Database engine, featuring multi-threaded architecture, Dijkstra's SPF algorithm, Red-Black tree-based storage, and an IOS-style route policy framework.

**Built for:** Demonstrating deep expertise in IGP protocol internals, control-plane engineering, and systems-level networking software development.

---

## Table of Contents

- [Overview](#overview)
- [Architecture](#architecture)
- [Features](#features)
- [Building](#building)
- [Running](#running)
  - [Demo Mode](#demo-mode)
  - [Loading a Topology File](#loading-a-topology-file)
  - [Interactive CLI Commands](#interactive-cli-commands)
- [Testing](#testing)
- [Project Structure](#project-structure)
- [Topology File Format](#topology-file-format)
- [Design Highlights](#design-highlights)

---

## Overview

This project implements the core components of an OSPF link-state routing engine:

1. **Link State Database (LSDB)** — Thread-safe storage of LSAs using a custom Red-Black tree, supporting O(log n) insert, lookup, and delete operations.
2. **SPF Algorithm** — Dijkstra's Shortest Path First algorithm with an indexed binary min-heap priority queue, computing shortest-path trees and installing routes.
3. **Multi-threaded Engine** — Producer-consumer architecture with separate threads for packet processing, SPF computation, and LSA aging.
4. **Route Policy Framework** — IOS-style prefix-lists and route-maps for filtering and modifying routes during redistribution.

The engine processes OSPF Router LSAs (Type 1), Network LSAs (Type 2), Summary LSAs (Type 3), and External LSAs (Type 5), maintains LSA versioning with sequence numbers, and performs automatic MaxAge expiration.

---

## Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                        LSDB Engine                              │
│                                                                 │
│  ┌──────────────┐    ┌──────────────┐    ┌───────────────┐     │
│  │   Receiver    │    │     SPF      │    │    Aging       │     │
│  │   Thread      │    │    Thread    │    │   Thread       │     │
│  │  (Producer)   │    │  (Consumer)  │    │  (Periodic)    │     │
│  └──────┬───────┘    └──────┬───────┘    └──────┬────────┘     │
│         │                   │                   │               │
│         │    Event Queue    │                   │               │
│         ├───────────────────┘                   │               │
│         ▼                                       │               │
│  ┌──────────────────────────────────────────────┴──────────┐   │
│  │              LSDB (Red-Black Tree)                       │   │
│  │              [pthread_rwlock_t]                           │   │
│  └──────────────────┬───────────────────────────────────────┘   │
│                     │                                           │
│                     ▼                                           │
│  ┌──────────────────────────────────────────────────────────┐   │
│  │              Routing Table                                │   │
│  │              [Prefix → Next-Hop, Metric]                  │   │
│  └──────────────────────────────────────────────────────────┘   │
│                     │                                           │
│                     ▼                                           │
│  ┌──────────────────────────────────────────────────────────┐   │
│  │              Route Policy Engine                          │   │
│  │              [Prefix-Lists, Route-Maps]                   │   │
│  └──────────────────────────────────────────────────────────┘   │
└─────────────────────────────────────────────────────────────────┘
```

---

## Features

| Feature | Description |
|---------|-------------|
| **Red-Black Tree LSDB** | Custom RB-tree with sentinel nodes for O(log n) LSA operations |
| **Dijkstra SPF** | Shortest-path computation with indexed binary min-heap (supports decrease-key) |
| **Multi-threading** | 3-thread architecture: receiver, SPF calculator, LSA aging scanner |
| **Thread Safety** | Read-write locks on LSDB, mutex-protected routing table, bounded event queue |
| **LSA Versioning** | Sequence number comparison per RFC 2328 §13.1 |
| **LSA Aging** | Automatic MaxAge expiration (3600s) with periodic scanning |
| **SPF Hold-down** | Configurable delay timer to coalesce rapid topology changes |
| **Route Policy** | Prefix-lists with ge/le modifiers, route-maps with match/set clauses |
| **Topology Simulation** | Load network topologies from config files, simulate link failures and cost changes |
| **Interactive CLI** | IOS-style command interface for inspection and simulation |

---

## Building

### Prerequisites

- GCC (C11 support)
- GNU Make
- POSIX threads (pthreads)
- Linux (tested on Ubuntu 20.04+, RHEL 8+)

### Build Commands

```bash
# Build the engine
make

# Build with debug symbols and AddressSanitizer
make debug

# Clean build artifacts
make clean
```

The compiled binary is placed at `build/bin/lsdb-engine`.

---

## Running

### Demo Mode

The fastest way to see the engine in action. Loads a built-in 5-router topology with pre-configured route policies:

```bash
./build/bin/lsdb-engine --demo
```

This creates the following network:

```
     10.0.12.0/24     10.0.23.0/24
  R1 ----------- R2 ----------- R3
  |               |               |
  | 10.0.14.0/24  | 10.0.25.0/24  | 10.0.35.0/24
  |               |               |
  R4 ----------- R5 -----------(R3)
     10.0.45.0/24
```

- R1 (1.1.1.1) — SPF root (local router)
- R4 (4.4.4.4) — Area Border Router
- R5 (5.5.5.5) — AS Boundary Router, redistributes 172.16.0.0/16

### Loading a Topology File

```bash
./build/bin/lsdb-engine --file configs/sample_topology.conf --router-id 1.1.1.1
```

### Command-Line Options

| Option | Description |
|--------|-------------|
| `--demo` | Load built-in demo topology |
| `--file FILE` | Load topology from configuration file |
| `--router-id ID` | Set local router ID (default: 1.1.1.1) |
| `--log-level LVL` | Set logging: debug, info, warn, error |
| `--help` | Show help message |

### Interactive CLI Commands

Once running, the engine presents an interactive CLI:

```
lsdb-engine> help

=== LSDB Engine Commands ===

  show lsdb              - Display the Link State Database
  show routes            - Display the IP routing table
  show spf               - Display SPF statistics
  show stats             - Display engine statistics
  show prefix-list NAME  - Display a prefix-list
  show route-map NAME    - Display a route-map

  spf run                - Trigger SPF computation
  load FILE              - Load topology from file

  sim link-down R1 R2    - Simulate link failure between R1 and R2
  sim link-cost R1 R2 N  - Change link cost between R1 and R2 to N

  lookup IP              - Lookup route for destination IP
  filter PREFIX/LEN NAME - Test prefix against a prefix-list

  log debug|info|warn|error - Set log level
  help                   - Show this help
  quit                   - Exit the engine
```

#### Example Session

```
lsdb-engine> show routes

=== IP Routing Table (15 routes) ===
Type   Destination        Next-Hop           Metric   Adv-Router
--------------------------------------------------------------
C      10.0.1.0/24        0.0.0.0            1        1.1.1.1
O      10.0.2.0/24        2.2.2.2            11       2.2.2.2
O      10.0.3.0/24        2.2.2.2            26       3.3.3.3
O      10.0.4.0/24        4.4.4.4            21       4.4.4.4
O      10.0.5.0/24        2.2.2.2            21       5.5.5.5
...

lsdb-engine> lookup 10.0.3.5
Match: O   10.0.3.0/24 via 2.2.2.2, metric 26, adv 3.3.3.3

lsdb-engine> sim link-down 1.1.1.1 2.2.2.2
Simulated link-down between 1.1.1.1 and 2.2.2.2
SPF will recompute automatically.

lsdb-engine> show routes
(Routes now show traffic re-routed through R4→R5→R2/R3)

lsdb-engine> filter 10.1.0.0/16 FILTER-RFC1918
Prefix 10.1.0.0/16 evaluated against 'FILTER-RFC1918': DENY
```

---

## Testing

```bash
# Build and run all unit tests
make test
```

Test suites:

| Test | What it validates |
|------|-------------------|
| `test_rbtree` | Red-Black tree insert, delete, search, traversal, large-scale operations |
| `test_lsdb` | LSA creation, versioning, LSDB install/lookup/remove, type handling |
| `test_spf` | Dijkstra correctness on linear and triangle topologies, shortest-path selection |
| `test_route_policy` | Prefix-list matching with ge/le, route-map application, RFC 1918 filtering |

---

## Project Structure

```
lsdb-engine/
├── Makefile                    # Build system
├── README.md                   # This file
├── DESIGN.md                   # Design & architecture deep-dive
│
├── include/                    # Header files
│   ├── common.h                # Common types, IP utilities
│   ├── log.h                   # Logging infrastructure
│   ├── rbtree.h                # Red-Black tree interface
│   ├── pqueue.h                # Priority queue (min-heap)
│   ├── lsa.h                   # LSA types and operations
│   ├── lsdb.h                  # Thread-safe LSDB
│   ├── spf.h                   # SPF algorithm
│   ├── route_table.h           # Routing table
│   ├── route_policy.h          # Prefix-lists and route-maps
│   └── engine.h                # Engine core & threading
│
├── src/                        # Implementation
│   ├── log.c                   # Timestamped logging with levels
│   ├── rbtree.c                # Red-Black tree (CLRS-based)
│   ├── pqueue.c                # Indexed binary min-heap
│   ├── lsa.c                   # LSA operations & checksums
│   ├── lsdb.c                  # LSDB with rwlock, aging
│   ├── spf.c                   # Dijkstra with next-hop tracing
│   ├── route_table.c           # Route storage & LPM lookup
│   ├── route_policy.c          # Prefix-list & route-map eval
│   ├── engine.c                # Thread management, event queue
│   └── main.c                  # CLI & demo topology
│
├── tests/                      # Unit tests
│   ├── test_rbtree.c
│   ├── test_lsdb.c
│   ├── test_spf.c
│   └── test_route_policy.c
│
└── configs/                    # Sample configurations
    └── sample_topology.conf
```

---

## Topology File Format

```
# Comments start with #

router <router-id>
  link p2p <neighbor-id> <interface-ip> <metric>
  link stub <network> <mask> <metric>
  link transit <DR-ip> <interface-ip> <metric>
  flags [B] [E] [V]

external <asbr-id> <network> <mask> <metric> [E1|E2]
```

**Example:**
```
router 1.1.1.1
  link p2p 2.2.2.2 10.0.12.1 10
  link stub 10.0.1.0 255.255.255.0 1

external 5.5.5.5 172.16.0.0 255.255.0.0 100 E2
```

---

## Design Highlights

For a comprehensive deep-dive into the architecture, design decisions, module interactions, and step-by-step build guidance, see **[DESIGN.md](DESIGN.md)**.

Key decisions:

- **Red-Black tree over hash table** — Provides ordered traversal (required for deterministic LSDB dumps), worst-case O(log n) guarantees, and demonstrates advanced data structure knowledge.
- **Indexed binary heap** — Enables O(log n) decrease-key operations for Dijkstra, critical for performance on large topologies.
- **Read-write locks** — Allow concurrent LSDB reads (multiple show commands) while serializing writes (LSA installs), maximizing throughput.
- **SPF hold-down timer** — Prevents SPF storms during topology flaps, a real-world OSPF optimization.
- **Event queue with condition variables** — Efficient producer-consumer pattern avoiding busy-waiting and ensuring bounded memory usage.

---

## License

This project is developed as a portfolio demonstration. Feel free to use it as a reference for learning IGP internals and systems programming concepts.

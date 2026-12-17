# PseudoCodeInterpreter

Transform pseudocode into a fast, executable programming language. Programs can
be run interactively or from `.ps` scripts with `pseudo`, compiled to native
machine code via the LLVM AOT compiler `pseudoc`, and analyzed with a built-in
**Hybrid Symbolic + Empirical Time/Space Complexity Analyzer**.

See the full language reference in [`docs/README.md`](docs/README.md) and
performance benchmarks in [`benchmark/README.md`](benchmark/README.md).

## Quick Start

```sh
make              # builds `pseudo` (interpreter + REPL + complexity analyzer)
make lsp          # builds `pseudo-lsp` (Language Server Protocol daemon)
make compiler     # builds `pseudoc` (LLVM AOT compiler) and `build/libpseudort.a`
make test         # runs the GoogleTest unit test suite
make test-compiler# runs differential interpreter-vs-LLVM compiler tests
make vsix         # packages the VS Code extension into an installable .vsix
```

Run, compile, or analyze any `.ps` file:

```sh
./pseudo program.ps                 # execute script
./pseudo                            # launch interactive line-editing REPL
./pseudoc program.ps -o program     # compile to native binary (-O2 LLVM IR)
./pseudo --analyze program.ps       # run hybrid symbolic + empirical complexity analysis
./pseudo --analyze-static program.ps# run static asymptotic analysis only
./pseudo --analyze-json program.ps  # emit structured JSON report (used by VS Code Webview)
```

## Hybrid Complexity Analysis Tool

`pseudo --analyze` combines two complementary engines:

1. **Symbolic Static Analyzer**:
   - Full asymptotic algebra across `O(1)`, `O(log n)`, `O(log^k n)`, `O(sqrt(n))`, `O(n)`, `O(n log n)`, `O(n^k)`, `O(c^n)`, and `O(n!)`.
   - **Master Theorem** (Cases 1–3) for divide-and-conquer recurrences (`T(n) = a T(n/b) + f(n)`), disjoint range-partition recurrences (`T(n) = T(k) + T(n - k) + f(n)`, distinguishing `Θ(n log n)` average from `O(n^2)` worst-case), and linear/branching decrement recurrences.
   - **Runtime Auto-Memoization Awareness**: detects when pure numeric recursion (`O(1.618^n)`) collapses to `O(n)` time and `O(n)` cache space under Pseudo's automatic memoization.
   - **Structural Pattern Detection**: harmonic series (`for j <- i to n step i` -> `O(n log n)`), binary search halving (`O(log n)`), `i * i <= n` trial division (`O(sqrt(n))`), and amortized `O(n)` monotonic-stack / two-pointer loops, plus inter-procedural call-graph propagation and line-level hotspot reports.
2. **Empirical Dynamic Profiler (1D Curve & 2D Bivariate Surface Fitter)**:
   - Instruments the interpreter with a step-budgeted `ExecutionMetrics` counter (steps, comparisons, calls, loop iterations, heap allocations, peak recursion stack depth) across 1–3 parameter algorithms — including 1D scaling (`int`, `array`, `string`, `(array, target)`, `(array, 1, n)`, Fibonacci worst-case `(a, b)`, exponent scaling) and **2D asymmetric `(N, M)` bivariate surface fitting** (`O(n + m)`, `O(n * m)`, `O(n log m)`, `O(2^(n + m))`) with `R^2` goodness-of-fit.

Inside the interactive REPL (`./pseudo`), use `:analyze <AlgorithmName>`, `:symbols`, or `:help` at any time.

## Language Highlights

### Core Data Types & Operators
- **Primitives**: 64-bit `Int`, 64-bit `Float`, UTF-8 `Str`, booleans (`true` / `false`), and `none`.
- **Assignment & Comparisons**: `<-` assignment; `=`, `!=`, `<`, `>`, `<=`, `>=` comparisons; `and`, `or`, `not` short-circuit logic; `in` containment check (`x in arr`, `sub in str`, `key in table`).
- **1-Indexed `Array`** (`{1, 2, 3}` or `[1, 2, 3]`, backed by an unboxed `int64_t` fast representation for numeric arrays):
  `push`, `pop`, `front`, `back`, `size`, `is_empty`, `insert`, `remove`, `resize`, `clear`, `sort`, `reverse`, `slice(l, r)`, `contains`, `index_of`.
- **`Str` Methods**:
  `size`, `is_empty`, `substr(pos, [len])`, `slice(l, r)`, `find(pat, [start])`, `contains`, `split([delim])`, `trim`, `upper`, `lower`, `starts_with`, `ends_with`, `replace(old, new)`.
- **`HashTable()`**:
  `set`, `get`, `contains`, `remove`, `size`, `is_empty`, `keys`, `values`, `clear`, plus `table[key]` indexing and `for k in table do` iteration.
- **File I/O (`open(path, [mode])`)**:
  Supports `"r"`, `"w"`, `"a"`, `"rw"` modes with `read()`, `read_line()`, `read_all()`, `read_lines()`, `write(s)`, `write_line(s)`, `eof()`, `is_open()`, and `close()`.

### Control Flow, Functions & Structs

```pseudo
Algorithm demo(items):
    items.sort()
    total <- 0
    for x in items do
        if x < 0 then continue
        total <- total + x
    return total
```

- Range loops (`for i <- 1 to n [step k] do`), container foreach loops (`for x in iterable do`), `while cond do`, and `repeat ... until cond`, all supporting `break` and `continue`.
- `Algorithm name(params):` definitions with automatic memoization for pure numeric self-recursion.
- `Struct Name:` definitions with fixed-slot `O(1)` field layout, inline or out-of-line `Algorithm Name::method():` definitions, `constructor`, and `destructor`.

### Built-in Functions
- I/O & System: `print(...)`, `read()`, `read_line()`, `open(path, [mode])`, `clear()`, `quit()`
- Conversions & Inspection: `int(v)`, `float(v)`, `string(v)`, `type(v)`, `len(v)`, `ord(ch)`, `chr(code)`
- Math: `abs(x)`, `min(...)`, `max(...)`, `sqrt(x)`

## Standard Library (`lib/`)

Import modules with `import <name>`:

- **`import dsa`** (`lib/dsa.ps`):
  - `Stack`, `Queue`, `Deque` (`push_front`, `push_back`, `pop_front`, `pop_back`, `front`, `back`)
  - `MinHeap` / `Heap` and `MaxHeap` (`push`, `pop`, `peek`, `clear`, `size`, `is_empty`)
  - `LinkedList` (`append`, `prepend`, `pop_front`, `get`, `set`, `contains`)
  - `Tree`, `RBTree` (red-black balanced ordered set), and `BTree(degree)` — all supporting `insert`, `remove`, `contains`, `min`, `max`, `size`, `is_empty`
  - `DSU` (disjoint-set union with path compression and union by rank)
- **`import math`** (`lib/math.ps`):
  - `gcd`, `lcm`, `mod_pow`, `factorial`, `nCr`, `is_prime`, `sieve`
- **`import algo`** (`lib/algo.ps`):
  - `binary_search`, `lower_bound`, `upper_bound`, `merge_sort`, `quick_sort`, `prefix_sums`, `kadane_max_subarray`, `lis_length`, `edit_distance`
- **`import graph`** (`lib/graph.ps`):
  - `Graph(vertex_count, directed)` with `add_edge(u, v, w)`, `add_unweighted_edge(u, v)`, `bfs`, `shortest_hops`, `dfs`, `dijkstra`, `topological_sort`, `kruskal_mst`

## Editor Extensions (VS Code & Zed)

### VS Code Extension (`editors/vscode`)
Provides full `.ps` syntax highlighting, snippets, zero-dependency `pseudo-lsp` integration (diagnostics, cross-import Go-to-Definition, context-aware `.` completions, Document Symbols, Signature Help, and live **Complexity CodeLens**), one-click Interpreter / LLVM Native execution, and an **Interactive Complexity Analysis Webview** with SVG empirical scaling curves and 2D `N × M` bivariate surface heatmaps.

```sh
make && make lsp && make compiler && make vsix
code --install-extension editors/vscode/pseudocode-language-support-0.2.0.vsix
# Or symlink directly for development:
ln -s "$(pwd)/editors/vscode" ~/.vscode/extensions/pseudocode-language-support
```

See [`editors/vscode/README.md`](editors/vscode/README.md) for shortcuts and configuration settings.

### Zed Extension (`editors/zed`)
1. Run `make && make lsp`.
2. In Zed, run `zed: install dev extension` and select `editors/zed`.

# PseudoCodeInterpreter

Transform pseudocode into a fast, expressive, executable programming language.
Programs can be run interactively or from `.ps` scripts with `pseudo`, compiled
to native executables with the LLVM AOT compiler `pseudoc`, and analyzed with a
built-in **Hybrid Symbolic + Empirical (1D & 2D Bivariate) Complexity Analyzer**.

- **Language Guide**: [`docs/README.md`](docs/README.md)
- **Performance Benchmarks**: [`benchmark/README.md`](benchmark/README.md)
- **VS Code Extension Guide**: [`editors/vscode/README.md`](editors/vscode/README.md)

## Key Capabilities

- **Interpreter & Bytecode Expression JIT (`pseudo`)**: Fast tree-walk execution backed by 1-byte `ValueKind` tags, unboxed `int64_t` numeric arrays, fixed-slot `Struct` instances, hot-expression bytecode JIT, and automatic memoization for pure numeric self-recursion.
- **LLVM Native AOT Compiler (`pseudoc`)**: Lowers `.ps` programs (including `import` modules, `Struct`s, closures/methods, `HashTable`, and File I/O) to `-O2` optimized LLVM IR and links against `libpseudort.a` with per-callsite polymorphic inline caches (`2x–5.9x` faster than the interpreter).
- **Hybrid Complexity Analyzer (`pseudo --analyze`)**: Combines symbolic recurrence/loop analysis (Master Theorem, range-partition recursion, harmonic series, amortized monotonic-stack & two-pointer loops, heap vs. call-stack space) with an empirical 1D curve & 2D `(N, M)` bivariate surface fitter (`R^2`).
- **Interactive Line-Editing REPL**: Raw `termios` shell with command history, cursor movement, automatic 4-space block indentation, and `:help`, `:symbols`, `:analyze` meta-commands.
- **IDE Tooling (`pseudo-lsp`, VS Code & Zed)**: Zero-dependency Language Server with cross-import Go-to-Definition, context-aware `.` completions, Document Symbols, Signature Help, live Complexity CodeLens, and an interactive VS Code Complexity Webview (`.vsix` packaged via `make vsix`).
- **Batteries-Included Standard Library (`lib/`)**: `dsa` (`Stack`, `Queue`, `Deque`, `MinHeap`/`MaxHeap`, `LinkedList`, `Tree`, `RBTree`, `BTree`, `DSU`), `math`, `algo`, and `graph`.

## Prerequisites & Quick Start

- **C++17 compiler** (`clang++` or `g++`) and `python3` (for `.vsix` packaging & benchmark runner).
- **LLVM development libraries** *(optional, required only for `make compiler` / `pseudoc`)*:
  - macOS: `brew install llvm`
  - Ubuntu / Debian: `sudo apt-get install llvm-dev clang lld`
- **GoogleTest submodule** *(required only for `make test`)*:
  ```sh
  git submodule update --init --recursive
  ```

Build targets:

```sh
make               # builds ./pseudo (interpreter + REPL + complexity analyzer)
make lsp           # builds ./pseudo-lsp (Language Server Protocol daemon)
make compiler      # builds ./pseudoc (LLVM AOT compiler) and build/libpseudort.a
make vsix          # packages editors/vscode/pseudocode-language-support-0.2.0.vsix
make test          # runs the GoogleTest unit test suite (41 tests)
make test-compiler # runs differential interpreter-vs-LLVM compiler tests (11 suites)
```

Run, compile, or analyze any `.ps` program:

```sh
./pseudo program.ps                  # execute a pseudocode script
./pseudo                             # start interactive line-editing REPL
./pseudoc program.ps -o program      # compile to native executable (-O2 LLVM IR)
./pseudo --analyze program.ps        # hybrid symbolic + empirical complexity report
./pseudo --analyze-static program.ps # fast static asymptotic analysis only
./pseudo --analyze-json program.ps   # machine-readable JSON report (used by VS Code)
```

## Interactive REPL

Launch `./pseudo` with no arguments to enter the interactive shell:

- **History & Cursor Editing**: `Up` / `Down` arrows browse history; `Left` / `Right`, `Ctrl-A` (start), `Ctrl-E` (end), `Ctrl-U` (clear prefix), `Tab` (4-space indent), `Backspace` (smart 4-space dedent), and `Delete`.
- **Multi-Line Auto-Indentation**: Lines ending with `:`, `then`, `do`, `else`, or `repeat` automatically open an indented block (`...`). Submit a finished block by pressing `Enter` on an empty line.
- **Meta-Commands**:
  - `:help` — display REPL commands and shortcuts
  - `:symbols` — inspect all defined variables, `Algorithm`s, and `Struct`s in the current session
  - `:analyze [target]` — run hybrid complexity analysis on session definitions, an inline snippet, or a `.ps` file path

## Compiling to Native Code (`pseudoc`)

```sh
make compiler
./pseudoc benchmark/pseudo/rbtree_ordered_set.ps -o rbtree_bench
./rbtree_bench
```

Compiler CLI options:

- `-o <output>`: output executable path (defaults to the input file's basename).
- `--emit-llvm`: print optimized LLVM IR to stdout instead of linking an executable.
- `--runtime-lib <path>`: explicit path to `libpseudort.a` (can also be set via `$PSEUDO_RT_LIB`; auto-detected next to `pseudoc` by default).

*(Note: In compiled mode, a loop evaluated purely for side effects as the final statement of a function without an explicit `return` yields `NONE` rather than collecting per-iteration values into an implicit array.)*

### Performance Highlights (`pseudo` vs `pseudoc`)

Measured on Apple Silicon (`python3 benchmark/run_benchmarks.py --iterations 7 --warmup 2`; full details in [`benchmark/README.md`](benchmark/README.md)):

| Benchmark | Interpreter (`pseudo`) | Compiled (`pseudoc`) | Speedup | Compiled Peak RSS |
| --- | ---: | ---: | ---: | ---: |
| `cpu_arithmetic` | `0.0238s` | `0.0055s` | **4.3x** | `2.3 MiB` |
| `function_calls` | `0.0174s` | `0.0040s` | **4.3x** | `2.3 MiB` |
| `array_memory` | `0.0158s` | `0.0069s` | **2.3x** | `2.8 MiB` |
| `array_push_pop` | `0.0134s` | `0.0059s` | **2.3x** | `3.2 MiB` |
| `string_concat` | `0.0106s` | `0.0053s` | **2.0x** | `2.4 MiB` |
| `rbtree_ordered_set` | `0.0724s` | `0.0127s` | **5.7x** | `3.0 MiB` |
| `btree_ordered_set` | `0.1222s` | `0.0207s` | **5.9x** | `2.7 MiB` |

## Hybrid Complexity Analysis Tool

`pseudo --analyze` fuses static symbolic derivation with dynamic step-count curve and surface fitting:

1. **Symbolic Static Engine**:
   - **Asymptotic Algebra**: Closed over `O(1)`, `O(log n)`, `O(log^k n)`, `O(sqrt(n))`, `O(n)`, `O(n log n)`, `O(n^k)`, `O(c^n)`, and `O(n!)`, reporting Worst-Case (`O`), Best-Case (`Ω`), Expected (`Θ`), and Amortized bounds alongside Auxiliary Heap Space vs. Call-Stack Space.
   - **Recurrence Solver**: Applies **Master Theorem (Cases 1–3)** for divide-and-conquer (`T(n) = a T(n/b) + f(n)`), distinguishes QuickSort-style range-partition average `Θ(n log n)` from `O(n^2)` worst-case (`T(n) = T(k) + T(n - k) + f(n)`), and solves subtract-and-conquer / multi-branching recurrences.
   - **Runtime Auto-Memoization Detection**: Recognizes pure numeric self-recursion (such as `fib(n)` or 2D grid recurrences) where exponential trees collapse to polynomial unique states (`O(1.618^n)` -> `O(n)` time with `O(n)` cache space).
   - **Structural Loop & Call-Graph Insights**: Detects harmonic series (`for j <- i to n step i` -> `O(n log n)`), binary search interval halving (`O(log n)`), `i * i <= n` bounds (`O(sqrt(n))`), amortized `O(n)` monotonic-stack / two-pointer loops, 3-pass inter-procedural call propagation, and line-level hotspots.
2. **Empirical Dynamic Profiler (1D Curve & 2D Bivariate Surface Fitter)**:
   - Runs a step-budgeted `ExecutionMetrics` probe (tracking steps, comparisons, calls, loop iterations, heap allocations, and peak recursion depth) across 1–3 parameter algorithms.
   - Supports 1D input synthesis (`int`, `array`, `string`, `(array, target)`, `(array, 1, n)`, Lamé Fibonacci worst-case `(a, b)`, exponent scaling) and **2D asymmetric `(N, M)` bivariate surface fitting** across 18 candidate models (`O(n + m)`, `O(n * m)`, `O(n log m)`, `O(2^(n + m))`, etc.) with `R^2` goodness-of-fit.

Example output (`./pseudo --analyze lib/algo.ps`):

```text
Algorithm merge_sort(arr)  [line 56]
  Time   : Worst O(n log n) | Best Ω(1)
  Space  : Total O(n) (Aux Heap O(n), Call Stack O(log n))
  Recur  : T(n) = 2 * T(n/2) + O(n)
  Method : Master Theorem Case 2: f(n) = O(n) matches n^(log_2 2) -> multiply by log n.
  Profile: Empirical fit: O(n log n) (R^2 = 0.9999 across 5 array scales)
           N=16:2373 steps, N=32:5534 steps, N=64:12447 steps, N=128:28388 steps, N=256:63177 steps

Algorithm edit_distance(s1, s2)  [line 119]
  Time   : Worst O(n^2) | Best Ω(1)
  Space  : Total O(n) (Aux Heap O(n), Call Stack O(1))
  Method : Non-recursive control-flow composition across loop & call hierarchy.
  Hotspot: [L124] for j -> O(n) (Linear loop over range)
  Hotspot: [L130] for j -> O(n) (Linear loop over range)
  Hotspot: [L126] for i -> O(n^2) (Linear loop over range)
  Profile: Empirical 2D surface fit: O(n * m) (R^2 = 1.0000 across 10 2D (string, string) grid points)
           (8,8):2479, (8,16):4789, (16,8):4875, (16,16):9447, (16,32):18587, (32,16):18765, (32,32):36951, (16,48):27729, (48,16):28081, (48,48):82545 steps
```

Additional flags: pass `--include-stdlib` to include imported `lib/*.ps` functions in the report, or `--no-empirical` to disable dynamic probing.

## Language Overview

### Data Types

| Type | Syntax / Constructor | Description |
| --- | --- | --- |
| `Int` | `42`, `-7` | 64-bit signed integer. |
| `Float` | `3.14`, `-0.5` | 64-bit IEEE-754 floating-point number. |
| `Str` | `"hello\n"` | Double-quoted string (`\"`, `\\`, `\n`, `\r`, `\t`), **1-indexed** (`s[1]`). |
| `Array` | `{1, 2, 3}` or `[1, 2, 3]` | **1-indexed** dynamic array (unboxed `int64_t` fast path for numeric arrays; heterogeneous values supported). |
| `HashTable` | `HashTable()` | `O(1)` average-time hash map supporting `table[key] <- val`, `key in table`, and `for k in table do`. |
| `File` | `open(path, [mode])` | Streaming file handle supporting `"r"`, `"w"`, `"a"`, and `"rw"` / `"r+"` modes. |
| `Boolean` / `None` | `true` (`1`), `false` (`0`), `none` | Truth values and null sentinel (`NONE`). |

- **`Array` Methods**: `push(v)` / `push_back(v)`, `pop()` / `pop_back()`, `front()`, `back()`, `size()`, `is_empty()`, `clear()`, `insert(idx, v)`, `remove(idx)`, `resize(n)`, `sort()`, `reverse()`, `slice(start, end)`, `contains(v)`, `index_of(v)`.
- **`Str` Methods**: `size()`, `is_empty()`, `substr(start, [len])`, `slice(start, end)`, `find(pat, [start])`, `contains(pat)`, `starts_with(prefix)`, `ends_with(suffix)`, `trim()`, `upper()`, `lower()`, `replace(old_sub, new_sub)`, `split([delim])`.
- **`HashTable` Methods**: `set(k, v)`, `get(k)`, `contains(k)`, `remove(k)`, `size()`, `is_empty()`, `keys()`, `values()`, `clear()`.
- **`File` Methods**: `read()`, `read_line()`, `read_all()`, `read_lines()`, `write(text)`, `write_line(text)`, `eof()`, `is_open()`, `close()`.

### Operators

- **Assignment**: `x <- 10`, `arr[i] <- v`, `table[k] <- v`, `obj.field <- v`
- **Arithmetic**: `+`, `-`, `*`, `/` (integer division for `Int / Int`, float otherwise), `%` (modulo), `^` (power)
- **String Operations**: `s1 + s2` (concatenation, with `O(1)` amortized in-place optimization on `s <- s + suffix`), `s * k` (repetition)
- **Comparison**: `=` (equality), `!=`, `<`, `>`, `<=`, `>=`
- **Containment**: `x in container` (`Array`, `Str` substring, or `HashTable` key)
- **Logical**: `and`, `or` (short-circuiting), `not`, plus `//` single-line comments

### Control Structures

Indented blocks use **4 spaces** per level. All loop constructs support `break` and `continue`.

```pseudo
// Conditional
if score >= 90 then
    grade <- "A"
else if score >= 80 then
    grade <- "B"
else
    grade <- "C"

// 1-based inclusive range loop (optional step)
for i <- 1 to 10 step 2 do
    print(i)

// Container foreach loop (Array, Str, or HashTable)
for x in {10, 20, 30} do
    print(x)

// While & Repeat-Until
while n > 1 do
    n <- n / 2

repeat
    x <- x * 2
until x > 1000
```

### Functions (`Algorithm`) & `Struct`s

Functions are declared with `Algorithm`. Pure numeric self-recursive functions are automatically memoized by both `pseudo` and `pseudoc`:

```pseudo
Algorithm fib(n):
    if n <= 1 then return n
    return fib(n - 1) + fib(n - 2)
```

Custom data structures declare fields at the top of a `Struct` block and define methods either inline or out-of-line via `::`:

```pseudo
Struct List:
    head
    tail

    Algorithm List constructor(_head, _tail):
        self.head <- _head
        self.tail <- _tail

    Algorithm List destructor():
        print("Destroying List instance")

    Algorithm get_head():
        return self.head

Algorithm List::set_head(h):
    self.head <- h

item <- List(1, 2)
item.set_head(10)
print(item.get_head())
```

### Built-in Functions

| Category | Built-ins |
| --- | --- |
| I/O & System | `print(v1, ...)`, `read()`, `read_line()`, `open(path, [mode])`, `clear()`, `quit()` |
| Type & Conversion | `int(v)`, `float(v)`, `string(v)`, `type(v)`, `HashTable()` |
| Math & Sequences | `abs(x)`, `sqrt(x)`, `min(...)`, `max(...)`, `len(v)`, `ord(ch)`, `chr(code)` |

## Imports & Standard Library (`lib/`)

Use `import <module>` (resolves `lib/<module>.ps`) or `import "relative/path.ps"`. Modules are loaded once per run and circular imports are rejected cleanly.

- **`import dsa`** (`lib/dsa.ps`):
  - `Stack` (`push`, `pop`, `peek`, `size`, `is_empty`)
  - `Queue` (`enqueue`, `dequeue`, `front`, `size`, `is_empty`)
  - `Deque` (`push_front`, `push_back`, `pop_front`, `pop_back`, `front`, `back`, `clear`, `size`, `is_empty`)
  - `MinHeap` (alias `Heap`) & `MaxHeap` (`push`, `pop`, `peek`, `clear`, `size`, `is_empty`)
  - `LinkedList` (`append`, `prepend`, `pop_front`, `get`, `set`, `contains`, `size`, `is_empty`)
  - `Tree`, `RBTree` (red-black tree), `BTree(degree)` (`insert`, `remove`, `contains`, `min`, `max`, `size`, `is_empty`, plus `root_color` / `height`)
  - `DSU` (`make_set`, `find`, `merge`, `connected`, `size`)
- **`import math`** (`lib/math.ps`):
  - `gcd(a, b)`, `lcm(a, b)`, `mod_pow(base, exp, mod)`, `factorial(n)`, `nCr(n, r)`, `is_prime(n)`, `sieve(n)`
- **`import algo`** (`lib/algo.ps`):
  - `binary_search(arr, target)`, `lower_bound(arr, target)`, `upper_bound(arr, target)`, `merge_sorted(a, b)`, `merge_sort(arr)`, `quick_sort(arr)`, `prefix_sums(arr)`, `kadane_max_subarray(arr)`, `lis_length(arr)`, `edit_distance(s1, s2)`
- **`import graph`** (`lib/graph.ps`):
  - `Graph(vertex_count, directed)` with `add_edge(u, v, w)`, `add_unweighted_edge(u, v)`, `bfs(start)`, `shortest_hops(start)`, `dfs(start)`, `dijkstra(start)`, `topological_sort()`, `kruskal_mst()`

```pseudo
import dsa
import algo

tree <- RBTree()
for x in {15, 6, 18, 3, 7, 17, 20} do
    tree.insert(x)
tree.remove(6)
print(tree.min(), tree.max(), tree.size()) // 3 20 6
print(edit_distance("kitten", "sitting"))  // 3
```

## Editor Extensions (VS Code & Zed)

### VS Code Extension (`editors/vscode`)

Provides TextMate syntax highlighting, code snippets, a zero-dependency `pseudo-lsp` client (live diagnostics, cross-import Go-to-Definition, context-aware `.` completions, Document Symbols, Signature Help, and live **Complexity CodeLens**), one-click script / native LLVM execution (`Cmd+Alt+R` / `Ctrl+Alt+R`), and an **Interactive Complexity Analysis Webview** (`Cmd+Alt+A` / `Ctrl+Alt+A`) featuring 1D SVG scaling charts and 2D `N × M` bivariate surface heatmaps.

Build and install from the `.vsix` package (zero external npm packages required):

```sh
make && make lsp && make compiler && make vsix
code --install-extension editors/vscode/pseudocode-language-support-0.2.0.vsix
```

Or symlink directly for extension development:

```sh
ln -s "$(pwd)/editors/vscode" ~/.vscode/extensions/pseudocode-language-support
```

### Zed Extension (`editors/zed`)

1. Build the interpreter and language server:
   ```sh
   make && make lsp
   ```
2. Open Zed, run `zed: install dev extension` from the command palette, and select `editors/zed`.
3. To use `pseudo-lsp` outside this repository worktree, install it onto your `PATH` (`sudo cp pseudo-lsp /usr/local/bin/pseudo-lsp`).

## Language Formal Grammar

- **`statement`**:
  - `NEWLINE* expr (NEWLINE TAB_correct_amount expr)* NEWLINE`
  - `SEMICOLON* expr (SEMICOLON expr)* SEMICOLON`
- **`expr`**:
  - `return expr` | `break` | `continue`
  - `comp-expr ((and | or) comp-expr)*`
- **`comp-expr`**:
  - `not comp-expr`
  - `arith-expr ((EQUAL | NEQ | LESS | GREATER | LEQ | GEQ | in) arith-expr)*`
- **`arith-expr`**: `term ((ADD | SUB) term)*`
- **`term`**: `factor ((MUL | DIV | MOD) factor)*`
- **`factor`**: `(ADD | SUB) factor` | `power`
- **`power`**: `postfix (POW factor)*`
- **`postfix`**:
  - `atom (LEFT_PAREN (expr (COMMA expr)*)? RIGHT_PAREN | LEFT_SQUARE expr RIGHT_SQUARE | DOT IDENTIFIER)* (ASSIGN expr)?`
- **`atom`**:
  - `INT | FLOAT | STRING | true | false | none`
  - `IDENTIFIER (ASSIGN expr)?`
  - `LEFT_PAREN expr RIGHT_PAREN`
  - `array-expr` (`{...}` or `[...]`)
  - `if-expr` | `for-expr` | `foreach-expr` | `while-expr` | `repeat-expr`
  - `algo-def` | `struct-def`
- **`if-expr`**: `if expr then block (else (if-expr | block))?`
- **`for-expr`**: `for IDENTIFIER ASSIGN expr to expr (step expr)? do block`
- **`foreach-expr`**: `for IDENTIFIER in expr do block`
- **`while-expr`**: `while expr do block`
- **`repeat-expr`**: `repeat block until expr`
- **`algo-def`**: `Algorithm (IDENTIFIER (SCOPE_RES IDENTIFIER)?)? LEFT_PAREN (IDENTIFIER (COMMA IDENTIFIER)*)? RIGHT_PAREN COLON block`
- **`struct-def`**: `Struct IDENTIFIER COLON NEWLINE (TAB IDENTIFIER NEWLINE)* (TAB algo-def)*`

## Development & Verification

```sh
make test                      # GoogleTest unit tests (41 tests)
make test-compiler             # Interpreter vs. LLVM AOT differential tests
bash ci/clang-format-check.sh  # Verify C/C++ formatting (--Werror)
bash ci/clang-tidy-check.sh    # Run clang-tidy static analysis (--warnings-as-errors='*')
python3 benchmark/run_benchmarks.py --compare all
```

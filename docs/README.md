# Pseudo Language Guide

This guide documents the pseudocode language, standard library, native LLVM
compiler, and hybrid complexity analyzer implemented in this repository.

## Contents

- [Quick start](#quick-start)
- [Interactive REPL](#interactive-repl)
- [Hybrid complexity analyzer](#hybrid-complexity-analyzer)
- [Values and types](#values-and-types)
- [Operators and expressions](#operators-and-expressions)
- [Control flow](#control-flow)
- [Functions (`Algorithm`)](#functions-algorithm)
- [Arrays, Strings, HashTables, and File I/O](#arrays-strings-hashtables-and-file-io)
- [Structs and methods](#structs-and-methods)
- [Built-in functions](#built-in-functions)
- [Standard library (`dsa`, `math`, `algo`, `graph`)](#standard-library-dsa-math-algo-graph)

## Quick start

```sh
make              # builds ./pseudo
make lsp          # builds ./pseudo-lsp
make compiler     # builds ./pseudoc + build/libpseudort.a
```

Run a script or compile to a native executable:

```sh
./pseudo example/struct.ps
./pseudoc example/struct.ps -o struct_bin && ./struct_bin
```

## Interactive REPL

Launch `./pseudo` with no arguments for an interactive session featuring raw
terminal line editing:

- **Up / Down arrows**: browse command history
- **Left / Right / Home / End / Backspace / Delete**: inline cursor editing
- **Multi-line auto-indentation**: lines ending with `:`, `then`, `do`, `else`, or `repeat` automatically indent by 4 spaces; press Enter on an empty line to execute the block
- **REPL meta-commands**:
  - `:help` — list available REPL commands
  - `:symbols` — inspect all user variables, functions, and structs in scope
  - `:analyze [name]` — run static + empirical complexity analysis on live session definitions

## Hybrid complexity analyzer

Analyze any `.ps` program from the command line:

```sh
./pseudo --analyze path/to/file.ps
./pseudo --analyze-static path/to/file.ps
./pseudo --analyze-json path/to/file.ps
```

The analyzer derives Worst-Case (`O`), Best-Case (`Ω`), and Amortized bounds,
separates Auxiliary Heap Space from Recursion Call-Stack Space, solves divide-and-conquer
and decrement recurrences, detects Pseudo's automatic numeric memoization, flags
line-level hotspots, and (in `--analyze` / `--analyze-json`) empirically probes
1–3 parameter functions across 1D scaling sizes `N` and 2D asymmetric `(N, M)` grids
to fit actual step-count curves and bivariate surfaces (`O(n + m)`, `O(n * m)`, `O(2^(n + m))`, etc.) with `R^2`.

## Values and types

| Type | Example | Notes |
| --- | --- | --- |
| `Int` | `42`, `-7` | 64-bit signed integer. |
| `Float` | `3.14` | 64-bit IEEE-754 float. |
| `Str` | `"hello"` | Double-quoted string (`\n`, `\t`, `\r`, `\"`, `\\`), 1-indexed. |
| `Array` | `{1, 2, 3}`, `[1, 2, 3]` | Mutable 1-indexed dynamic array (unboxed fast path for integers). |
| `HashTable` | `HashTable()` | `O(1)` average key-value map. |
| `File` | `open("data.txt", "r")` | Streaming file handle for reading and writing. |
| `Instance` | `RBTree()` | Instance of a `Struct` definition. |
| `Boolean` / `None` | `true` (`1`), `false` (`0`), `none` | Boolean truth values and null sentinel. |

## Operators and expressions

- Assignment: `x <- expr` (indexed/member assignment: `arr[i] <- v`, `table[k] <- v`, `obj.field <- v`)
- Arithmetic: `+`, `-`, `*`, `/` (integer division for `Int / Int`, float otherwise), `%`, `^`
- String ops: `s1 + s2` (concatenation, with `O(1)` amortized in-place optimization for `s <- s + suffix`), `s * k` (repetition)
- Comparison: `=`, `!=`, `<`, `>`, `<=`, `>=`
- Containment: `item in container` (works on `Array` in `O(n)`, `Str` substring in `O(n)`, and `HashTable` key in `O(1)` average)
- Logical: `and`, `or` (short-circuiting), `not`

## Control flow

Blocks use **4 spaces** per indentation level.

```pseudo
// Conditional
if score >= 90 then
    grade <- "A"
else if score >= 80 then
    grade <- "B"
else
    grade <- "C"

// 1-based inclusive range loop
for i <- 1 to 10 step 2 do
    print(i)

// Container foreach loop (Array elements, Str characters, or HashTable keys)
for item in {10, 20, 30} do
    print(item)

// While & Repeat-Until
while n > 1 do
    n <- n / 2

repeat
    x <- x + 1
until x >= 10
```

All loops support `break` and `continue`.

## Functions (`Algorithm`)

```pseudo
Algorithm fib(n):
    if n <= 1 then return n
    return fib(n - 1) + fib(n - 2)
```

Pure numeric self-recursive functions like `fib` are automatically memoized by
both `pseudo` and `pseudoc`, running in `O(n)` time instead of `O(1.618^n)`.

## Arrays, Strings, HashTables, and File I/O

### Array methods
- `push(v)` / `push_back(v)`, `pop()` / `pop_back()`, `front()`, `back()`, `size()`, `is_empty()`, `clear()`
- `insert(index, v)`, `remove(index)`, `resize(n)`
- `sort()` (in-place ascending sort), `reverse()`, `slice(start, end)` (1-based inclusive), `contains(v)`, `index_of(v)` (returns `0` if absent)

### String methods
- `size()`, `is_empty()`, `substr(start, [length])`, `slice(start, end)`
- `find(pattern, [start])` (1-based index or `0`), `contains(pattern)`, `starts_with(prefix)`, `ends_with(suffix)`
- `trim()`, `upper()`, `lower()`, `replace(old_sub, new_sub)`, `split([delimiter])`

### HashTable methods
- `set(k, v)`, `get(k)`, `contains(k)`, `remove(k)`, `size()`, `is_empty()`, `keys()`, `values()`, `clear()`, plus `table[k]` and `k in table`.

### File I/O (`open(path, [mode])`)
```pseudo
out <- open("/tmp/notes.txt", "w")
out.write_line("first line")
out.write_line("second line")
out.close()

inp <- open("/tmp/notes.txt", "r")
for line in inp.read_lines() do
    print(line)
inp.close()
```
Modes: `"r"` (default), `"w"`, `"a"`, `"rw"`/`"r+"`. Methods: `read()`, `read_line()`, `read_all()`, `read_lines()`, `write(text)`, `write_line(text)`, `eof()`, `is_open()`, `close()`.

## Structs and methods

```pseudo
Struct Counter:
    value

    Algorithm Counter constructor(start):
        self.value <- start

    Algorithm inc(delta):
        self.value <- self.value + delta
        return self.value

c <- Counter(10)
print(c.inc(5)) // 15
```

Methods may also be defined outside the struct block with `Algorithm Counter::reset():`.

## Built-in functions

| Function | Description |
| --- | --- |
| `print(v1, v2, ...)` | Prints space-separated values followed by a newline. |
| `read()` / `read_line()` | Reads a whitespace token or full line from standard input. |
| `open(path, [mode])` | Opens a `File` handle. |
| `int(v)`, `float(v)`, `string(v)` | Converts values between numeric and string types. |
| `abs(x)`, `sqrt(x)` | Absolute value and floating-point square root. |
| `min(...)`, `max(...)` | Minimum / maximum across 2+ arguments or a single `Array`. |
| `len(x)` | Length of `Array`, `Str`, or `HashTable`. |
| `ord(ch)` / `chr(code)` | ASCII byte value of a character / 1-character string from code `0..255`. |
| `type(x)` | Returns type name (`"Int"`, `"Float"`, `"Str"`, `"Array"`, `"HashTable"`, `"File"`, or Struct name). |
| `HashTable()` | Constructs a new hash table. |
| `clear()` / `quit()` | Clears terminal screen / exits interpreter. |

## Standard library (`dsa`, `math`, `algo`, `graph`)

### `import dsa`
- `Stack`: `push`, `pop`, `peek`, `size`, `is_empty`
- `Queue`: `enqueue`, `dequeue`, `front`, `size`, `is_empty`
- `Deque`: `push_front`, `push_back`, `pop_front`, `pop_back`, `front`, `back`, `size`, `is_empty`, `clear`
- `MinHeap` (alias `Heap`) & `MaxHeap`: `push`, `pop`, `peek`, `size`, `is_empty`, `clear`
- `LinkedList`: `append`, `prepend`, `pop_front`, `get`, `set`, `contains`, `size`, `is_empty`
- `Tree`, `RBTree`, `BTree(degree)`: `insert`, `remove`, `contains`, `min`, `max`, `size`, `is_empty` (plus `root_color()` on `RBTree`/`BTree` and `height()` on `BTree`)
- `DSU`: `make_set`, `find`, `merge`, `connected`, `size`

### `import math`
- `gcd(a, b)`, `lcm(a, b)`, `mod_pow(base, exp, mod)`, `factorial(n)`, `nCr(n, r)`, `is_prime(n)`, `sieve(n)`

### `import algo`
- `binary_search(arr, target)`, `lower_bound(arr, target)`, `upper_bound(arr, target)`
- `merge_sort(arr)`, `quick_sort(arr)`
- `prefix_sums(arr)`, `kadane_max_subarray(arr)`, `lis_length(arr)`, `edit_distance(s1, s2)`

### `import graph`
- `Graph(vertex_count, directed)`: `add_edge(u, v, w)`, `add_unweighted_edge(u, v)`, `bfs(start)`, `shortest_hops(start)`, `dfs(start)`, `dijkstra(start)`, `topological_sort()`, `kruskal_mst()`

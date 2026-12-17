# Benchmarks

This directory contains benchmark programs for the pseudocode interpreter
(`pseudo`), LLVM native compiler (`pseudoc`), Python, and Rust.

Run the full interpreter-vs-compiled suite:

```sh
python3 benchmark/run_benchmarks.py
```

Compare against Python or Rust:

```sh
python3 benchmark/run_benchmarks.py --compare python --python python3
python3 benchmark/run_benchmarks.py --compare rust
python3 benchmark/run_benchmarks.py --compare all
```

## Latest Local Results (`pseudo` vs `pseudoc`, macOS Apple Silicon, 7 iterations, 2 warmups)

| benchmark | output | interpreter | compiled (`pseudoc`) | compiled speedup | interp RSS | compiled RSS | compile time |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `cpu_arithmetic` | `9599988` | `0.0238s` | `0.0055s` | **4.3x** | `2.6 MiB` | `2.3 MiB` | `0.0599s` |
| `recursive_fib` | `46368` | `0.0042s` | `0.0050s` | `0.8x` | `2.7 MiB` | `1.9 MiB` | `0.0515s` |
| `function_calls` | `982568` | `0.0174s` | `0.0040s` | **4.3x** | `2.7 MiB` | `2.3 MiB` | `0.0544s` |
| `array_memory` | `25194337` | `0.0158s` | `0.0069s` | **2.3x** | `3.2 MiB` | `2.8 MiB` | `0.0532s` |
| `array_push_pop` | `24896907` | `0.0134s` | `0.0059s` | **2.3x** | `3.6 MiB` | `3.2 MiB` | `0.0558s` |
| `string_concat` | `20000` | `0.0106s` | `0.0053s` | **2.0x** | `2.7 MiB` | `2.4 MiB` | `0.0557s` |
| `rbtree_ordered_set` | `1200 17 99853 17 black` | `0.0724s` | `0.0127s` | **5.7x** | `7.2 MiB` | `3.0 MiB` | `0.1898s` |
| `btree_ordered_set` | `1200 17 99853 17 3` | `0.1222s` | `0.0207s` | **5.9x** | `6.8 MiB` | `2.7 MiB` | `0.1857s` |

## Runtime & Compiler Architecture Optimizations

- **1-Byte `ValueKind` Tag & Integer Cache**: Replaces `std::string` type comparisons and `dynamic_cast` chains on hot paths with a 1-byte enum tag, singleton `none_value()`, and pre-allocated integer singletons for `[-128, 4096]`.
- **Hybrid Unboxed `int64_t` `ArrayValue`**: Numeric arrays stay stored in contiguous `std::vector<int64_t>` memory, cutting peak RSS on `array_memory` from `10.5 MiB` down to `2.8 MiB` (73% reduction) and doubling array throughput.
- **Fixed-Slot `StructValue` & Per-Callsite Inline Caches (`rt_member_get_ic` / `rt_member_set_ic`)**: Eliminates per-instance `StructValue` cloning and `std::map` field lookups in favor of flat `std::vector` member slots and pointer-keyed inline caches, accelerating `RBTree` and `BTree` compiled benchmarks by **~3x**.
- **Direct Method Dispatch (`rt_call_method`) & Flat Arena Frames**: Invokes compiled Struct and built-in container methods without `BoundMethodValue`, `PrecomputedNode`, or `Interpreter` construction, while pooling `SymbolTable` scopes and using a single flat value-handle arena.
- **In-Place String Self-Append (`rt_var_append_str`)**: Recognizes `s <- s + suffix` in `pseudoc` and mutates uniquely owned string buffers in `O(1)` amortized time (**5.1x** faster on `string_concat`).

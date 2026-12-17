# Pseudocode for VS Code

Rich language support, native LLVM execution, and hybrid symbolic + empirical complexity analysis (including 2D `(N × M)` bivariate surface fitting) for **Pseudocode (`.ps`)**.

## Features

- **Syntax Highlighting & Indentation**: Full TextMate grammar (`Algorithm`, `Struct`, `for x in`, `<-`, `::`, standard library structures) and automatic 4-space block indentation.
- **Zero-Dependency `pseudo-lsp` Integration**:
  - Real-time diagnostics with multi-block error recovery
  - Cross-import Go-to-Definition (`F12` on `import dsa`, `RBTree()`, or `tree.insert`)
  - Context-aware `.` member completions (`Array`, `Str`, `HashTable`, `File`, and user/stdlib `Struct`s)
  - Document Symbols outline & parameter Signature Help
  - Live **Time & Space Complexity CodeLens** above every `Algorithm`
- **One-Click Execution & Native Compilation**:
  - **Run Current File** (`Cmd+Alt+R` / `Ctrl+Alt+R`) via `pseudo`
  - **Compile & Run Native Binary** via `pseudoc` (LLVM AOT compiler)
- **Interactive Complexity Analysis Webview** (`Cmd+Alt+A` / `Ctrl+Alt+A` or click any CodeLens):
  - Symbolic Master Theorem & recurrence derivations, best/amortized/worst time, heap/stack space split, clickable line hotspots, 1D SVG step-scaling curves, and 2D `(N × M)` bivariate surface step heatmaps (`pseudo --analyze-json`).

## Building & Installing `.vsix`

1. Build the binaries and package the `.vsix` archive from the repository root (zero external npm packages needed):
   ```bash
   make && make lsp && make compiler && make vsix
   ```
2. Install the packaged `.vsix` in VS Code (or symlink for live development):
   ```bash
   code --install-extension editors/vscode/pseudocode-language-support-0.2.0.vsix
   # Or symlink directly:
   ln -s "$(pwd)/editors/vscode" ~/.vscode/extensions/pseudocode-language-support
   ```

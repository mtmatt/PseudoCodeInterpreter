"use strict";

const vscode = require("vscode");
const cp = require("child_process");
const fs = require("fs");
const path = require("path");
const os = require("os");

/**
 * Resolve a Pseudo toolchain binary (`pseudo`, `pseudoc`, or `pseudo-lsp`)
 * checking user settings first, then workspace roots, extension relative parent, and PATH.
 */
function resolveBinary(binaryName, settingKey, documentUri) {
  const config = vscode.workspace.getConfiguration("pseudocode", documentUri);
  const configured = (config.get(settingKey) || "").trim();
  if (configured) {
    return configured;
  }

  const candidates = [];
  if (documentUri && documentUri.fsPath) {
    const folder = vscode.workspace.getWorkspaceFolder(documentUri);
    if (folder) {
      candidates.push(path.join(folder.uri.fsPath, binaryName));
    }
    candidates.push(path.join(path.dirname(documentUri.fsPath), binaryName));
  }
  for (const folder of vscode.workspace.workspaceFolders || []) {
    candidates.push(path.join(folder.uri.fsPath, binaryName));
  }
  // If developing directly inside `editors/vscode`, check repo root (`../..`)
  candidates.push(path.resolve(__dirname, "..", "..", binaryName));

  for (const candidate of candidates) {
    try {
      fs.accessSync(candidate, fs.constants.X_OK);
      return candidate;
    } catch (_) {
      // continue searching
    }
  }
  return binaryName;
}

/**
 * Lightweight zero-dependency stdio JSON-RPC 2.0 client for `pseudo-lsp`.
 */
class PseudoLspClient {
  constructor(outputChannel, diagnosticCollection) {
    this.output = outputChannel;
    this.diagnostics = diagnosticCollection;
    this.proc = null;
    this.nextId = 1;
    this.pending = new Map();
    this.buffer = Buffer.alloc(0);
    this.ready = false;
    this.cwd = process.cwd();
  }

  start(lspBinary, cwd) {
    this.stop();
    this.cwd = cwd || process.cwd();
    this.output.appendLine(`[pseudo-lsp] Starting ${lspBinary} (cwd: ${this.cwd})`);

    try {
      this.proc = cp.spawn(lspBinary, [], {
        cwd: this.cwd,
        stdio: ["pipe", "pipe", "pipe"],
      });
    } catch (err) {
      this.output.appendLine(`[pseudo-lsp] Failed to spawn: ${err.message}`);
      return false;
    }

    this.proc.on("error", (err) => {
      this.output.appendLine(`[pseudo-lsp] Process error: ${err.message}`);
      this.rejectAll(err);
      this.ready = false;
    });

    this.proc.stderr.on("data", (chunk) => {
      this.output.append(`[pseudo-lsp stderr] ${chunk.toString("utf8")}`);
    });

    this.proc.stdout.on("data", (chunk) => {
      this.buffer = Buffer.concat([this.buffer, chunk]);
      this.drainBuffer();
    });

    this.proc.on("exit", (code, signal) => {
      this.output.appendLine(`[pseudo-lsp] Exited (code=${code}, signal=${signal})`);
      this.rejectAll(new Error("pseudo-lsp exited"));
      this.proc = null;
      this.ready = false;
    });

    this.request("initialize", {
      processId: process.pid,
      rootUri: vscode.Uri.file(this.cwd).toString(),
      capabilities: {},
    })
      .then(() => {
        this.notify("initialized", {});
        this.ready = true;
        for (const doc of vscode.workspace.textDocuments) {
          if (doc.languageId === "pseudocode") {
            this.didOpen(doc);
          }
        }
      })
      .catch((err) => {
        this.output.appendLine(`[pseudo-lsp] Initialize failed: ${err.message}`);
      });

    return true;
  }

  stop() {
    if (!this.proc) {
      return;
    }
    try {
      this.notify("exit", {});
      this.proc.kill();
    } catch (_) {
      // ignore
    }
    this.rejectAll(new Error("LSP client stopped"));
    this.proc = null;
    this.ready = false;
    this.buffer = Buffer.alloc(0);
  }

  rejectAll(err) {
    for (const [, entry] of this.pending) {
      entry.reject(err);
    }
    this.pending.clear();
  }

  drainBuffer() {
    while (true) {
      const sepIdx = this.buffer.indexOf("\r\n\r\n");
      if (sepIdx === -1) {
        return;
      }
      const headerStr = this.buffer.slice(0, sepIdx).toString("ascii");
      const match = /Content-Length:\s*(\d+)/i.exec(headerStr);
      if (!match) {
        this.buffer = this.buffer.slice(sepIdx + 4);
        continue;
      }
      const contentLen = parseInt(match[1], 10);
      const bodyStart = sepIdx + 4;
      if (this.buffer.length < bodyStart + contentLen) {
        return;
      }
      const jsonText = this.buffer.slice(bodyStart, bodyStart + contentLen).toString("utf8");
      this.buffer = this.buffer.slice(bodyStart + contentLen);

      try {
        const msg = JSON.parse(jsonText);
        this.handleMessage(msg);
      } catch (err) {
        this.output.appendLine(`[pseudo-lsp] Bad JSON message: ${err.message}`);
      }
    }
  }

  handleMessage(msg) {
    if (Object.prototype.hasOwnProperty.call(msg, "id") && this.pending.has(msg.id)) {
      const entry = this.pending.get(msg.id);
      this.pending.delete(msg.id);
      if (msg.error) {
        entry.reject(new Error(msg.error.message || "LSP error"));
      } else {
        entry.resolve(msg.result);
      }
      return;
    }

    if (msg.method === "textDocument/publishDiagnostics" && msg.params) {
      const uri = vscode.Uri.parse(msg.params.uri);
      const list = (msg.params.diagnostics || []).map((d) => {
        const range = new vscode.Range(
          d.range.start.line,
          d.range.start.character,
          d.range.end.line,
          d.range.end.character
        );
        const diag = new vscode.Diagnostic(range, d.message, vscode.DiagnosticSeverity.Error);
        diag.source = d.source || "pseudo-lsp";
        return diag;
      });
      this.diagnostics.set(uri, list);
    }
  }

  sendRaw(payloadObj) {
    if (!this.proc || !this.proc.stdin.writable) {
      return false;
    }
    const body = Buffer.from(JSON.stringify(payloadObj), "utf8");
    const header = Buffer.from(`Content-Length: ${body.length}\r\n\r\n`, "ascii");
    this.proc.stdin.write(Buffer.concat([header, body]));
    return true;
  }

  notify(method, params) {
    this.sendRaw({ jsonrpc: "2.0", method, params });
  }

  request(method, params) {
    return new Promise((resolve, reject) => {
      const id = this.nextId++;
      if (!this.sendRaw({ jsonrpc: "2.0", id, method, params })) {
        reject(new Error("pseudo-lsp is not running"));
        return;
      }
      this.pending.set(id, { resolve, reject });
    });
  }

  didOpen(document) {
    if (document.languageId !== "pseudocode") return;
    this.notify("textDocument/didOpen", {
      textDocument: {
        uri: document.uri.toString(),
        languageId: "pseudocode",
        version: document.version,
        text: document.getText(),
      },
    });
  }

  didChange(document) {
    if (document.languageId !== "pseudocode") return;
    this.notify("textDocument/didChange", {
      textDocument: {
        uri: document.uri.toString(),
        version: document.version,
      },
      contentChanges: [{ text: document.getText() }],
    });
  }

  didClose(document) {
    if (document.languageId !== "pseudocode") return;
    this.notify("textDocument/didClose", {
      textDocument: { uri: document.uri.toString() },
    });
    this.diagnostics.delete(document.uri);
  }
}

function mapLspCompletionKind(kind) {
  switch (kind) {
    case 2:
      return vscode.CompletionItemKind.Method;
    case 3:
      return vscode.CompletionItemKind.Function;
    case 5:
      return vscode.CompletionItemKind.Field;
    case 6:
      return vscode.CompletionItemKind.Variable;
    case 7:
      return vscode.CompletionItemKind.Struct;
    case 9:
      return vscode.CompletionItemKind.Module;
    case 12:
      return vscode.CompletionItemKind.Value;
    case 14:
      return vscode.CompletionItemKind.Keyword;
    default:
      return vscode.CompletionItemKind.Text;
  }
}

function mapLspSymbolKind(kind) {
  switch (kind) {
    case 6:
      return vscode.SymbolKind.Method;
    case 8:
      return vscode.SymbolKind.Field;
    case 12:
      return vscode.SymbolKind.Function;
    case 13:
      return vscode.SymbolKind.Variable;
    case 23:
      return vscode.SymbolKind.Struct;
    default:
      return vscode.SymbolKind.Object;
  }
}

function escapeHtml(text) {
  return String(text || "")
    .replace(/&/g, "&amp;")
    .replace(/</g, "&lt;")
    .replace(/>/g, "&gt;")
    .replace(/"/g, "&quot;");
}

function renderScalingChartSvg(samples) {
  if (!samples || samples.length < 2) {
    return "";
  }
  const width = 560;
  const height = 200;
  const padL = 62;
  const padR = 24;
  const padT = 20;
  const padB = 36;
  const plotW = width - padL - padR;
  const plotH = height - padT - padB;

  const minN = samples[0].n;
  const maxN = Math.max(minN + 1, samples[samples.length - 1].n);
  const maxSteps = Math.max(1, ...samples.map((s) => s.steps));

  const xOf = (n) => padL + ((n - minN) / (maxN - minN)) * plotW;
  const yOf = (steps) => padT + plotH - (steps / maxSteps) * plotH;

  const polyPoints = samples.map((s) => `${xOf(s.n).toFixed(1)},${yOf(s.steps).toFixed(1)}`).join(" ");
  const areaPoints =
    `${xOf(samples[0].n).toFixed(1)},${(padT + plotH).toFixed(1)} ` +
    polyPoints +
    ` ${xOf(samples[samples.length - 1].n).toFixed(1)},${(padT + plotH).toFixed(1)}`;

  const circles = samples
    .map((s) => {
      const cx = xOf(s.n).toFixed(1);
      const cy = yOf(s.steps).toFixed(1);
      return `
        <circle cx="${cx}" cy="${cy}" r="4.5" fill="#38bdf8" stroke="#0f172a" stroke-width="1.5"/>
        <text x="${cx}" y="${padT + plotH + 18}" text-anchor="middle" fill="#94a3b8" font-size="11">N=${s.n}</text>
      `;
    })
    .join("");

  return `
    <svg viewBox="0 0 ${width} ${height}" class="chart-svg" role="img" aria-label="Empirical step scaling">
      <defs>
        <linearGradient id="stepGrad" x1="0" y1="0" x2="0" y2="1">
          <stop offset="0%" stop-color="#38bdf8" stop-opacity="0.35"/>
          <stop offset="100%" stop-color="#38bdf8" stop-opacity="0.02"/>
        </linearGradient>
      </defs>
      <line x1="${padL}" y1="${padT}" x2="${padL}" y2="${padT + plotH}" stroke="#334155" stroke-width="1"/>
      <line x1="${padL}" y1="${padT + plotH}" x2="${padL + plotW}" y2="${padT + plotH}" stroke="#334155" stroke-width="1"/>
      <line x1="${padL}" y1="${padT + plotH / 2}" x2="${padL + plotW}" y2="${padT + plotH / 2}" stroke="#1e293b" stroke-dasharray="4 4"/>
      <text x="${padL - 8}" y="${padT + 9}" text-anchor="end" fill="#94a3b8" font-size="11">${maxSteps}</text>
      <text x="${padL - 8}" y="${padT + plotH / 2 + 4}" text-anchor="end" fill="#64748b" font-size="10">${Math.round(maxSteps / 2)}</text>
      <text x="${padL - 8}" y="${padT + plotH}" text-anchor="end" fill="#94a3b8" font-size="11">0</text>
      <polygon points="${areaPoints}" fill="url(#stepGrad)"/>
      <polyline fill="none" stroke="#38bdf8" stroke-width="2.5" points="${polyPoints}"/>
      ${circles}
    </svg>
  `;
}

function buildComplexityHtml(report, focusAlgo) {
  const warningsHtml = (report.warnings || [])
    .map((w) => `<div class="warning-banner">Warning: ${escapeHtml(w)}</div>`)
    .join("");

  const algCards = (report.algorithms || [])
    .map((alg) => {
      const sig = `${alg.name}(${(alg.params || []).join(", ")})`;
      const isFocused = focusAlgo && alg.name === focusAlgo;

      const amortBadge = alg.hasAmortized
        ? `<span class="badge badge-amort">Amortized ${escapeHtml(alg.amortizedTime)}</span>`
        : "";
      const memoBadge = alg.isAutoMemoized
        ? `<span class="badge badge-memo">Auto-Memoized (from ${escapeHtml(alg.unmemoizedTime)})</span>`
        : "";
      const recurRow = alg.isRecursive
        ? `<div class="meta-row"><span class="meta-label">Recurrence</span><code>${escapeHtml(alg.recurrence)}</code></div>`
        : "";

      const hotspotsHtml =
        alg.hotspots && alg.hotspots.length > 0
          ? `<div class="subsection">
              <div class="sub-title">Line Hotspots</div>
              <div class="hotspot-list">
                ${alg.hotspots
                  .map(
                    (h) => `
                  <div class="hotspot-item">
                    <button class="line-link" data-line="${h.line}">L${h.line}</button>
                    <code>${escapeHtml(h.construct)}</code>
                    <span class="hotspot-bound">${escapeHtml(h.bound)}</span>
                    <span class="hotspot-note">${escapeHtml(h.note)}</span>
                  </div>`
                  )
                  .join("")}
              </div>
            </div>`
          : "";

      const insightsHtml =
        alg.insights && alg.insights.length > 0
          ? `<div class="subsection">
              <div class="sub-title">Optimization & Structural Insights</div>
              <ul class="insight-list">
                ${alg.insights.map((ins) => `<li>${escapeHtml(ins)}</li>`).join("")}
              </ul>
            </div>`
          : "";

function renderBivariateHeatmap(samples) {
  if (!samples || samples.length === 0) return "";
  const ns = Array.from(new Set(samples.map((s) => s.n))).sort((a, b) => a - b);
  const ms = Array.from(new Set(samples.map((s) => s.m))).sort((a, b) => a - b);
  if (ns.length < 2 || ms.length < 2) return "";

  const lookup = new Map();
  let maxSteps = 1;
  for (const s of samples) {
    lookup.set(`${s.n}:${s.m}`, s.steps);
    if (s.steps > maxSteps) maxSteps = s.steps;
  }

  const headCols = ms.map((m) => `<th>M=${m}</th>`).join("");
  const bodyRows = ns
    .map((n) => {
      const cells = ms
        .map((m) => {
          const val = lookup.get(`${n}:${m}`);
          if (val === undefined) {
            return `<td style="color:#475569">—</td>`;
          }
          const alpha = (0.08 + 0.45 * (val / maxSteps)).toFixed(3);
          return `<td style="background:rgba(56,189,248,${alpha});color:#f8fafc">${val}</td>`;
        })
        .join("");
      return `<tr><th>N=${n}</th>${cells}</tr>`;
    })
    .join("");

  return `
    <div style="margin:8px 0 12px 0">
      <div class="sub-title">2D Surface Step Matrix (N × M)</div>
      <table class="sample-table">
        <thead><tr><th>N \\ M</th>${headCols}</tr></thead>
        <tbody>${bodyRows}</tbody>
      </table>
    </div>
  `;
}

      let empiricalHtml = "";
      if (alg.empirical && alg.empirical.executed) {
        const emp = alg.empirical;
        const is2D = Boolean(emp.isBivariate);
        const chartSamples = is2D
          ? (emp.samples || []).filter((s) => s.n === s.m)
          : emp.samples || [];
        const unmemoNote = emp.unmemoizedFittedBigO
          ? ` <span class="badge badge-memo">Unmemoized ${escapeHtml(emp.unmemoizedFittedBigO)}</span>`
          : "";
        const rows = (emp.samples || [])
          .map(
            (s) => `
            <tr>
              <td>${is2D ? `(${s.n}, ${s.m})` : s.n}</td>
              <td>${s.steps}</td>
              <td>${s.comparisons}</td>
              <td>${s.calls}</td>
              <td>${s.loopIterations}</td>
              <td>${s.peakDepth}</td>
            </tr>`
          )
          .join("");
        empiricalHtml = `
          <div class="subsection empirical-box">
            <div class="emp-header">
              <span class="sub-title">Empirical Dynamic Profile (${escapeHtml(emp.inputKind)})</span>
              <div>
                <span class="badge badge-emp">${is2D ? "2D Surface" : "Fitted"} ${escapeHtml(emp.fittedBigO)} · R² = ${Number(emp.rSquared).toFixed(4)}</span>
                ${unmemoNote}
              </div>
            </div>
            ${renderScalingChartSvg(chartSamples.length >= 2 ? chartSamples : emp.samples)}
            ${is2D ? renderBivariateHeatmap(emp.samples) : ""}
            <table class="sample-table">
              <thead>
                <tr><th>${is2D ? "Input (N, M)" : "Input N"}</th><th>Steps</th><th>Comparisons</th><th>Calls</th><th>Loop Iters</th><th>Peak Stack</th></tr>
              </thead>
              <tbody>${rows}</tbody>
            </table>
          </div>
        `;
      }

      return `
        <section class="algo-card ${isFocused ? "focused-card" : ""}" id="algo-${escapeHtml(alg.name)}">
          <div class="card-header">
            <div>
              <h2 class="algo-title">${escapeHtml(sig)}</h2>
              <button class="line-link" data-line="${alg.line}">Jump to line ${alg.line}</button>
            </div>
            <div class="badge-group">
              <span class="badge badge-time">Worst ${escapeHtml(alg.worstTime)}</span>
              <span class="badge badge-best">Best ${escapeHtml(alg.bestTime)}</span>
              ${amortBadge}
              <span class="badge badge-space">Space ${escapeHtml(alg.totalSpace)}</span>
              ${memoBadge}
            </div>
          </div>
          <div class="meta-grid">
            ${recurRow}
            <div class="meta-row">
              <span class="meta-label">Memory Split</span>
              <span>Aux Heap <code>${escapeHtml(alg.auxSpace)}</code> · Call Stack <code>${escapeHtml(alg.stackSpace)}</code></span>
            </div>
            <div class="meta-row">
              <span class="meta-label">Derivation</span>
              <span>${escapeHtml(alg.derivation)}</span>
            </div>
          </div>
          ${hotspotsHtml}
          ${insightsHtml}
          ${empiricalHtml}
        </section>
      `;
    })
    .join("");

  const emptyState =
    !report.algorithms || report.algorithms.length === 0
      ? `<div class="empty-note">No <code>Algorithm</code> definitions found in this file. Top-level script complexity is shown above.</div>`
      : "";

  return `<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8"/>
<meta name="viewport" content="width=device-width, initial-scale=1.0"/>
<title>Pseudocode Complexity Report</title>
<style>
  :root {
    --bg: #0b1120;
    --panel: #111827;
    --panel-alt: #1e293b;
    --border: #263248;
    --text: #e2e8f0;
    --muted: #94a3b8;
    --accent: #38bdf8;
    --green: #4ade80;
    --amber: #fbbf24;
    --purple: #c084fc;
  }
  body {
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    background: var(--bg);
    color: var(--text);
    margin: 0;
    padding: 24px;
    line-height: 1.5;
  }
  .top-header {
    display: flex;
    justify-content: space-between;
    align-items: baseline;
    border-bottom: 1px solid var(--border);
    padding-bottom: 14px;
    margin-bottom: 20px;
  }
  .top-header h1 {
    font-size: 1.35rem;
    margin: 0;
    color: #f8fafc;
  }
  .file-label {
    color: var(--muted);
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    font-size: 0.85rem;
  }
  .summary-strip {
    display: grid;
    grid-template-columns: repeat(3, minmax(0, 1fr));
    gap: 12px;
    margin-bottom: 22px;
  }
  .kpi-box {
    background: var(--panel);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 12px 16px;
  }
  .kpi-label {
    font-size: 0.78rem;
    text-transform: uppercase;
    letter-spacing: 0.05em;
    color: var(--muted);
  }
  .kpi-val {
    font-size: 1.25rem;
    font-weight: 700;
    margin-top: 4px;
    color: var(--accent);
  }
  .warning-banner {
    background: rgba(239, 68, 68, 0.15);
    border: 1px solid rgba(239, 68, 68, 0.4);
    color: #fca5a5;
    padding: 10px 14px;
    border-radius: 8px;
    margin-bottom: 16px;
  }
  .algo-card {
    background: var(--panel);
    border: 1px solid var(--border);
    border-radius: 12px;
    padding: 18px 20px;
    margin-bottom: 18px;
  }
  .focused-card {
    border-color: var(--accent);
    box-shadow: 0 0 0 1px rgba(56, 189, 248, 0.35);
  }
  .card-header {
    display: flex;
    justify-content: space-between;
    align-items: flex-start;
    flex-wrap: wrap;
    gap: 12px;
    margin-bottom: 12px;
  }
  .algo-title {
    margin: 0 0 4px 0;
    font-size: 1.1rem;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    color: #f8fafc;
  }
  .badge-group {
    display: flex;
    flex-wrap: wrap;
    gap: 6px;
  }
  .badge {
    font-size: 0.78rem;
    font-weight: 600;
    padding: 3px 9px;
    border-radius: 999px;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
  }
  .badge-time { background: rgba(74, 222, 128, 0.14); color: var(--green); border: 1px solid rgba(74, 222, 128, 0.35); }
  .badge-best { background: rgba(148, 163, 184, 0.14); color: #cbd5e1; border: 1px solid rgba(148, 163, 184, 0.3); }
  .badge-amort { background: rgba(56, 189, 248, 0.15); color: var(--accent); border: 1px solid rgba(56, 189, 248, 0.35); }
  .badge-space { background: rgba(251, 191, 36, 0.14); color: var(--amber); border: 1px solid rgba(251, 191, 36, 0.35); }
  .badge-memo { background: rgba(192, 132, 252, 0.15); color: var(--purple); border: 1px solid rgba(192, 132, 252, 0.35); }
  .badge-emp { background: rgba(56, 189, 248, 0.16); color: var(--accent); border: 1px solid rgba(56, 189, 248, 0.35); }
  .meta-grid {
    display: grid;
    gap: 6px;
    font-size: 0.9rem;
    background: rgba(15, 23, 42, 0.55);
    padding: 10px 12px;
    border-radius: 8px;
  }
  .meta-row {
    display: grid;
    grid-template-columns: 110px 1fr;
    gap: 10px;
  }
  .meta-label {
    color: var(--muted);
    font-weight: 600;
  }
  code {
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    background: rgba(30, 41, 59, 0.85);
    padding: 1px 6px;
    border-radius: 4px;
    color: #bae6fd;
  }
  .subsection {
    margin-top: 14px;
  }
  .sub-title {
    font-size: 0.82rem;
    font-weight: 600;
    text-transform: uppercase;
    letter-spacing: 0.04em;
    color: var(--muted);
    margin-bottom: 8px;
  }
  .hotspot-list {
    display: grid;
    gap: 6px;
  }
  .hotspot-item {
    display: flex;
    align-items: center;
    flex-wrap: wrap;
    gap: 8px;
    font-size: 0.88rem;
  }
  .hotspot-bound {
    color: var(--green);
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
    font-weight: 600;
  }
  .hotspot-note {
    color: var(--muted);
  }
  .line-link {
    background: var(--panel-alt);
    color: var(--accent);
    border: 1px solid var(--border);
    border-radius: 5px;
    padding: 2px 7px;
    font-size: 0.76rem;
    cursor: pointer;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
  }
  .line-link:hover {
    border-color: var(--accent);
  }
  .insight-list {
    margin: 0;
    padding-left: 18px;
    color: #bae6fd;
    font-size: 0.88rem;
  }
  .empirical-box {
    background: rgba(15, 23, 42, 0.65);
    border: 1px solid var(--border);
    border-radius: 10px;
    padding: 12px 14px;
  }
  .emp-header {
    display: flex;
    justify-content: space-between;
    align-items: center;
    flex-wrap: wrap;
    gap: 8px;
    margin-bottom: 8px;
  }
  .chart-svg {
    width: 100%;
    max-width: 600px;
    height: auto;
    display: block;
    margin: 6px 0 10px 0;
  }
  .sample-table {
    width: 100%;
    border-collapse: collapse;
    font-size: 0.82rem;
    font-family: ui-monospace, SFMono-Regular, Menlo, monospace;
  }
  .sample-table th, .sample-table td {
    text-align: right;
    padding: 5px 8px;
    border-bottom: 1px solid var(--border);
  }
  .sample-table th:first-child, .sample-table td:first-child {
    text-align: left;
  }
  .sample-table th {
    color: var(--muted);
    font-weight: 600;
  }
  .empty-note {
    color: var(--muted);
    padding: 20px;
    text-align: center;
    background: var(--panel);
    border-radius: 10px;
    border: 1px solid var(--border);
  }
</style>
</head>
<body>
  <div class="top-header">
    <h1>Pseudocode Hybrid Complexity Analyzer</h1>
    <span class="file-label">${escapeHtml(path.basename(report.file || ""))}</span>
  </div>
  ${warningsHtml}
  <div class="summary-strip">
    <div class="kpi-box">
      <div class="kpi-label">Top-Level Time</div>
      <div class="kpi-val">${escapeHtml(report.topLevelTime || "O(1)")}</div>
    </div>
    <div class="kpi-box">
      <div class="kpi-label">Top-Level Aux Space</div>
      <div class="kpi-val">${escapeHtml(report.topLevelSpace || "O(1)")}</div>
    </div>
    <div class="kpi-box">
      <div class="kpi-label">Analyzed Algorithms</div>
      <div class="kpi-val">${(report.algorithms || []).length}</div>
    </div>
  </div>
  ${algCards}
  ${emptyState}
  <script>
    const vscode = acquireVsCodeApi();
    document.querySelectorAll(".line-link").forEach((btn) => {
      btn.addEventListener("click", () => {
        const line = parseInt(btn.getAttribute("data-line") || "1", 10);
        vscode.postMessage({ type: "jumpToLine", line });
      });
    });
    const focused = document.querySelector(".focused-card");
    if (focused) {
      focused.scrollIntoView({ behavior: "smooth", block: "start" });
    }
  </script>
</body>
</html>`;
}

let lspClient = null;
let sharedTerminal = null;
let complexityPanel = null;

function getOrCreateTerminal(cwd) {
  if (sharedTerminal && sharedTerminal.exitStatus === undefined) {
    return sharedTerminal;
  }
  sharedTerminal = vscode.window.createTerminal({
    name: "Pseudocode",
    cwd,
  });
  return sharedTerminal;
}

function shellQuote(arg) {
  return `"${String(arg).replace(/(["\\$`])/g, "\\$1")}"`;
}

function activate(context) {
  const output = vscode.window.createOutputChannel("Pseudocode");
  const diagnostics = vscode.languages.createDiagnosticCollection("pseudocode");
  lspClient = new PseudoLspClient(output, diagnostics);

  const statusBar = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Right, 100);
  statusBar.text = "$(graph-line) Pseudo Complexity";
  statusBar.tooltip = "Analyze Time & Space Complexity of current Pseudocode file";
  statusBar.command = "pseudocode.analyzeComplexity";
  context.subscriptions.push(output, diagnostics, statusBar);

  function updateStatusBar(editor) {
    if (editor && editor.document && editor.document.languageId === "pseudocode") {
      statusBar.show();
    } else {
      statusBar.hide();
    }
  }

  function ensureLspStarted(docUri) {
    if (lspClient.proc) {
      return;
    }
    const folder =
      (docUri && vscode.workspace.getWorkspaceFolder(docUri)) ||
      (vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0]);
    const cwd = folder ? folder.uri.fsPath : path.resolve(__dirname, "..", "..");
    const lspBin = resolveBinary("pseudo-lsp", "lspPath", docUri);
    lspClient.start(lspBin, cwd);
  }

  updateStatusBar(vscode.window.activeTextEditor);
  const firstPseudoDoc = vscode.workspace.textDocuments.find((d) => d.languageId === "pseudocode");
  ensureLspStarted(firstPseudoDoc ? firstPseudoDoc.uri : undefined);

  context.subscriptions.push(
    vscode.window.onDidChangeActiveTextEditor((editor) => {
      updateStatusBar(editor);
      if (editor && editor.document.languageId === "pseudocode") {
        ensureLspStarted(editor.document.uri);
      }
    }),
    vscode.workspace.onDidOpenTextDocument((doc) => {
      if (doc.languageId === "pseudocode") {
        ensureLspStarted(doc.uri);
        if (lspClient.ready) lspClient.didOpen(doc);
      }
    }),
    vscode.workspace.onDidChangeTextDocument((ev) => {
      if (ev.document.languageId === "pseudocode" && lspClient.ready) {
        lspClient.didChange(ev.document);
      }
    }),
    vscode.workspace.onDidCloseTextDocument((doc) => {
      if (doc.languageId === "pseudocode" && lspClient.ready) {
        lspClient.didClose(doc);
      }
    })
  );

  const selector = { language: "pseudocode", scheme: "file" };

  // 1. Completion Provider
  context.subscriptions.push(
    vscode.languages.registerCompletionItemProvider(
      selector,
      {
        async provideCompletionItems(document, position) {
          if (!lspClient.ready) return [];
          const res = await lspClient.request("textDocument/completion", {
            textDocument: { uri: document.uri.toString() },
            position: { line: position.line, character: position.character },
          });
          return (res || []).map((item) => {
            const ci = new vscode.CompletionItem(item.label, mapLspCompletionKind(item.kind));
            ci.detail = item.detail || "";
            if (item.insertText) {
              ci.insertText =
                item.insertTextFormat === 2
                  ? new vscode.SnippetString(item.insertText)
                  : item.insertText;
            }
            return ci;
          });
        },
      },
      ".",
      "("
    )
  );

  // 2. Hover Provider
  context.subscriptions.push(
    vscode.languages.registerHoverProvider(selector, {
      async provideHover(document, position) {
        if (!lspClient.ready) return null;
        const res = await lspClient.request("textDocument/hover", {
          textDocument: { uri: document.uri.toString() },
          position: { line: position.line, character: position.character },
        });
        if (!res || !res.contents || !res.contents.value) return null;
        const md = new vscode.MarkdownString(res.contents.value);
        return new vscode.Hover(md);
      },
    })
  );

  // 3. Go-to-Definition Provider
  context.subscriptions.push(
    vscode.languages.registerDefinitionProvider(selector, {
      async provideDefinition(document, position) {
        if (!lspClient.ready) return null;
        const res = await lspClient.request("textDocument/definition", {
          textDocument: { uri: document.uri.toString() },
          position: { line: position.line, character: position.character },
        });
        if (!res || !res.uri || !res.range) return null;
        return new vscode.Location(
          vscode.Uri.parse(res.uri),
          new vscode.Range(
            res.range.start.line,
            res.range.start.character,
            res.range.end.line,
            res.range.end.character
          )
        );
      },
    })
  );

  // 4. Document Symbols Provider
  context.subscriptions.push(
    vscode.languages.registerDocumentSymbolProvider(selector, {
      async provideDocumentSymbols(document) {
        if (!lspClient.ready) return [];
        const res = await lspClient.request("textDocument/documentSymbol", {
          textDocument: { uri: document.uri.toString() },
        });
        const toDocSym = (s) => {
          const range = new vscode.Range(
            s.range.start.line,
            s.range.start.character,
            s.range.end.line,
            s.range.end.character
          );
          const sel = s.selectionRange
            ? new vscode.Range(
                s.selectionRange.start.line,
                s.selectionRange.start.character,
                s.selectionRange.end.line,
                s.selectionRange.end.character
              )
            : range;
          const sym = new vscode.DocumentSymbol(
            s.name,
            s.detail || "",
            mapLspSymbolKind(s.kind),
            range,
            sel
          );
          if (Array.isArray(s.children)) {
            sym.children = s.children.map(toDocSym);
          }
          return sym;
        };
        return (res || []).map(toDocSym);
      },
    })
  );

  // 5. Signature Help Provider
  context.subscriptions.push(
    vscode.languages.registerSignatureHelpProvider(
      selector,
      {
        async provideSignatureHelp(document, position) {
          if (!lspClient.ready) return null;
          const res = await lspClient.request("textDocument/signatureHelp", {
            textDocument: { uri: document.uri.toString() },
            position: { line: position.line, character: position.character },
          });
          if (!res || !Array.isArray(res.signatures) || res.signatures.length === 0) {
            return null;
          }
          const sh = new vscode.SignatureHelp();
          sh.signatures = res.signatures.map((sig) => {
            const si = new vscode.SignatureInformation(sig.label);
            si.parameters = (sig.parameters || []).map((p) => new vscode.ParameterInformation(p.label));
            return si;
          });
          sh.activeSignature = res.activeSignature || 0;
          sh.activeParameter = res.activeParameter || 0;
          return sh;
        },
      },
      "(",
      ","
    )
  );

  // 6. Complexity CodeLens Provider
  context.subscriptions.push(
    vscode.languages.registerCodeLensProvider(selector, {
      async provideCodeLenses(document) {
        const cfg = vscode.workspace.getConfiguration("pseudocode", document.uri);
        if (!cfg.get("enableCodeLens", true) || !lspClient.ready) {
          return [];
        }
        const res = await lspClient.request("textDocument/codeLens", {
          textDocument: { uri: document.uri.toString() },
        });
        return (res || []).map((lens) => {
          const range = new vscode.Range(
            lens.range.start.line,
            lens.range.start.character,
            lens.range.end.line,
            lens.range.end.character
          );
          return new vscode.CodeLens(range, {
            title: lens.command.title,
            command: lens.command.command,
            arguments: lens.command.arguments || [],
          });
        });
      },
    })
  );

  // Commands
  context.subscriptions.push(
    vscode.commands.registerCommand("pseudocode.runFile", async () => {
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      await editor.document.save();
      const filePath = editor.document.uri.fsPath;
      const folder = vscode.workspace.getWorkspaceFolder(editor.document.uri);
      const cwd = folder ? folder.uri.fsPath : path.dirname(filePath);
      const pseudoBin = resolveBinary("pseudo", "executablePath", editor.document.uri);
      const term = getOrCreateTerminal(cwd);
      term.show(true);
      term.sendText(`${shellQuote(pseudoBin)} ${shellQuote(filePath)}`);
    }),

    vscode.commands.registerCommand("pseudocode.compileAndRun", async () => {
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      await editor.document.save();
      const filePath = editor.document.uri.fsPath;
      const folder = vscode.workspace.getWorkspaceFolder(editor.document.uri);
      const cwd = folder ? folder.uri.fsPath : path.dirname(filePath);
      const pseudocBin = resolveBinary("pseudoc", "compilerPath", editor.document.uri);
      const outBin = path.join(
        os.tmpdir(),
        `pseudo_${path.basename(filePath, ".ps")}_${process.pid}`
      );
      const term = getOrCreateTerminal(cwd);
      term.show(true);
      term.sendText(
        `${shellQuote(pseudocBin)} ${shellQuote(filePath)} -o ${shellQuote(outBin)} && ${shellQuote(outBin)}`
      );
    }),

    vscode.commands.registerCommand("pseudocode.openRepl", () => {
      const editor = vscode.window.activeTextEditor;
      const uri = editor ? editor.document.uri : undefined;
      const folder =
        (uri && vscode.workspace.getWorkspaceFolder(uri)) ||
        (vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0]);
      const cwd = folder ? folder.uri.fsPath : process.cwd();
      const pseudoBin = resolveBinary("pseudo", "executablePath", uri);
      const term = getOrCreateTerminal(cwd);
      term.show(false);
      term.sendText(shellQuote(pseudoBin));
    }),

    vscode.commands.registerCommand("pseudocode.restartLsp", () => {
      const editor = vscode.window.activeTextEditor;
      const uri = editor ? editor.document.uri : undefined;
      lspClient.stop();
      ensureLspStarted(uri);
      vscode.window.showInformationMessage("Pseudocode Language Server restarted.");
    }),

    vscode.commands.registerCommand("pseudocode.analyzeComplexity", async (argFilePath, focusAlgo) => {
      const editor = vscode.window.activeTextEditor;
      let targetPath = typeof argFilePath === "string" && argFilePath ? argFilePath : "";
      let targetUri = null;

      if (editor && editor.document.languageId === "pseudocode") {
        await editor.document.save();
        if (!targetPath) {
          targetPath = editor.document.uri.fsPath;
        }
        targetUri = editor.document.uri;
      } else if (targetPath) {
        targetUri = vscode.Uri.file(targetPath);
      }

      if (!targetPath) {
        vscode.window.showWarningMessage("Open a Pseudocode (.ps) file to analyze its complexity.");
        return;
      }

      const folder =
        (targetUri && vscode.workspace.getWorkspaceFolder(targetUri)) ||
        (vscode.workspace.workspaceFolders && vscode.workspace.workspaceFolders[0]);
      const cwd = folder ? folder.uri.fsPath : path.dirname(targetPath);
      const pseudoBin = resolveBinary("pseudo", "executablePath", targetUri);

      cp.execFile(
        pseudoBin,
        ["--analyze-json", targetPath],
        { cwd, maxBuffer: 8 * 1024 * 1024 },
        (err, stdout, stderr) => {
          if (err) {
            vscode.window.showErrorMessage(
              `Complexity analysis failed: ${stderr || err.message}`
            );
            return;
          }

          let report;
          try {
            report = JSON.parse(stdout);
          } catch (parseErr) {
            vscode.window.showErrorMessage(
              `Failed to parse complexity JSON output: ${parseErr.message}`
            );
            return;
          }

          if (!complexityPanel) {
            complexityPanel = vscode.window.createWebviewPanel(
              "pseudocodeComplexity",
              "Pseudocode Complexity Report",
              vscode.ViewColumn.Beside,
              { enableScripts: true }
            );
            complexityPanel.onDidDispose(() => {
              complexityPanel = null;
            });
            complexityPanel.webview.onDidReceiveMessage(async (msg) => {
              if (msg && msg.type === "jumpToLine" && targetUri) {
                const doc = await vscode.workspace.openTextDocument(targetUri);
                const ed = await vscode.window.showTextDocument(doc, vscode.ViewColumn.One);
                const lineIdx = Math.max(0, (msg.line || 1) - 1);
                const pos = new vscode.Position(lineIdx, 0);
                ed.selection = new vscode.Selection(pos, pos);
                ed.revealRange(new vscode.Range(pos, pos), vscode.TextEditorRevealType.InCenter);
              }
            });
          } else {
            complexityPanel.reveal(vscode.ViewColumn.Beside, true);
          }

          complexityPanel.title = `Complexity: ${path.basename(targetPath)}`;
          complexityPanel.webview.html = buildComplexityHtml(report, focusAlgo);
        }
      );
    })
  );
}

function deactivate() {
  if (lspClient) {
    lspClient.stop();
  }
}

module.exports = { activate, deactivate };

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "complexity.h"
#include "lexer.h"
#include "node.h"
#include "parser.h"
#include "position.h"
#include "token.h"

namespace {

namespace fs = std::filesystem;

struct Json {
    using Object = std::map<std::string, Json>;
    using Array = std::vector<Json>;
    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value;

    Json() : value(nullptr) {}
    Json(std::nullptr_t) : value(nullptr) {}
    Json(bool v) : value(v) {}
    Json(double v) : value(v) {}
    Json(int v) : value(static_cast<double>(v)) {}
    Json(const char* v) : value(std::string(v)) {}
    Json(std::string v) : value(std::move(v)) {}
    Json(Array v) : value(std::move(v)) {}
    Json(Object v) : value(std::move(v)) {}

    const Object* object() const { return std::get_if<Object>(&value); }
    const Array* array() const { return std::get_if<Array>(&value); }
    const std::string* string() const { return std::get_if<std::string>(&value); }
    bool is_null() const { return std::holds_alternative<std::nullptr_t>(value); }
};

class JsonParser {
   public:
    explicit JsonParser(const std::string& _input) : input(_input) {}

    Json parse() {
        skip_ws();
        return parse_value();
    }

   private:
    Json parse_value() {
        skip_ws();
        if (pos >= input.size()) return nullptr;
        char ch = input[pos];
        if (ch == '"') return parse_string();
        if (ch == '{') return parse_object();
        if (ch == '[') return parse_array();
        if (ch == 't') {
            pos += 4;
            return true;
        }
        if (ch == 'f') {
            pos += 5;
            return false;
        }
        if (ch == 'n') {
            pos += 4;
            return nullptr;
        }
        return parse_number();
    }

    Json parse_object() {
        Json::Object object;
        ++pos;
        skip_ws();
        while (pos < input.size() && input[pos] != '}') {
            Json key_json = parse_string();
            std::string key = key_json.string() ? *key_json.string() : "";
            skip_ws();
            if (pos < input.size() && input[pos] == ':') ++pos;
            object[key] = parse_value();
            skip_ws();
            if (pos < input.size() && input[pos] == ',') {
                ++pos;
                skip_ws();
            }
        }
        if (pos < input.size() && input[pos] == '}') ++pos;
        return object;
    }

    Json parse_array() {
        Json::Array array;
        ++pos;
        skip_ws();
        while (pos < input.size() && input[pos] != ']') {
            array.push_back(parse_value());
            skip_ws();
            if (pos < input.size() && input[pos] == ',') {
                ++pos;
                skip_ws();
            }
        }
        if (pos < input.size() && input[pos] == ']') ++pos;
        return array;
    }

    Json parse_string() {
        std::string out;
        if (pos < input.size() && input[pos] == '"') ++pos;
        while (pos < input.size()) {
            char ch = input[pos++];
            if (ch == '"') break;
            if (ch != '\\') {
                out += ch;
                continue;
            }
            if (pos >= input.size()) break;
            char escaped = input[pos++];
            switch (escaped) {
                case '"':
                    out += '"';
                    break;
                case '\\':
                    out += '\\';
                    break;
                case '/':
                    out += '/';
                    break;
                case 'b':
                    out += '\b';
                    break;
                case 'f':
                    out += '\f';
                    break;
                case 'n':
                    out += '\n';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 't':
                    out += '\t';
                    break;
                case 'u':
                    if (pos + 4 <= input.size()) pos += 4;
                    out += '?';
                    break;
                default:
                    out += escaped;
                    break;
            }
        }
        return out;
    }

    Json parse_number() {
        std::size_t start = pos;
        if (pos < input.size() && input[pos] == '-') ++pos;
        while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos]))) ++pos;
        if (pos < input.size() && input[pos] == '.') {
            ++pos;
            while (pos < input.size() && std::isdigit(static_cast<unsigned char>(input[pos])))
                ++pos;
        }
        return std::stod(input.substr(start, pos - start));
    }

    void skip_ws() {
        while (pos < input.size() && std::isspace(static_cast<unsigned char>(input[pos]))) ++pos;
    }

    const std::string& input;
    std::size_t pos{0};
};

const Json* get(const Json& json, const std::string& key) {
    const auto* object = json.object();
    if (!object) return nullptr;
    auto it = object->find(key);
    return it == object->end() ? nullptr : &it->second;
}

const Json* at_path(const Json& json, std::initializer_list<const char*> path) {
    const Json* current = &json;
    for (const char* key : path) {
        current = get(*current, key);
        if (!current) return nullptr;
    }
    return current;
}

std::string json_escape(const std::string& text) {
    std::string out;
    for (char ch : text) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    out += "\\u00";
                    const char* hex = "0123456789abcdef";
                    auto byte = static_cast<unsigned char>(ch);
                    out += hex[(byte >> 4) & 0xf];
                    out += hex[byte & 0xf];
                } else {
                    out += ch;
                }
        }
    }
    return out;
}

std::string stringify(const Json& json) {
    if (json.is_null()) return "null";
    if (const auto* b = std::get_if<bool>(&json.value)) return *b ? "true" : "false";
    if (const auto* n = std::get_if<double>(&json.value)) {
        std::ostringstream out;
        out << *n;
        return out.str();
    }
    if (const auto* s = json.string()) return "\"" + json_escape(*s) + "\"";
    if (const auto* array = json.array()) {
        std::string out = "[";
        for (std::size_t i = 0; i < array->size(); ++i) {
            if (i) out += ",";
            out += stringify((*array)[i]);
        }
        out += "]";
        return out;
    }
    const auto* object = json.object();
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : *object) {
        if (!first) out += ",";
        first = false;
        out += "\"" + json_escape(key) + "\":" + stringify(value);
    }
    out += "}";
    return out;
}

void send_json(const std::string& payload) {
    std::cout << "Content-Length: " << payload.size() << "\r\n\r\n" << payload;
    std::cout.flush();
}

void send_response(const Json& id, const std::string& result) {
    send_json("{\"jsonrpc\":\"2.0\",\"id\":" + stringify(id) + ",\"result\":" + result + "}");
}

void send_error(const Json& id, int code, const std::string& message) {
    send_json("{\"jsonrpc\":\"2.0\",\"id\":" + stringify(id) + ",\"error\":{\"code\":" +
              std::to_string(code) + ",\"message\":\"" + json_escape(message) + "\"}}");
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string uri_to_path(const std::string& uri) {
    std::string prefix = "file://";
    if (uri.rfind(prefix, 0) != 0) return uri;
    std::string raw = uri.substr(prefix.size());
    std::string decoded;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '%' && i + 2 < raw.size()) {
            int hi = hex_val(raw[i + 1]);
            int lo = hex_val(raw[i + 2]);
            if (hi >= 0 && lo >= 0) {
                decoded += static_cast<char>((hi << 4) | lo);
                i += 2;
                continue;
            }
        }
        decoded += raw[i];
    }
    return decoded;
}

std::string path_to_uri(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::weakly_canonical(p, ec);
    if (ec) abs = fs::absolute(p, ec);
    std::string s = abs.string();
    std::string out = "file://";
    for (unsigned char ch : s) {
        if (std::isalnum(ch) || ch == '/' || ch == '-' || ch == '_' || ch == '.' || ch == ':') {
            out += static_cast<char>(ch);
        } else {
            const char* hex = "0123456789ABCDEF";
            out += '%';
            out += hex[(ch >> 4) & 0xf];
            out += hex[ch & 0xf];
        }
    }
    return out;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines{""};
    for (char ch : text) {
        if (ch == '\n') {
            lines.push_back("");
        } else {
            lines.back() += ch;
        }
    }
    return lines;
}

int line_length(const std::vector<std::string>& lines, int line) {
    if (line < 0 || line >= static_cast<int>(lines.size())) return 0;
    return static_cast<int>(lines[static_cast<std::size_t>(line)].size());
}

std::string range_json(int start_line, int start_char, int end_line, int end_char) {
    return "{\"start\":{\"line\":" + std::to_string(std::max(0, start_line)) +
           ",\"character\":" + std::to_string(std::max(0, start_char)) +
           "},\"end\":{\"line\":" + std::to_string(std::max(0, end_line)) +
           ",\"character\":" + std::to_string(std::max(0, end_char)) + "}}";
}

std::string diagnostic_json(const std::string& message, int line, int col,
                            const std::vector<std::string>& lines) {
    int l = std::max(0, line);
    int c = std::max(0, col);
    int end_c = std::min(std::max(c + 1, 1), std::max(line_length(lines, l), c + 1));
    return "{\"range\":" + range_json(l, c, l, end_c) +
           ",\"severity\":1,\"source\":\"pseudo-lsp\",\"message\":\"" + json_escape(message) +
           "\"}";
}

std::string trim_ws(const std::string& s) {
    std::size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    std::size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool parse_import_stmt(const std::string& line, std::string& target) {
    std::string trimmed = trim_ws(line);
    if (trimmed.rfind("import", 0) != 0) return false;
    if (trimmed.size() > 6 && !std::isspace(static_cast<unsigned char>(trimmed[6]))) return false;
    target = trim_ws(trimmed.substr(6));
    auto cpos = target.find("//");
    if (cpos != std::string::npos) target = trim_ws(target.substr(0, cpos));
    if (target.empty()) return false;
    if (target.size() >= 2 && target.front() == '"' && target.back() == '"') {
        target = target.substr(1, target.size() - 2);
    }
    return !target.empty();
}

std::optional<fs::path> resolve_import_file(const std::string& target, const fs::path& doc_path) {
    fs::path base_dir = doc_path.has_parent_path() ? doc_path.parent_path() : fs::current_path();
    std::vector<fs::path> candidates;
    fs::path tp(target);
    if (tp.is_absolute()) {
        candidates.push_back(tp);
    } else {
        if (!tp.has_extension()) {
            candidates.push_back(fs::current_path() / "lib" / (target + ".ps"));
            candidates.push_back(base_dir / "lib" / (target + ".ps"));
            if (base_dir.has_parent_path()) {
                candidates.push_back(base_dir.parent_path() / "lib" / (target + ".ps"));
            }
        }
        candidates.push_back(base_dir / tp);
        candidates.push_back(fs::current_path() / tp);
        if (!tp.has_extension()) {
            candidates.push_back(base_dir / (target + ".ps"));
            candidates.push_back(fs::current_path() / (target + ".ps"));
        }
    }
    for (const auto& c : candidates) {
        std::error_code ec;
        if (fs::exists(c, ec) && fs::is_regular_file(c, ec)) {
            return c;
        }
    }
    return std::nullopt;
}

struct SymbolDef {
    std::string name;
    std::string detail;
    std::string uri;
    int line{0};
    int col{0};
    int kind{12};  // LSP SymbolKind: 12=Function, 23=Struct, 6=Method, 8=Field, 13=Variable
    std::vector<std::string> params;
    std::string struct_name;
};

struct StructSchema {
    std::string name;
    std::string uri;
    int line{0};
    int col{0};
    std::vector<SymbolDef> fields;
    std::vector<SymbolDef> methods;
};

struct DocumentModel {
    std::string uri;
    std::string file_path;
    std::string text;
    std::vector<std::string> lines;
    std::vector<std::pair<int, fs::path>> resolved_imports;
    std::unordered_map<std::string, SymbolDef> algos;
    std::unordered_map<std::string, StructSchema> structs;
    std::unordered_map<std::string, SymbolDef> variables;
    std::unordered_map<std::string, std::string> inferred_var_types;
    ProgramComplexityReport complexity;
};

std::string sanitize_imports_for_local_parse(const std::string& text) {
    std::vector<std::string> lines = split_lines(text);
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::string target;
        if (parse_import_stmt(lines[i], target)) {
            out += "\n";
        } else {
            out += lines[i];
            if (i + 1 < lines.size()) out += "\n";
        }
    }
    return out;
}

void index_ast_symbols(const NodeList& ast, const std::string& source_uri, bool is_primary,
                       DocumentModel& model) {
    for (const auto& node : ast) {
        if (!node) continue;
        std::string t = node->get_type();
        if (t == NODE_ALGODEF) {
            SymbolDef sym;
            sym.name = node->get_name();
            sym.uri = source_uri;
            if (auto tok = node->get_tok()) {
                sym.line = std::max(0, tok->get_pos().line);
                sym.col = std::max(0, tok->get_pos().column);
            }
            for (const auto& p : node->get_toks()) {
                sym.params.push_back(p->get_value());
            }
            std::string sig = "Algorithm " + sym.name + "(";
            for (std::size_t i = 0; i < sym.params.size(); ++i) {
                if (i > 0) sig += ", ";
                sig += sym.params[i];
            }
            sig += ")";
            sym.detail = sig;

            auto sep = sym.name.find("::");
            if (sep != std::string::npos) {
                sym.struct_name = sym.name.substr(0, sep);
                sym.kind = 6;
                std::string short_m = sym.name.substr(sep + 2);
                SymbolDef mdef = sym;
                mdef.name = short_m;
                model.structs[sym.struct_name].methods.push_back(mdef);
            }
            model.algos[sym.name] = std::move(sym);
            if (is_primary) {
                if (auto* adef = dynamic_cast<AlgorithmDefNode*>(node.get())) {
                    index_ast_symbols(adef->get_body(), source_uri, true, model);
                }
            }
        } else if (t == NODE_STRUCTDEF) {
            StructSchema sc;
            sc.name = node->get_name();
            sc.uri = source_uri;
            if (auto tok = node->get_tok()) {
                sc.line = std::max(0, tok->get_pos().line);
                sc.col = std::max(0, tok->get_pos().column);
            }
            for (const auto& ftok : node->get_toks()) {
                SymbolDef f;
                f.name = ftok->get_value();
                f.detail = sc.name + "." + f.name;
                f.uri = source_uri;
                f.line = std::max(0, ftok->get_pos().line);
                f.col = std::max(0, ftok->get_pos().column);
                f.kind = 8;
                f.struct_name = sc.name;
                sc.fields.push_back(std::move(f));
            }
            for (const auto& mnode : node->get_child()) {
                if (!mnode || mnode->get_type() != NODE_ALGODEF) continue;
                SymbolDef m;
                m.name = mnode->get_name();
                m.struct_name = sc.name;
                m.uri = source_uri;
                m.kind = 6;
                if (auto tok = mnode->get_tok()) {
                    m.line = std::max(0, tok->get_pos().line);
                    m.col = std::max(0, tok->get_pos().column);
                }
                for (const auto& p : mnode->get_toks()) {
                    m.params.push_back(p->get_value());
                }
                std::string sig = "Algorithm " + sc.name + "::" + m.name + "(";
                for (std::size_t i = 0; i < m.params.size(); ++i) {
                    if (i > 0) sig += ", ";
                    sig += m.params[i];
                }
                sig += ")";
                m.detail = sig;
                model.algos[sc.name + "::" + m.name] = m;
                sc.methods.push_back(std::move(m));
            }
            model.structs[sc.name] = std::move(sc);
        } else if (is_primary && t == NODE_VARASSIGN) {
            SymbolDef v;
            v.name = node->get_name();
            v.uri = source_uri;
            v.kind = 13;
            if (auto tok = node->get_tok()) {
                v.line = std::max(0, tok->get_pos().line);
                v.col = std::max(0, tok->get_pos().column);
            }
            std::shared_ptr<Node> rhs = node->get_child()[0];
            std::string vtype = "Value";
            if (rhs->get_type() == NODE_ARRAY) {
                vtype = "Array";
            } else if (rhs->get_type() == NODE_VALUE) {
                std::string tt = rhs->get_tok()->get_type();
                if (tt == TOKEN_STRING) vtype = "Str";
                if (tt == TOKEN_INT) vtype = "Int";
                if (tt == TOKEN_FLOAT) vtype = "Float";
            } else if (rhs->get_type() == NODE_ALGOCALL) {
                std::string cname = rhs->get_name();
                if (cname == "HashTable")
                    vtype = "HashTable";
                else if (cname == "open")
                    vtype = "File";
                else if (model.structs.count(cname))
                    vtype = cname;
            }
            v.detail = v.name + " : " + vtype;
            model.inferred_var_types[v.name] = vtype;
            if (!model.variables.count(v.name)) {
                model.variables[v.name] = std::move(v);
            }
        }
    }
}

void collect_imported_symbols(const fs::path& file_path, std::set<std::string>& visited,
                              DocumentModel& model) {
    std::error_code ec;
    fs::path canon = fs::weakly_canonical(file_path, ec);
    std::string key = ec ? file_path.string() : canon.string();
    if (!visited.insert(key).second) return;

    std::ifstream in(file_path);
    if (!in) return;
    std::ostringstream buf;
    buf << in.rdbuf();
    std::string content = buf.str();

    std::vector<std::string> lines = split_lines(content);
    for (const auto& l : lines) {
        std::string target;
        if (parse_import_stmt(l, target)) {
            if (auto sub = resolve_import_file(target, file_path)) {
                collect_imported_symbols(*sub, visited, model);
            }
        }
    }

    std::string clean = sanitize_imports_for_local_parse(content);
    std::string imp_uri = path_to_uri(file_path);
    Lexer lexer(imp_uri, clean);
    TokenList tokens = lexer.make_tokens();
    if (tokens.empty() || tokens[0]->get_type() == TOKEN_ERROR) return;
    Parser parser(tokens);
    NodeList ast = parser.parse();
    index_ast_symbols(ast, imp_uri, false, model);
}

std::string build_model_and_diagnostics(const std::string& uri, const std::string& text,
                                        DocumentModel& model) {
    model = DocumentModel{};
    model.uri = uri;
    model.file_path = uri_to_path(uri);
    model.text = text;
    model.lines = split_lines(text);

    std::vector<std::string> diagnostics;
    fs::path doc_path(model.file_path);
    std::set<std::string> visited_imports;

    // 1. Validate & index imports
    for (std::size_t i = 0; i < model.lines.size(); ++i) {
        std::string target;
        if (parse_import_stmt(model.lines[i], target)) {
            if (auto resolved = resolve_import_file(target, doc_path)) {
                model.resolved_imports.emplace_back(static_cast<int>(i), *resolved);
                collect_imported_symbols(*resolved, visited_imports, model);
            } else {
                diagnostics.push_back(diagnostic_json("Cannot resolve import \"" + target + "\"",
                                                      static_cast<int>(i), 0, model.lines));
            }
        }
    }

    // 2. Lex & Parse primary document (with multi-block recovery if a top-level block fails)
    std::string parse_text = sanitize_imports_for_local_parse(text);
    Lexer lexer(uri, parse_text);
    TokenList tokens = lexer.make_tokens();
    bool has_lex_error = false;
    for (const auto& token : tokens) {
        if (token->get_type() == TOKEN_ERROR) {
            diagnostics.push_back(diagnostic_json(token->get_value(), token->get_pos().line,
                                                  token->get_pos().column, model.lines));
            has_lex_error = true;
        }
    }

    if (!has_lex_error && !tokens.empty()) {
        // Split top-level chunks (line indentation == 0) so an error in one function does not hide
        // symbols or errors in other functions!
        std::vector<TokenList> chunks;
        TokenList current_chunk;
        std::size_t idx = 0;
        while (idx < tokens.size()) {
            if (tokens[idx]->get_type() == TOKEN_NEWLINE) {
                std::size_t look = idx + 1;
                int tabs = 0;
                while (look < tokens.size() && tokens[look]->get_type() == TOKEN_TAB) {
                    ++tabs;
                    ++look;
                }
                if (look < tokens.size() && tokens[look]->get_type() != TOKEN_NEWLINE &&
                    tabs == 0 && !current_chunk.empty()) {
                    // Check if next token is `else`, which continues a top-level `if`!
                    bool is_else = (tokens[look]->get_type() == TOKEN_KEYWORD &&
                                    tokens[look]->get_value() == "else");
                    bool is_until = (tokens[look]->get_type() == TOKEN_KEYWORD &&
                                     tokens[look]->get_value() == "until");
                    if (!is_else && !is_until) {
                        current_chunk.push_back(tokens[idx]);
                        chunks.push_back(std::move(current_chunk));
                        current_chunk.clear();
                        ++idx;
                        continue;
                    }
                }
            }
            current_chunk.push_back(tokens[idx]);
            ++idx;
        }
        if (!current_chunk.empty()) {
            chunks.push_back(std::move(current_chunk));
        }

        NodeList valid_ast;
        for (const auto& chunk : chunks) {
            Parser parser(chunk);
            NodeList sub_ast = parser.parse();
            bool chunk_err = false;
            for (const auto& node : sub_ast) {
                if (node && node->get_type() == NODE_ERROR) {
                    chunk_err = true;
                    if (auto tok = node->get_tok()) {
                        diagnostics.push_back(diagnostic_json(tok->get_value(), tok->get_pos().line,
                                                              tok->get_pos().column, model.lines));
                    } else {
                        diagnostics.push_back(diagnostic_json(node->get_node(), 0, 0, model.lines));
                    }
                    break;
                }
            }
            if (!chunk_err) {
                for (const auto& n : sub_ast) valid_ast.push_back(n);
            }
        }
        index_ast_symbols(valid_ast, uri, true, model);

        if (diagnostics.empty()) {
            AnalysisOptions opts;
            opts.run_empirical = false;
            opts.include_imported_stdlib = false;
            model.complexity = ComplexityAnalyzer::analyze_source(model.file_path, text, opts);
        }
    }

    std::string out =
        "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/"
        "publishDiagnostics\",\"params\":{\"uri\":\"" +
        json_escape(uri) + "\",\"diagnostics\":[";
    for (std::size_t i = 0; i < diagnostics.size(); ++i) {
        if (i) out += ",";
        out += diagnostics[i];
    }
    out += "]}}";
    return out;
}

struct BuiltinMethodDoc {
    std::string label;
    std::string detail;
    std::string snippet;
};

const std::unordered_map<std::string, std::vector<BuiltinMethodDoc>>& builtin_type_methods() {
    static const std::unordered_map<std::string, std::vector<BuiltinMethodDoc>> TABLE{
        {"Array",
         {
             {"push", "Array.push(value) — O(1) amortized", "push(${0:value})"},
             {"pop", "Array.pop() — O(1)", "pop()"},
             {"size", "Array.size() -> Int — O(1)", "size()"},
             {"is_empty", "Array.is_empty() -> Bool — O(1)", "is_empty()"},
             {"front", "Array.front() — O(1)", "front()"},
             {"back", "Array.back() — O(1)", "back()"},
             {"resize", "Array.resize(new_size) — O(n)", "resize(${0:n})"},
             {"insert", "Array.insert(index, value) — O(n)", "insert(${1:index}, ${0:value})"},
             {"remove", "Array.remove(index) — O(n)", "remove(${0:index})"},
             {"sort", "Array.sort() — O(n log n) ascending sort", "sort()"},
             {"reverse", "Array.reverse() — O(n) in-place reverse", "reverse()"},
             {"slice", "Array.slice(start, end) — O(n) 1-based subarray",
              "slice(${1:start}, ${0:end})"},
             {"contains", "Array.contains(value) -> Bool — O(n)", "contains(${0:value})"},
             {"index_of", "Array.index_of(value) -> Int — O(n)", "index_of(${0:value})"},
             {"clear", "Array.clear() — O(1)", "clear()"},
         }},
        {"Str",
         {
             {"size", "Str.size() -> Int — O(1)", "size()"},
             {"is_empty", "Str.is_empty() -> Bool — O(1)", "is_empty()"},
             {"substr", "Str.substr(start, [len]) -> Str", "substr(${1:start}, ${0:len})"},
             {"slice", "Str.slice(start, end) -> Str", "slice(${1:start}, ${0:end})"},
             {"find", "Str.find(pattern, [start]) -> Int (1-based or 0)", "find(${0:pattern})"},
             {"contains", "Str.contains(pattern) -> Bool", "contains(${0:pattern})"},
             {"split", "Str.split([delimiter]) -> Array", "split(${0:delim})"},
             {"trim", "Str.trim() -> Str", "trim()"},
             {"upper", "Str.upper() -> Str", "upper()"},
             {"lower", "Str.lower() -> Str", "lower()"},
             {"starts_with", "Str.starts_with(prefix) -> Bool", "starts_with(${0:prefix})"},
             {"ends_with", "Str.ends_with(suffix) -> Bool", "ends_with(${0:suffix})"},
             {"replace", "Str.replace(old_sub, new_sub) -> Str",
              "replace(${1:old_sub}, ${0:new_sub})"},
         }},
        {"HashTable",
         {
             {"set", "HashTable.set(key, value) — O(1) avg", "set(${1:key}, ${0:value})"},
             {"get", "HashTable.get(key) — O(1) avg", "get(${0:key})"},
             {"contains", "HashTable.contains(key) -> Bool — O(1) avg", "contains(${0:key})"},
             {"remove", "HashTable.remove(key) — O(1) avg", "remove(${0:key})"},
             {"size", "HashTable.size() -> Int — O(1)", "size()"},
             {"is_empty", "HashTable.is_empty() -> Bool — O(1)", "is_empty()"},
             {"keys", "HashTable.keys() -> Array — O(n)", "keys()"},
             {"values", "HashTable.values() -> Array — O(n)", "values()"},
             {"clear", "HashTable.clear() — O(n)", "clear()"},
         }},
        {"File",
         {
             {"read", "File.read() -> Str | NONE", "read()"},
             {"read_line", "File.read_line() -> Str | NONE", "read_line()"},
             {"read_all", "File.read_all() -> Str", "read_all()"},
             {"read_lines", "File.read_lines() -> Array", "read_lines()"},
             {"write", "File.write(text) -> Int", "write(${0:text})"},
             {"write_line", "File.write_line(text) -> Int", "write_line(${0:text})"},
             {"eof", "File.eof() -> Bool", "eof()"},
             {"is_open", "File.is_open() -> Bool", "is_open()"},
             {"close", "File.close()", "close()"},
         }},
    };
    return TABLE;
}

std::string receiver_before_dot(const std::vector<std::string>& lines, int line, int character) {
    if (line < 0 || line >= static_cast<int>(lines.size())) return "";
    const std::string& text = lines[static_cast<std::size_t>(line)];
    int pos = std::clamp(character, 0, static_cast<int>(text.size()));
    while (pos > 0 &&
           (std::isalnum(static_cast<unsigned char>(text[static_cast<std::size_t>(pos - 1)])) ||
            text[static_cast<std::size_t>(pos - 1)] == '_')) {
        --pos;
    }
    if (pos <= 0 || text[static_cast<std::size_t>(pos - 1)] != '.') return "";
    int end = pos - 1;
    int start = end;
    while (start > 0 &&
           (std::isalnum(static_cast<unsigned char>(text[static_cast<std::size_t>(start - 1)])) ||
            text[static_cast<std::size_t>(start - 1)] == '_')) {
        --start;
    }
    return text.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
}

std::string completion_items_for(const DocumentModel* doc, int line, int character) {
    struct Item {
        std::string label;
        int kind;
        std::string detail;
        std::string insert_text;
    };
    std::vector<Item> items;
    std::set<std::string> seen;
    auto push_item = [&](const std::string& label, int kind, const std::string& detail,
                         const std::string& insert_text) {
        if (seen.insert(label + ":" + detail).second) {
            items.push_back({label, kind, detail, insert_text});
        }
    };

    // Context-aware member completion after `receiver.`!
    if (doc != nullptr) {
        std::string recv = receiver_before_dot(doc->lines, line, character);
        if (!recv.empty()) {
            std::string rtype;
            auto it = doc->inferred_var_types.find(recv);
            if (it != doc->inferred_var_types.end()) {
                rtype = it->second;
            } else if (recv == "self") {
                // Find enclosing Struct if cursor is inside a Struct block
                for (const auto& [sname, sc] : doc->structs) {
                    if (sc.uri == doc->uri && sc.line <= line) {
                        rtype = sname;
                    }
                }
            }

            if (!rtype.empty() && doc->structs.count(rtype)) {
                const auto& sc = doc->structs.at(rtype);
                for (const auto& f : sc.fields) {
                    push_item(f.name, 5, f.detail, f.name);
                }
                for (const auto& m : sc.methods) {
                    if (m.name == "constructor" || m.name == "destructor") continue;
                    std::string snip = m.name + "(";
                    for (std::size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0) snip += ", ";
                        snip += "${" + std::to_string(i + 1) + ":" + m.params[i] + "}";
                    }
                    snip += ")";
                    push_item(m.name, 2, m.detail, snip);
                }
            } else if (!rtype.empty() && builtin_type_methods().count(rtype)) {
                for (const auto& bm : builtin_type_methods().at(rtype)) {
                    push_item(bm.label, 2, bm.detail, bm.snippet);
                }
            } else {
                // Unknown receiver type: offer all known struct fields/methods + builtin container
                // methods
                for (const auto& [tname, methods] : builtin_type_methods()) {
                    (void)tname;
                    for (const auto& bm : methods) {
                        push_item(bm.label, 2, bm.detail, bm.snippet);
                    }
                }
                if (doc != nullptr) {
                    for (const auto& [sname, sc] : doc->structs) {
                        (void)sname;
                        for (const auto& m : sc.methods) {
                            if (m.name == "constructor" || m.name == "destructor") continue;
                            push_item(m.name, 2, m.detail, m.name + "(${0})");
                        }
                    }
                }
            }

            std::string out = "[";
            for (std::size_t i = 0; i < items.size(); ++i) {
                if (i) out += ",";
                out += "{\"label\":\"" + json_escape(items[i].label) +
                       "\",\"kind\":" + std::to_string(items[i].kind) + ",\"detail\":\"" +
                       json_escape(items[i].detail) +
                       "\",\"insertTextFormat\":2,\"insertText\":\"" +
                       json_escape(items[i].insert_text) + "\"}";
            }
            out += "]";
            return out;
        }
    }

    // Top-level / general completion: keywords, builtins, standard libraries, and user symbols!
    push_item("Algorithm", 14, "Define an algorithm", "Algorithm ${1:name}(${2:args}):\n    ${0}");
    push_item("Struct", 14, "Define a struct", "Struct ${1:Name}:\n    ${0}");
    push_item("if", 14, "Conditional block", "if ${1:condition} then\n    ${0}");
    push_item("else", 14, "Else branch", "else\n    ${0}");
    push_item("for", 14, "Range for loop", "for ${1:i} <- ${2:1} to ${3:n} do\n    ${0}");
    push_item("for in", 14, "Container foreach loop", "for ${1:item} in ${2:items} do\n    ${0}");
    push_item("while", 14, "While loop", "while ${1:condition} do\n    ${0}");
    push_item("repeat", 14, "Repeat-until loop", "repeat\n    ${1}\nuntil ${0:condition}");
    push_item("return", 14, "Return from algorithm", "return ${0:value}");
    push_item("break", 14, "Exit nearest loop", "break");
    push_item("continue", 14, "Next loop iteration", "continue");
    push_item("in", 14, "Containment check / foreach", "in ");
    push_item("import dsa", 9, "Import Data Structures stdlib", "import dsa");
    push_item("import algo", 9, "Import Algorithms stdlib", "import algo");
    push_item("import graph", 9, "Import Graph Algorithms stdlib", "import graph");
    push_item("import math", 9, "Import Number Theory & Math stdlib", "import math");
    push_item("true", 12, "Boolean true (1)", "true");
    push_item("false", 12, "Boolean false (0)", "false");
    push_item("none", 12, "Null / none constant", "none");

    // Builtin functions
    push_item("print", 3, "print(values...) — Write to stdout", "print(${0:value})");
    push_item("read", 3, "read() -> Str — Read whitespace token", "read()");
    push_item("read_line", 3, "read_line() -> Str — Read full line", "read_line()");
    push_item("open", 3, "open(path, [mode]) -> File", "open(${1:\"file.txt\"}, ${0:\"r\"})");
    push_item("HashTable", 7, "HashTable() — O(1) key-value hash map", "HashTable()");
    push_item("int", 3, "int(v) -> Int", "int(${0:value})");
    push_item("float", 3, "float(v) -> Float", "float(${0:value})");
    push_item("string", 3, "string(v) -> Str", "string(${0:value})");
    push_item("abs", 3, "abs(x) -> Int | Float", "abs(${0:x})");
    push_item("min", 3, "min(a, b, ...) or min(array)", "min(${1:a}, ${0:b})");
    push_item("max", 3, "max(a, b, ...) or max(array)", "max(${1:a}, ${0:b})");
    push_item("len", 3, "len(container) -> Int", "len(${0:x})");
    push_item("ord", 3, "ord(char) -> Int ASCII code", "ord(${0:ch})");
    push_item("chr", 3, "chr(code) -> Str 1-char string", "chr(${0:code})");
    push_item("sqrt", 3, "sqrt(x) -> Float", "sqrt(${0:x})");
    push_item("type", 3, "type(x) -> Str type name", "type(${0:x})");

    // Dynamic user & imported symbols!
    if (doc != nullptr) {
        for (const auto& [aname, sym] : doc->algos) {
            if (aname.find("::") != std::string::npos) continue;
            std::string snip = aname + "(";
            for (std::size_t i = 0; i < sym.params.size(); ++i) {
                if (i > 0) snip += ", ";
                snip += "${" + std::to_string(i + 1) + ":" + sym.params[i] + "}";
            }
            snip += ")";
            push_item(aname, 3, sym.detail, snip);
        }
        for (const auto& [sname, sc] : doc->structs) {
            std::string snip = sname + "(";
            for (const auto& m : sc.methods) {
                if (m.name == "constructor") {
                    for (std::size_t i = 0; i < m.params.size(); ++i) {
                        if (i > 0) snip += ", ";
                        snip += "${" + std::to_string(i + 1) + ":" + m.params[i] + "}";
                    }
                    break;
                }
            }
            snip += ")";
            push_item(sname, 7, "Struct " + sname, snip);
        }
        for (const auto& [vname, vsym] : doc->variables) {
            push_item(vname, 6, vsym.detail, vname);
        }
    }

    std::string out = "[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i) out += ",";
        out += "{\"label\":\"" + json_escape(items[i].label) +
               "\",\"kind\":" + std::to_string(items[i].kind) + ",\"detail\":\"" +
               json_escape(items[i].detail) + "\",\"insertTextFormat\":2,\"insertText\":\"" +
               json_escape(items[i].insert_text) + "\"}";
    }
    out += "]";
    return out;
}

std::string word_at(const std::vector<std::string>& lines, int target_line, int target_character) {
    if (target_line < 0 || target_line >= static_cast<int>(lines.size())) return "";
    const std::string& line = lines[static_cast<std::size_t>(target_line)];
    int character = std::clamp(target_character, 0, static_cast<int>(line.size()));
    int start = character;
    while (start > 0 &&
           (std::isalnum(static_cast<unsigned char>(line[static_cast<std::size_t>(start - 1)])) ||
            line[static_cast<std::size_t>(start - 1)] == '_')) {
        --start;
    }
    int end = character;
    while (end < static_cast<int>(line.size()) &&
           (std::isalnum(static_cast<unsigned char>(line[static_cast<std::size_t>(end)])) ||
            line[static_cast<std::size_t>(end)] == '_')) {
        ++end;
    }
    return line.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
}

std::optional<std::string> static_hover_for(const std::string& word) {
    static const std::map<std::string, std::string> DOCS{
        {"Algorithm", "Defines a reusable algorithm: `Algorithm name(a, b):`."},
        {"Struct", "Defines a custom data structure with fields and methods."},
        {"if", "Conditional expression: `if cond then ... else ...`."},
        {"for", "Range or container loop: `for i <- 1 to n do` or `for x in items do`."},
        {"in", "Containment check (`x in container`) or foreach loop (`for x in items do`)."},
        {"while", "Executes block while condition evaluates to `true` (`1`)."},
        {"repeat", "Executes block at least once until trailing condition becomes `true`."},
        {"print", "`print(values...)` — Writes space-separated values to stdout. **Time**: `O(1)`"},
        {"read", "`read() -> Str` — Reads next whitespace-delimited token from stdin."},
        {"read_line", "`read_line() -> Str` — Reads an entire line from stdin."},
        {"open",
         "`open(path, [mode]) -> File` — Opens a file (`\"r\"`, `\"w\"`, `\"a\"`, `\"rw\"`). "
         "Methods: `read()`, `read_line()`, `read_all()`, `read_lines()`, `write(s)`, "
         "`write_line(s)`, `eof()`, `close()`."},
        {"HashTable",
         "`HashTable()` — Mutable key-value hash table (**O(1)** average `get`, `set`, "
         "`contains`, `remove`; also supports `table[key]` indexing)."},
        {"int", "`int(v) -> Int` — Converts string or float to 64-bit integer."},
        {"float", "`float(v) -> Float` — Converts string or integer to 64-bit float."},
        {"string", "`string(v) -> Str` — Formats value as string."},
        {"abs", "`abs(x)` — Numeric absolute value. **Time**: `O(1)`"},
        {"min", "`min(a, b, ...)` or `min(array)` — Minimum value."},
        {"max", "`max(a, b, ...)` or `max(array)` — Maximum value."},
        {"len",
         "`len(x) -> Int` — Element count of `Array`, `Str`, or `HashTable`. **Time**: `O(1)`"},
        {"ord", "`ord(ch) -> Int` — ASCII byte value of character. **Time**: `O(1)`"},
        {"chr",
         "`chr(code) -> Str` — 1-character string from ASCII code `0..255`. **Time**: `O(1)`"},
        {"sqrt", "`sqrt(x) -> Float` — Square root. **Time**: `O(1)`"},
        {"type", "`type(x) -> Str` — Runtime type or Struct name of `x`. **Time**: `O(1)`"},
        {"sort", "`arr.sort()` — In-place ascending sort (**O(n log n)**)."},
        {"slice", "`arr.slice(l, r)` / `str.slice(l, r)` — 1-based inclusive slice (**O(n)**)."},
    };
    auto it = DOCS.find(word);
    if (it == DOCS.end()) return std::nullopt;
    return it->second;
}

std::optional<std::string> hover_for_doc(const DocumentModel& doc, int line, int character) {
    std::string word = word_at(doc.lines, line, character);
    if (word.empty()) return std::nullopt;

    // Check complexity report first for rich algorithmic hover!
    for (const auto& alg : doc.complexity.algorithms) {
        std::string short_n = alg.name;
        auto sep = short_n.find("::");
        if (sep != std::string::npos) short_n = short_n.substr(sep + 2);
        if (alg.name == word || short_n == word) {
            std::ostringstream md;
            md << "```pseudo\nAlgorithm " << alg.name << "(";
            for (std::size_t i = 0; i < alg.params.size(); ++i) {
                if (i) md << ", ";
                md << alg.params[i];
            }
            md << ")\n```\n\n";
            md << "- **Worst Time**: `" << alg.worst_time.to_big_o() << "`  |  **Best**: `"
               << alg.best_time.to_omega() << "`";
            if (alg.has_amortized_note) {
                md << "  |  **Amortized**: `" << alg.amortized_time.to_big_o() << "`";
            }
            md << "\n- **Space**: `" << alg.total_space.to_big_o() << "` *(Aux `"
               << alg.aux_space.to_big_o() << "`, Stack `" << alg.stack_space.to_big_o() << "`)*\n";
            if (alg.is_recursive) {
                md << "- **Recurrence**: `" << alg.recurrence << "`\n";
            }
            md << "- **Analysis**: " << alg.derivation;
            return md.str();
        }
    }

    if (doc.structs.count(word)) {
        const auto& sc = doc.structs.at(word);
        std::ostringstream md;
        md << "```pseudo\nStruct " << sc.name << "\n```\n";
        if (!sc.fields.empty()) {
            md << "\n**Fields**: ";
            for (std::size_t i = 0; i < sc.fields.size(); ++i) {
                if (i) md << ", ";
                md << "`" << sc.fields[i].name << "`";
            }
            md << "\n";
        }
        if (!sc.methods.empty()) {
            md << "\n**Methods**: ";
            for (std::size_t i = 0; i < sc.methods.size(); ++i) {
                if (i) md << ", ";
                md << "`" << sc.methods[i].name << "()`";
            }
        }
        return md.str();
    }

    if (doc.algos.count(word)) {
        const auto& sym = doc.algos.at(word);
        return "```pseudo\n" + sym.detail + "\n```";
    }

    if (doc.variables.count(word)) {
        return "```pseudo\n" + doc.variables.at(word).detail + "\n```";
    }

    return static_hover_for(word);
}

std::string definition_for_doc(const DocumentModel& doc, int line, int character) {
    // Check if cursor is on an `import <module>` line!
    for (const auto& [imp_line, imp_path] : doc.resolved_imports) {
        if (imp_line == line) {
            return "{\"uri\":\"" + json_escape(path_to_uri(imp_path)) +
                   "\",\"range\":" + range_json(0, 0, 0, 0) + "}";
        }
    }

    std::string word = word_at(doc.lines, line, character);
    if (word.empty()) return "null";

    // Check `recv.method` first!
    std::string recv = receiver_before_dot(doc.lines, line, character);
    if (!recv.empty()) {
        std::string rtype;
        auto it = doc.inferred_var_types.find(recv);
        if (it != doc.inferred_var_types.end()) rtype = it->second;
        if (!rtype.empty() && doc.structs.count(rtype)) {
            const auto& sc = doc.structs.at(rtype);
            for (const auto& f : sc.fields) {
                if (f.name == word) {
                    return "{\"uri\":\"" + json_escape(f.uri) + "\",\"range\":" +
                           range_json(f.line, f.col, f.line,
                                      f.col + static_cast<int>(f.name.size())) +
                           "}";
                }
            }
            for (const auto& m : sc.methods) {
                if (m.name == word) {
                    return "{\"uri\":\"" + json_escape(m.uri) + "\",\"range\":" +
                           range_json(m.line, m.col, m.line,
                                      m.col + static_cast<int>(m.name.size())) +
                           "}";
                }
            }
        }
    }

    if (doc.algos.count(word)) {
        const auto& s = doc.algos.at(word);
        return "{\"uri\":\"" + json_escape(s.uri) + "\",\"range\":" +
               range_json(s.line, s.col, s.line, s.col + static_cast<int>(s.name.size())) + "}";
    }
    if (doc.structs.count(word)) {
        const auto& s = doc.structs.at(word);
        return "{\"uri\":\"" + json_escape(s.uri) + "\",\"range\":" +
               range_json(s.line, s.col, s.line, s.col + static_cast<int>(s.name.size())) + "}";
    }
    if (doc.variables.count(word)) {
        const auto& s = doc.variables.at(word);
        return "{\"uri\":\"" + json_escape(s.uri) + "\",\"range\":" +
               range_json(s.line, s.col, s.line, s.col + static_cast<int>(s.name.size())) + "}";
    }
    return "null";
}

std::string document_symbols_json(const DocumentModel& doc) {
    std::vector<std::string> entries;
    for (const auto& [sname, sc] : doc.structs) {
        if (sc.uri != doc.uri) continue;
        std::string r =
            range_json(sc.line, sc.col, sc.line, sc.col + static_cast<int>(sname.size()));
        std::string children = "[";
        bool first = true;
        for (const auto& f : sc.fields) {
            if (!first) children += ",";
            first = false;
            std::string fr =
                range_json(f.line, f.col, f.line, f.col + static_cast<int>(f.name.size()));
            children += "{\"name\":\"" + json_escape(f.name) + "\",\"kind\":8,\"range\":" + fr +
                        ",\"selectionRange\":" + fr + "}";
        }
        for (const auto& m : sc.methods) {
            if (m.uri != doc.uri) continue;
            if (!first) children += ",";
            first = false;
            std::string mr =
                range_json(m.line, m.col, m.line, m.col + static_cast<int>(m.name.size()));
            children += "{\"name\":\"" + json_escape(m.name) + "\",\"kind\":6,\"range\":" + mr +
                        ",\"selectionRange\":" + mr + "}";
        }
        children += "]";
        entries.push_back("{\"name\":\"" + json_escape(sname) + "\",\"kind\":23,\"range\":" + r +
                          ",\"selectionRange\":" + r + ",\"children\":" + children + "}");
    }

    for (const auto& [aname, sym] : doc.algos) {
        if (sym.uri != doc.uri || !sym.struct_name.empty()) continue;
        std::string r =
            range_json(sym.line, sym.col, sym.line, sym.col + static_cast<int>(aname.size()));
        entries.push_back("{\"name\":\"" + json_escape(aname) + "\",\"detail\":\"" +
                          json_escape(sym.detail) + "\",\"kind\":12,\"range\":" + r +
                          ",\"selectionRange\":" + r + "}");
    }

    std::string out = "[";
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i) out += ",";
        out += entries[i];
    }
    out += "]";
    return out;
}

std::string code_lenses_json(const DocumentModel& doc) {
    std::vector<std::string> lenses;
    for (const auto& alg : doc.complexity.algorithms) {
        int line = std::max(0, alg.line - 1);
        std::string title = "Time: " + alg.worst_time.to_big_o();
        if (alg.has_amortized_note) {
            title += " (amortized " + alg.amortized_time.to_big_o() + ")";
        }
        title += "  |  Space: " + alg.total_space.to_big_o();
        if (alg.is_auto_memoized) {
            title += "  [auto-memoized from " + alg.unmemoized_time.to_big_o() + "]";
        } else if (alg.is_recursive && !alg.recurrence.empty()) {
            title += "  [" + alg.recurrence + "]";
        }

        lenses.push_back("{\"range\":" + range_json(line, 0, line, 0) +
                         ",\"command\":{\"title\":\"" + json_escape(title) +
                         "\",\"command\":\"pseudocode.analyzeComplexity\",\"arguments\":[\"" +
                         json_escape(doc.file_path) + "\",\"" + json_escape(alg.name) + "\"]}}");
    }

    std::string out = "[";
    for (std::size_t i = 0; i < lenses.size(); ++i) {
        if (i) out += ",";
        out += lenses[i];
    }
    out += "]";
    return out;
}

std::string signature_help_json(const DocumentModel& doc, int line, int character) {
    if (line < 0 || line >= static_cast<int>(doc.lines.size())) return "null";
    const std::string& text = doc.lines[static_cast<std::size_t>(line)];
    int pos = std::clamp(character, 0, static_cast<int>(text.size()));

    int depth = 0;
    int commas = 0;
    int open_paren = -1;
    for (int i = pos - 1; i >= 0; --i) {
        char c = text[static_cast<std::size_t>(i)];
        if (c == ')')
            ++depth;
        else if (c == '(') {
            if (depth == 0) {
                open_paren = i;
                break;
            }
            --depth;
        } else if (c == ',' && depth == 0) {
            ++commas;
        }
    }
    if (open_paren <= 0) return "null";

    std::string callee = word_at(doc.lines, line, open_paren);
    if (callee.empty()) return "null";

    const SymbolDef* target = nullptr;
    if (doc.algos.count(callee)) {
        target = &doc.algos.at(callee);
    } else {
        for (const auto& [k, v] : doc.algos) {
            auto sep = k.find("::");
            if (sep != std::string::npos && k.substr(sep + 2) == callee) {
                target = &v;
                break;
            }
        }
    }
    if (!target) return "null";

    std::string params_json = "[";
    for (std::size_t i = 0; i < target->params.size(); ++i) {
        if (i) params_json += ",";
        params_json += "{\"label\":\"" + json_escape(target->params[i]) + "\"}";
    }
    params_json += "]";

    int active_param =
        target->params.empty() ? 0 : std::min(commas, static_cast<int>(target->params.size()) - 1);
    return "{\"signatures\":[{\"label\":\"" + json_escape(target->detail) +
           "\",\"parameters\":" + params_json +
           "}],\"activeSignature\":0,\"activeParameter\":" + std::to_string(active_param) + "}";
}

std::optional<std::string> read_message() {
    std::string line;
    std::size_t content_length = 0;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) break;
        std::string prefix = "Content-Length:";
        if (line.rfind(prefix, 0) == 0) {
            content_length = static_cast<std::size_t>(std::stoul(line.substr(prefix.size())));
        }
    }
    if (content_length == 0 || std::cin.eof()) return std::nullopt;
    std::string content(content_length, '\0');
    std::cin.read(content.data(), static_cast<std::streamsize>(content_length));
    if (std::cin.gcount() != static_cast<std::streamsize>(content_length)) return std::nullopt;
    return content;
}

}  // namespace

int main() {
    std::map<std::string, DocumentModel> documents;
    bool running = true;

    while (running) {
        auto content = read_message();
        if (!content) break;

        Json message;
        try {
            message = JsonParser(*content).parse();
        } catch (const std::exception& ex) {
            std::cerr << "pseudo-lsp: failed to parse JSON-RPC message: " << ex.what() << "\n";
            continue;
        }

        const Json* id = get(message, "id");
        const Json* method_json = get(message, "method");
        std::string method = method_json && method_json->string() ? *method_json->string() : "";

        if (method == "initialize") {
            std::string result =
                "{\"capabilities\":{"
                "\"textDocumentSync\":1,"
                "\"completionProvider\":{\"triggerCharacters\":[\".\",\"(\"]},"
                "\"hoverProvider\":true,"
                "\"definitionProvider\":true,"
                "\"documentSymbolProvider\":true,"
                "\"codeLensProvider\":{\"resolveProvider\":false},"
                "\"signatureHelpProvider\":{\"triggerCharacters\":[\"(\",\",\"]}"
                "}}";
            if (id) send_response(*id, result);
        } else if (method == "initialized") {
            continue;
        } else if (method == "shutdown") {
            if (id) send_response(*id, "null");
        } else if (method == "exit") {
            running = false;
        } else if (method == "textDocument/didOpen") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* text = at_path(message, {"params", "textDocument", "text"});
            if (uri && text && uri->string() && text->string()) {
                DocumentModel model;
                std::string diag =
                    build_model_and_diagnostics(*uri->string(), *text->string(), model);
                documents[*uri->string()] = std::move(model);
                send_json(diag);
            }
        } else if (method == "textDocument/didChange") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* changes = at_path(message, {"params", "contentChanges"});
            if (uri && uri->string() && changes && changes->array() && !changes->array()->empty()) {
                const Json* text = get(changes->array()->front(), "text");
                if (text && text->string()) {
                    DocumentModel model;
                    std::string diag =
                        build_model_and_diagnostics(*uri->string(), *text->string(), model);
                    documents[*uri->string()] = std::move(model);
                    send_json(diag);
                }
            }
        } else if (method == "textDocument/didClose") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            if (uri && uri->string()) {
                documents.erase(*uri->string());
                send_json(
                    "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\","
                    "\"params\":{\"uri\":\"" +
                    json_escape(*uri->string()) + "\",\"diagnostics\":[]}}");
            }
        } else if (method == "textDocument/completion") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* line = at_path(message, {"params", "position", "line"});
            const Json* character = at_path(message, {"params", "position", "character"});
            const auto* line_num = line ? std::get_if<double>(&line->value) : nullptr;
            const auto* char_num = character ? std::get_if<double>(&character->value) : nullptr;
            const DocumentModel* doc = (uri && uri->string() && documents.count(*uri->string()))
                                           ? &documents.at(*uri->string())
                                           : nullptr;
            if (id) {
                send_response(*id,
                              completion_items_for(doc, line_num ? static_cast<int>(*line_num) : 0,
                                                   char_num ? static_cast<int>(*char_num) : 0));
            }
        } else if (method == "textDocument/hover") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* line = at_path(message, {"params", "position", "line"});
            const Json* character = at_path(message, {"params", "position", "character"});
            const auto* line_num = line ? std::get_if<double>(&line->value) : nullptr;
            const auto* char_num = character ? std::get_if<double>(&character->value) : nullptr;
            std::string result = "null";
            if (uri && uri->string() && line_num && char_num && documents.count(*uri->string())) {
                if (auto hover =
                        hover_for_doc(documents.at(*uri->string()), static_cast<int>(*line_num),
                                      static_cast<int>(*char_num))) {
                    result = "{\"contents\":{\"kind\":\"markdown\",\"value\":\"" +
                             json_escape(*hover) + "\"}}";
                }
            }
            if (id) send_response(*id, result);
        } else if (method == "textDocument/definition") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* line = at_path(message, {"params", "position", "line"});
            const Json* character = at_path(message, {"params", "position", "character"});
            const auto* line_num = line ? std::get_if<double>(&line->value) : nullptr;
            const auto* char_num = character ? std::get_if<double>(&character->value) : nullptr;
            std::string result = "null";
            if (uri && uri->string() && line_num && char_num && documents.count(*uri->string())) {
                result =
                    definition_for_doc(documents.at(*uri->string()), static_cast<int>(*line_num),
                                       static_cast<int>(*char_num));
            }
            if (id) send_response(*id, result);
        } else if (method == "textDocument/documentSymbol") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            std::string result = "[]";
            if (uri && uri->string() && documents.count(*uri->string())) {
                result = document_symbols_json(documents.at(*uri->string()));
            }
            if (id) send_response(*id, result);
        } else if (method == "textDocument/codeLens") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            std::string result = "[]";
            if (uri && uri->string() && documents.count(*uri->string())) {
                result = code_lenses_json(documents.at(*uri->string()));
            }
            if (id) send_response(*id, result);
        } else if (method == "textDocument/signatureHelp") {
            const Json* uri = at_path(message, {"params", "textDocument", "uri"});
            const Json* line = at_path(message, {"params", "position", "line"});
            const Json* character = at_path(message, {"params", "position", "character"});
            const auto* line_num = line ? std::get_if<double>(&line->value) : nullptr;
            const auto* char_num = character ? std::get_if<double>(&character->value) : nullptr;
            std::string result = "null";
            if (uri && uri->string() && line_num && char_num && documents.count(*uri->string())) {
                result =
                    signature_help_json(documents.at(*uri->string()), static_cast<int>(*line_num),
                                        static_cast<int>(*char_num));
            }
            if (id) send_response(*id, result);
        } else if (id) {
            send_error(*id, -32601, "Method not implemented: " + method);
        }
    }

    return 0;
}

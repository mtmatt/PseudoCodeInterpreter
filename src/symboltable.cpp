/// --------------------
/// SymbolTable
/// --------------------

#include "symboltable.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "color.h"
#include "node.h"
#include "position.h"
#include "token.h"
#include "value.h"

namespace {

std::shared_ptr<Value> make_builtin(const std::string& name,
                                    const std::vector<std::string>& params = {}) {
    TokenList param_tokens;
    param_tokens.reserve(params.size());
    for (const auto& param : params) {
        param_tokens.push_back(
            std::make_shared<TypedToken<std::string>>(TOKEN_STRING, Position(), param));
    }
    return std::make_shared<BuiltinAlgoValue>(
        name, std::make_shared<AlgorithmDefNode>(
                  std::make_shared<TypedToken<std::string>>(TOKEN_STRING, Position(), name),
                  param_tokens));
}

}  // namespace

const std::unordered_map<std::string, std::shared_ptr<Value>>& builtin_algos() {
    static const std::unordered_map<std::string, std::shared_ptr<Value>> TABLE{
        {"print", make_builtin("print", {"s"})},   {"read", make_builtin("read")},
        {"read_line", make_builtin("read_line")},  {"open", make_builtin("open", {"path"})},
        {"clear", make_builtin("clear")},          {"quit", make_builtin("quit")},
        {"int", make_builtin("int", {"n"})},       {"float", make_builtin("float", {"n"})},
        {"string", make_builtin("string", {"s"})}, {"HashTable", make_builtin("HashTable")},
        {"abs", make_builtin("abs", {"x"})},       {"min", make_builtin("min", {"a", "b"})},
        {"max", make_builtin("max", {"a", "b"})},  {"len", make_builtin("len", {"x"})},
        {"ord", make_builtin("ord", {"ch"})},      {"chr", make_builtin("chr", {"code"})},
        {"sqrt", make_builtin("sqrt", {"x"})},     {"type", make_builtin("type", {"x"})},
    };
    return TABLE;
}

std::shared_ptr<Value> SymbolTable::get(const std::string& name) {
    for (const SymbolTable* cur = this; cur != nullptr; cur = cur->parent) {
        auto found = cur->symbols.find(name);
        if (found != cur->symbols.end()) {
            return found->second;
        }
    }
    const auto& builtins = builtin_algos();
    auto builtin_found = builtins.find(name);
    if (builtin_found != builtins.end()) {
        return builtin_found->second;
    }
    return std::make_shared<ErrorValue>(
        VALUE_ERROR,
        Color(0xFF, 0x39, 0x6E).get() + "Identifier: \"" + name + "\" has not defined\n" RESET);
}

void SymbolTable::set(const std::string& name, std::shared_ptr<Value> value) {
    if (value->kind() == ValueKind::VK_INSTANCE) {
        contains_instance = true;
    }
    symbols[name] = std::move(value);
}

void SymbolTable::erase(const std::string& name) { symbols.erase(name); }

void SymbolTable::reset(SymbolTable* new_parent) {
    symbols.clear();
    parent = new_parent;
    contains_instance = false;
}

bool SymbolTable::contains_local(const std::string& name) const {
    return symbols.find(name) != symbols.end();
}

std::shared_ptr<Value> SymbolTable::get_local(const std::string& name) const {
    auto found = symbols.find(name);
    if (found == symbols.end()) {
        return nullptr;
    }
    return found->second;
}

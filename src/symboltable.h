/// --------------------
/// SymbolTable
/// --------------------

#ifndef SYMBOL_H
#define SYMBOL_H

#include <memory>
#include <string>
#include <unordered_map>

#include "value.h"

const std::unordered_map<std::string, std::shared_ptr<Value>>& builtin_algos();

class SymbolTable {
   public:
    explicit SymbolTable(SymbolTable* _parent = nullptr) : parent(_parent) {}
    std::shared_ptr<Value> get(const std::string& name);
    void set(const std::string& name, std::shared_ptr<Value> value);
    void erase(const std::string& name);
    void reset(SymbolTable* new_parent = nullptr);
    bool contains_local(const std::string& name) const;
    std::shared_ptr<Value> get_local(const std::string& name) const;
    const std::unordered_map<std::string, std::shared_ptr<Value>>& get_symbols() const {
        return symbols;
    }
    SymbolTable* get_parent() const { return parent; }
    bool has_instances() const { return contains_instance; }

   protected:
    std::unordered_map<std::string, std::shared_ptr<Value>> symbols;
    SymbolTable* parent;
    bool contains_instance{false};
};

#endif

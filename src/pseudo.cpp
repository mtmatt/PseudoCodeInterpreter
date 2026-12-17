#include "pseudo.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "analysis.h"
#include "color.h"
#include "error.h"
#include "imports.h"
#include "interpreter.h"
#include "jit.h"
#include "lexer.h"
#include "node.h"
#include "parser.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

/// --------------------
/// Value Singletons & Fast Factories
/// --------------------

namespace {
constexpr int64_t SMALL_INT_MIN = -128;
constexpr int64_t SMALL_INT_MAX = 4096;
constexpr std::size_t SMALL_INT_COUNT = static_cast<std::size_t>(SMALL_INT_MAX - SMALL_INT_MIN + 1);
}  // namespace

const std::shared_ptr<Value>& none_value() {
    static const std::shared_ptr<Value> NONE_SINGLETON =
        std::make_shared<Value>(VALUE_NONE, ValueKind::VK_NONE);
    return NONE_SINGLETON;
}

std::shared_ptr<Value> make_int_value(int64_t v) {
    if (v >= SMALL_INT_MIN && v <= SMALL_INT_MAX) {
        static const auto SMALL_INTS = []() {
            std::array<std::shared_ptr<Value>, SMALL_INT_COUNT> table{};
            for (int64_t cur = SMALL_INT_MIN; cur <= SMALL_INT_MAX; ++cur) {
                table[static_cast<std::size_t>(cur - SMALL_INT_MIN)] =
                    std::make_shared<TypedValue<int64_t>>(VALUE_INT, ValueKind::VK_INT, cur);
            }
            return table;
        }();
        return SMALL_INTS[static_cast<std::size_t>(v - SMALL_INT_MIN)];
    }
    return std::make_shared<TypedValue<int64_t>>(VALUE_INT, ValueKind::VK_INT, v);
}

std::shared_ptr<Value> Value::execute(const NodeList&, SymbolTable*) { return none_value(); }

std::ostream& operator<<(std::ostream& out, Value& number) {
    out << number.get_num();
    return out;
}

int64_t Value::as_int() { return std::stoll(get_num()); }

double Value::as_double() { return std::stod(get_num()); }

std::string Value::as_string() { return get_num(); }

bool Value::is_one() { return std::stoll(get_num()) == 1; }

template <typename T>
std::string TypedValue<T>::get_num() {
    if constexpr (std::is_same_v<T, int64_t>) {
        return std::to_string(value);
    } else if constexpr (std::is_same_v<T, double>) {
        std::ostringstream ss;
        ss << value;
        return ss.str();
    } else {
        return value;
    }
}

template <typename T>
int64_t TypedValue<T>::as_int() {
    if constexpr (std::is_same_v<T, int64_t>) {
        return value;
    } else if constexpr (std::is_same_v<T, double>) {
        return static_cast<int64_t>(value);
    } else {
        return std::stoll(value);
    }
}

template <typename T>
double TypedValue<T>::as_double() {
    if constexpr (std::is_same_v<T, double>) {
        return value;
    } else if constexpr (std::is_same_v<T, int64_t>) {
        return static_cast<double>(value);
    } else {
        return std::stod(value);
    }
}

template <typename T>
std::string TypedValue<T>::as_string() {
    if constexpr (std::is_same_v<T, std::string>) {
        return value;
    } else {
        return get_num();
    }
}

template <typename T>
bool TypedValue<T>::is_one() {
    if constexpr (std::is_same_v<T, int64_t>) {
        return value == 1;
    } else if constexpr (std::is_same_v<T, double>) {
        return value == 1.0;
    } else {
        return std::stoll(value) == 1;
    }
}

template <typename T>
bool TypedValue<T>::append_string(const std::string& suffix) {
    if constexpr (std::is_same_v<T, std::string>) {
        value += suffix;
        return true;
    }
    return false;
}

template <typename T>
std::string TypedValue<T>::repr() {
    if (type == VALUE_FLOAT || type == VALUE_INT) {
        return get_num();
    }
    if constexpr (std::is_same_v<T, std::string>) {
        if (type == VALUE_STRING) {
            std::string ret;
            ret.reserve(value.size() + 2);
            ret += '\"';
            for (char ch : value) {
                auto found = REVERSE_ESCAPE_CHAR.find(ch);
                if (found != REVERSE_ESCAPE_CHAR.end()) {
                    ret += '\\';
                    ret += found->second;
                } else {
                    ret += ch;
                }
            }
            ret += '\"';
            return ret;
        }
    }
    return get_num();
}

/// --------------------
/// ArrayValue (Unboxed i64 + Boxed Hybrid)
/// --------------------

ArrayValue::ArrayValue(ValueList _value) : Value(VALUE_ARRAY, ValueKind::VK_ARRAY) {
    bool can_unbox = true;
    for (const auto& elem : _value) {
        if (elem->kind() != ValueKind::VK_INT && elem->kind() != ValueKind::VK_NONE) {
            can_unbox = false;
            break;
        }
    }
    if (can_unbox) {
        unboxed_i64 = true;
        i64_data.resize(_value.size());
        i64_defined.resize(_value.size());
        for (std::size_t i = 0; i < _value.size(); ++i) {
            if (_value[i]->kind() == ValueKind::VK_INT) {
                i64_data[i] = _value[i]->as_int();
                i64_defined[i] = 1;
            } else {
                i64_data[i] = 0;
                i64_defined[i] = 0;
            }
        }
    } else {
        unboxed_i64 = false;
        value = std::move(_value);
    }
}

void ArrayValue::ensure_boxed() {
    if (!unboxed_i64) return;
    value.resize(i64_data.size());
    for (std::size_t i = 0; i < i64_data.size(); ++i) {
        value[i] = i64_defined[i] != 0 ? make_int_value(i64_data[i]) : std::make_shared<Value>();
    }
    i64_data.clear();
    i64_data.shrink_to_fit();
    i64_defined.clear();
    i64_defined.shrink_to_fit();
    unboxed_i64 = false;
}

std::string ArrayValue::get_num() {
    std::ostringstream ss;
    ss << "{";
    if (unboxed_i64) {
        for (std::size_t i = 0; i < i64_data.size(); ++i) {
            if (i > 0) ss << ", ";
            if (i64_defined[i] != 0) {
                ss << i64_data[i];
            } else {
                ss << VALUE_NONE;
            }
        }
    } else {
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (i > 0) ss << ", ";
            ss << value[i]->repr();
        }
    }
    ss << "}";
    return ss.str();
}

std::shared_ptr<Value> ArrayValue::get_at(int p) const {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR,
            "Index out of range, size: " + std::to_string(n) + ", position: " + std::to_string(p));
    }
    auto idx = static_cast<std::size_t>(p - 1);
    if (unboxed_i64) {
        return i64_defined[idx] != 0 ? make_int_value(i64_data[idx]) : none_value();
    }
    return value[idx];
}

std::shared_ptr<Value> ArrayValue::set_at(int p, std::shared_ptr<Value> new_value) {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n) {
        return new_value;
    }
    auto idx = static_cast<std::size_t>(p - 1);
    if (unboxed_i64) {
        if (new_value->kind() == ValueKind::VK_INT) {
            i64_data[idx] = new_value->as_int();
            i64_defined[idx] = 1;
            return new_value;
        }
        if (new_value->kind() == ValueKind::VK_NONE) {
            i64_data[idx] = 0;
            i64_defined[idx] = 0;
            return new_value;
        }
        ensure_boxed();
    }
    value[idx] = new_value;
    return new_value;
}

void ArrayValue::push_i64(int64_t v) {
    if (ExecutionMetrics* m = Interpreter::active_metrics()) {
        ++m->allocations;
    }
    if (unboxed_i64) {
        i64_data.push_back(v);
        i64_defined.push_back(1);
    } else {
        value.push_back(make_int_value(v));
    }
}

bool ArrayValue::try_get_i64(int64_t p, int64_t& out) const {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n) {
        return false;
    }
    auto idx = static_cast<std::size_t>(p - 1);
    if (unboxed_i64) {
        if (i64_defined[idx] == 0) return false;
        out = i64_data[idx];
        return true;
    }
    if (value[idx]->kind() == ValueKind::VK_INT) {
        out = value[idx]->as_int();
        return true;
    }
    return false;
}

bool ArrayValue::set_i64(int64_t p, int64_t v) {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n) {
        return false;
    }
    auto idx = static_cast<std::size_t>(p - 1);
    if (unboxed_i64) {
        i64_data[idx] = v;
        i64_defined[idx] = 1;
        return true;
    }
    value[idx] = make_int_value(v);
    return true;
}

bool ArrayValue::try_pop_i64(int64_t& out) {
    if (empty()) return false;
    if (unboxed_i64) {
        if (i64_defined.back() == 0) return false;
        out = i64_data.back();
        i64_data.pop_back();
        i64_defined.pop_back();
        return true;
    }
    if (value.back()->kind() == ValueKind::VK_INT) {
        out = value.back()->as_int();
        value.pop_back();
        return true;
    }
    return false;
}

void ArrayValue::push_back(std::shared_ptr<Value> new_value) {
    if (ExecutionMetrics* m = Interpreter::active_metrics()) {
        ++m->allocations;
    }
    if (unboxed_i64) {
        if (new_value->kind() == ValueKind::VK_INT) {
            i64_data.push_back(new_value->as_int());
            i64_defined.push_back(1);
            return;
        }
        if (new_value->kind() == ValueKind::VK_NONE) {
            i64_data.push_back(0);
            i64_defined.push_back(0);
            return;
        }
        ensure_boxed();
    }
    value.push_back(std::move(new_value));
}

std::shared_ptr<Value> ArrayValue::insert(int p, std::shared_ptr<Value> new_value) {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n + 1) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR,
            "Index out of range, size: " + std::to_string(n) + ", position: " + std::to_string(p));
    }
    auto offset = static_cast<std::ptrdiff_t>(p - 1);
    if (unboxed_i64) {
        if (new_value->kind() == ValueKind::VK_INT) {
            i64_data.insert(i64_data.begin() + offset, new_value->as_int());
            i64_defined.insert(i64_defined.begin() + offset, 1);
            return new_value;
        }
        if (new_value->kind() == ValueKind::VK_NONE) {
            i64_data.insert(i64_data.begin() + offset, 0);
            i64_defined.insert(i64_defined.begin() + offset, 0);
            return new_value;
        }
        ensure_boxed();
    }
    value.insert(value.begin() + offset, new_value);
    return new_value;
}

std::shared_ptr<Value> ArrayValue::remove(int p) {
    std::size_t n = raw_size();
    if (p < 1 || static_cast<std::size_t>(p) > n) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR,
            "Index out of range, size: " + std::to_string(n) + ", position: " + std::to_string(p));
    }
    auto offset = static_cast<std::ptrdiff_t>(p - 1);
    if (unboxed_i64) {
        auto idx = static_cast<std::size_t>(p - 1);
        std::shared_ptr<Value> ret =
            i64_defined[idx] != 0 ? make_int_value(i64_data[idx]) : none_value();
        i64_data.erase(i64_data.begin() + offset);
        i64_defined.erase(i64_defined.begin() + offset);
        return ret;
    }
    std::shared_ptr<Value> ret = value[static_cast<std::size_t>(p - 1)];
    value.erase(value.begin() + offset);
    return ret;
}

std::shared_ptr<Value> ArrayValue::pop_back() {
    if (empty()) return std::make_shared<ErrorValue>(VALUE_ERROR, "Pop an empty array");
    if (unboxed_i64) {
        bool def = i64_defined.back() != 0;
        int64_t v = i64_data.back();
        i64_data.pop_back();
        i64_defined.pop_back();
        return def ? make_int_value(v) : none_value();
    }
    std::shared_ptr<Value> ret = value.back();
    value.pop_back();
    return ret;
}

std::shared_ptr<Value> ArrayValue::back_value() const {
    if (empty()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "Cannot call back on an empty array\n");
    }
    return get_at(static_cast<int>(raw_size()));
}

std::shared_ptr<Value> ArrayValue::front_value() const {
    if (empty()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "Cannot call front on an empty array\n");
    }
    return get_at(1);
}

std::shared_ptr<Value>& ArrayValue::back() {
    ensure_boxed();
    return value.back();
}

std::shared_ptr<Value>& ArrayValue::operator[](int p) {
    ensure_boxed();
    if (1 <= p && static_cast<std::size_t>(p) <= value.size()) {
        return value[static_cast<std::size_t>(p - 1)];
    }
    error = std::make_shared<ErrorValue>(
        VALUE_ERROR, "Index out of range, size: " + std::to_string(value.size()) +
                         ", position: " + std::to_string(p));
    return error;
}

void ArrayValue::resize(int new_size) {
    if (new_size < 0) return;
    auto target = static_cast<std::size_t>(new_size);
    if (ExecutionMetrics* m = Interpreter::active_metrics()) {
        if (target > raw_size()) {
            m->allocations += static_cast<int64_t>(target - raw_size());
        }
    }
    if (unboxed_i64) {
        i64_data.resize(target, 0);
        i64_defined.resize(target, 0);
        return;
    }
    if (target < value.size()) {
        value.resize(target);
    } else if (target > value.size()) {
        std::size_t old_size = value.size();
        value.resize(target);
        for (std::size_t i = old_size; i < target; ++i) {
            value[i] = none_value();
        }
    }
}

void ArrayValue::clear() {
    value.clear();
    i64_data.clear();
    i64_defined.clear();
    unboxed_i64 = true;
}

void ArrayValue::reverse() {
    if (unboxed_i64) {
        std::reverse(i64_data.begin(), i64_data.end());
        std::reverse(i64_defined.begin(), i64_defined.end());
    } else {
        std::reverse(value.begin(), value.end());
    }
}

void ArrayValue::sort_asc() {
    if (unboxed_i64) {
        bool all_def = true;
        for (uint8_t d : i64_defined) {
            if (d == 0) {
                all_def = false;
                break;
            }
        }
        if (all_def) {
            std::sort(i64_data.begin(), i64_data.end());
            return;
        }
        ensure_boxed();
    }
    std::sort(value.begin(), value.end(),
              [](const std::shared_ptr<Value>& lhs, const std::shared_ptr<Value>& rhs) {
                  if ((lhs->kind() == ValueKind::VK_INT || lhs->kind() == ValueKind::VK_FLOAT) &&
                      (rhs->kind() == ValueKind::VK_INT || rhs->kind() == ValueKind::VK_FLOAT)) {
                      if (lhs->kind() == ValueKind::VK_INT && rhs->kind() == ValueKind::VK_INT) {
                          return lhs->as_int() < rhs->as_int();
                      }
                      return lhs->as_double() < rhs->as_double();
                  }
                  return lhs->as_string() < rhs->as_string();
              });
}

int64_t ArrayValue::index_of_value(const std::shared_ptr<Value>& target) const {
    if (unboxed_i64) {
        if (target->kind() == ValueKind::VK_INT) {
            int64_t tv = target->as_int();
            for (std::size_t i = 0; i < i64_data.size(); ++i) {
                if (i64_defined[i] != 0 && i64_data[i] == tv) {
                    return static_cast<int64_t>(i + 1);
                }
            }
            return 0;
        }
        if (target->kind() == ValueKind::VK_FLOAT) {
            double tv = target->as_double();
            for (std::size_t i = 0; i < i64_data.size(); ++i) {
                if (i64_defined[i] != 0 && static_cast<double>(i64_data[i]) == tv) {
                    return static_cast<int64_t>(i + 1);
                }
            }
            return 0;
        }
        if (target->kind() == ValueKind::VK_NONE) {
            for (std::size_t i = 0; i < i64_defined.size(); ++i) {
                if (i64_defined[i] == 0) return static_cast<int64_t>(i + 1);
            }
        }
        return 0;
    }
    for (std::size_t i = 0; i < value.size(); ++i) {
        std::shared_ptr<Value> eq = (value[i] == target);
        if (eq->as_int() != 0) {
            return static_cast<int64_t>(i + 1);
        }
    }
    return 0;
}

bool ArrayValue::contains_value(const std::shared_ptr<Value>& target) const {
    return index_of_value(target) != 0;
}

std::shared_ptr<ArrayValue> ArrayValue::slice(int start_idx, int end_idx) const {
    int n = static_cast<int>(raw_size());
    auto out = std::make_shared<ArrayValue>();
    if (n == 0 || start_idx > end_idx) return out;
    int s = std::max(1, start_idx);
    int e = std::min(n, end_idx);
    if (s > e) return out;
    for (int i = s; i <= e; ++i) {
        out->push_back(get_at(i));
    }
    return out;
}

/// --------------------
/// HashTableValue & FileValue
/// --------------------

std::string HashTableValue::key_id(std::shared_ptr<Value> key) const {
    ValueKind k = key->kind();
    if (k == ValueKind::VK_ARRAY || k == ValueKind::VK_INSTANCE || k == ValueKind::VK_STRUCT ||
        k == ValueKind::VK_HASH_TABLE || k == ValueKind::VK_ALGO || k == ValueKind::VK_FILE) {
        return key->get_type() +
               ":ptr:" + std::to_string(reinterpret_cast<std::uintptr_t>(key.get()));
    }
    return key->get_type() + ":" + key->repr();
}

std::string HashTableValue::get_num() {
    std::ostringstream ss;
    ss << "{";
    if (!entries.empty()) {
        ss << entries[0].key->repr() << ": " << entries[0].value->repr();
    }
    for (std::size_t i = 1; i < entries.size(); ++i) {
        ss << ", " << entries[i].key->repr() << ": " << entries[i].value->repr();
    }
    ss << "}";
    return ss.str();
}

std::shared_ptr<Value> HashTableValue::get(std::shared_ptr<Value> key) {
    auto found = index.find(key_id(key));
    if (found == index.end()) {
        return none_value();
    }
    return entries[found->second].value;
}

std::shared_ptr<Value> HashTableValue::set(std::shared_ptr<Value> key,
                                           std::shared_ptr<Value> value) {
    std::string id = key_id(key);
    auto found = index.find(id);
    if (found != index.end()) {
        entries[found->second].value = value;
        return value;
    }
    if (ExecutionMetrics* m = Interpreter::active_metrics()) {
        ++m->allocations;
    }
    index[id] = entries.size();
    entries.push_back({std::move(key), value});
    return value;
}

std::shared_ptr<Value> HashTableValue::remove(std::shared_ptr<Value> key) {
    std::string id = key_id(key);
    auto found = index.find(id);
    if (found == index.end()) {
        return none_value();
    }

    std::size_t removed = found->second;
    std::shared_ptr<Value> value = entries[removed].value;
    index.erase(found);
    if (removed != entries.size() - 1) {
        entries[removed] = entries.back();
        index[key_id(entries[removed].key)] = removed;
    }
    entries.pop_back();
    return value;
}

bool HashTableValue::contains(std::shared_ptr<Value> key) const {
    return index.count(key_id(key)) != 0;
}

std::shared_ptr<Value> HashTableValue::size() const {
    return make_int_value(static_cast<int64_t>(entries.size()));
}

ValueList HashTableValue::key_list() const {
    ValueList out;
    out.reserve(entries.size());
    for (const Entry& entry : entries) {
        out.push_back(entry.key);
    }
    return out;
}

std::shared_ptr<Value> HashTableValue::keys() const {
    return std::make_shared<ArrayValue>(key_list());
}

std::shared_ptr<Value> HashTableValue::values() const {
    ValueList out;
    out.reserve(entries.size());
    for (const Entry& entry : entries) {
        out.push_back(entry.value);
    }
    return std::make_shared<ArrayValue>(std::move(out));
}

void HashTableValue::clear() {
    entries.clear();
    index.clear();
}

FileValue::FileValue(std::string _path, std::string _mode)
    : Value(VALUE_FILE, ValueKind::VK_FILE), path(std::move(_path)), mode(std::move(_mode)) {
    std::ios_base::openmode open_mode = std::ios::in;
    if (mode == "r") {
        open_mode = std::ios::in;
    } else if (mode == "w") {
        open_mode = std::ios::out | std::ios::trunc;
    } else if (mode == "a") {
        open_mode = std::ios::out | std::ios::app;
    } else if (mode == "rw" || mode == "r+") {
        open_mode = std::ios::in | std::ios::out;
    }
    stream.open(path, open_mode);
}

FileValue::~FileValue() { close(); }

std::shared_ptr<Value> FileValue::read_token() {
    if (!stream.is_open()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "File is not open: " + path + "\n");
    }
    std::string tok;
    if (!(stream >> tok)) {
        return none_value();
    }
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     std::move(tok));
}

std::shared_ptr<Value> FileValue::read_line() {
    if (!stream.is_open()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "File is not open: " + path + "\n");
    }
    std::string line;
    if (!std::getline(stream, line)) {
        return none_value();
    }
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     std::move(line));
}

std::shared_ptr<Value> FileValue::read_all() {
    if (!stream.is_open()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "File is not open: " + path + "\n");
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     buffer.str());
}

std::shared_ptr<Value> FileValue::read_lines() {
    if (!stream.is_open()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "File is not open: " + path + "\n");
    }
    ValueList lines;
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::make_shared<TypedValue<std::string>>(
            VALUE_STRING, ValueKind::VK_STRING, std::move(line)));
    }
    return std::make_shared<ArrayValue>(std::move(lines));
}

std::shared_ptr<Value> FileValue::write_text(const std::string& text) {
    if (!stream.is_open()) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "File is not open: " + path + "\n");
    }
    stream << text;
    if (!stream) {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "Failed writing to file: " + path + "\n");
    }
    return make_int_value(static_cast<int64_t>(text.size()));
}

void FileValue::close() {
    if (stream.is_open()) {
        stream.flush();
        stream.close();
    }
}

/// --------------------
/// Algorithms, Builtins & Method Dispatch
/// --------------------

std::shared_ptr<Value> BaseAlgoValue::set_args(const NodeList& args, SymbolTable& sym,
                                               Interpreter& interpreter) {
    if (args.size() < arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too few arguments" RESET);
    }
    if (args.size() > arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too many arguments" RESET);
    }

    for (std::size_t i = 0; i < args.size(); ++i) {
        std::shared_ptr<Value> v = interpreter.visit(args[i]);
        if (v->kind() == ValueKind::VK_ERROR) return v;
        sym.set(arg_names[i], std::move(v));
    }
    return none_value();
}

class ScopeCleaner {
   public:
    explicit ScopeCleaner(SymbolTable& _sym) : sym(_sym) {}
    ~ScopeCleaner() {
        if (!sym.has_instances()) {
            return;
        }
        for (const auto& [name, val] : sym.get_symbols()) {
            (void)name;
            if (val->kind() == ValueKind::VK_INSTANCE && val.use_count() == 1) {
                auto* inst = static_cast<InstanceValue*>(val.get());
                std::shared_ptr<Value> self_ptr = val;
                std::shared_ptr<Value> dtor = inst->get_member("destructor", self_ptr);
                if (dtor->kind() == ValueKind::VK_ALGO) {
                    dtor->execute({}, sym.get_parent());
                }
            }
        }
    }

   private:
    SymbolTable& sym;
};

namespace {

struct RecursionDepthGuard {
    ExecutionMetrics* metrics;
    explicit RecursionDepthGuard(ExecutionMetrics* m) : metrics(m) {
        if (metrics != nullptr) {
            ++metrics->algo_calls;
            ++metrics->current_recursion_depth;
            if (metrics->current_recursion_depth > metrics->peak_recursion_depth) {
                metrics->peak_recursion_depth = metrics->current_recursion_depth;
            }
        }
    }
    ~RecursionDepthGuard() {
        if (metrics != nullptr) {
            --metrics->current_recursion_depth;
        }
    }
};

bool is_pure_numeric_node(const std::shared_ptr<Node>& node, const std::string& algo_name,
                          const std::unordered_set<std::string>& arg_names) {
    if (!node) return false;

    std::string type = node->get_type();
    if (type == NODE_VALUE) {
        std::string token_type = node->get_tok()->get_type();
        return token_type == TOKEN_INT || token_type == TOKEN_FLOAT;
    }
    if (type == NODE_VARACCESS) {
        return arg_names.count(node->get_name()) != 0;
    }
    if (type == NODE_BINOP) {
        NodeList child = node->get_child();
        return child.size() == 2 && is_pure_numeric_node(child[0], algo_name, arg_names) &&
               is_pure_numeric_node(child[1], algo_name, arg_names);
    }
    if (type == NODE_UNARYOP) {
        NodeList child = node->get_child();
        return child.size() == 1 && is_pure_numeric_node(child[0], algo_name, arg_names);
    }
    if (type == NODE_RETURN) {
        NodeList child = node->get_child();
        return child.size() == 1 && is_pure_numeric_node(child[0], algo_name, arg_names);
    }
    if (type == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (!is_pure_numeric_node(if_node->get_condition(), algo_name, arg_names)) return false;
        for (const auto& expr : if_node->get_expr()) {
            if (!is_pure_numeric_node(expr, algo_name, arg_names)) return false;
        }
        for (const auto& expr : if_node->get_else()) {
            if (!is_pure_numeric_node(expr, algo_name, arg_names)) return false;
        }
        return true;
    }
    if (type == NODE_ALGOCALL) {
        auto* call_node = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (call_node->get_call()->get_type() != NODE_VARACCESS ||
            call_node->get_name() != algo_name) {
            return false;
        }
        for (const auto& arg : call_node->get_args()) {
            if (!is_pure_numeric_node(arg, algo_name, arg_names)) return false;
        }
        return true;
    }

    return false;
}

bool has_self_call(const std::shared_ptr<Node>& node, const std::string& algo_name) {
    if (!node) return false;

    if (node->get_type() == NODE_ALGOCALL) {
        auto* call_node = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (call_node->get_call()->get_type() == NODE_VARACCESS &&
            call_node->get_name() == algo_name) {
            return true;
        }
        for (const auto& arg : call_node->get_args()) {
            if (has_self_call(arg, algo_name)) return true;
        }
        return false;
    }

    if (node->get_type() == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (has_self_call(if_node->get_condition(), algo_name)) return true;
        for (const auto& expr : if_node->get_expr()) {
            if (has_self_call(expr, algo_name)) return true;
        }
        for (const auto& expr : if_node->get_else()) {
            if (has_self_call(expr, algo_name)) return true;
        }
        return false;
    }

    for (const auto& child : node->get_child()) {
        if (has_self_call(child, algo_name)) return true;
    }
    return false;
}

std::shared_ptr<Node> single_return_numeric_expr(const std::shared_ptr<Node>& node,
                                                 const std::string& algo_name,
                                                 const std::vector<std::string>& args) {
    auto* algo_node = dynamic_cast<AlgorithmDefNode*>(node.get());
    if (!algo_node || algo_node->get_body().size() != 1) return nullptr;

    std::shared_ptr<Node> ret = algo_node->get_body()[0];
    if (ret->get_type() != NODE_RETURN || has_self_call(ret, algo_name)) return nullptr;

    NodeList child = ret->get_child();
    if (child.size() != 1) return nullptr;

    std::unordered_set<std::string> arg_set(args.begin(), args.end());
    if (!is_pure_numeric_node(child[0], algo_name, arg_set)) return nullptr;
    return child[0];
}

std::string numeric_cache_key(const ValueList& values) {
    std::string key;
    for (const auto& value : values) {
        if (value->kind() != ValueKind::VK_INT && value->kind() != ValueKind::VK_FLOAT) return "";
        key += value->get_type();
        key += ':';
        key += value->get_num();
        key += '|';
    }
    return key;
}

}  // namespace

bool is_memoizable_numeric_algo(const std::shared_ptr<Node>& node, const std::string& algo_name,
                                const std::vector<std::string>& args) {
    auto* algo_node = dynamic_cast<AlgorithmDefNode*>(node.get());
    if (!algo_node || args.empty()) return false;

    bool recursive = false;
    std::unordered_set<std::string> arg_set(args.begin(), args.end());
    for (const auto& expr : algo_node->get_body()) {
        if (!is_pure_numeric_node(expr, algo_name, arg_set)) return false;
        recursive = recursive || has_self_call(expr, algo_name);
    }
    return recursive;
}

namespace {
std::unordered_map<std::size_t, std::unordered_map<std::string, std::shared_ptr<Value>>>&
global_algo_memo_results() {
    static std::unordered_map<std::size_t, std::unordered_map<std::string, std::shared_ptr<Value>>>
        memoized_results;
    return memoized_results;
}
}  // namespace

void AlgoValue::clear_memo_caches() { global_algo_memo_results().clear(); }

std::shared_ptr<Value> AlgoValue::execute_evaluated(const ValueList& evaluated_args,
                                                    SymbolTable* parent,
                                                    std::shared_ptr<Value> self_obj) {
    static std::unordered_map<std::size_t, bool> memoizable_by_node;
    auto& memoized_results = global_algo_memo_results();
    static std::unordered_map<std::size_t, JitProgram> single_return_jit;
    static std::unordered_set<std::size_t> single_return_jit_disabled;

    if (evaluated_args.size() < arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too few arguments" RESET);
    }
    if (evaluated_args.size() > arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too many arguments" RESET);
    }

    ExecutionMetrics* metrics = Interpreter::active_metrics();
    RecursionDepthGuard depth_guard(metrics);

    SymbolTable sym(parent);
    ScopeCleaner cleaner(sym);
    if (self_obj) {
        sym.set("self", std::move(self_obj));
    }
    Interpreter interpreter(sym);

    std::size_t node_id = value->get_id();
    bool allow_memo =
        (metrics == nullptr || !metrics->disable_auto_memo) && !sym.contains_local("self");
    if (allow_memo) {
        auto memoizable_found = memoizable_by_node.find(node_id);
        if (memoizable_found == memoizable_by_node.end()) {
            memoizable_found =
                memoizable_by_node
                    .emplace(node_id, is_memoizable_numeric_algo(value, algo_name, arg_names))
                    .first;
        }
        if (memoizable_found->second) {
            std::string cache_key = numeric_cache_key(evaluated_args);
            if (!cache_key.empty()) {
                auto& cache = memoized_results[node_id];
                auto cached = cache.find(cache_key);
                if (cached != cache.end()) {
                    return cached->second;
                }
                for (std::size_t i = 0; i < evaluated_args.size(); ++i) {
                    sym.set(arg_names[i], evaluated_args[i]);
                }
                auto* algo_node = dynamic_cast<AlgorithmDefNode*>(value.get());
                std::shared_ptr<Value> ret = none_value();
                for (const auto& stmt : algo_node->get_body()) {
                    ret = interpreter.visit(stmt);
                    if (ret->kind() == ValueKind::VK_RETURN) {
                        ret = static_cast<ReturnValue*>(ret.get())->get_value();
                        break;
                    }
                    if (ret->kind() == ValueKind::VK_ERROR) {
                        return ret;
                    }
                }
                if (ret->kind() == ValueKind::VK_INT || ret->kind() == ValueKind::VK_FLOAT) {
                    cache[cache_key] = ret;
                }
                return ret;
            }
        }
    }

    for (std::size_t i = 0; i < evaluated_args.size(); ++i) {
        sym.set(arg_names[i], evaluated_args[i]);
    }

    if (metrics == nullptr && !sym.contains_local("self") &&
        !single_return_jit_disabled.count(node_id)) {
        auto compiled = single_return_jit.find(node_id);
        if (compiled == single_return_jit.end()) {
            std::shared_ptr<Node> return_expr =
                single_return_numeric_expr(value, algo_name, arg_names);
            if (return_expr) {
                std::optional<JitProgram> program = ExpressionJit::compile(return_expr);
                if (program) {
                    compiled = single_return_jit.emplace(node_id, std::move(*program)).first;
                } else {
                    single_return_jit_disabled.insert(node_id);
                }
            } else {
                single_return_jit_disabled.insert(node_id);
            }
        }
        if (compiled != single_return_jit.end()) {
            std::optional<std::shared_ptr<Value>> jit_result = compiled->second.execute(sym);
            if (jit_result) {
                return *jit_result;
            }
        }
    }

    auto* algo_node = dynamic_cast<AlgorithmDefNode*>(value.get());
    std::shared_ptr<Value> ret = none_value();
    for (const auto& stmt : algo_node->get_body()) {
        ret = interpreter.visit(stmt);
        if (ret->kind() == ValueKind::VK_ERROR) return ret;
        if (ret->kind() == ValueKind::VK_RETURN) {
            return static_cast<ReturnValue*>(ret.get())->get_value();
        }
    }
    return ret;
}

std::shared_ptr<Value> AlgoValue::execute(const NodeList& args, SymbolTable* parent) {
    if (args.size() < arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too few arguments" RESET);
    }
    if (args.size() > arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too many arguments" RESET);
    }

    SymbolTable arg_eval_sym(parent);
    ScopeCleaner arg_cleaner(arg_eval_sym);
    Interpreter eval_interpreter(arg_eval_sym);
    ValueList evaluated;
    evaluated.reserve(args.size());
    for (const auto& arg : args) {
        std::shared_ptr<Value> v = eval_interpreter.visit(arg);
        if (v->kind() == ValueKind::VK_ERROR) return v;
        evaluated.push_back(std::move(v));
    }
    return execute_evaluated(evaluated, parent, nullptr);
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_evaluated(const ValueList& evaluated_args) {
    if (algo_name == "print") {
        std::string output;
        for (std::size_t i = 0; i < evaluated_args.size(); ++i) {
            if (i > 0) output += " ";
            output += evaluated_args[i]->get_num();
        }
        return execute_print(output);
    }
    if (algo_name == "open") {
        if (evaluated_args.empty() || evaluated_args.size() > 2) {
            return std::make_shared<ErrorValue>(
                VALUE_ERROR, "open expects 1 or 2 arguments: open(path, [mode])\n");
        }
        std::string path = evaluated_args[0]->as_string();
        std::string mode = evaluated_args.size() == 2 ? evaluated_args[1]->as_string() : "r";
        auto file = std::make_shared<FileValue>(path, mode);
        if (!file->is_open()) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "Cannot open file: " + path + "\n");
        }
        return file;
    }
    if (algo_name == "abs") {
        if (evaluated_args.size() != 1) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect one argument for abs\n");
        }
        const auto& v = evaluated_args[0];
        if (v->kind() == ValueKind::VK_FLOAT) {
            return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                        std::abs(v->as_double()));
        }
        if (v->kind() == ValueKind::VK_INT) {
            int64_t x = v->as_int();
            return make_int_value(x < 0 ? -x : x);
        }
        return std::make_shared<ErrorValue>(VALUE_ERROR, "abs expects a numeric argument\n");
    }
    if (algo_name == "min" || algo_name == "max") {
        bool want_min = (algo_name == "min");
        if (evaluated_args.empty()) {
            return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                algo_name + " expects at least one argument\n");
        }
        if (evaluated_args.size() == 1 && evaluated_args[0]->kind() == ValueKind::VK_ARRAY) {
            auto* arr = static_cast<ArrayValue*>(evaluated_args[0].get());
            if (arr->empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    algo_name + "() arg is an empty array\n");
            }
            std::shared_ptr<Value> best = arr->get_at(1);
            for (std::size_t i = 2; i <= arr->raw_size(); ++i) {
                std::shared_ptr<Value> cur = arr->get_at(static_cast<int>(i));
                std::shared_ptr<Value> cmp = want_min ? (cur < best) : (cur > best);
                if (cmp->as_int() != 0) best = cur;
            }
            return best;
        }
        if (evaluated_args.size() < 2) {
            return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                algo_name + " expects two or more arguments\n");
        }
        std::shared_ptr<Value> best = evaluated_args[0];
        for (std::size_t i = 1; i < evaluated_args.size(); ++i) {
            std::shared_ptr<Value> cmp =
                want_min ? (evaluated_args[i] < best) : (evaluated_args[i] > best);
            if (cmp->as_int() != 0) best = evaluated_args[i];
        }
        return best;
    }
    if (algo_name == "len") {
        if (evaluated_args.size() != 1) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect one argument for len\n");
        }
        const auto& v = evaluated_args[0];
        if (v->kind() == ValueKind::VK_ARRAY) {
            return make_int_value(
                static_cast<int64_t>(static_cast<ArrayValue*>(v.get())->raw_size()));
        }
        if (v->kind() == ValueKind::VK_STRING) {
            return make_int_value(static_cast<int64_t>(v->as_string().size()));
        }
        if (v->kind() == ValueKind::VK_HASH_TABLE) {
            return static_cast<HashTableValue*>(v.get())->size();
        }
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "len expects an Array, Str, or HashTable\n");
    }
    if (algo_name == "ord") {
        if (evaluated_args.size() != 1 || evaluated_args[0]->kind() != ValueKind::VK_STRING) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "ord expects a non-empty string\n");
        }
        std::string s = evaluated_args[0]->as_string();
        if (s.empty()) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "ord expects a non-empty string\n");
        }
        return make_int_value(static_cast<int64_t>(static_cast<unsigned char>(s[0])));
    }
    if (algo_name == "chr") {
        if (evaluated_args.size() != 1 || evaluated_args[0]->kind() != ValueKind::VK_INT) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "chr expects an integer code\n");
        }
        int64_t code = evaluated_args[0]->as_int();
        if (code < 0 || code > 255) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "chr code out of range 0..255\n");
        }
        return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                         std::string(1, static_cast<char>(code)));
    }
    if (algo_name == "sqrt") {
        if (evaluated_args.size() != 1) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "sqrt expects one numeric argument\n");
        }
        double x = evaluated_args[0]->as_double();
        if (x < 0.0) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "sqrt of negative number\n");
        }
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT, std::sqrt(x));
    }
    if (algo_name == "type") {
        if (evaluated_args.size() != 1) {
            return std::make_shared<ErrorValue>(VALUE_ERROR, "type expects one argument\n");
        }
        const auto& v = evaluated_args[0];
        if (v->kind() == ValueKind::VK_INSTANCE) {
            return std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING,
                static_cast<InstanceValue*>(v.get())->struct_def->name);
        }
        return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                         v->get_type());
    }

    if (evaluated_args.size() < arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too few arguments" RESET);
    }
    if (evaluated_args.size() > arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too many arguments" RESET);
    }

    if (algo_name == "read") return execute_read();
    if (algo_name == "read_line") return execute_read_line();
    if (algo_name == "clear") return execute_clear();
    if (algo_name == "quit") std::exit(0);
    if (algo_name == "int") {
        if (evaluated_args[0]->kind() == ValueKind::VK_INT) return evaluated_args[0];
        if (evaluated_args[0]->kind() == ValueKind::VK_FLOAT) {
            return make_int_value(evaluated_args[0]->as_int());
        }
        return execute_int(evaluated_args[0]->get_num());
    }
    if (algo_name == "float") {
        if (evaluated_args[0]->kind() == ValueKind::VK_FLOAT) return evaluated_args[0];
        if (evaluated_args[0]->kind() == ValueKind::VK_INT) {
            return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                        evaluated_args[0]->as_double());
        }
        return execute_float(evaluated_args[0]->get_num());
    }
    if (algo_name == "string") return execute_string(evaluated_args[0]->get_num());
    if (algo_name == "HashTable") {
        if (ExecutionMetrics* m = Interpreter::active_metrics()) {
            ++m->allocations;
        }
        return std::make_shared<HashTableValue>();
    }
    return none_value();
}

std::shared_ptr<Value> BuiltinAlgoValue::execute(const NodeList& args, SymbolTable* parent) {
    SymbolTable sym(parent);
    ScopeCleaner cleaner(sym);
    Interpreter interpreter(sym);
    ValueList evaluated;
    evaluated.reserve(args.size());
    for (const auto& arg : args) {
        std::shared_ptr<Value> v = interpreter.visit(arg);
        if (v->kind() == ValueKind::VK_ERROR) return v;
        evaluated.push_back(std::move(v));
    }
    return execute_evaluated(evaluated);
}

std::shared_ptr<Value> dispatch_builtin_method(const std::shared_ptr<Value>& receiver,
                                               const std::string& method_name,
                                               const ValueList& args) {
    if (receiver->kind() == ValueKind::VK_ARRAY) {
        auto* arr_obj = static_cast<ArrayValue*>(receiver.get());
        if (method_name == "push" || method_name == "push_back") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "Expect one argument for " + method_name + "\n");
            }
            arr_obj->push_back(args[0]);
            return args[0];
        }
        if (method_name == "pop" || method_name == "pop_back") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "Expect zero argument for " + method_name + "\n");
            }
            if (arr_obj->empty()) {
                std::cout << "Cannot " << method_name << " from an empty array\n";
                return none_value();
            }
            return arr_obj->pop_back();
        }
        if (method_name == "resize") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for resize\n");
            }
            if (args[0]->kind() != ValueKind::VK_INT) {
                std::cout << "Argument for resize must be an integer\n";
                return none_value();
            }
            int64_t new_size = args[0]->as_int();
            if (new_size < 0) {
                std::cout << "Resize argument cannot be negative\n";
                return none_value();
            }
            arr_obj->resize(static_cast<int>(new_size));
            return receiver;
        }
        if (method_name == "insert") {
            if (args.size() != 2) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect two arguments for insert\n");
            }
            return arr_obj->insert(static_cast<int>(args[0]->as_int()), args[1]);
        }
        if (method_name == "remove") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for remove\n");
            }
            return arr_obj->remove(static_cast<int>(args[0]->as_int()));
        }
        if (method_name == "size") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for size\n");
            }
            return arr_obj->size();
        }
        if (method_name == "is_empty") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for is_empty\n");
            }
            return make_bool_value(arr_obj->empty());
        }
        if (method_name == "back") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero arguments for back\n");
            }
            return arr_obj->back_value();
        }
        if (method_name == "front") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero arguments for front\n");
            }
            return arr_obj->front_value();
        }
        if (method_name == "clear") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for clear\n");
            }
            arr_obj->clear();
            return receiver;
        }
        if (method_name == "reverse") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for reverse\n");
            }
            arr_obj->reverse();
            return receiver;
        }
        if (method_name == "sort") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for sort\n");
            }
            arr_obj->sort_asc();
            return receiver;
        }
        if (method_name == "contains") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for contains\n");
            }
            return make_bool_value(arr_obj->contains_value(args[0]));
        }
        if (method_name == "index_of") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for index_of\n");
            }
            return make_int_value(arr_obj->index_of_value(args[0]));
        }
        if (method_name == "slice") {
            if (args.size() != 2) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect two arguments for slice(start, end)\n");
            }
            return arr_obj->slice(static_cast<int>(args[0]->as_int()),
                                  static_cast<int>(args[1]->as_int()));
        }
    } else if (receiver->kind() == ValueKind::VK_STRING) {
        std::string s = receiver->as_string();
        if (method_name == "size" || method_name == "length") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for size\n");
            }
            return make_int_value(static_cast<int64_t>(s.size()));
        }
        if (method_name == "is_empty") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for is_empty\n");
            }
            return make_bool_value(s.empty());
        }
        if (method_name == "substr") {
            if (args.empty() || args.size() > 2) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "substr expects 1 or 2 arguments: substr(start, [len])\n");
            }
            int64_t start = args[0]->as_int();
            if (start < 1) start = 1;
            if (static_cast<std::size_t>(start) > s.size()) {
                return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                                 "");
            }
            std::size_t pos = static_cast<std::size_t>(start - 1);
            std::size_t count = std::string::npos;
            if (args.size() == 2) {
                int64_t len = args[1]->as_int();
                if (len <= 0) {
                    return std::make_shared<TypedValue<std::string>>(VALUE_STRING,
                                                                     ValueKind::VK_STRING, "");
                }
                count = static_cast<std::size_t>(len);
            }
            return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                             s.substr(pos, count));
        }
        if (method_name == "slice") {
            if (args.size() != 2) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "slice expects 2 arguments: slice(start, end)\n");
            }
            int64_t start = std::max<int64_t>(1, args[0]->as_int());
            int64_t end = std::min<int64_t>(static_cast<int64_t>(s.size()), args[1]->as_int());
            if (start > end || s.empty()) {
                return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                                 "");
            }
            return std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING,
                s.substr(static_cast<std::size_t>(start - 1),
                         static_cast<std::size_t>(end - start + 1)));
        }
        if (method_name == "find") {
            if (args.empty() || args.size() > 2) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "find expects 1 or 2 arguments: find(pattern, [start])\n");
            }
            std::string pat = args[0]->as_string();
            std::size_t start_pos = 0;
            if (args.size() == 2) {
                int64_t s_idx = args[1]->as_int();
                if (s_idx > 1) start_pos = static_cast<std::size_t>(s_idx - 1);
            }
            if (start_pos > s.size()) return make_int_value(0);
            std::size_t found = s.find(pat, start_pos);
            return make_int_value(found == std::string::npos ? 0 : static_cast<int64_t>(found + 1));
        }
        if (method_name == "contains") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for contains\n");
            }
            return make_bool_value(s.find(args[0]->as_string()) != std::string::npos);
        }
        if (method_name == "starts_with") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for starts_with\n");
            }
            std::string p = args[0]->as_string();
            return make_bool_value(s.size() >= p.size() && s.compare(0, p.size(), p) == 0);
        }
        if (method_name == "ends_with") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for ends_with\n");
            }
            std::string p = args[0]->as_string();
            return make_bool_value(s.size() >= p.size() &&
                                   s.compare(s.size() - p.size(), p.size(), p) == 0);
        }
        if (method_name == "trim") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for trim\n");
            }
            std::size_t b = 0;
            while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
            std::size_t e = s.size();
            while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
            return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                             s.substr(b, e - b));
        }
        if (method_name == "upper" || method_name == "lower") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "Expect zero argument for " + method_name + "\n");
            }
            std::string out = s;
            bool to_up = (method_name == "upper");
            for (char& ch : out) {
                ch = static_cast<char>(to_up ? std::toupper(static_cast<unsigned char>(ch))
                                             : std::tolower(static_cast<unsigned char>(ch)));
            }
            return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                             std::move(out));
        }
        if (method_name == "replace") {
            if (args.size() != 2) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "replace expects 2 arguments: replace(old_sub, new_sub)\n");
            }
            std::string from = args[0]->as_string();
            std::string to = args[1]->as_string();
            if (from.empty()) return receiver;
            std::string out;
            std::size_t last = 0;
            std::size_t pos = 0;
            while ((pos = s.find(from, last)) != std::string::npos) {
                out.append(s, last, pos - last);
                out += to;
                last = pos + from.size();
            }
            out.append(s, last, std::string::npos);
            return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                             std::move(out));
        }
        if (method_name == "split") {
            if (args.size() > 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "split expects 0 or 1 argument\n");
            }
            ValueList parts;
            if (args.empty()) {
                std::istringstream iss(s);
                std::string word;
                while (iss >> word) {
                    parts.push_back(std::make_shared<TypedValue<std::string>>(
                        VALUE_STRING, ValueKind::VK_STRING, std::move(word)));
                }
            } else {
                std::string delim = args[0]->as_string();
                if (delim.empty()) {
                    parts.reserve(s.size());
                    for (char ch : s) {
                        parts.push_back(std::make_shared<TypedValue<std::string>>(
                            VALUE_STRING, ValueKind::VK_STRING, std::string(1, ch)));
                    }
                } else {
                    std::size_t start = 0;
                    std::size_t pos = 0;
                    while ((pos = s.find(delim, start)) != std::string::npos) {
                        parts.push_back(std::make_shared<TypedValue<std::string>>(
                            VALUE_STRING, ValueKind::VK_STRING, s.substr(start, pos - start)));
                        start = pos + delim.size();
                    }
                    parts.push_back(std::make_shared<TypedValue<std::string>>(
                        VALUE_STRING, ValueKind::VK_STRING, s.substr(start)));
                }
            }
            return std::make_shared<ArrayValue>(std::move(parts));
        }
    } else if (receiver->kind() == ValueKind::VK_HASH_TABLE) {
        auto* table_obj = static_cast<HashTableValue*>(receiver.get());
        if (method_name == "set") {
            if (args.size() != 2) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect two arguments for set\n");
            }
            return table_obj->set(args[0], args[1]);
        }
        if (method_name == "get") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect one argument for get\n");
            }
            return table_obj->get(args[0]);
        }
        if (method_name == "contains") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for contains\n");
            }
            return make_bool_value(table_obj->contains(args[0]));
        }
        if (method_name == "remove") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect one argument for remove\n");
            }
            return table_obj->remove(args[0]);
        }
        if (method_name == "size") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for size\n");
            }
            return table_obj->size();
        }
        if (method_name == "is_empty") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for is_empty\n");
            }
            return make_bool_value(table_obj->raw_size() == 0);
        }
        if (method_name == "keys") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for keys\n");
            }
            return table_obj->keys();
        }
        if (method_name == "values") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for values\n");
            }
            return table_obj->values();
        }
        if (method_name == "clear") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for clear\n");
            }
            table_obj->clear();
            return receiver;
        }
    } else if (receiver->kind() == ValueKind::VK_FILE) {
        auto* file_obj = static_cast<FileValue*>(receiver.get());
        if (method_name == "read") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for read\n");
            }
            return file_obj->read_token();
        }
        if (method_name == "read_line") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for read_line\n");
            }
            return file_obj->read_line();
        }
        if (method_name == "read_all") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for read_all\n");
            }
            return file_obj->read_all();
        }
        if (method_name == "read_lines") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for read_lines\n");
            }
            return file_obj->read_lines();
        }
        if (method_name == "write" || method_name == "write_line") {
            if (args.size() != 1) {
                return std::make_shared<ErrorValue>(
                    VALUE_ERROR, "Expect one argument for " + method_name + "\n");
            }
            std::string text = args[0]->as_string();
            if (method_name == "write_line") text += "\n";
            return file_obj->write_text(text);
        }
        if (method_name == "close") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for close\n");
            }
            file_obj->close();
            return none_value();
        }
        if (method_name == "eof") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Expect zero argument for eof\n");
            }
            return make_bool_value(file_obj->eof());
        }
        if (method_name == "is_open") {
            if (!args.empty()) {
                return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                    "Expect zero argument for is_open\n");
            }
            return make_bool_value(file_obj->is_open());
        }
    }

    return std::make_shared<ErrorValue>(
        VALUE_ERROR, "Unknown member or invalid object for " + method_name + "\n");
}

std::shared_ptr<Value> BoundMethodValue::execute(const NodeList& args, SymbolTable* parent) {
    SymbolTable eval_sym(parent);
    ScopeCleaner eval_cleaner(eval_sym);
    Interpreter eval_interpreter(eval_sym);
    ValueList evaluated;
    evaluated.reserve(args.size());
    for (const auto& arg : args) {
        std::shared_ptr<Value> v = eval_interpreter.visit(arg);
        if (v->kind() == ValueKind::VK_ERROR) return v;
        evaluated.push_back(std::move(v));
    }

    ValueKind okind = obj->kind();
    if (okind == ValueKind::VK_ARRAY || okind == ValueKind::VK_STRING ||
        okind == ValueKind::VK_HASH_TABLE || okind == ValueKind::VK_FILE) {
        return dispatch_builtin_method(obj, method_name, evaluated);
    }

    if (okind == ValueKind::VK_INSTANCE) {
        auto* inst_obj = static_cast<InstanceValue*>(obj.get());
        auto mfound = inst_obj->struct_def->methods.find(method_name);
        if (mfound != inst_obj->struct_def->methods.end()) {
            std::shared_ptr<Value> method = mfound->second;
            if (auto* algo_val = dynamic_cast<AlgoValue*>(method.get())) {
                return algo_val->execute_evaluated(evaluated, parent, obj);
            }
            if (method->kind() != ValueKind::VK_ALGO) {
                return std::make_shared<ErrorValue>(VALUE_ERROR, "Method is not an algorithm");
            }
            NodeList precomputed_args;
            precomputed_args.reserve(evaluated.size());
            for (const auto& v : evaluated) {
                precomputed_args.push_back(std::make_shared<PrecomputedNode>(v));
            }
            SymbolTable sym(parent);
            sym.set("self", obj);
            return method->execute(precomputed_args, &sym);
        }
    }
    return std::make_shared<ErrorValue>(
        VALUE_ERROR, "Unknown member or invalid object for " + method_name + "\n");
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_print(const std::string& str) {
    std::cout << str << "\n";
    return none_value();
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_read() {
    std::string ret;
    std::cin >> ret;
    std::cin.ignore();
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     std::move(ret));
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_read_line() {
    std::string ret;
    std::getline(std::cin, ret);
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     std::move(ret));
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_clear() {
    (void)std::system("clear");
    return none_value();
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_int(const std::string& str) {
    if (str.empty() ||
        (str[0] != '-' && str[0] != '+' && !std::isdigit(static_cast<unsigned char>(str[0])))) {
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "Cannot convert \"" + str + "\" to an int");
    }
    if ((str[0] == '-' || str[0] == '+') && str.size() == 1) {
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "Cannot convert \"" + str + "\" to an int");
    }
    for (std::size_t i{1}; i < str.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(str[i]))) {
            return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                "Cannot convert \"" + str + "\" to an int");
        }
    }
    return make_int_value(std::stoll(str));
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_float(const std::string& str) {
    int point{0};
    if (str.empty() ||
        (str[0] != '-' && str[0] != '+' && !std::isdigit(static_cast<unsigned char>(str[0])))) {
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "Cannot convert \"" + str + "\" to a float");
    }
    if ((str[0] == '-' || str[0] == '+') && str.size() == 1) {
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "Cannot convert \"" + str + "\" to a float");
    }
    for (std::size_t i{1}; i < str.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(str[i])) && (str[i] != '.' || point == 1)) {
            return std::make_shared<ErrorValue>(VALUE_ERROR,
                                                "Cannot convert \"" + str + "\" to a float");
        }
        if (str[i] == '.') point++;
    }
    return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT, std::stod(str));
}

std::shared_ptr<Value> BuiltinAlgoValue::execute_string(const std::string& str) {
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING, str);
}

std::shared_ptr<Value> contains_in(const std::shared_ptr<Value>& item,
                                   const std::shared_ptr<Value>& container) {
    if (container->kind() == ValueKind::VK_ARRAY) {
        return make_bool_value(static_cast<ArrayValue*>(container.get())->contains_value(item));
    }
    if (container->kind() == ValueKind::VK_HASH_TABLE) {
        return make_bool_value(static_cast<HashTableValue*>(container.get())->contains(item));
    }
    if (container->kind() == ValueKind::VK_STRING) {
        if (item->kind() != ValueKind::VK_STRING) {
            return std::make_shared<ErrorValue>(
                VALUE_ERROR, "String 'in' operator requires a string left operand\n");
        }
        return make_bool_value(container->as_string().find(item->as_string()) != std::string::npos);
    }
    return std::make_shared<ErrorValue>(
        VALUE_ERROR, "'in' operator expects Array, Str, or HashTable on right side\n");
}

std::shared_ptr<Value> operator+(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_int_value(a->as_int() + b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    a->as_double() + b->as_double());
    if (a->kind() == ValueKind::VK_STRING && b->kind() == ValueKind::VK_STRING)
        return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                         a->as_string() + b->as_string());
    return std::make_shared<ErrorValue>(VALUE_ERROR,
                                        Color(0xFF, 0x39, 0x6E).get() +
                                            "Runtime ERROR: ADD operation can only apply on "
                                            "number or two string\n" RESET);
}

std::shared_ptr<Value> operator-(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_int_value(a->as_int() - b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    a->as_double() - b->as_double());
    return std::make_shared<ErrorValue>(
        VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() +
                         "Runtime ERROR: SUB operation can only apply on number\n" RESET);
}

std::shared_ptr<Value> operator*(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_int_value(a->as_int() * b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    a->as_double() * b->as_double());
    if (a->kind() == ValueKind::VK_STRING && b->kind() == ValueKind::VK_INT) {
        std::string ret, str_a{a->as_string()};
        int64_t times{b->as_int()};
        if (times > 0) {
            ret.reserve(str_a.size() * static_cast<std::size_t>(times));
            for (int64_t i{0}; i < times; ++i) ret += str_a;
        }
        return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                         std::move(ret));
    }
    return std::make_shared<ErrorValue>(VALUE_ERROR,
                                        Color(0xFF, 0x39, 0x6E).get() +
                                            "Runtime ERROR: MUL operation can only apply on "
                                            "number or string and int\n" RESET);
}

std::shared_ptr<Value> operator/(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (b->as_double() == 0.0)
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Runtime ERROR: DIV by 0\n" RESET);
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_int_value(a->as_int() / b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    a->as_double() / b->as_double());
    return std::make_shared<ErrorValue>(
        VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() +
                         "Runtime ERROR: DIV operation can only apply on number\n" RESET);
}

std::shared_ptr<Value> operator%(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() != ValueKind::VK_INT || b->kind() != ValueKind::VK_INT)
        return std::make_shared<ErrorValue>(
            VALUE_ERROR,
            Color(0xFF, 0x39, 0x6E).get() + "Cannot apply \"%\" operation on float\n" RESET);
    if (b->as_int() == 0)
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Runtime ERROR: DIV by 0\n" RESET);
    return make_int_value(a->as_int() % b->as_int());
}

namespace {
bool is_identity_compared(ValueKind k) {
    return k == ValueKind::VK_INSTANCE || k == ValueKind::VK_ARRAY ||
           k == ValueKind::VK_HASH_TABLE || k == ValueKind::VK_STRUCT || k == ValueKind::VK_FILE;
}
}  // namespace

std::shared_ptr<Value> operator==(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() == b->as_int());
    if (is_identity_compared(a->kind()) || is_identity_compared(b->kind()))
        return make_bool_value(a.get() == b.get());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() == b->as_double());
    return make_bool_value(a->as_string() == b->as_string());
}

std::shared_ptr<Value> operator!=(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() != b->as_int());
    if (is_identity_compared(a->kind()) || is_identity_compared(b->kind()))
        return make_bool_value(a.get() != b.get());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() != b->as_double());
    return make_bool_value(a->as_string() != b->as_string());
}

std::shared_ptr<Value> operator<(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() < b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() < b->as_double());
    return make_bool_value(a->as_string() < b->as_string());
}

std::shared_ptr<Value> operator>(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() > b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() > b->as_double());
    return make_bool_value(a->as_string() > b->as_string());
}

std::shared_ptr<Value> operator<=(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() <= b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() <= b->as_double());
    return make_bool_value(a->as_string() <= b->as_string());
}

std::shared_ptr<Value> operator>=(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT)
        return make_bool_value(a->as_int() >= b->as_int());
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() >= b->as_double());
    return make_bool_value(a->as_string() >= b->as_string());
}

std::shared_ptr<Value> operator&&(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() != 0 && b->as_double() != 0);
    return make_bool_value(a->as_int() != 0 && b->as_int() != 0);
}

std::shared_ptr<Value> operator||(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return make_bool_value(a->as_double() != 0 || b->as_double() != 0);
    return make_bool_value(a->as_int() != 0 || b->as_int() != 0);
}

std::shared_ptr<Value> operator-(std::shared_ptr<Value> a) {
    if (a->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    -a->as_double());
    return make_int_value(-a->as_int());
}

std::shared_ptr<Value> operator!(std::shared_ptr<Value> a) {
    if (a->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    a->as_double() == 0);
    return make_bool_value(a->as_int() == 0);
}

std::shared_ptr<Value> pow(std::shared_ptr<Value> a, std::shared_ptr<Value> b) {
    if (a->as_double() == 0.0 && b->as_double() == 0.0)
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Runtime ERROR: 0 to the 0\n" RESET);
    if (a->kind() == ValueKind::VK_FLOAT || b->kind() == ValueKind::VK_FLOAT)
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    std::pow(a->as_double(), b->as_double()));
    return make_int_value(static_cast<int64_t>(std::pow(a->as_int(), b->as_int())));
}

std::shared_ptr<Value> InstanceValue::get_member(const std::string& name,
                                                 std::shared_ptr<Value> self) {
    int slot = struct_def->find_slot(name);
    if (slot >= 0) {
        return slots[static_cast<std::size_t>(slot)];
    }
    auto extra = extra_members.find(name);
    if (extra != extra_members.end()) {
        return extra->second;
    }
    if (struct_def->methods.count(name)) {
        if (self.get() == nullptr) {
            return std::make_shared<BoundMethodValue>(std::make_shared<InstanceValue>(*this), name);
        }
        return std::make_shared<BoundMethodValue>(std::move(self), name);
    }
    return std::make_shared<ErrorValue>(VALUE_ERROR, "Member not found: " + name);
}

void InstanceValue::set_member(const std::string& name, std::shared_ptr<Value> val) {
    int slot = struct_def->find_slot(name);
    if (slot >= 0) {
        slots[static_cast<std::size_t>(slot)] = std::move(val);
    } else {
        extra_members[name] = std::move(val);
    }
}

std::shared_ptr<Value> StructValue::execute(const NodeList& args, SymbolTable* parent) {
    if (ExecutionMetrics* m = Interpreter::active_metrics()) {
        m->allocations += static_cast<int64_t>(members.size()) + 1;
    }
    std::shared_ptr<StructValue> self_def =
        std::static_pointer_cast<StructValue>(shared_from_this());
    auto instance = std::make_shared<InstanceValue>(std::move(self_def));

    auto ctor_it = methods.find("constructor");
    if (ctor_it != methods.end()) {
        if (auto* algo_ctor = dynamic_cast<AlgoValue*>(ctor_it->second.get())) {
            SymbolTable eval_sym(parent);
            ScopeCleaner eval_cleaner(eval_sym);
            Interpreter eval_interpreter(eval_sym);
            ValueList evaluated;
            evaluated.reserve(args.size());
            for (const auto& arg : args) {
                std::shared_ptr<Value> v = eval_interpreter.visit(arg);
                if (v->kind() == ValueKind::VK_ERROR) return v;
                evaluated.push_back(std::move(v));
            }
            std::shared_ptr<Value> ret = algo_ctor->execute_evaluated(evaluated, parent, instance);
            if (ret->kind() == ValueKind::VK_ERROR) return ret;
        } else {
            auto bound_ctor = std::make_shared<BoundMethodValue>(instance, "constructor");
            std::shared_ptr<Value> ret = bound_ctor->execute(args, parent);
            if (ret->kind() == ValueKind::VK_ERROR) return ret;
        }
    }

    return instance;
}

/// --------------------
/// Import Expansion & Runner
/// --------------------

namespace {

std::string trim(const std::string& str) {
    std::size_t begin = 0;
    while (begin < str.size() && std::isspace(static_cast<unsigned char>(str[begin]))) {
        begin++;
    }

    std::size_t end = str.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(str[end - 1]))) {
        end--;
    }
    return str.substr(begin, end - begin);
}

bool parse_import_line(const std::string& line, std::string& target) {
    std::string trimmed = trim(line);
    std::string keyword = "import";
    if (trimmed.rfind(keyword, 0) != 0) {
        return false;
    }
    if (trimmed.size() > keyword.size() &&
        !std::isspace(static_cast<unsigned char>(trimmed[keyword.size()]))) {
        return false;
    }

    target = trim(trimmed.substr(keyword.size()));
    auto comment_pos = target.find("//");
    if (comment_pos != std::string::npos) {
        target = trim(target.substr(0, comment_pos));
    }
    if (target.empty()) {
        return false;
    }

    if (target.front() == '"' && target.back() == '"' && target.size() >= 2) {
        target = target.substr(1, target.size() - 2);
    }
    return !target.empty();
}

std::vector<std::filesystem::path> candidate_import_paths(const std::string& target,
                                                          const std::filesystem::path& base_dir) {
    namespace fs = std::filesystem;
    fs::path target_path(target);
    std::vector<fs::path> candidates;

    if (target_path.is_absolute()) {
        candidates.push_back(target_path);
    } else {
        if (!target_path.has_extension()) {
            candidates.push_back(fs::current_path() / "lib" / (target + ".ps"));
            candidates.push_back(base_dir / "lib" / (target + ".ps"));
            if (base_dir.has_parent_path()) {
                candidates.push_back(base_dir.parent_path() / "lib" / (target + ".ps"));
            }
        }
        candidates.push_back(base_dir / target_path);
        candidates.push_back(fs::current_path() / target_path);
    }

    if (!target_path.has_extension()) {
        candidates.push_back(base_dir / (target + ".ps"));
        candidates.push_back(fs::current_path() / (target + ".ps"));
    }

    return candidates;
}

bool read_file(const std::filesystem::path& path, std::string& text) {
    std::ifstream input(path);
    if (!input) {
        return false;
    }
    std::stringstream buffer;
    buffer << input.rdbuf();
    text = buffer.str();
    if (!text.empty() && text.back() != '\n') {
        text += '\n';
    }
    return true;
}

bool resolve_import(const std::string& target, const std::filesystem::path& base_dir,
                    std::filesystem::path& resolved) {
    namespace fs = std::filesystem;
    for (const auto& candidate : candidate_import_paths(target, base_dir)) {
        std::error_code ec;
        if (fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
            resolved = fs::weakly_canonical(candidate, ec);
            if (ec) {
                resolved = fs::absolute(candidate, ec);
            }
            return true;
        }
    }
    return false;
}

}  // namespace

bool expand_imports(const std::string& file_name, const std::string& text, ImportState& state,
                    std::string& expanded, std::string& error) {
    namespace fs = std::filesystem;
    fs::path current_path(file_name);
    fs::path base_dir = current_path.has_parent_path() ? fs::absolute(current_path).parent_path()
                                                       : fs::current_path();

    std::stringstream input(text);
    std::string line;
    while (std::getline(input, line)) {
        std::string target;
        if (!parse_import_line(line, target)) {
            expanded += line + "\n";
            continue;
        }

        fs::path import_path;
        if (!resolve_import(target, base_dir, import_path)) {
            error = "Import ERROR: cannot resolve \"" + target + "\" from " + base_dir.string();
            return false;
        }

        std::string import_key = import_path.string();
        if (state.loaded.count(import_key)) {
            continue;
        }
        if (state.loading.count(import_key)) {
            error = "Import ERROR: circular import involving " + import_key;
            return false;
        }

        std::string import_text;
        if (!read_file(import_path, import_text)) {
            error = "Import ERROR: cannot read " + import_key;
            return false;
        }

        state.loading.insert(import_key);
        std::string import_expanded;
        if (!expand_imports(import_key, import_text, state, import_expanded, error)) {
            return false;
        }
        state.loading.erase(import_key);
        state.loaded.insert(import_key);
        expanded += import_expanded;
        expanded += "\n";
    }
    return true;
}

std::string run(std::string file_name, std::string text, SymbolTable& global_symbol_table) {
    ImportState import_state;
    std::string expanded_text;
    std::string import_error;
    if (!expand_imports(file_name, text, import_state, expanded_text, import_error)) {
        std::cout << import_error << "\n";
        return "ABORT";
    }

    Lexer lexer(file_name, expanded_text);
    TokenList tokens = lexer.make_tokens();
    if (tokens.empty()) return "";
    if (tokens[0]->get_type() == TOKEN_ERROR) {
        for (const auto& tok : tokens) {
            if (tok->get_type() == TOKEN_ERROR) {
                std::cout << "Error: " << tok->get_value() << ", line " << tok->get_pos().line + 1
                          << ", column: " << tok->get_pos().column << "\n";
                std::cout << error_marker(expanded_text, tok->get_pos(), tok->get_pos());
                return "ABORT";
            }
        }
    }

    Parser parser(tokens);
    NodeList ast = parser.parse();

    for (const auto& node : ast) {
        if (node->get_type() == NODE_ERROR) {
            std::shared_ptr<Token> err_tok = node->get_tok();
            if (err_tok) {
                std::cout << "Error: " << err_tok->get_value() << ", line "
                          << err_tok->get_pos().line + 1
                          << ", column: " << err_tok->get_pos().column << "\n";
                std::cout << error_marker(expanded_text, err_tok->get_pos(), err_tok->get_pos());
            } else {
                std::cout << "Error: " << node->get_node() << "\n";
            }
            return "ABORT";
        }
    }

    bool is_repl = (file_name == "stdin");
    Interpreter interpreter(global_symbol_table, is_repl);
    auto ret = std::make_shared<ArrayValue>();
    for (const auto& node : ast) {
        std::shared_ptr<Value> step_val = interpreter.visit(node);
        if (step_val->kind() == ValueKind::VK_ERROR) {
            std::cout << step_val->get_num() << "\n";
            return "ABORT";
        }
        if (is_repl) {
            ret->push_back(std::move(step_val));
        }
    }

    if (is_repl && !ret->empty()) {
        std::shared_ptr<ArrayValue> cur = ret;
        while (!cur->empty() && cur->back_value()->kind() == ValueKind::VK_ARRAY) {
            cur = std::static_pointer_cast<ArrayValue>(cur->back_value());
        }
        if (!cur->empty() && cur->get_at(1)->kind() != ValueKind::VK_NONE) {
            std::cout << cur->get_num() << "\n";
        }
    }
    return "";
}

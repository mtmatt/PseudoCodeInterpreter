/// --------------------
/// Value
/// --------------------

#ifndef VALUE_H
#define VALUE_H

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iosfwd>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "node.h"

const std::string VALUE_NONE{"NONE"};
const std::string VALUE_INT{"Int"};
const std::string VALUE_FLOAT{"Float"};
const std::string VALUE_ALGO{"Algo"};
const std::string VALUE_STRING{"Str"};
const std::string VALUE_ERROR{"ERROR"};
const std::string VALUE_ARRAY{"Array"};
const std::string VALUE_HASH_TABLE{"HashTable"};
const std::string VALUE_FILE{"File"};
const std::string VALUE_STRUCT{"Struct"};
const std::string VALUE_INSTANCE{"Instance"};
const std::string VALUE_RETURN{"Return"};
const std::string VALUE_BREAK{"Break"};
const std::string VALUE_CONTINUE{"Continue"};

enum class ValueKind : uint8_t {
    VK_NONE = 0,
    VK_INT,
    VK_FLOAT,
    VK_STRING,
    VK_ARRAY,
    VK_HASH_TABLE,
    VK_FILE,
    VK_STRUCT,
    VK_INSTANCE,
    VK_ALGO,
    VK_BUILTIN_ALGO,
    VK_BOUND_METHOD,
    VK_RETURN,
    VK_BREAK,
    VK_CONTINUE,
    VK_ERROR
};

const std::map<char, char> REVERSE_ESCAPE_CHAR{
    {'\n', 'n'}, {'\r', 'r'}, {'\b', 'b'}, {'\"', '\"'}, {'\'', '\''}, {'\\', '\\'}, {'\t', 't'}};

class SymbolTable;
class Interpreter;

inline ValueKind kind_from_type_name(const std::string& type_name) {
    if (type_name == VALUE_NONE) return ValueKind::VK_NONE;
    if (type_name == VALUE_INT) return ValueKind::VK_INT;
    if (type_name == VALUE_FLOAT) return ValueKind::VK_FLOAT;
    if (type_name == VALUE_STRING) return ValueKind::VK_STRING;
    if (type_name == VALUE_ALGO) return ValueKind::VK_ALGO;
    if (type_name == VALUE_ARRAY) return ValueKind::VK_ARRAY;
    if (type_name == VALUE_HASH_TABLE) return ValueKind::VK_HASH_TABLE;
    if (type_name == VALUE_FILE) return ValueKind::VK_FILE;
    if (type_name == VALUE_STRUCT) return ValueKind::VK_STRUCT;
    if (type_name == VALUE_INSTANCE) return ValueKind::VK_INSTANCE;
    if (type_name == VALUE_RETURN) return ValueKind::VK_RETURN;
    if (type_name == VALUE_BREAK) return ValueKind::VK_BREAK;
    if (type_name == VALUE_CONTINUE) return ValueKind::VK_CONTINUE;
    if (type_name == VALUE_ERROR) return ValueKind::VK_ERROR;
    return ValueKind::VK_NONE;
}

class Value : public std::enable_shared_from_this<Value> {
   public:
    Value(const std::string& _type = VALUE_NONE)
        : type(_type), value_kind(kind_from_type_name(_type)) {}
    Value(const std::string& _type, ValueKind _kind) : type(_type), value_kind(_kind) {}
    virtual ~Value() = default;
    virtual std::string get_num() { return type; }
    virtual std::string repr() { return type; }
    virtual std::string get_type() { return type; }
    ValueKind kind() const { return value_kind; }
    virtual int64_t as_int();
    virtual double as_double();
    virtual std::string as_string();
    virtual bool is_one();
    virtual bool append_string(const std::string&) { return false; }
    virtual std::shared_ptr<Value> execute(const NodeList& args = {},
                                           SymbolTable* parent = nullptr);
    friend std::ostream& operator<<(std::ostream& out, Value& token);

   protected:
    std::string type;
    ValueKind value_kind;
};

using ValueList = std::vector<std::shared_ptr<Value>>;

const std::shared_ptr<Value>& none_value();
std::shared_ptr<Value> make_int_value(int64_t v);
inline std::shared_ptr<Value> make_bool_value(bool b) { return make_int_value(b ? 1 : 0); }

template <typename T>
class TypedValue : public Value {
   public:
    TypedValue(const std::string& _type, const T& _value) : Value(_type), value(_value) {}
    TypedValue(const std::string& _type, ValueKind _kind, const T& _value)
        : Value(_type, _kind), value(_value) {}
    std::string get_num() override;
    std::string repr() override;
    int64_t as_int() override;
    double as_double() override;
    std::string as_string() override;
    bool is_one() override;
    bool append_string(const std::string&) override;
    const T& raw() const { return value; }

   protected:
    T value;
};

using ErrorValue = TypedValue<std::string>;

class BaseAlgoValue : public Value {
   public:
    BaseAlgoValue(const std::string& _algo_name, std::shared_ptr<Node> _value)
        : Value(VALUE_ALGO, ValueKind::VK_ALGO), algo_name(_algo_name), value(std::move(_value)) {
        for (const auto& tok : value->get_toks()) {
            arg_names.push_back(tok->get_value());
        }
    }
    std::string get_num() override { return algo_name; }
    virtual std::shared_ptr<Value> set_args(const NodeList&, SymbolTable&, Interpreter&);
    std::string repr() override { return get_num(); }

   protected:
    std::string algo_name;
    std::shared_ptr<Node> value;
    std::vector<std::string> arg_names;
};

class AlgoValue : public BaseAlgoValue {
   public:
    AlgoValue(const std::string& _algo_name, std::shared_ptr<Node> _value)
        : BaseAlgoValue(_algo_name, std::move(_value)) {}
    std::string get_num() override { return algo_name; }
    std::string repr() override { return get_num(); }
    std::shared_ptr<Value> execute(const NodeList& args = {},
                                   SymbolTable* parent = nullptr) override;
    std::shared_ptr<Value> execute_evaluated(const ValueList& evaluated_args,
                                             SymbolTable* parent = nullptr,
                                             std::shared_ptr<Value> self_obj = nullptr);
    static void clear_memo_caches();
    friend class BoundMethodValue;
    std::shared_ptr<Node> get_node_ptr() { return value; }
    const std::vector<std::string>& get_arg_names() const { return arg_names; }
};

class BuiltinAlgoValue : public BaseAlgoValue {
   public:
    BuiltinAlgoValue(const std::string& _algo_name, std::shared_ptr<Node> _value)
        : BaseAlgoValue(_algo_name, std::move(_value)) {}
    std::string get_num() override { return algo_name; }
    std::shared_ptr<Value> execute(const NodeList& args = {},
                                   SymbolTable* parent = nullptr) override;
    std::shared_ptr<Value> execute_evaluated(const ValueList& evaluated_args);
    std::shared_ptr<Value> execute_print(const std::string&);
    std::shared_ptr<Value> execute_read();
    std::shared_ptr<Value> execute_read_line();
    std::shared_ptr<Value> execute_clear();
    std::shared_ptr<Value> execute_int(const std::string&);
    std::shared_ptr<Value> execute_float(const std::string&);
    std::shared_ptr<Value> execute_string(const std::string&);
    std::string repr() override { return get_num(); }
};

class BoundMethodValue : public Value {
   public:
    BoundMethodValue(std::shared_ptr<Value> _obj, std::string _method_name)
        : Value(VALUE_ALGO, ValueKind::VK_ALGO),
          obj(std::move(_obj)),
          method_name(std::move(_method_name)) {}
    std::shared_ptr<Value> execute(const NodeList& args = {},
                                   SymbolTable* parent = nullptr) override;
    std::string get_num() override { return method_name; }
    std::string repr() override { return "<Bound Method " + method_name + ">"; }

   protected:
    std::shared_ptr<Value> obj;
    std::string method_name;
};

class ArrayValue : public Value {
   public:
    ArrayValue() : Value(VALUE_ARRAY, ValueKind::VK_ARRAY), unboxed_i64(true) {}
    explicit ArrayValue(ValueList _value);
    std::string get_num() override;
    std::shared_ptr<Value>& operator[](int p);
    std::shared_ptr<Value> get_at(int p) const;
    std::shared_ptr<Value> set_at(int p, std::shared_ptr<Value> new_value);
    void push_back(std::shared_ptr<Value> new_value);
    void push_i64(int64_t v);
    bool try_get_i64(int64_t p, int64_t& out) const;
    bool set_i64(int64_t p, int64_t v);
    bool try_pop_i64(int64_t& out);
    std::shared_ptr<Value> insert(int p, std::shared_ptr<Value> new_value);
    std::shared_ptr<Value> remove(int p);
    std::shared_ptr<Value> pop_back();
    std::size_t raw_size() const { return unboxed_i64 ? i64_data.size() : value.size(); }
    bool empty() const { return raw_size() == 0; }
    std::shared_ptr<Value>& size() {
        sz = make_int_value(static_cast<int64_t>(raw_size()));
        return sz;
    }
    std::shared_ptr<Value> back_value() const;
    std::shared_ptr<Value> front_value() const;
    std::shared_ptr<Value>& back();
    std::string repr() override { return get_num(); }
    void resize(int new_size);
    void clear();
    void reverse();
    void sort_asc();
    bool contains_value(const std::shared_ptr<Value>& target) const;
    int64_t index_of_value(const std::shared_ptr<Value>& target) const;
    std::shared_ptr<ArrayValue> slice(int start_idx, int end_idx) const;
    void ensure_boxed();

    std::shared_ptr<Value> sz, error;

   protected:
    ValueList value;
    std::vector<int64_t> i64_data;
    std::vector<uint8_t> i64_defined;
    bool unboxed_i64{false};
};

class HashTableValue : public Value {
   public:
    HashTableValue() : Value(VALUE_HASH_TABLE, ValueKind::VK_HASH_TABLE) {}
    std::string get_num() override;
    std::string repr() override { return get_num(); }
    std::shared_ptr<Value> get(std::shared_ptr<Value> key);
    std::shared_ptr<Value> set(std::shared_ptr<Value> key, std::shared_ptr<Value> value);
    std::shared_ptr<Value> remove(std::shared_ptr<Value> key);
    bool contains(std::shared_ptr<Value> key) const;
    std::size_t raw_size() const { return entries.size(); }
    std::shared_ptr<Value> size() const;
    std::shared_ptr<Value> keys() const;
    std::shared_ptr<Value> values() const;
    ValueList key_list() const;
    void clear();

   protected:
    struct Entry {
        std::shared_ptr<Value> key;
        std::shared_ptr<Value> value;
    };

    std::string key_id(std::shared_ptr<Value> key) const;

    std::vector<Entry> entries;
    std::unordered_map<std::string, std::size_t> index;
};

class FileValue : public Value {
   public:
    FileValue(std::string _path, std::string _mode);
    ~FileValue() override;
    std::string get_num() override { return "<File \"" + path + "\" (" + mode + ")>"; }
    std::string repr() override { return get_num(); }
    bool is_open() const { return stream.is_open(); }
    bool eof() const { return !stream.is_open() || stream.eof() || stream.peek() == EOF; }
    std::shared_ptr<Value> read_token();
    std::shared_ptr<Value> read_line();
    std::shared_ptr<Value> read_all();
    std::shared_ptr<Value> read_lines();
    std::shared_ptr<Value> write_text(const std::string& text);
    void close();

   protected:
    std::string path;
    std::string mode;
    mutable std::fstream stream;
};

std::shared_ptr<Value> operator+(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator-(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator*(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator/(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator%(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> pow(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> contains_in(const std::shared_ptr<Value>& item,
                                   const std::shared_ptr<Value>& container);

std::shared_ptr<Value> operator==(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator!=(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator<(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator>(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator<=(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator>=(std::shared_ptr<Value>, std::shared_ptr<Value>);

std::shared_ptr<Value> operator&&(std::shared_ptr<Value>, std::shared_ptr<Value>);
std::shared_ptr<Value> operator||(std::shared_ptr<Value>, std::shared_ptr<Value>);

std::shared_ptr<Value> operator-(std::shared_ptr<Value>);
std::shared_ptr<Value> operator!(std::shared_ptr<Value>);

class StructValue : public Value {
   public:
    StructValue(const std::string& _name, const std::vector<std::string>& _members,
                const std::map<std::string, std::shared_ptr<Value>>& _methods)
        : Value(VALUE_STRUCT, ValueKind::VK_STRUCT), name(_name), members(_members) {
        for (std::size_t i = 0; i < members.size(); ++i) {
            member_slots[members[i]] = i;
        }
        for (const auto& [mname, mval] : _methods) {
            methods[mname] = mval;
        }
    }

    std::string get_num() override { return name; }
    std::string repr() override { return "<Struct " + name + ">"; }
    int find_slot(const std::string& field_name) const {
        auto it = member_slots.find(field_name);
        return it == member_slots.end() ? -1 : static_cast<int>(it->second);
    }

    std::string name;
    std::vector<std::string> members;
    std::unordered_map<std::string, std::size_t> member_slots;
    std::unordered_map<std::string, std::shared_ptr<Value>> methods;
    std::shared_ptr<Value> execute(const NodeList& args = {},
                                   SymbolTable* parent = nullptr) override;
};

class InstanceValue : public Value {
   public:
    explicit InstanceValue(std::shared_ptr<StructValue> _struct_def)
        : Value(VALUE_INSTANCE, ValueKind::VK_INSTANCE),
          struct_def(std::move(_struct_def)),
          slots(struct_def->members.size(), none_value()) {}

    std::string get_num() override { return struct_def->name + " Instance"; }
    std::string repr() override { return "<Instance of " + struct_def->name + ">"; }

    std::shared_ptr<Value> get_member(const std::string& name,
                                      std::shared_ptr<Value> self = nullptr);
    void set_member(const std::string& name, std::shared_ptr<Value> val);

    const std::shared_ptr<Value>& get_slot(std::size_t slot) const { return slots[slot]; }
    void set_slot(std::size_t slot, std::shared_ptr<Value> val) { slots[slot] = std::move(val); }

    std::shared_ptr<StructValue> struct_def;
    std::vector<std::shared_ptr<Value>> slots;
    std::unordered_map<std::string, std::shared_ptr<Value>> extra_members;
};

class ReturnValue : public Value {
   public:
    explicit ReturnValue(std::shared_ptr<Value> _value)
        : Value(VALUE_RETURN, ValueKind::VK_RETURN), value(std::move(_value)) {}
    std::string get_num() override { return value->get_num(); }
    std::string repr() override { return value->repr(); }
    std::shared_ptr<Value> get_value() { return value; }

   protected:
    std::shared_ptr<Value> value;
};

class ControlValue : public Value {
   public:
    explicit ControlValue(const std::string& _type) : Value(_type) {}
};

class PrecomputedNode : public Node {
   public:
    explicit PrecomputedNode(std::shared_ptr<Value> _value) : value(std::move(_value)) {}
    std::string get_node() override { return "PRECOMPUTED"; }
    std::string get_type() override { return NODE_PRECOMPUTED; }
    std::shared_ptr<Value> get_value() { return value; }

   protected:
    std::shared_ptr<Value> value;
};

std::shared_ptr<Value> dispatch_builtin_method(const std::shared_ptr<Value>& receiver,
                                               const std::string& method_name,
                                               const ValueList& evaluated_args);

template class TypedValue<double>;
template class TypedValue<int64_t>;
template class TypedValue<std::string>;

#endif

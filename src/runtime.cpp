/// --------------------
/// Compiled-program runtime
/// --------------------

#include "runtime.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "color.h"
#include "interpreter.h"
#include "node.h"
#include "symboltable.h"
#include "value.h"

namespace {

// Single flat arena vector retains capacity across all loops & calls without
// inner vector malloc/free churn.
std::vector<std::shared_ptr<Value>> arena;
std::vector<std::unique_ptr<SymbolTable>> scopes;
std::vector<std::unique_ptr<SymbolTable>> free_scopes;
std::vector<std::unordered_map<int64_t, int64_t>> i64_memo_tables;

[[noreturn]] void rt_fail(const std::shared_ptr<Value>& err) {
    std::cout << err->get_num() << "\n";
    std::exit(1);
}

Value* track(std::shared_ptr<Value> value) {
    if (value->kind() == ValueKind::VK_ERROR) {
        rt_fail(value);
    }
    if (value->kind() == ValueKind::VK_NONE) {
        return none_value().get();
    }
    if (value->kind() == ValueKind::VK_INT) {
        int64_t v = value->as_int();
        if (v >= -128 && v <= 4096) {
            return make_int_value(v).get();
        }
    }
    Value* raw = value.get();
    arena.push_back(std::move(value));
    return raw;
}

std::shared_ptr<Value> ref(Value* v) { return v->shared_from_this(); }

SymbolTable& current_scope() { return *scopes.back(); }

void push_pooled_scope(SymbolTable* parent) {
    if (!free_scopes.empty()) {
        std::unique_ptr<SymbolTable> reused = std::move(free_scopes.back());
        free_scopes.pop_back();
        reused->reset(parent);
        scopes.push_back(std::move(reused));
    } else {
        scopes.push_back(std::make_unique<SymbolTable>(parent));
    }
}

class CompiledAlgoValue : public Value {
   public:
    CompiledAlgoValue(const std::string& _algo_name, Value* (*_fn)(),
                      std::vector<std::string> _arg_names, bool _memoizable)
        : Value(VALUE_ALGO, ValueKind::VK_ALGO),
          fn(_fn),
          algo_name(_algo_name),
          arg_names(std::move(_arg_names)),
          memoizable(_memoizable) {}

    std::string get_num() override { return algo_name; }
    std::string repr() override { return algo_name; }

    std::shared_ptr<Value> execute(const NodeList& args = {},
                                   SymbolTable* parent = nullptr) override;

    Value* (*fn)();
    std::string algo_name;
    std::vector<std::string> arg_names;
    bool memoizable;
    std::unordered_map<std::string, std::shared_ptr<Value>> memo;
};

std::string numeric_args_key(const ValueList& values) {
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

std::shared_ptr<Value> make_compiled_algo(const char* name, Value* (*fn)(),
                                          const char* const* arg_names, int64_t nargs,
                                          int64_t memoizable) {
    std::vector<std::string> names;
    names.reserve(static_cast<std::size_t>(nargs));
    for (int64_t i = 0; i < nargs; ++i) {
        names.emplace_back(arg_names[i]);
    }
    return std::make_shared<CompiledAlgoValue>(name, fn, std::move(names), memoizable != 0);
}

void run_scope_destructors(SymbolTable& scope) {
    if (!scope.has_instances()) {
        return;
    }
    for (const auto& [name, val] : scope.get_symbols()) {
        (void)name;
        if (val->kind() != ValueKind::VK_INSTANCE || val.use_count() != 1) {
            continue;
        }
        auto* inst = static_cast<InstanceValue*>(val.get());
        auto dtor_it = inst->struct_def->methods.find("destructor");
        if (dtor_it != inst->struct_def->methods.end()) {
            std::shared_ptr<Value> dtor = dtor_it->second;
            if (auto* compiled_dtor = dynamic_cast<CompiledAlgoValue*>(dtor.get())) {
                int64_t mark = rt_frame_mark();
                push_pooled_scope(scope.get_parent());
                scopes.back()->set("self", val);
                Value* res = compiled_dtor->fn();
                (void)res;
                rt_frame_release(mark);
                std::unique_ptr<SymbolTable> popped = std::move(scopes.back());
                scopes.pop_back();
                popped->reset(nullptr);
                free_scopes.push_back(std::move(popped));
            } else if (dtor->kind() == ValueKind::VK_ALGO) {
                std::shared_ptr<Value> self_ptr = val;
                std::shared_ptr<Value> bound = inst->get_member("destructor", self_ptr);
                std::shared_ptr<Value> ret = bound->execute({}, scope.get_parent());
                if (ret->kind() == ValueKind::VK_ERROR) {
                    rt_fail(ret);
                }
            }
        }
    }
}

void pop_pooled_scope() {
    run_scope_destructors(*scopes.back());
    std::unique_ptr<SymbolTable> popped = std::move(scopes.back());
    scopes.pop_back();
    popped->reset(nullptr);
    free_scopes.push_back(std::move(popped));
}

std::shared_ptr<Value> call_compiled(CompiledAlgoValue* algo, Value* const* argv, int64_t argc,
                                     SymbolTable* parent = nullptr,
                                     std::shared_ptr<Value> self_obj = nullptr) {
    auto uargc = static_cast<std::size_t>(argc);
    if (uargc < algo->arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too few arguments" RESET);
    }
    if (uargc > algo->arg_names.size()) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, Color(0xFF, 0x39, 0x6E).get() + "Too many arguments" RESET);
    }

    std::string memo_key;
    if (algo->memoizable && !self_obj) {
        ValueList args;
        args.reserve(uargc);
        for (std::size_t i = 0; i < uargc; ++i) {
            args.push_back(ref(argv[i]));
        }
        memo_key = numeric_args_key(args);
        if (!memo_key.empty()) {
            auto cached = algo->memo.find(memo_key);
            if (cached != algo->memo.end()) {
                return cached->second;
            }
        }
    }

    int64_t mark = rt_frame_mark();
    push_pooled_scope(parent != nullptr ? parent : &current_scope());
    if (self_obj) {
        scopes.back()->set("self", std::move(self_obj));
    }
    for (std::size_t i = 0; i < uargc; ++i) {
        scopes.back()->set(algo->arg_names[i], ref(argv[i]));
    }
    Value* result = algo->fn();
    std::shared_ptr<Value> kept = ref(result);
    rt_frame_release(mark);
    pop_pooled_scope();
    if (!memo_key.empty() &&
        (kept->kind() == ValueKind::VK_INT || kept->kind() == ValueKind::VK_FLOAT)) {
        algo->memo[memo_key] = kept;
    }
    return kept;
}

std::shared_ptr<Value> CompiledAlgoValue::execute(const NodeList& args, SymbolTable* parent) {
    SymbolTable sym(parent);
    Interpreter interpreter(sym);
    ValueList evaluated;
    std::vector<Value*> raw_ptrs;
    evaluated.reserve(args.size());
    raw_ptrs.reserve(args.size());
    for (const auto& arg : args) {
        std::shared_ptr<Value> v = interpreter.visit(arg);
        if (v->kind() == ValueKind::VK_ERROR) {
            return v;
        }
        raw_ptrs.push_back(v.get());
        evaluated.push_back(std::move(v));
    }
    return call_compiled(this, raw_ptrs.data(), static_cast<int64_t>(raw_ptrs.size()), &sym,
                         nullptr);
}

}  // namespace

extern "C" {

void rt_init() {
    arena.clear();
    arena.reserve(4096);
    scopes.clear();
    free_scopes.clear();
    free_scopes.reserve(64);
    scopes.push_back(std::make_unique<SymbolTable>());
}

Value* rt_make_int(int64_t v) { return track(make_int_value(v)); }

Value* rt_make_float(double v) {
    return track(std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT, v));
}

Value* rt_make_string(const char* s) {
    return track(std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                           std::string(s)));
}

Value* rt_make_none() { return none_value().get(); }

Value* rt_array_new() { return track(std::make_shared<ArrayValue>()); }

void rt_array_push(Value* arr, Value* v) { static_cast<ArrayValue*>(arr)->push_back(ref(v)); }

Value* rt_array_get_i64(Value* arr, int64_t index) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Indexing a non-array value"));
    }
    auto* array = static_cast<ArrayValue*>(arr);
    int64_t out = 0;
    if (array->try_get_i64(index, out)) {
        return rt_make_int(out);
    }
    return track(array->get_at(static_cast<int>(index)));
}

int64_t rt_array_get_i64_raw(Value* arr, int64_t index) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Indexing a non-array value"));
    }
    auto* array = static_cast<ArrayValue*>(arr);
    int64_t out = 0;
    if (array->try_get_i64(index, out)) {
        return out;
    }
    std::shared_ptr<Value> v = array->get_at(static_cast<int>(index));
    if (v->kind() == ValueKind::VK_ERROR) {
        rt_fail(v);
    }
    return v->as_int();
}

Value* rt_array_set_i64(Value* arr, int64_t index, int64_t value) {
    rt_array_set_i64_raw(arr, index, value);
    return rt_make_int(value);
}

void rt_array_set_i64_raw(Value* arr, int64_t index, int64_t value) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Indexing a non-array value"));
    }
    static_cast<ArrayValue*>(arr)->set_i64(index, value);
}

Value* rt_array_push_i64(Value* arr, int64_t value) {
    rt_array_push_i64_raw(arr, value);
    return rt_make_int(value);
}

void rt_array_push_i64_raw(Value* arr, int64_t value) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Calling push on a non-array value"));
    }
    static_cast<ArrayValue*>(arr)->push_i64(value);
}

Value* rt_array_resize_i64(Value* arr, int64_t new_size) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        return rt_call_method(arr, "resize", nullptr, 0);
    }
    if (new_size < 0) {
        std::cout << "Resize argument cannot be negative\n";
        return rt_make_none();
    }
    static_cast<ArrayValue*>(arr)->resize(static_cast<int>(new_size));
    return arr;
}

int64_t rt_array_pop_i64(Value* arr) {
    if (arr->kind() != ValueKind::VK_ARRAY) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Calling pop on a non-array value"));
    }
    auto* array = static_cast<ArrayValue*>(arr);
    int64_t out = 0;
    if (array->try_pop_i64(out)) {
        return out;
    }
    std::shared_ptr<Value> value = array->pop_back();
    if (value->kind() == ValueKind::VK_ERROR) {
        rt_fail(value);
    }
    return value->as_int();
}

int64_t rt_i64_memo_lookup(int64_t memo_id, int64_t arg, int64_t* out) {
    if (memo_id < 0) {
        return 0;
    }
    auto index = static_cast<std::size_t>(memo_id);
    if (i64_memo_tables.size() <= index) {
        i64_memo_tables.resize(index + 1);
        return 0;
    }
    auto found = i64_memo_tables[index].find(arg);
    if (found == i64_memo_tables[index].end()) {
        return 0;
    }
    *out = found->second;
    return 1;
}

void rt_i64_memo_store(int64_t memo_id, int64_t arg, int64_t value) {
    if (memo_id < 0) {
        return;
    }
    auto index = static_cast<std::size_t>(memo_id);
    if (i64_memo_tables.size() <= index) {
        i64_memo_tables.resize(index + 1);
    }
    i64_memo_tables[index][arg] = value;
}

Value* rt_get_var(const char* name) { return track(current_scope().get(name)); }

Value* rt_set_var(const char* name, Value* v) {
    std::shared_ptr<Value> val = ref(v);
    current_scope().set(name, val);
    return v;
}

Value* rt_var_append_str(const char* name, Value* suffix) {
    std::shared_ptr<Value> current = current_scope().get(name);
    if (current->kind() == ValueKind::VK_ERROR) {
        rt_fail(current);
    }
    if (current->kind() == ValueKind::VK_STRING && suffix->kind() == ValueKind::VK_STRING &&
        current.use_count() <= 2) {
        if (current->append_string(suffix->as_string())) {
            return current.get();
        }
    }
    Value* sum = rt_bin_op(RT_OP_ADD, current.get(), suffix);
    return rt_set_var(name, sum);
}

Value* rt_bin_op(int64_t op, Value* a, Value* b) {
    if (a->kind() == ValueKind::VK_INT && b->kind() == ValueKind::VK_INT) {
        int64_t lhs = a->as_int();
        int64_t rhs = b->as_int();
        switch (op) {
            case RT_OP_ADD:
                return rt_make_int(lhs + rhs);
            case RT_OP_SUB:
                return rt_make_int(lhs - rhs);
            case RT_OP_MUL:
                return rt_make_int(lhs * rhs);
            case RT_OP_DIV:
                if (rhs == 0) break;
                return rt_make_int(lhs / rhs);
            case RT_OP_MOD:
                if (rhs == 0) break;
                return rt_make_int(lhs % rhs);
            case RT_OP_EQUAL:
                return rt_make_int(lhs == rhs ? 1 : 0);
            case RT_OP_NEQ:
                return rt_make_int(lhs != rhs ? 1 : 0);
            case RT_OP_LESS:
                return rt_make_int(lhs < rhs ? 1 : 0);
            case RT_OP_GREATER:
                return rt_make_int(lhs > rhs ? 1 : 0);
            case RT_OP_LEQ:
                return rt_make_int(lhs <= rhs ? 1 : 0);
            case RT_OP_GEQ:
                return rt_make_int(lhs >= rhs ? 1 : 0);
            default:
                break;
        }
    }

    std::shared_ptr<Value> lhs = ref(a), rhs = ref(b);
    switch (op) {
        case RT_OP_ADD:
            return track(lhs + rhs);
        case RT_OP_SUB:
            return track(lhs - rhs);
        case RT_OP_MUL:
            return track(lhs * rhs);
        case RT_OP_DIV:
            return track(lhs / rhs);
        case RT_OP_MOD:
            return track(lhs % rhs);
        case RT_OP_POW:
            return track(pow(lhs, rhs));  // NOLINT(misc-include-cleaner): value.h overload
        case RT_OP_EQUAL:
            return track(lhs == rhs);
        case RT_OP_NEQ:
            return track(lhs != rhs);
        case RT_OP_LESS:
            return track(lhs < rhs);
        case RT_OP_GREATER:
            return track(lhs > rhs);
        case RT_OP_LEQ:
            return track(lhs <= rhs);
        case RT_OP_GEQ:
            return track(lhs >= rhs);
        case RT_OP_IN:
            return track(contains_in(lhs, rhs));
        default:
            rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Not a binary op\n"));
    }
}

Value* rt_unary_op(int64_t op, Value* a) {
    if (a->kind() == ValueKind::VK_INT) {
        int64_t v = a->as_int();
        if (op == RT_OP_UPLUS) return a;
        if (op == RT_OP_UNEG) return rt_make_int(-v);
        if (op == RT_OP_UNOT) return rt_make_int(v == 0 ? 1 : 0);
    }
    std::shared_ptr<Value> operand = ref(a);
    switch (op) {
        case RT_OP_UPLUS:
            return track(operand);
        case RT_OP_UNEG:
            return track(-operand);
        case RT_OP_UNOT:
            return track(!operand);
        default:
            rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Not an unary op\n"));
    }
}

Value* rt_bool(Value* v) { return rt_make_int(v->as_int() != 0 ? 1 : 0); }

int64_t rt_cond_eq1(Value* v) { return v->is_one() ? 1 : 0; }

int64_t rt_as_int(Value* v) { return v->as_int(); }

int64_t rt_for_cond(Value* i, Value* end, Value* step) {
    if (i->kind() == ValueKind::VK_INT && end->kind() == ValueKind::VK_INT &&
        step->kind() == ValueKind::VK_INT) {
        int64_t s = step->as_int();
        return s > 0 ? (i->as_int() <= end->as_int()) : (i->as_int() >= end->as_int());
    }
    if (step->as_double() > 0) {
        if (i->kind() == ValueKind::VK_FLOAT || end->kind() == ValueKind::VK_FLOAT)
            return i->as_double() <= end->as_double();
        return i->as_int() <= end->as_int();
    }
    if (i->kind() == ValueKind::VK_FLOAT || end->kind() == ValueKind::VK_FLOAT)
        return i->as_double() >= end->as_double();
    return i->as_int() >= end->as_int();
}

void rt_for_step_check(Value* step) {
    if (step->as_double() == 0) {
        rt_fail(std::make_shared<ErrorValue>(VALUE_ERROR, "Infinite for loop\n"));
    }
}

Value* rt_foreach_prepare(Value* iterable) {
    if (iterable->kind() == ValueKind::VK_ARRAY) {
        return iterable;
    }
    if (iterable->kind() == ValueKind::VK_STRING) {
        std::string text = iterable->as_string();
        ValueList chars;
        chars.reserve(text.size());
        for (char ch : text) {
            chars.push_back(std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING, std::string(1, ch)));
        }
        return track(std::make_shared<ArrayValue>(std::move(chars)));
    }
    if (iterable->kind() == ValueKind::VK_HASH_TABLE) {
        return track(static_cast<HashTableValue*>(iterable)->keys());
    }
    rt_fail(std::make_shared<ErrorValue>(
        VALUE_ERROR, "Cannot iterate over value of type " + iterable->get_type() + "\n"));
}

int64_t rt_array_len(Value* arr) {
    return static_cast<int64_t>(static_cast<ArrayValue*>(arr)->raw_size());
}

void rt_foreach_step(Value* arr, int64_t index, const char* var_name) {
    auto* array = static_cast<ArrayValue*>(arr);
    std::shared_ptr<Value> elem = array->get_at(static_cast<int>(index));
    if (elem->kind() == ValueKind::VK_ERROR) {
        rt_fail(elem);
    }
    current_scope().set(var_name, std::move(elem));
}

Value* rt_index(Value* obj, Value* idx) {
    if (obj->kind() == ValueKind::VK_ARRAY && idx->kind() == ValueKind::VK_INT) {
        return track(static_cast<ArrayValue*>(obj)->get_at(static_cast<int>(idx->as_int())));
    }
    if (obj->kind() == ValueKind::VK_STRING) {
        std::string str = obj->as_string();
        int p = static_cast<int>(idx->as_int());
        if (1 <= p && p <= static_cast<int>(str.size())) {
            return track(std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING,
                std::string(1, str[static_cast<std::size_t>(p - 1)])));
        }
        return track(std::make_shared<ErrorValue>(
            VALUE_ERROR, "Index out of range, size: " + std::to_string(str.size()) +
                             ", position: " + std::to_string(p)));
    }
    if (obj->kind() == ValueKind::VK_HASH_TABLE) {
        return track(static_cast<HashTableValue*>(obj)->get(ref(idx)));
    }
    if (obj->kind() != ValueKind::VK_ARRAY) {
        return track(std::make_shared<ErrorValue>(
            VALUE_ERROR, "Access can only apply on array, find " + obj->get_type() + "\n"));
    }
    return track(static_cast<ArrayValue*>(obj)->get_at(static_cast<int>(idx->as_int())));
}

Value* rt_index_assign(Value* obj, Value* idx, Value* v) {
    if (obj->kind() == ValueKind::VK_ARRAY) {
        static_cast<ArrayValue*>(obj)->set_at(static_cast<int>(idx->as_int()), ref(v));
        return v;
    }
    if (obj->kind() == ValueKind::VK_HASH_TABLE) {
        return track(static_cast<HashTableValue*>(obj)->set(ref(idx), ref(v)));
    }
    return track(std::make_shared<ErrorValue>(VALUE_ERROR,
                                              "Access can only apply on array or object member\n"));
}

Value* rt_member_access(Value* obj, const char* name) {
    ValueKind ok = obj->kind();
    if (ok == ValueKind::VK_INSTANCE) {
        return track(static_cast<InstanceValue*>(obj)->get_member(name, ref(obj)));
    }
    if (ok == ValueKind::VK_ARRAY || ok == ValueKind::VK_STRING || ok == ValueKind::VK_HASH_TABLE ||
        ok == ValueKind::VK_FILE) {
        return track(std::make_shared<BoundMethodValue>(ref(obj), name));
    }
    return track(std::make_shared<ErrorValue>(
        VALUE_ERROR, obj->get_num() + " has no member " + std::string(name) + "\n"));
}

Value* rt_member_assign(Value* obj, const char* name, Value* v) {
    if (obj->kind() == ValueKind::VK_INSTANCE) {
        static_cast<InstanceValue*>(obj)->set_member(name, ref(v));
        return v;
    }
    return track(std::make_shared<ErrorValue>(
        VALUE_ERROR, "Assignment to member only supported for Struct Instances\n"));
}

Value* rt_member_get_ic(Value* obj, const char* name, void** cache_struct, int64_t* cache_slot) {
    if (obj->kind() == ValueKind::VK_INSTANCE) {
        auto* inst = static_cast<InstanceValue*>(obj);
        if (inst->struct_def.get() == *cache_struct) {
            return track(inst->get_slot(static_cast<std::size_t>(*cache_slot)));
        }
        int slot = inst->struct_def->find_slot(name);
        if (slot >= 0) {
            *cache_struct = inst->struct_def.get();
            *cache_slot = slot;
            return track(inst->get_slot(static_cast<std::size_t>(slot)));
        }
        return track(inst->get_member(name, ref(obj)));
    }
    return rt_member_access(obj, name);
}

Value* rt_member_set_ic(Value* obj, const char* name, Value* v, void** cache_struct,
                        int64_t* cache_slot) {
    if (obj->kind() == ValueKind::VK_INSTANCE) {
        auto* inst = static_cast<InstanceValue*>(obj);
        if (inst->struct_def.get() == *cache_struct) {
            inst->set_slot(static_cast<std::size_t>(*cache_slot), ref(v));
            return v;
        }
        int slot = inst->struct_def->find_slot(name);
        if (slot >= 0) {
            *cache_struct = inst->struct_def.get();
            *cache_slot = slot;
            inst->set_slot(static_cast<std::size_t>(slot), ref(v));
            return v;
        }
        inst->set_member(name, ref(v));
        return v;
    }
    return rt_member_assign(obj, name, v);
}

Value* rt_make_algo(const char* name, Value* (*fn)(), const char* const* arg_names, int64_t nargs,
                    int64_t memoizable) {
    return track(make_compiled_algo(name, fn, arg_names, nargs, memoizable));
}

Value* rt_define_algo(const char* name, Value* (*fn)(), const char* const* arg_names, int64_t nargs,
                      int64_t memoizable) {
    std::shared_ptr<Value> algo = make_compiled_algo(name, fn, arg_names, nargs, memoizable);
    current_scope().set(name, algo);
    return algo.get();
}

Value* rt_define_struct(const char* name, const char* const* member_names, int64_t nmembers,
                        const char* const* method_names, Value** methods, int64_t nmethods) {
    std::vector<std::string> members;
    members.reserve(static_cast<std::size_t>(nmembers));
    for (int64_t i = 0; i < nmembers; ++i) {
        members.emplace_back(member_names[i]);
    }

    std::map<std::string, std::shared_ptr<Value>> method_map;
    for (int64_t i = 0; i < nmethods; ++i) {
        method_map[method_names[i]] = ref(methods[i]);
    }

    std::shared_ptr<Value> struct_value = std::make_shared<StructValue>(name, members, method_map);
    current_scope().set(name, struct_value);
    return struct_value.get();
}

Value* rt_struct_add_method(const char* struct_name, const char* method_name, Value* method) {
    std::shared_ptr<Value> struct_value = current_scope().get(struct_name);
    if (struct_value->kind() == ValueKind::VK_STRUCT) {
        static_cast<StructValue*>(struct_value.get())->methods[method_name] = ref(method);
    }
    return method;
}

Value* rt_call(Value* callee, Value** argv, int64_t argc) {
    if (auto* compiled = dynamic_cast<CompiledAlgoValue*>(callee)) {
        return track(call_compiled(compiled, argv, argc, nullptr, nullptr));
    }

    if (callee->kind() == ValueKind::VK_STRUCT) {
        auto* struct_val = static_cast<StructValue*>(callee);
        auto instance = std::make_shared<InstanceValue>(
            std::static_pointer_cast<StructValue>(struct_val->shared_from_this()));
        auto ctor_it = struct_val->methods.find("constructor");
        if (ctor_it != struct_val->methods.end()) {
            if (auto* compiled_ctor = dynamic_cast<CompiledAlgoValue*>(ctor_it->second.get())) {
                std::shared_ptr<Value> ret =
                    call_compiled(compiled_ctor, argv, argc, &current_scope(), instance);
                if (ret->kind() == ValueKind::VK_ERROR) {
                    rt_fail(ret);
                }
                return track(std::move(instance));
            }
        } else if (argc == 0) {
            return track(std::move(instance));
        }
    }

    ValueList args;
    args.reserve(static_cast<std::size_t>(argc));
    for (int64_t i = 0; i < argc; ++i) {
        args.push_back(ref(argv[i]));
    }

    if (auto* builtin = dynamic_cast<BuiltinAlgoValue*>(callee)) {
        return track(builtin->execute_evaluated(args));
    }

    NodeList arg_nodes;
    arg_nodes.reserve(static_cast<std::size_t>(argc));
    for (const auto& arg : args) {
        arg_nodes.push_back(std::make_shared<PrecomputedNode>(arg));
    }
    return track(callee->execute(arg_nodes, &current_scope()));
}

Value* rt_call_method(Value* obj, const char* method_name, Value** argv, int64_t argc) {
    ValueKind ok = obj->kind();
    if (ok == ValueKind::VK_ARRAY) {
        auto* arr = static_cast<ArrayValue*>(obj);
        std::string m(method_name);
        if (m == "size" && argc == 0) {
            return rt_make_int(static_cast<int64_t>(arr->raw_size()));
        }
        if ((m == "push" || m == "push_back") && argc == 1) {
            arr->push_back(ref(argv[0]));
            return argv[0];
        }
        if ((m == "pop" || m == "pop_back") && argc == 0) {
            if (arr->empty()) {
                std::cout << "Cannot " << m << " from an empty array\n";
                return rt_make_none();
            }
            return track(arr->pop_back());
        }
    }

    if (ok == ValueKind::VK_INSTANCE) {
        auto* inst = static_cast<InstanceValue*>(obj);
        auto mfound = inst->struct_def->methods.find(method_name);
        if (mfound != inst->struct_def->methods.end()) {
            if (auto* compiled = dynamic_cast<CompiledAlgoValue*>(mfound->second.get())) {
                return track(call_compiled(compiled, argv, argc, &current_scope(), ref(obj)));
            }
        }
        int slot = inst->struct_def->find_slot(method_name);
        if (slot >= 0) {
            Value* fn_val = inst->get_slot(static_cast<std::size_t>(slot)).get();
            return rt_call(fn_val, argv, argc);
        }
    }

    ValueList args;
    args.reserve(static_cast<std::size_t>(argc));
    for (int64_t i = 0; i < argc; ++i) {
        args.push_back(ref(argv[i]));
    }

    if (ok == ValueKind::VK_ARRAY || ok == ValueKind::VK_STRING || ok == ValueKind::VK_HASH_TABLE ||
        ok == ValueKind::VK_FILE) {
        return track(dispatch_builtin_method(ref(obj), method_name, args));
    }

    Value* bound = rt_member_access(obj, method_name);
    return rt_call(bound, argv, argc);
}

int64_t rt_frame_mark() { return static_cast<int64_t>(arena.size()); }

void rt_frame_push() {}

void rt_frame_release(int64_t mark) {
    if (mark >= 0 && static_cast<std::size_t>(mark) < arena.size()) {
        arena.resize(static_cast<std::size_t>(mark));
    }
}

int64_t rt_loop_slot_alloc() {
    auto slot = static_cast<int64_t>(arena.size());
    arena.push_back(none_value());
    return slot;
}

void rt_loop_keep(int64_t slot_index, Value* v) {
    arena[static_cast<std::size_t>(slot_index)] = ref(v);
}

}  // extern "C"

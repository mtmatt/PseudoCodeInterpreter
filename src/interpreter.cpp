/// --------------------
/// Interpreter
/// --------------------

#include "interpreter.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "jit.h"
#include "node.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

namespace {
constexpr int JIT_HOT_THRESHOLD = 8;
thread_local ExecutionMetrics* current_metrics = nullptr;

bool is_jit_root(const std::shared_ptr<Node>& node) {
    if (!node) return false;
    std::string type = node->get_type();
    return type == NODE_BINOP || type == NODE_UNARYOP || type == NODE_ALGOCALL;
}

bool has_assignment_node(const std::shared_ptr<Node>& node) {
    if (!node) return false;
    std::string type = node->get_type();
    if (type == NODE_VARASSIGN || type == NODE_ARRASSIGN) {
        return true;
    }
    if (type == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (has_assignment_node(if_node->get_condition())) return true;
        for (const auto& expr : if_node->get_expr()) {
            if (has_assignment_node(expr)) return true;
        }
        for (const auto& expr : if_node->get_else()) {
            if (has_assignment_node(expr)) return true;
        }
        return false;
    }
    for (const auto& child : node->get_child()) {
        if (has_assignment_node(child)) return true;
    }
    return false;
}
}  // namespace

ExecutionMetrics* Interpreter::active_metrics() { return current_metrics; }

void Interpreter::set_active_metrics(ExecutionMetrics* metrics) { current_metrics = metrics; }

std::shared_ptr<Value> Interpreter::visit(std::shared_ptr<Node> node) {
    if (current_metrics != nullptr) {
        ++current_metrics->steps;
        if (current_metrics->max_steps_limit > 0 &&
            current_metrics->steps > current_metrics->max_steps_limit) {
            current_metrics->step_limit_exceeded = true;
            return std::make_shared<ErrorValue>(VALUE_ERROR, "__STEP_LIMIT__");
        }
    } else if (std::optional<std::shared_ptr<Value>> jit_result = try_visit_jit(node)) {
        return *jit_result;
    }

    std::string type = node->get_type();
    if (type == NODE_VALUE) return visit_number(node);
    if (type == NODE_VARACCESS) return visit_var_access(node);
    if (type == NODE_VARASSIGN) return visit_var_assign(node);
    if (type == NODE_BINOP) return visit_bin_op(node);
    if (type == NODE_UNARYOP) return visit_unary_op(node);
    if (type == NODE_IF) return visit_if(node);
    if (type == NODE_FOR) return visit_for(node);
    if (type == NODE_FOREACH) return visit_foreach(node);
    if (type == NODE_WHILE) return visit_while(node);
    if (type == NODE_REPEAT) return visit_repeat(node);
    if (type == NODE_ALGODEF) return visit_algo_def(node);
    if (type == NODE_STRUCTDEF) return visit_struct_def(node);
    if (type == NODE_ALGOCALL) return visit_algo_call(node);
    if (type == NODE_ARRAY) return visit_array(node);
    if (type == NODE_ARRACCESS) return visit_array_access(node);
    if (type == NODE_ARRASSIGN) return visit_array_assign(node);
    if (type == NODE_MEMACCESS) return visit_member_access(node);
    if (type == NODE_RETURN) return visit_return(node);
    if (type == NODE_BREAK) return std::make_shared<ControlValue>(VALUE_BREAK);
    if (type == NODE_CONTINUE) return std::make_shared<ControlValue>(VALUE_CONTINUE);
    if (type == NODE_PRECOMPUTED) {
        return dynamic_cast<PrecomputedNode*>(node.get())->get_value();
    }
    return std::make_shared<ErrorValue>(VALUE_ERROR, "Fail to get result\n");
}

std::optional<std::shared_ptr<Value>> Interpreter::try_visit_jit(
    const std::shared_ptr<Node>& node) {
    static std::unordered_map<std::size_t, JitCacheEntry> jit_cache;

    if (!is_jit_root(node)) {
        return std::nullopt;
    }

    JitCacheEntry& entry = jit_cache[node->get_id()];
    if (entry.disabled) {
        return std::nullopt;
    }

    if (entry.program) {
        return entry.program->execute(symbol_table);
    }

    ++entry.hits;
    if (entry.hits < JIT_HOT_THRESHOLD) {
        return std::nullopt;
    }

    entry.program = ExpressionJit::compile(node);
    if (!entry.program) {
        entry.disabled = true;
        return std::nullopt;
    }

    return entry.program->execute(symbol_table);
}

std::shared_ptr<Value> Interpreter::visit_number(std::shared_ptr<Node> node) {
    std::string tok_type = node->get_tok()->get_type();
    if (tok_type == TOKEN_INT) {
        return make_int_value(std::stoll(node->get_tok()->get_value()));
    }
    if (tok_type == TOKEN_FLOAT) {
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    std::stod(node->get_tok()->get_value()));
    }
    if (tok_type == TOKEN_STRING) {
        return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                         node->get_tok()->get_value());
    }
    return std::make_shared<ErrorValue>(VALUE_ERROR, "Not a value type\n");
}

std::shared_ptr<Value> Interpreter::visit_var_access(std::shared_ptr<Node> node) {
    return symbol_table.get(node->get_name());
}

std::shared_ptr<Value> Interpreter::visit_var_assign(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    std::string var_name = node->get_name();
    if (child[0]->get_type() == NODE_BINOP && child[0]->get_tok()->get_type() == TOKEN_ADD) {
        NodeList add_child = child[0]->get_child();
        if (add_child[0]->get_type() == NODE_VARACCESS && add_child[0]->get_name() == var_name) {
            std::shared_ptr<Value> current = symbol_table.get(var_name);
            if (current->kind() == ValueKind::VK_STRING && current.use_count() <= 2) {
                std::shared_ptr<Value> suffix = visit(add_child[1]);
                if (suffix->kind() == ValueKind::VK_ERROR) {
                    return suffix;
                }
                if (suffix->kind() == ValueKind::VK_STRING &&
                    current->append_string(suffix->as_string())) {
                    return current;
                }
            }
        }
    }
    std::shared_ptr<Value> value = visit(child[0]);
    if (value->kind() == ValueKind::VK_ERROR) return value;
    symbol_table.set(var_name, value);
    return value;
}

std::shared_ptr<Value> Interpreter::visit_bin_op(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    std::shared_ptr<Value> a = visit(child[0]);
    if (a->kind() == ValueKind::VK_ERROR) return a;
    std::shared_ptr<Token> op_tok = node->get_tok();
    if (op_tok->get_type() == TOKEN_KEYWORD && op_tok->get_value() == "and") {
        if (a->as_int() == 0) return make_int_value(0);
        std::shared_ptr<Value> b = visit(child[1]);
        if (b->kind() == ValueKind::VK_ERROR) return b;
        return make_bool_value(b->as_int() != 0);
    }
    if (op_tok->get_type() == TOKEN_KEYWORD && op_tok->get_value() == "or") {
        if (a->as_int() != 0) return make_int_value(1);
        std::shared_ptr<Value> b = visit(child[1]);
        if (b->kind() == ValueKind::VK_ERROR) return b;
        return make_bool_value(b->as_int() != 0);
    }
    std::shared_ptr<Value> b = visit(child[1]);
    if (b->kind() == ValueKind::VK_ERROR) return b;
    return bin_op(a, b, op_tok);
}

std::shared_ptr<Value> Interpreter::visit_unary_op(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    std::shared_ptr<Value> a = visit(child[0]);
    if (a->kind() == ValueKind::VK_ERROR) return a;
    return unary_op(a, node->get_tok());
}

std::shared_ptr<Value> Interpreter::visit_array(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    ValueList array_value;
    array_value.reserve(child.size());
    for (std::size_t i{0}; i < child.size(); ++i) {
        std::shared_ptr<Value> elem = visit(child[i]);
        if (elem->kind() == ValueKind::VK_ERROR) return elem;
        array_value.push_back(std::move(elem));
    }
    if (current_metrics != nullptr) {
        current_metrics->allocations += static_cast<int64_t>(array_value.size()) + 1;
    }
    return std::make_shared<ArrayValue>(std::move(array_value));
}

std::shared_ptr<Value> Interpreter::visit_array_access(std::shared_ptr<Node> node) {
    NodeList child{node->get_child()};
    std::shared_ptr<Value> arr{visit(child[0])};
    if (arr->kind() == ValueKind::VK_ERROR) return arr;
    std::shared_ptr<Value> index{visit(child[1])};
    if (index->kind() == ValueKind::VK_ERROR) return index;

    if (arr->kind() == ValueKind::VK_STRING) {
        std::string str = arr->as_string();
        int p = static_cast<int>(index->as_int());
        if (1 <= p && p <= static_cast<int>(str.size())) {
            return std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING,
                std::string(1, str[static_cast<std::size_t>(p - 1)]));
        }
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, "Index out of range, size: " + std::to_string(str.size()) +
                             ", position: " + std::to_string(p));
    }
    if (arr->kind() == ValueKind::VK_HASH_TABLE) {
        return static_cast<HashTableValue*>(arr.get())->get(index);
    }
    if (arr->kind() != ValueKind::VK_ARRAY) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, "Access can only apply on array, find " + arr->get_type() + "\n");
    }
    return static_cast<ArrayValue*>(arr.get())->get_at(static_cast<int>(index->as_int()));
}

std::shared_ptr<Value> Interpreter::visit_array_assign(std::shared_ptr<Node> node) {
    NodeList child{node->get_child()};
    if (child[0]->get_type() == NODE_MEMACCESS) {
        std::shared_ptr<Node> obj_node = child[0]->get_child()[0];
        std::shared_ptr<Node> member_node = child[0]->get_child()[1];

        std::shared_ptr<Value> obj = visit(obj_node);
        if (obj->kind() == ValueKind::VK_ERROR) return obj;
        if (obj->kind() == ValueKind::VK_INSTANCE) {
            auto* inst = static_cast<InstanceValue*>(obj.get());
            std::shared_ptr<Value> val = visit(child[1]);
            if (val->kind() == ValueKind::VK_ERROR) return val;
            inst->set_member(member_node->get_name(), val);
            return val;
        }
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, "Assignment to member only supported for Struct Instances\n");
    }
    if (child[0]->get_type() != NODE_ARRACCESS) {
        return std::make_shared<ErrorValue>(VALUE_ERROR,
                                            "Access can only apply on array or object member\n");
    }
    NodeList access_child{child[0]->get_child()};
    std::shared_ptr<Value> obj{visit(access_child[0])};
    if (obj->kind() == ValueKind::VK_ERROR) return obj;
    std::shared_ptr<Value> key{visit(access_child[1])};
    if (key->kind() == ValueKind::VK_ERROR) return key;
    std::shared_ptr<Value> value{visit(child[1])};
    if (value->kind() == ValueKind::VK_ERROR) return value;

    if (obj->kind() == ValueKind::VK_HASH_TABLE) {
        return static_cast<HashTableValue*>(obj.get())->set(key, value);
    }
    if (obj->kind() != ValueKind::VK_ARRAY) {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, "Access can only apply on array, find " + obj->get_type() + "\n");
    }
    return static_cast<ArrayValue*>(obj.get())->set_at(static_cast<int>(key->as_int()), value);
}

std::shared_ptr<Value> Interpreter::visit_member_access(std::shared_ptr<Node> node) {
    NodeList child{node->get_child()};
    std::shared_ptr<Value> obj{visit(child[0])};
    if (obj->kind() == ValueKind::VK_ERROR) return obj;
    std::shared_ptr<Node>& member{child[1]};

    if (obj->kind() == ValueKind::VK_ARRAY || obj->kind() == ValueKind::VK_STRING ||
        obj->kind() == ValueKind::VK_HASH_TABLE || obj->kind() == ValueKind::VK_FILE) {
        return std::make_shared<BoundMethodValue>(obj, member->get_name());
    }
    if (obj->kind() == ValueKind::VK_INSTANCE) {
        auto* inst = static_cast<InstanceValue*>(obj.get());
        return inst->get_member(member->get_name(), obj);
    }
    return std::make_shared<ErrorValue>(
        VALUE_ERROR, obj->get_num() + " has no member " + member->get_name() + "\n");
}

std::shared_ptr<Value> Interpreter::visit_if(std::shared_ptr<Node> node) {
    auto* if_node = dynamic_cast<IfNode*>(node.get());
    std::shared_ptr<Value> cond = visit(if_node->get_condition());
    if (cond->kind() == ValueKind::VK_ERROR) return cond;
    if (cond->is_one()) {
        std::shared_ptr<Value> ret;
        for (const auto& expr : if_node->get_expr()) {
            ret = visit(expr);
            ValueKind rk = ret->kind();
            if (rk == ValueKind::VK_ERROR || rk == ValueKind::VK_RETURN ||
                rk == ValueKind::VK_BREAK || rk == ValueKind::VK_CONTINUE) {
                return ret;
            }
        }
        return ret;
    }
    if (!if_node->get_else().empty()) {
        std::shared_ptr<Value> ret;
        for (const auto& expr : if_node->get_else()) {
            ret = visit(expr);
            ValueKind rk = ret->kind();
            if (rk == ValueKind::VK_ERROR || rk == ValueKind::VK_RETURN ||
                rk == ValueKind::VK_BREAK || rk == ValueKind::VK_CONTINUE) {
                return ret;
            }
        }
        return ret;
    }
    return make_int_value(0);
}

std::shared_ptr<Value> Interpreter::visit_for(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    std::shared_ptr<Value> i = visit(child[0]);
    if (i->kind() == ValueKind::VK_ERROR) return i;
    std::shared_ptr<Value> step;
    if (child[2] != nullptr) {
        step = visit(child[2]);
        if (step->kind() == ValueKind::VK_ERROR) return step;
    } else {
        step = make_int_value(1);
    }
    std::shared_ptr<Value> end_value = visit(child[1]);
    if (end_value->kind() == ValueKind::VK_ERROR) return end_value;
    std::function<bool(const std::shared_ptr<Value>&, const std::shared_ptr<Value>&)> condition;
    if (step->as_double() > 0) {
        condition = [](const std::shared_ptr<Value>& cur,
                       const std::shared_ptr<Value>& end) -> bool {
            if (cur->kind() == ValueKind::VK_FLOAT || end->kind() == ValueKind::VK_FLOAT)
                return cur->as_double() <= end->as_double();
            return cur->as_int() <= end->as_int();
        };
    } else if (step->as_double() < 0) {
        condition = [](const std::shared_ptr<Value>& cur,
                       const std::shared_ptr<Value>& end) -> bool {
            if (cur->kind() == ValueKind::VK_FLOAT || end->kind() == ValueKind::VK_FLOAT)
                return cur->as_double() >= end->as_double();
            return cur->as_int() >= end->as_int();
        };
    } else {
        return std::make_shared<ErrorValue>(VALUE_ERROR, "Infinite for loop\n");
    }

    std::string fast_assign_name;
    std::optional<JitProgram> fast_assign_program;
    std::optional<JitProgram> fast_array_index_program;
    std::optional<JitProgram> fast_array_value_program;
    ArrayValue* fast_array = nullptr;
    std::string fast_call_assign_name;
    std::vector<std::string> fast_call_arg_names;
    std::vector<JitProgram> fast_call_arg_programs;
    std::optional<JitProgram> fast_call_body_program;
    if (current_metrics == nullptr && !collect_loop_results && child.size() == 4) {
        if (child[3]->get_type() == NODE_VARASSIGN) {
            NodeList assign_child = child[3]->get_child();
            fast_assign_name = child[3]->get_name();
            fast_assign_program = ExpressionJit::compile(assign_child[0]);
            if (!fast_assign_program && assign_child[0]->get_type() == NODE_ALGOCALL) {
                auto* call_node = dynamic_cast<AlgorithmCallNode*>(assign_child[0].get());
                if (call_node->get_call()->get_type() == NODE_VARACCESS) {
                    std::shared_ptr<Value> callee = symbol_table.get(call_node->get_name());
                    auto* algo = dynamic_cast<AlgoValue*>(callee.get());
                    if (algo) {
                        auto* algo_node =
                            dynamic_cast<AlgorithmDefNode*>(algo->get_node_ptr().get());
                        if (algo_node && algo_node->get_body().size() == 1 &&
                            algo_node->get_body()[0]->get_type() == NODE_RETURN &&
                            call_node->get_args().size() == algo->get_arg_names().size()) {
                            NodeList return_child = algo_node->get_body()[0]->get_child();
                            fast_call_body_program = ExpressionJit::compile(return_child[0]);
                            if (fast_call_body_program) {
                                bool args_compiled = true;
                                for (const auto& arg : call_node->get_args()) {
                                    std::optional<JitProgram> arg_program =
                                        ExpressionJit::compile(arg);
                                    if (!arg_program) {
                                        args_compiled = false;
                                        break;
                                    }
                                    fast_call_arg_programs.push_back(std::move(*arg_program));
                                }
                                if (args_compiled) {
                                    fast_call_assign_name = child[3]->get_name();
                                    fast_call_arg_names = algo->get_arg_names();
                                } else {
                                    fast_call_body_program.reset();
                                    fast_call_arg_programs.clear();
                                }
                            }
                        }
                    }
                }
            }
        } else if (child[3]->get_type() == NODE_ARRASSIGN) {
            NodeList assign_child = child[3]->get_child();
            if (assign_child[0]->get_type() == NODE_ARRACCESS) {
                NodeList access_child = assign_child[0]->get_child();
                if (access_child[0]->get_type() == NODE_VARACCESS) {
                    std::shared_ptr<Value> array = symbol_table.get(access_child[0]->get_name());
                    if (array->kind() == ValueKind::VK_ARRAY) {
                        fast_array = static_cast<ArrayValue*>(array.get());
                        fast_array_index_program = ExpressionJit::compile(access_child[1]);
                        fast_array_value_program = ExpressionJit::compile(assign_child[1]);
                    }
                }
            }
        }
    }

    ValueList ret;
    std::string loop_var_name = child[0]->get_name();
    while (condition(i, end_value)) {
        if (current_metrics != nullptr) {
            ++current_metrics->loop_iterations;
        }
        if (fast_assign_program) {
            std::optional<std::shared_ptr<Value>> val = fast_assign_program->execute(symbol_table);
            if (!val) {
                fast_assign_program.reset();
                std::shared_ptr<Value> fallback = visit(child[3]);
                if (fallback->kind() == ValueKind::VK_ERROR ||
                    fallback->kind() == ValueKind::VK_RETURN)
                    return fallback;
                if (fallback->kind() == ValueKind::VK_BREAK) goto end_for_loop;
                if (fallback->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
            } else {
                if ((*val)->kind() == ValueKind::VK_ERROR || (*val)->kind() == ValueKind::VK_RETURN)
                    return *val;
                symbol_table.set(fast_assign_name, *val);
            }
        } else if (fast_call_body_program) {
            ValueList saved_values;
            std::vector<bool> had_saved_values;
            bool failed = false;
            for (std::size_t arg_index = 0; arg_index < fast_call_arg_programs.size();
                 ++arg_index) {
                std::optional<std::shared_ptr<Value>> arg =
                    fast_call_arg_programs[arg_index].execute(symbol_table);
                if (!arg || (*arg)->kind() == ValueKind::VK_ERROR) {
                    if (arg && (*arg)->kind() == ValueKind::VK_ERROR) return *arg;
                    failed = true;
                    break;
                }
                const std::string& arg_name = fast_call_arg_names[arg_index];
                had_saved_values.push_back(symbol_table.contains_local(arg_name));
                saved_values.push_back(symbol_table.get_local(arg_name));
                symbol_table.set(arg_name, *arg);
            }

            if (!failed) {
                std::optional<std::shared_ptr<Value>> val =
                    fast_call_body_program->execute(symbol_table);
                if (!val) {
                    failed = true;
                } else if ((*val)->kind() == ValueKind::VK_ERROR ||
                           (*val)->kind() == ValueKind::VK_RETURN) {
                    return *val;
                } else if ((*val)->kind() == ValueKind::VK_BREAK) {
                    goto end_for_loop;
                } else if ((*val)->kind() == ValueKind::VK_CONTINUE) {
                    goto next_for_iteration;
                } else {
                    symbol_table.set(fast_call_assign_name, *val);
                }
            }

            for (int arg_index = static_cast<int>(had_saved_values.size()) - 1; arg_index >= 0;
                 --arg_index) {
                auto idx = static_cast<std::size_t>(arg_index);
                if (had_saved_values[idx]) {
                    symbol_table.set(fast_call_arg_names[idx], saved_values[idx]);
                } else {
                    symbol_table.erase(fast_call_arg_names[idx]);
                }
            }

            if (failed) {
                fast_call_body_program.reset();
                std::shared_ptr<Value> fallback = visit(child[3]);
                if (fallback->kind() == ValueKind::VK_ERROR ||
                    fallback->kind() == ValueKind::VK_RETURN)
                    return fallback;
                if (fallback->kind() == ValueKind::VK_BREAK) goto end_for_loop;
                if (fallback->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
            }
        } else if (fast_array && fast_array_index_program && fast_array_value_program) {
            std::optional<std::shared_ptr<Value>> index =
                fast_array_index_program->execute(symbol_table);
            std::optional<std::shared_ptr<Value>> val =
                fast_array_value_program->execute(symbol_table);
            if (!index || !val) {
                fast_array = nullptr;
                std::shared_ptr<Value> fallback = visit(child[3]);
                if (fallback->kind() == ValueKind::VK_ERROR ||
                    fallback->kind() == ValueKind::VK_RETURN)
                    return fallback;
                if (fallback->kind() == ValueKind::VK_BREAK) goto end_for_loop;
                if (fallback->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
            } else {
                if ((*index)->kind() == ValueKind::VK_ERROR) return *index;
                if ((*val)->kind() == ValueKind::VK_ERROR || (*val)->kind() == ValueKind::VK_RETURN)
                    return *val;
                if ((*val)->kind() == ValueKind::VK_BREAK) goto end_for_loop;
                if ((*val)->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
                fast_array->set_at(static_cast<int>((*index)->as_int()), *val);
            }
        } else if (child.size() == 4) {
            std::shared_ptr<Value> val = visit(child[3]);
            if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                return val;
            if (val->kind() == ValueKind::VK_BREAK) goto end_for_loop;
            if (val->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
            if (collect_loop_results) {
                ret.push_back(val);
            }
        } else {
            for (std::size_t index{3}; index < child.size(); ++index) {
                std::shared_ptr<Value> val{visit(child[index])};
                if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                    return val;
                if (val->kind() == ValueKind::VK_BREAK) goto end_for_loop;
                if (val->kind() == ValueKind::VK_CONTINUE) goto next_for_iteration;
            }
        }
    next_for_iteration:
        std::shared_ptr<Value> next_i =
            (i->kind() == ValueKind::VK_INT && step->kind() == ValueKind::VK_INT)
                ? make_int_value(i->as_int() + step->as_int())
                : (i + step);
        symbol_table.set(loop_var_name, next_i);
        i = std::move(next_i);
    }
end_for_loop:
    if (!collect_loop_results) {
        return none_value();
    }
    if (child.size() != 4) ret.push_back(none_value());
    return std::make_shared<ArrayValue>(std::move(ret));
}

std::shared_ptr<Value> Interpreter::visit_foreach(std::shared_ptr<Node> node) {
    auto* foreach_node = dynamic_cast<ForEachNode*>(node.get());
    std::shared_ptr<Value> container = visit(foreach_node->get_iterable());
    if (container->kind() == ValueKind::VK_ERROR) return container;

    ValueList items;
    if (container->kind() == ValueKind::VK_ARRAY) {
        auto* arr = static_cast<ArrayValue*>(container.get());
        std::size_t n = arr->raw_size();
        items.reserve(n);
        for (std::size_t idx = 1; idx <= n; ++idx) {
            items.push_back(arr->get_at(static_cast<int>(idx)));
        }
    } else if (container->kind() == ValueKind::VK_STRING) {
        std::string text = container->as_string();
        items.reserve(text.size());
        for (char ch : text) {
            items.push_back(std::make_shared<TypedValue<std::string>>(
                VALUE_STRING, ValueKind::VK_STRING, std::string(1, ch)));
        }
    } else if (container->kind() == ValueKind::VK_HASH_TABLE) {
        items = static_cast<HashTableValue*>(container.get())->key_list();
    } else {
        return std::make_shared<ErrorValue>(
            VALUE_ERROR, "Cannot iterate over value of type " + container->get_type() + "\n");
    }

    std::string var_name = foreach_node->get_name();
    const NodeList& body = foreach_node->get_body();
    ValueList ret;

    for (const auto& item : items) {
        if (current_metrics != nullptr) {
            ++current_metrics->loop_iterations;
        }
        symbol_table.set(var_name, item);
        if (body.size() == 1) {
            std::shared_ptr<Value> val = visit(body[0]);
            if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                return val;
            if (val->kind() == ValueKind::VK_BREAK) break;
            if (val->kind() == ValueKind::VK_CONTINUE) continue;
            if (collect_loop_results) {
                ret.push_back(val);
            }
        } else {
            bool should_break = false;
            bool should_continue = false;
            for (const auto& stmt : body) {
                std::shared_ptr<Value> val = visit(stmt);
                if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                    return val;
                if (val->kind() == ValueKind::VK_BREAK) {
                    should_break = true;
                    break;
                }
                if (val->kind() == ValueKind::VK_CONTINUE) {
                    should_continue = true;
                    break;
                }
            }
            if (should_break) break;
            if (should_continue) continue;
        }
    }

    if (!collect_loop_results) {
        return none_value();
    }
    return std::make_shared<ArrayValue>(std::move(ret));
}

std::shared_ptr<Value> Interpreter::visit_while(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    ValueList ret;
    while (true) {
        std::shared_ptr<Value> cond = visit(child[0]);
        if (cond->kind() == ValueKind::VK_ERROR) return cond;
        if (cond->as_int() != 1) break;
        if (current_metrics != nullptr) {
            ++current_metrics->loop_iterations;
        }
        if (child.size() == 2) {
            std::shared_ptr<Value> val = visit(child[1]);
            if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                return val;
            if (val->kind() == ValueKind::VK_BREAK) break;
            if (val->kind() == ValueKind::VK_CONTINUE) continue;
            if (collect_loop_results) {
                ret.push_back(val);
            }
        } else {
            bool should_continue = false;
            bool should_break = false;
            for (std::size_t index{1}; index < child.size(); ++index) {
                std::shared_ptr<Value> val{visit(child[index])};
                if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                    return val;
                if (val->kind() == ValueKind::VK_BREAK) {
                    should_break = true;
                    break;
                }
                if (val->kind() == ValueKind::VK_CONTINUE) {
                    should_continue = true;
                    break;
                }
            }
            if (should_break) break;
            if (should_continue) continue;
        }
    }
    if (!collect_loop_results) {
        return none_value();
    }
    return std::make_shared<ArrayValue>(std::move(ret));
}

std::shared_ptr<Value> Interpreter::visit_repeat(std::shared_ptr<Node> node) {
    NodeList child = node->get_child();
    ValueList ret;
    while (true) {
        if (current_metrics != nullptr) {
            ++current_metrics->loop_iterations;
        }
        if (child.size() == 2) {
            std::shared_ptr<Value> val = visit(child[1]);
            if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                return val;
            if (val->kind() == ValueKind::VK_BREAK) break;
            if (val->kind() == ValueKind::VK_CONTINUE) goto check_repeat_cond;
            if (collect_loop_results) {
                ret.push_back(val);
            }
        } else {
            bool should_continue = false;
            bool should_break = false;
            for (std::size_t index{1}; index < child.size(); ++index) {
                std::shared_ptr<Value> val{visit(child[index])};
                if (val->kind() == ValueKind::VK_ERROR || val->kind() == ValueKind::VK_RETURN)
                    return val;
                if (val->kind() == ValueKind::VK_BREAK) {
                    should_break = true;
                    break;
                }
                if (val->kind() == ValueKind::VK_CONTINUE) {
                    should_continue = true;
                    break;
                }
            }
            if (should_break) break;
            if (should_continue) goto check_repeat_cond;
        }
    check_repeat_cond:
        std::shared_ptr<Value> cond = visit(child[0]);
        if (cond->kind() == ValueKind::VK_ERROR) return cond;
        if (cond->as_int() != 0) break;
    }
    if (!collect_loop_results) {
        return none_value();
    }
    return std::make_shared<ArrayValue>(std::move(ret));
}

std::shared_ptr<Value> Interpreter::visit_algo_def(std::shared_ptr<Node> node) {
    std::string algo_name = node->get_name();
    std::shared_ptr<Value> value = std::make_shared<AlgoValue>(algo_name, node);

    std::size_t pos = algo_name.find("::");
    if (pos != std::string::npos) {
        std::string struct_name = algo_name.substr(0, pos);
        std::string method_name = algo_name.substr(pos + 2);

        std::shared_ptr<Value> struct_val = symbol_table.get(struct_name);
        if (struct_val->kind() == ValueKind::VK_STRUCT) {
            auto* s = static_cast<StructValue*>(struct_val.get());
            s->methods[method_name] = value;
        }
    }

    symbol_table.set(algo_name, value);
    return value;
}

std::shared_ptr<Value> Interpreter::visit_algo_call(std::shared_ptr<Node> node) {
    if (std::optional<std::shared_ptr<Value>> direct = try_visit_direct_method_call(node)) {
        return *direct;
    }

    auto* algo_call_node = dynamic_cast<AlgorithmCallNode*>(node.get());
    std::shared_ptr<Node> algo_node = algo_call_node->get_call();
    std::shared_ptr<Value> algo;
    if (algo_node->get_type() == NODE_VARACCESS) {
        algo = symbol_table.get(algo_call_node->get_name());
    } else {
        algo = visit(algo_node);
    }
    if (algo->kind() == ValueKind::VK_ERROR) return algo;
    return algo->execute(algo_call_node->get_args(), &symbol_table);
}

std::optional<std::shared_ptr<Value>> Interpreter::try_visit_direct_method_call(
    const std::shared_ptr<Node>& node) {
    auto* algo_call_node = dynamic_cast<AlgorithmCallNode*>(node.get());
    if (!algo_call_node) {
        return std::nullopt;
    }

    std::shared_ptr<Node> call_node = algo_call_node->get_call();
    if (call_node->get_type() != NODE_MEMACCESS) {
        return std::nullopt;
    }

    NodeList member_child = call_node->get_child();
    std::shared_ptr<Value> obj = visit(member_child[0]);
    if (obj->kind() == ValueKind::VK_ERROR) {
        return obj;
    }

    std::string method_name = member_child[1]->get_name();
    const NodeList& args = algo_call_node->get_args();

    auto visit_arg = [this](const std::shared_ptr<Node>& arg) -> std::shared_ptr<Value> {
        if (!has_assignment_node(arg)) {
            return visit(arg);
        }
        SymbolTable arg_scope(&symbol_table);
        Interpreter arg_interpreter(arg_scope, collect_loop_results);
        return arg_interpreter.visit(arg);
    };

    ValueList evaluated_args;
    evaluated_args.reserve(args.size());
    for (const auto& arg : args) {
        std::shared_ptr<Value> v = visit_arg(arg);
        if (v->kind() == ValueKind::VK_ERROR) {
            return v;
        }
        evaluated_args.push_back(std::move(v));
    }

    ValueKind okind = obj->kind();
    if (okind == ValueKind::VK_ARRAY || okind == ValueKind::VK_STRING ||
        okind == ValueKind::VK_HASH_TABLE || okind == ValueKind::VK_FILE) {
        return dispatch_builtin_method(obj, method_name, evaluated_args);
    }

    if (okind == ValueKind::VK_INSTANCE) {
        auto* inst = static_cast<InstanceValue*>(obj.get());
        auto mfound = inst->struct_def->methods.find(method_name);
        if (mfound != inst->struct_def->methods.end()) {
            if (auto* algo_val = dynamic_cast<AlgoValue*>(mfound->second.get())) {
                return algo_val->execute_evaluated(evaluated_args, &symbol_table, obj);
            }
        }
        // Might be a callable stored inside a member slot!
        int slot = inst->struct_def->find_slot(method_name);
        if (slot >= 0) {
            std::shared_ptr<Value> fn_val = inst->get_slot(static_cast<std::size_t>(slot));
            if (auto* algo_val = dynamic_cast<AlgoValue*>(fn_val.get())) {
                return algo_val->execute_evaluated(evaluated_args, &symbol_table, nullptr);
            }
        }
    }

    return std::nullopt;
}

std::shared_ptr<Value> Interpreter::bin_op(std::shared_ptr<Value> a, std::shared_ptr<Value> b,
                                           std::shared_ptr<Token> op) {
    const std::string& op_type = op->get_type();
    if (op_type == TOKEN_ADD) return a + b;
    if (op_type == TOKEN_SUB) return a - b;
    if (op_type == TOKEN_MUL) return a * b;
    if (op_type == TOKEN_DIV) return a / b;
    if (op_type == TOKEN_MOD) return a % b;
    if (op_type == TOKEN_POW) return pow(a, b);  // NOLINT(misc-include-cleaner): value.h overload
    if (current_metrics != nullptr) {
        ++current_metrics->comparisons;
    }
    if (op_type == TOKEN_EQUAL) return a == b;
    if (op_type == TOKEN_NEQ) return a != b;
    if (op_type == TOKEN_LESS) return a < b;
    if (op_type == TOKEN_GREATER) return a > b;
    if (op_type == TOKEN_LEQ) return a <= b;
    if (op_type == TOKEN_GEQ) return a >= b;
    if (op_type == TOKEN_KEYWORD && op->get_value() == "in") return contains_in(a, b);
    if (op_type == TOKEN_KEYWORD && op->get_value() == "and") return a && b;
    if (op_type == TOKEN_KEYWORD && op->get_value() == "or") return a || b;

    return std::make_shared<ErrorValue>(VALUE_ERROR, "Not a binary op\n");
}

std::shared_ptr<Value> Interpreter::unary_op(std::shared_ptr<Value> a, std::shared_ptr<Token> op) {
    if (op->get_type() == TOKEN_ADD) return a;
    if (op->get_type() == TOKEN_SUB) return -a;
    if (op->get_type() == TOKEN_KEYWORD && op->get_value() == "not") return !a;
    return std::make_shared<ErrorValue>(VALUE_ERROR, "Not an unary op\n");
}

std::shared_ptr<Value> Interpreter::visit_struct_def(std::shared_ptr<Node> node) {
    auto* struct_node = dynamic_cast<StructDefNode*>(node.get());
    std::string name = struct_node->get_name();
    std::vector<std::string> members;
    for (const auto& tok : struct_node->get_toks()) {
        members.push_back(tok->get_value());
    }

    std::map<std::string, std::shared_ptr<Value>> methods;
    for (const auto& method_node : struct_node->get_child()) {
        std::string method_name = method_node->get_name();
        methods[method_name] = std::make_shared<AlgoValue>(method_name, method_node);
    }

    std::shared_ptr<Value> struct_val = std::make_shared<StructValue>(name, members, methods);
    symbol_table.set(name, struct_val);
    return struct_val;
}

std::shared_ptr<Value> Interpreter::visit_return(std::shared_ptr<Node> node) {
    auto* ret_node = dynamic_cast<ReturnNode*>(node.get());
    std::shared_ptr<Value> val = visit(ret_node->get_child()[0]);
    if (val->kind() == ValueKind::VK_ERROR) return val;
    return std::make_shared<ReturnValue>(val);
}

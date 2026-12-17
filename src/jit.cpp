/// --------------------
/// Adaptive expression JIT
/// --------------------

#include "jit.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "color.h"
#include "node.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

namespace {

struct JitNumber {
    bool is_float{false};
    int64_t int_value{0};
    double float_value{0.0};

    static JitNumber from_int(int64_t value) {
        return JitNumber{false, value, static_cast<double>(value)};
    }

    static JitNumber from_float(double value) {
        return JitNumber{true, static_cast<int64_t>(value), value};
    }

    double as_double() const { return is_float ? float_value : static_cast<double>(int_value); }

    int64_t as_int() const { return is_float ? static_cast<int64_t>(float_value) : int_value; }
};

bool push_binary_op(const std::string& token_type, const std::string& token_value,
                    std::vector<JitInstruction>& instructions) {
    if (token_type == TOKEN_ADD)
        instructions.push_back({JitOp::ADD});
    else if (token_type == TOKEN_SUB)
        instructions.push_back({JitOp::SUB});
    else if (token_type == TOKEN_MUL)
        instructions.push_back({JitOp::MUL});
    else if (token_type == TOKEN_DIV)
        instructions.push_back({JitOp::DIV});
    else if (token_type == TOKEN_MOD)
        instructions.push_back({JitOp::MOD});
    else if (token_type == TOKEN_POW)
        instructions.push_back({JitOp::POW});
    else if (token_type == TOKEN_EQUAL)
        instructions.push_back({JitOp::EQUAL});
    else if (token_type == TOKEN_NEQ)
        instructions.push_back({JitOp::NOT_EQUAL});
    else if (token_type == TOKEN_LESS)
        instructions.push_back({JitOp::LESS});
    else if (token_type == TOKEN_GREATER)
        instructions.push_back({JitOp::GREATER});
    else if (token_type == TOKEN_LEQ)
        instructions.push_back({JitOp::LESS_EQUAL});
    else if (token_type == TOKEN_GEQ)
        instructions.push_back({JitOp::GREATER_EQUAL});
    else if (token_type == TOKEN_KEYWORD && token_value == "and")
        instructions.push_back({JitOp::AND});
    else if (token_type == TOKEN_KEYWORD && token_value == "or")
        instructions.push_back({JitOp::OR});
    else
        return false;
    return true;
}

bool push_unary_op(const std::string& token_type, const std::string& token_value,
                   std::vector<JitInstruction>& instructions) {
    if (token_type == TOKEN_ADD) return true;
    if (token_type == TOKEN_SUB)
        instructions.push_back({JitOp::NEGATE});
    else if (token_type == TOKEN_KEYWORD && token_value == "not")
        instructions.push_back({JitOp::NOT});
    else
        return false;
    return true;
}

bool is_array_method_call(const std::shared_ptr<Node>& node, std::string& array_name,
                          std::string& method_name, NodeList& args);

bool compile_node(const std::shared_ptr<Node>& node, std::vector<JitInstruction>& instructions) {
    if (!node) return false;

    std::string node_type = node->get_type();
    if (node_type == NODE_VALUE) {
        std::shared_ptr<Token> token = node->get_tok();
        if (token->get_type() == TOKEN_INT) {
            instructions.push_back({JitOp::PUSH_INT, std::stoll(token->get_value())});
            return true;
        }
        if (token->get_type() == TOKEN_FLOAT) {
            JitInstruction instruction{JitOp::PUSH_FLOAT};
            instruction.float_value = std::stod(token->get_value());
            instructions.push_back(instruction);
            return true;
        }
        return false;
    }

    if (node_type == NODE_VARACCESS) {
        JitInstruction instruction{JitOp::LOAD_VAR};
        instruction.name = node->get_name();
        instructions.push_back(instruction);
        return true;
    }

    if (node_type == NODE_ARRACCESS) {
        NodeList child = node->get_child();
        if (child.size() != 2 || child[0]->get_type() != NODE_VARACCESS) return false;
        if (!compile_node(child[1], instructions)) return false;
        JitInstruction instruction{JitOp::LOAD_ARRAY};
        instruction.name = child[0]->get_name();
        instructions.push_back(instruction);
        return true;
    }

    if (node_type == NODE_ALGOCALL) {
        std::string array_name;
        std::string method_name;
        NodeList args;
        if (!is_array_method_call(node, array_name, method_name, args)) return false;

        if (method_name == "push" || method_name == "push_back") {
            if (args.size() != 1 || !compile_node(args[0], instructions)) return false;
            JitInstruction instruction{JitOp::PUSH_ARRAY};
            instruction.name = array_name;
            instructions.push_back(instruction);
            return true;
        }

        if (method_name == "pop" || method_name == "pop_back") {
            if (!args.empty()) return false;
            JitInstruction instruction{JitOp::POP_ARRAY};
            instruction.name = array_name;
            instructions.push_back(instruction);
            return true;
        }

        return false;
    }

    if (node_type == NODE_BINOP) {
        NodeList child = node->get_child();
        if (child.size() != 2) return false;
        if (!compile_node(child[0], instructions)) return false;
        if (!compile_node(child[1], instructions)) return false;
        std::shared_ptr<Token> token = node->get_tok();
        return push_binary_op(token->get_type(), token->get_value(), instructions);
    }

    if (node_type == NODE_UNARYOP) {
        NodeList child = node->get_child();
        if (child.size() != 1) return false;
        if (!compile_node(child[0], instructions)) return false;
        std::shared_ptr<Token> token = node->get_tok();
        return push_unary_op(token->get_type(), token->get_value(), instructions);
    }

    return false;
}

std::shared_ptr<Value> to_value(const JitNumber& number) {
    if (number.is_float) {
        return std::make_shared<TypedValue<double>>(VALUE_FLOAT, ValueKind::VK_FLOAT,
                                                    number.float_value);
    }
    return make_int_value(number.int_value);
}

std::shared_ptr<Value> runtime_error(const std::string& message) {
    return std::make_shared<ErrorValue>(VALUE_ERROR,
                                        Color(0xFF, 0x39, 0x6E).get() + message + RESET);
}

bool is_array_method_call(const std::shared_ptr<Node>& node, std::string& array_name,
                          std::string& method_name, NodeList& args) {
    if (node->get_type() != NODE_ALGOCALL) return false;
    auto* call_node = dynamic_cast<AlgorithmCallNode*>(node.get());
    std::shared_ptr<Node> callee = call_node->get_call();
    if (callee->get_type() != NODE_MEMACCESS) return false;
    NodeList member_child = callee->get_child();
    if (member_child.size() != 2 || member_child[0]->get_type() != NODE_VARACCESS) {
        return false;
    }
    array_name = member_child[0]->get_name();
    method_name = member_child[1]->get_name();
    args = call_node->get_args();
    return true;
}

}  // namespace

std::optional<JitProgram> ExpressionJit::compile(const std::shared_ptr<Node>& node) {
    std::vector<JitInstruction> instructions;
    if (!compile_node(node, instructions)) {
        return std::nullopt;
    }
    return JitProgram(std::move(instructions));
}

std::optional<std::shared_ptr<Value>> JitProgram::execute(SymbolTable& symbols) const {
    std::vector<JitNumber> stack;
    stack.reserve(instructions.size());

    auto pop = [&stack]() -> std::optional<JitNumber> {
        if (stack.empty()) return std::nullopt;
        JitNumber value = stack.back();
        stack.pop_back();
        return value;
    };

    for (const JitInstruction& instruction : instructions) {
        switch (instruction.op) {
            case JitOp::PUSH_INT:
                stack.push_back(JitNumber::from_int(instruction.int_value));
                break;
            case JitOp::PUSH_FLOAT:
                stack.push_back(JitNumber::from_float(instruction.float_value));
                break;
            case JitOp::LOAD_VAR: {
                std::shared_ptr<Value> value = symbols.get(instruction.name);
                if (value->kind() == ValueKind::VK_ERROR) return value;
                if (value->kind() == ValueKind::VK_INT)
                    stack.push_back(JitNumber::from_int(value->as_int()));
                else if (value->kind() == ValueKind::VK_FLOAT)
                    stack.push_back(JitNumber::from_float(value->as_double()));
                else
                    return std::nullopt;
                break;
            }
            case JitOp::LOAD_ARRAY: {
                std::optional<JitNumber> index = pop();
                if (!index || index->is_float) return std::nullopt;
                std::shared_ptr<Value> array = symbols.get(instruction.name);
                if (array->kind() == ValueKind::VK_ERROR) return array;
                if (array->kind() != ValueKind::VK_ARRAY) return std::nullopt;
                auto* array_value = static_cast<ArrayValue*>(array.get());
                int64_t fast_i64 = 0;
                if (array_value->try_get_i64(index->int_value, fast_i64)) {
                    stack.push_back(JitNumber::from_int(fast_i64));
                    break;
                }
                std::shared_ptr<Value> value =
                    array_value->get_at(static_cast<int>(index->int_value));
                if (value->kind() == ValueKind::VK_ERROR) return value;
                if (value->kind() == ValueKind::VK_INT)
                    stack.push_back(JitNumber::from_int(value->as_int()));
                else if (value->kind() == ValueKind::VK_FLOAT)
                    stack.push_back(JitNumber::from_float(value->as_double()));
                else
                    return std::nullopt;
                break;
            }
            case JitOp::PUSH_ARRAY: {
                std::optional<JitNumber> number = pop();
                if (!number) return std::nullopt;
                std::shared_ptr<Value> array = symbols.get(instruction.name);
                if (array->kind() == ValueKind::VK_ERROR) return array;
                if (array->kind() != ValueKind::VK_ARRAY) return std::nullopt;
                auto* array_value = static_cast<ArrayValue*>(array.get());
                if (!number->is_float) {
                    array_value->push_i64(number->int_value);
                } else {
                    array_value->push_back(to_value(*number));
                }
                stack.push_back(*number);
                break;
            }
            case JitOp::POP_ARRAY: {
                std::shared_ptr<Value> array = symbols.get(instruction.name);
                if (array->kind() == ValueKind::VK_ERROR) return array;
                if (array->kind() != ValueKind::VK_ARRAY) return std::nullopt;
                auto* array_value = static_cast<ArrayValue*>(array.get());
                if (array_value->empty()) return runtime_error("Cannot pop from an empty array\n");
                int64_t fast_i64 = 0;
                if (array_value->try_pop_i64(fast_i64)) {
                    stack.push_back(JitNumber::from_int(fast_i64));
                    break;
                }
                std::shared_ptr<Value> value = array_value->pop_back();
                if (value->kind() == ValueKind::VK_ERROR) return value;
                if (value->kind() == ValueKind::VK_INT)
                    stack.push_back(JitNumber::from_int(value->as_int()));
                else if (value->kind() == ValueKind::VK_FLOAT)
                    stack.push_back(JitNumber::from_float(value->as_double()));
                else
                    return std::nullopt;
                break;
            }
            case JitOp::ADD:
            case JitOp::SUB:
            case JitOp::MUL:
            case JitOp::DIV:
            case JitOp::MOD:
            case JitOp::POW:
            case JitOp::EQUAL:
            case JitOp::NOT_EQUAL:
            case JitOp::LESS:
            case JitOp::GREATER:
            case JitOp::LESS_EQUAL:
            case JitOp::GREATER_EQUAL:
            case JitOp::AND:
            case JitOp::OR: {
                std::optional<JitNumber> rhs = pop();
                std::optional<JitNumber> lhs = pop();
                if (!lhs || !rhs) return std::nullopt;
                bool use_float = lhs->is_float || rhs->is_float;
                switch (instruction.op) {
                    case JitOp::ADD:
                        stack.push_back(
                            use_float ? JitNumber::from_float(lhs->as_double() + rhs->as_double())
                                      : JitNumber::from_int(lhs->int_value + rhs->int_value));
                        break;
                    case JitOp::SUB:
                        stack.push_back(
                            use_float ? JitNumber::from_float(lhs->as_double() - rhs->as_double())
                                      : JitNumber::from_int(lhs->int_value - rhs->int_value));
                        break;
                    case JitOp::MUL:
                        stack.push_back(
                            use_float ? JitNumber::from_float(lhs->as_double() * rhs->as_double())
                                      : JitNumber::from_int(lhs->int_value * rhs->int_value));
                        break;
                    case JitOp::DIV:
                        if (rhs->as_double() == 0.0)
                            return runtime_error("Runtime ERROR: DIV by 0\n");
                        stack.push_back(
                            use_float ? JitNumber::from_float(lhs->as_double() / rhs->as_double())
                                      : JitNumber::from_int(lhs->int_value / rhs->int_value));
                        break;
                    case JitOp::MOD:
                        if (lhs->is_float || rhs->is_float) return std::nullopt;
                        stack.push_back(JitNumber::from_int(lhs->int_value % rhs->int_value));
                        break;
                    case JitOp::POW:
                        if (lhs->as_double() == 0.0 && rhs->as_double() == 0.0) {
                            return runtime_error("Runtime ERROR: 0 to the 0\n");
                        }
                        stack.push_back(use_float ? JitNumber::from_float(std::pow(
                                                        lhs->as_double(), rhs->as_double()))
                                                  : JitNumber::from_int(static_cast<int64_t>(
                                                        std::pow(lhs->int_value, rhs->int_value))));
                        break;
                    case JitOp::EQUAL:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() == rhs->as_double()
                                                          : lhs->int_value == rhs->int_value));
                        break;
                    case JitOp::NOT_EQUAL:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() != rhs->as_double()
                                                          : lhs->int_value != rhs->int_value));
                        break;
                    case JitOp::LESS:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() < rhs->as_double()
                                                          : lhs->int_value < rhs->int_value));
                        break;
                    case JitOp::GREATER:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() > rhs->as_double()
                                                          : lhs->int_value > rhs->int_value));
                        break;
                    case JitOp::LESS_EQUAL:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() <= rhs->as_double()
                                                          : lhs->int_value <= rhs->int_value));
                        break;
                    case JitOp::GREATER_EQUAL:
                        stack.push_back(
                            JitNumber::from_int(use_float ? lhs->as_double() >= rhs->as_double()
                                                          : lhs->int_value >= rhs->int_value));
                        break;
                    case JitOp::AND:
                        stack.push_back(JitNumber::from_int(lhs->as_double() != 0.0 &&
                                                            rhs->as_double() != 0.0));
                        break;
                    case JitOp::OR:
                        stack.push_back(JitNumber::from_int(lhs->as_double() != 0.0 ||
                                                            rhs->as_double() != 0.0));
                        break;
                    default:
                        return std::nullopt;
                }
                break;
            }
            case JitOp::NEGATE: {
                std::optional<JitNumber> value = pop();
                if (!value) return std::nullopt;
                stack.push_back(value->is_float ? JitNumber::from_float(-value->float_value)
                                                : JitNumber::from_int(-value->int_value));
                break;
            }
            case JitOp::NOT: {
                std::optional<JitNumber> value = pop();
                if (!value) return std::nullopt;
                if (value->is_float) {
                    stack.push_back(JitNumber::from_float(value->as_double() == 0.0));
                } else {
                    stack.push_back(JitNumber::from_int(value->as_int() == 0));
                }
                break;
            }
        }
    }

    if (stack.size() != 1) return std::nullopt;
    return to_value(stack.back());
}

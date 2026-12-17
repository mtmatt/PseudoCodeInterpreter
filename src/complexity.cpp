/// --------------------
/// Advanced Hybrid Complexity Analyzer
/// --------------------

#include "complexity.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <streambuf>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "analysis.h"
#include "color.h"
#include "imports.h"
#include "interpreter.h"
#include "lexer.h"
#include "node.h"
#include "parser.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

namespace {

constexpr double EPSILON = 1e-6;

ComplexityClass classify_poly_log(double p, int q) {
    if (p < EPSILON) {
        if (q <= 0) return ComplexityClass::CC_CONSTANT;
        if (q == 1) return ComplexityClass::CC_LOGARITHMIC;
        return ComplexityClass::CC_POLY_LOGARITHMIC;
    }
    if (std::abs(p - 0.5) < 1e-3 && q == 0) {
        return ComplexityClass::CC_SQRT;
    }
    if (std::abs(p - 1.0) < 1e-3) {
        if (q <= 0) return ComplexityClass::CC_LINEAR;
        if (q == 1) return ComplexityClass::CC_LINEARITHMIC;
        return ComplexityClass::CC_POLY_LINEARITHMIC;
    }
    if (p > 1.0 && p < 2.0 - 1e-3 && q == 0) {
        return ComplexityClass::CC_SUB_QUADRATIC;
    }
    if (std::abs(p - 2.0) < 1e-3 && q == 0) {
        return ComplexityClass::CC_QUADRATIC;
    }
    return ComplexityClass::CC_POLYNOMIAL;
}

std::string format_exponent(double value) {
    int rounded = static_cast<int>(std::round(value));
    if (std::abs(value - static_cast<double>(rounded)) < 1e-3) {
        return std::to_string(rounded);
    }
    std::ostringstream out;
    out << std::fixed << std::setprecision(3) << value;
    std::string s = out.str();
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string format_bound_body(const AsymptoticBound& b) {
    if (b.cls == ComplexityClass::CC_UNKNOWN) return "?";
    if (b.cls == ComplexityClass::CC_FACTORIAL) return "n!";
    if (b.cls == ComplexityClass::CC_EXPONENTIAL) {
        return format_exponent(b.exp_base) + "^n";
    }
    if (b.poly_exp < EPSILON && b.log_exp <= 0) {
        return "1";
    }

    std::string out;
    if (b.poly_exp >= EPSILON) {
        if (std::abs(b.poly_exp - 0.5) < 1e-3) {
            out += "sqrt(n)";
        } else if (std::abs(b.poly_exp - 1.0) < 1e-3) {
            out += "n";
        } else {
            out += "n^" + format_exponent(b.poly_exp);
        }
    }
    if (b.log_exp > 0) {
        if (!out.empty()) out += " ";
        if (b.log_exp == 1) {
            out += "log n";
        } else {
            out += "log^" + std::to_string(b.log_exp) + " n";
        }
    }
    return out.empty() ? "1" : out;
}

std::string json_escape_str(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (char ch : text) {
        switch (ch) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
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
                if (static_cast<unsigned char>(ch) >= 0x20) {
                    out += ch;
                }
                break;
        }
    }
    return out;
}

}  // namespace

AsymptoticBound AsymptoticBound::constant() {
    return AsymptoticBound{ComplexityClass::CC_CONSTANT, 0.0, 0, 1.0};
}

AsymptoticBound AsymptoticBound::logarithmic(int power) {
    int p = std::max(1, power);
    return AsymptoticBound{
        p == 1 ? ComplexityClass::CC_LOGARITHMIC : ComplexityClass::CC_POLY_LOGARITHMIC, 0.0, p,
        1.0};
}

AsymptoticBound AsymptoticBound::sqrt_n() {
    return AsymptoticBound{ComplexityClass::CC_SQRT, 0.5, 0, 1.0};
}

AsymptoticBound AsymptoticBound::linear() {
    return AsymptoticBound{ComplexityClass::CC_LINEAR, 1.0, 0, 1.0};
}

AsymptoticBound AsymptoticBound::linearithmic(int log_power) {
    int q = std::max(1, log_power);
    return AsymptoticBound{
        q == 1 ? ComplexityClass::CC_LINEARITHMIC : ComplexityClass::CC_POLY_LINEARITHMIC, 1.0, q,
        1.0};
}

AsymptoticBound AsymptoticBound::polynomial(double degree, int log_power) {
    double d = std::max(0.0, degree);
    int q = std::max(0, log_power);
    return AsymptoticBound{classify_poly_log(d, q), d, q, 1.0};
}

AsymptoticBound AsymptoticBound::exponential(double base) {
    double b = std::max(1.01, base);
    return AsymptoticBound{ComplexityClass::CC_EXPONENTIAL, 0.0, 0, b};
}

AsymptoticBound AsymptoticBound::factorial() {
    return AsymptoticBound{ComplexityClass::CC_FACTORIAL, 0.0, 0, 10.0};
}

AsymptoticBound AsymptoticBound::unknown() {
    return AsymptoticBound{ComplexityClass::CC_UNKNOWN, 0.0, 0, 1.0};
}

int AsymptoticBound::rank_score() const {
    switch (cls) {
        case ComplexityClass::CC_CONSTANT:
            return 0;
        case ComplexityClass::CC_LOGARITHMIC:
        case ComplexityClass::CC_POLY_LOGARITHMIC:
            return 1;
        case ComplexityClass::CC_SQRT:
        case ComplexityClass::CC_LINEAR:
        case ComplexityClass::CC_LINEARITHMIC:
        case ComplexityClass::CC_POLY_LINEARITHMIC:
        case ComplexityClass::CC_SUB_QUADRATIC:
        case ComplexityClass::CC_QUADRATIC:
        case ComplexityClass::CC_POLYNOMIAL:
            return 2;
        case ComplexityClass::CC_EXPONENTIAL:
            return 3;
        case ComplexityClass::CC_FACTORIAL:
            return 4;
        case ComplexityClass::CC_UNKNOWN:
            return 5;
    }
    return 0;
}

bool AsymptoticBound::operator<(const AsymptoticBound& other) const {
    int r1 = rank_score();
    int r2 = other.rank_score();
    if (r1 != r2) return r1 < r2;
    if (cls == ComplexityClass::CC_EXPONENTIAL) {
        return exp_base < other.exp_base - EPSILON;
    }
    if (std::abs(poly_exp - other.poly_exp) > EPSILON) {
        return poly_exp < other.poly_exp;
    }
    return log_exp < other.log_exp;
}

bool AsymptoticBound::operator==(const AsymptoticBound& other) const {
    return !(*this < other) && !(other < *this);
}

AsymptoticBound AsymptoticBound::max_of(const AsymptoticBound& a, const AsymptoticBound& b) {
    return (a < b) ? b : a;
}

AsymptoticBound AsymptoticBound::multiply(const AsymptoticBound& a, const AsymptoticBound& b) {
    if (a.cls == ComplexityClass::CC_UNKNOWN || b.cls == ComplexityClass::CC_UNKNOWN) {
        return unknown();
    }
    if (a.cls == ComplexityClass::CC_FACTORIAL || b.cls == ComplexityClass::CC_FACTORIAL) {
        return factorial();
    }
    if (a.cls == ComplexityClass::CC_EXPONENTIAL && b.cls == ComplexityClass::CC_EXPONENTIAL) {
        return exponential(a.exp_base * b.exp_base);
    }
    if (a.cls == ComplexityClass::CC_EXPONENTIAL) return a;
    if (b.cls == ComplexityClass::CC_EXPONENTIAL) return b;
    double p = a.poly_exp + b.poly_exp;
    int q = a.log_exp + b.log_exp;
    return polynomial(p, q);
}

std::string AsymptoticBound::to_big_o() const { return "O(" + format_bound_body(*this) + ")"; }

std::string AsymptoticBound::to_omega() const { return "Ω(" + format_bound_body(*this) + ")"; }

std::string AsymptoticBound::to_theta() const { return "Θ(" + format_bound_body(*this) + ")"; }

namespace {

int node_line(const std::shared_ptr<Node>& node) {
    if (!node) return 0;
    if (std::shared_ptr<Token> tok = node->get_tok()) {
        return tok->get_pos().line + 1;
    }
    if (node->get_type() == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        int l = node_line(if_node->get_condition());
        if (l > 0) return l;
        for (const auto& c : if_node->get_expr()) {
            l = node_line(c);
            if (l > 0) return l;
        }
        return 0;
    }
    for (const auto& c : node->get_child()) {
        int l = node_line(c);
        if (l > 0) return l;
    }
    return 0;
}

std::optional<int64_t> eval_const_int(const std::shared_ptr<Node>& node) {
    if (!node) return std::nullopt;
    if (node->get_type() == NODE_VALUE && node->get_tok()->get_type() == TOKEN_INT) {
        return std::stoll(node->get_tok()->get_value());
    }
    if (node->get_type() == NODE_UNARYOP && node->get_tok()->get_type() == TOKEN_SUB) {
        auto inner = eval_const_int(node->get_child()[0]);
        if (inner) return -(*inner);
    }
    if (node->get_type() == NODE_BINOP) {
        auto lhs = eval_const_int(node->get_child()[0]);
        auto rhs = eval_const_int(node->get_child()[1]);
        if (lhs && rhs) {
            std::string op = node->get_tok()->get_type();
            if (op == TOKEN_ADD) return *lhs + *rhs;
            if (op == TOKEN_SUB) return *lhs - *rhs;
            if (op == TOKEN_MUL) return *lhs * *rhs;
            if (op == TOKEN_DIV && *rhs != 0) return *lhs / *rhs;
        }
    }
    return std::nullopt;
}

bool expr_references_var(const std::shared_ptr<Node>& node, const std::string& var_name) {
    if (!node) return false;
    if (node->get_type() == NODE_VARACCESS && node->get_name() == var_name) return true;
    if (node->get_type() == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (expr_references_var(call->get_call(), var_name)) return true;
    }
    if (node->get_type() == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (expr_references_var(if_node->get_condition(), var_name)) return true;
        for (const auto& e : if_node->get_expr()) {
            if (expr_references_var(e, var_name)) return true;
        }
        for (const auto& e : if_node->get_else()) {
            if (expr_references_var(e, var_name)) return true;
        }
        return false;
    }
    for (const auto& c : node->get_child()) {
        if (expr_references_var(c, var_name)) return true;
    }
    return false;
}

bool has_early_exit(const NodeList& body, bool count_break) {
    for (const auto& stmt : body) {
        if (!stmt) continue;
        std::string t = stmt->get_type();
        if (t == NODE_RETURN) return true;
        if (count_break && t == NODE_BREAK) return true;
        if (t == NODE_IF) {
            auto* if_node = dynamic_cast<IfNode*>(stmt.get());
            if (has_early_exit(if_node->get_expr(), count_break) ||
                has_early_exit(if_node->get_else(), count_break)) {
                return true;
            }
        }
    }
    return false;
}

bool body_has_interactive_io(const std::shared_ptr<Node>& node) {
    if (!node) return false;
    std::string t = node->get_type();
    if (t == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (call->get_call()->get_type() == NODE_VARACCESS) {
            std::string name = call->get_name();
            if (name == "read" || name == "read_line" || name == "open" || name == "quit" ||
                name == "clear") {
                return true;
            }
        }
    }
    if (t == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (body_has_interactive_io(if_node->get_condition())) return true;
        for (const auto& e : if_node->get_expr()) {
            if (body_has_interactive_io(e)) return true;
        }
        for (const auto& e : if_node->get_else()) {
            if (body_has_interactive_io(e)) return true;
        }
        return false;
    }
    for (const auto& c : node->get_child()) {
        if (body_has_interactive_io(c)) return true;
    }
    return false;
}

struct LoopUpdateSummary {
    bool has_multiplicative{false};
    bool has_tree_advance{false};
    bool has_list_advance{false};
    bool has_container_pop{false};
    bool has_mid_halving{false};
    bool has_additive{false};
    std::set<std::string> popped_containers;
    std::set<std::string> incremented_vars;
};

void scan_while_updates(const NodeList& stmts, LoopUpdateSummary& out) {
    for (const auto& stmt : stmts) {
        if (!stmt) continue;
        std::string t = stmt->get_type();
        if (t == NODE_VARASSIGN) {
            std::string lhs = stmt->get_name();
            std::shared_ptr<Node> rhs = stmt->get_child()[0];
            if (rhs->get_type() == NODE_BINOP) {
                std::string op = rhs->get_tok()->get_type();
                NodeList rc = rhs->get_child();
                if ((op == TOKEN_MUL || op == TOKEN_DIV) &&
                    (expr_references_var(rc[0], lhs) || expr_references_var(rc[1], lhs))) {
                    auto c0 = eval_const_int(rc[0]);
                    auto c1 = eval_const_int(rc[1]);
                    if ((!c0 || std::abs(*c0) >= 2) && (!c1 || std::abs(*c1) >= 2)) {
                        out.has_multiplicative = true;
                    }
                }
                if (op == TOKEN_DIV && (lhs == "mid" || lhs == "m")) {
                    auto divisor = eval_const_int(rc[1]);
                    if (divisor && *divisor == 2) {
                        out.has_mid_halving = true;
                    }
                }
                if ((op == TOKEN_ADD || op == TOKEN_SUB) && expr_references_var(rc[0], lhs)) {
                    out.has_additive = true;
                    out.incremented_vars.insert(lhs);
                }
            } else if (rhs->get_type() == NODE_MEMACCESS) {
                NodeList mc = rhs->get_child();
                std::string field = mc[1]->get_name();
                if (mc[0]->get_type() == NODE_VARACCESS && mc[0]->get_name() == lhs) {
                    if (field == "left" || field == "right" || field == "parent") {
                        out.has_tree_advance = true;
                    } else if (field == "next" || field == "prev") {
                        out.has_list_advance = true;
                    }
                }
            } else if (rhs->get_type() == NODE_ARRACCESS) {
                NodeList ac = rhs->get_child();
                if (ac[0]->get_type() == NODE_MEMACCESS) {
                    NodeList mc = ac[0]->get_child();
                    if (mc[0]->get_type() == NODE_VARACCESS && mc[0]->get_name() == lhs &&
                        mc[1]->get_name() == "children") {
                        out.has_tree_advance = true;
                    }
                }
            }
        } else if (t == NODE_ALGOCALL) {
            auto* call = dynamic_cast<AlgorithmCallNode*>(stmt.get());
            if (call->get_call()->get_type() == NODE_MEMACCESS) {
                NodeList mc = call->get_call()->get_child();
                std::string mname = mc[1]->get_name();
                if (mname == "pop" || mname == "pop_back" || mname == "pop_front" ||
                    mname == "dequeue") {
                    out.has_container_pop = true;
                    if (mc[0]->get_type() == NODE_VARACCESS) {
                        out.popped_containers.insert(mc[0]->get_name());
                    }
                }
            }
        } else if (t == NODE_IF) {
            auto* if_node = dynamic_cast<IfNode*>(stmt.get());
            scan_while_updates(if_node->get_expr(), out);
            scan_while_updates(if_node->get_else(), out);
        } else if (t == NODE_FOR || t == NODE_WHILE || t == NODE_REPEAT || t == NODE_FOREACH) {
            NodeList children = stmt->get_child();
            scan_while_updates(children, out);
        }
    }
}

bool condition_is_sqrt_bound(const std::shared_ptr<Node>& cond) {
    if (!cond || cond->get_type() != NODE_BINOP) return false;
    std::string op = cond->get_tok()->get_type();
    if (op != TOKEN_LESS && op != TOKEN_LEQ && op != TOKEN_GREATER && op != TOKEN_GEQ) {
        return false;
    }
    NodeList cc = cond->get_child();
    auto is_square = [](const std::shared_ptr<Node>& e) {
        if (!e || e->get_type() != NODE_BINOP) return false;
        std::string eop = e->get_tok()->get_type();
        NodeList ec = e->get_child();
        if (eop == TOKEN_MUL && ec[0]->get_type() == NODE_VARACCESS &&
            ec[1]->get_type() == NODE_VARACCESS && ec[0]->get_name() == ec[1]->get_name()) {
            return true;
        }
        if (eop == TOKEN_POW) {
            auto exp_val = eval_const_int(ec[1]);
            if (exp_val && *exp_val == 2) return true;
        }
        return false;
    };
    auto is_sqrt_call = [](const std::shared_ptr<Node>& e) {
        return e && e->get_type() == NODE_ALGOCALL && e->get_name() == "sqrt";
    };
    return is_square(cc[0]) || is_square(cc[1]) || is_sqrt_call(cc[0]) || is_sqrt_call(cc[1]);
}

enum class ReductionKind {
    RK_NONE,
    RK_DIVIDE,
    RK_PARTITION,
    RK_SUBTRACT,
    RK_UNKNOWN,
};

struct SelfCallInfo {
    int count{0};
    ReductionKind reduction{ReductionKind::RK_NONE};
    int divide_factor{2};
    int subtract_step{1};
};

SelfCallInfo merge_sequential_calls(const SelfCallInfo& a, const SelfCallInfo& b) {
    SelfCallInfo out;
    out.count = a.count + b.count;
    if (a.count == 0) return b;
    if (b.count == 0) return a;
    if (a.reduction == ReductionKind::RK_DIVIDE && b.reduction == ReductionKind::RK_DIVIDE) {
        out.reduction = ReductionKind::RK_DIVIDE;
        out.divide_factor = std::min(a.divide_factor, b.divide_factor);
    } else if (a.reduction == ReductionKind::RK_PARTITION ||
               b.reduction == ReductionKind::RK_PARTITION) {
        out.reduction = ReductionKind::RK_PARTITION;
    } else if (a.reduction == ReductionKind::RK_SUBTRACT &&
               b.reduction == ReductionKind::RK_SUBTRACT) {
        out.reduction = ReductionKind::RK_SUBTRACT;
        out.subtract_step = std::min(a.subtract_step, b.subtract_step);
    } else if (a.reduction == ReductionKind::RK_DIVIDE || b.reduction == ReductionKind::RK_DIVIDE) {
        out.reduction = ReductionKind::RK_DIVIDE;
        out.divide_factor =
            a.reduction == ReductionKind::RK_DIVIDE ? a.divide_factor : b.divide_factor;
    } else {
        out.reduction = a.reduction != ReductionKind::RK_NONE ? a.reduction : b.reduction;
    }
    return out;
}

SelfCallInfo merge_branch_calls(const SelfCallInfo& a, const SelfCallInfo& b) {
    if (a.count != b.count) {
        return a.count > b.count ? a : b;
    }
    if (a.reduction == ReductionKind::RK_SUBTRACT && b.reduction == ReductionKind::RK_DIVIDE)
        return a;
    return b.count > 0 ? b : a;
}

ReductionKind classify_arg_reduction(const std::shared_ptr<Node>& arg,
                                     const std::vector<std::string>& params, int& div_b,
                                     int& sub_c) {
    if (!arg) return ReductionKind::RK_UNKNOWN;
    if (arg->get_type() == NODE_BINOP) {
        std::string op = arg->get_tok()->get_type();
        NodeList ch = arg->get_child();
        if (op == TOKEN_DIV) {
            auto d = eval_const_int(ch[1]);
            if (d && *d >= 2) {
                div_b = static_cast<int>(*d);
                return ReductionKind::RK_DIVIDE;
            }
        }
        if (op == TOKEN_SUB) {
            for (const auto& p : params) {
                if (ch[0]->get_type() == NODE_VARACCESS && ch[0]->get_name() == p) {
                    auto c = eval_const_int(ch[1]);
                    if (c && *c >= 1) {
                        sub_c = static_cast<int>(*c);
                        return ReductionKind::RK_SUBTRACT;
                    }
                }
            }
        }
    }
    if (arg->get_type() == NODE_VARACCESS) {
        std::string v = arg->get_name();
        if (v == "mid" || v == "half" || v == "left_half" || v == "right_half") {
            div_b = 2;
            return ReductionKind::RK_DIVIDE;
        }
        if (v.find("child") != std::string::npos || v == "left" || v == "right") {
            div_b = 2;
            return ReductionKind::RK_DIVIDE;
        }
    }
    if (arg->get_type() == NODE_ARRACCESS) {
        NodeList ac = arg->get_child();
        if (ac[0]->get_type() == NODE_MEMACCESS &&
            ac[0]->get_child()[1]->get_name() == "children") {
            div_b = 2;
            return ReductionKind::RK_DIVIDE;
        }
    }
    if (arg->get_type() == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(arg.get());
        if (call->get_call()->get_type() == NODE_MEMACCESS) {
            std::string m = call->get_call()->get_child()[1]->get_name();
            if (m == "slice" || m == "substr") {
                div_b = 2;
                return ReductionKind::RK_DIVIDE;
            }
        }
    }
    return ReductionKind::RK_UNKNOWN;
}

SelfCallInfo extract_self_calls(const std::shared_ptr<Node>& node, const std::string& self_short,
                                const std::string& self_full,
                                const std::vector<std::string>& params,
                                const std::set<std::string>& halved_vars) {
    SelfCallInfo info;
    if (!node) return info;
    std::string t = node->get_type();

    if (t == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        SelfCallInfo cond_info = extract_self_calls(if_node->get_condition(), self_short, self_full,
                                                    params, halved_vars);
        SelfCallInfo then_info;
        for (const auto& s : if_node->get_expr()) {
            then_info = merge_sequential_calls(
                then_info, extract_self_calls(s, self_short, self_full, params, halved_vars));
        }
        SelfCallInfo else_info;
        for (const auto& s : if_node->get_else()) {
            else_info = merge_sequential_calls(
                else_info, extract_self_calls(s, self_short, self_full, params, halved_vars));
        }
        return merge_sequential_calls(cond_info, merge_branch_calls(then_info, else_info));
    }

    if (t == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
        bool is_self = false;
        if (call->get_call()->get_type() == NODE_VARACCESS) {
            std::string cname = call->get_name();
            is_self = (cname == self_short || cname == self_full);
        } else if (call->get_call()->get_type() == NODE_MEMACCESS) {
            NodeList mc = call->get_call()->get_child();
            if (mc[0]->get_type() == NODE_VARACCESS && mc[0]->get_name() == "self" &&
                mc[1]->get_name() == self_short) {
                is_self = true;
            }
        }

        SelfCallInfo args_info;
        for (const auto& a : call->get_args()) {
            args_info = merge_sequential_calls(
                args_info, extract_self_calls(a, self_short, self_full, params, halved_vars));
        }

        if (is_self) {
            SelfCallInfo here;
            here.count = 1;
            here.reduction = ReductionKind::RK_UNKNOWN;
            for (const auto& a : call->get_args()) {
                if (a->get_type() == NODE_VARACCESS && halved_vars.count(a->get_name())) {
                    here.reduction = ReductionKind::RK_DIVIDE;
                    here.divide_factor = 2;
                    break;
                }
                // Check `mid - 1` or `mid + 1` where `mid` is in halved_vars!
                if (a->get_type() == NODE_BINOP) {
                    NodeList ac = a->get_child();
                    if ((ac[0]->get_type() == NODE_VARACCESS &&
                         halved_vars.count(ac[0]->get_name())) ||
                        (ac[1]->get_type() == NODE_VARACCESS &&
                         halved_vars.count(ac[1]->get_name()))) {
                        here.reduction = ReductionKind::RK_DIVIDE;
                        here.divide_factor = 2;
                        break;
                    }
                }
                int db = 2;
                int sc = 1;
                ReductionKind rk = classify_arg_reduction(a, params, db, sc);
                if (rk == ReductionKind::RK_DIVIDE) {
                    here.reduction = ReductionKind::RK_DIVIDE;
                    here.divide_factor = db;
                    break;
                }
                if (rk == ReductionKind::RK_SUBTRACT) {
                    here.reduction = ReductionKind::RK_SUBTRACT;
                    here.subtract_step = sc;
                }
            }
            if (here.reduction == ReductionKind::RK_UNKNOWN && params.size() >= 2 &&
                call->get_args().size() == params.size()) {
                std::size_t n_args = call->get_args().size();
                const auto& lo_arg = call->get_args()[n_args - 2];
                const auto& hi_arg = call->get_args()[n_args - 1];
                const std::string& lo_param = params[n_args - 2];
                const std::string& hi_param = params[n_args - 1];
                bool keeps_lo =
                    (lo_arg->get_type() == NODE_VARACCESS && lo_arg->get_name() == lo_param) &&
                    !(hi_arg->get_type() == NODE_VARACCESS && hi_arg->get_name() == hi_param);
                bool keeps_hi =
                    (hi_arg->get_type() == NODE_VARACCESS && hi_arg->get_name() == hi_param) &&
                    !(lo_arg->get_type() == NODE_VARACCESS && lo_arg->get_name() == lo_param);
                if (keeps_lo || keeps_hi) {
                    here.reduction = ReductionKind::RK_PARTITION;
                }
            }
            return merge_sequential_calls(args_info, here);
        }
        return args_info;
    }

    for (const auto& c : node->get_child()) {
        info = merge_sequential_calls(
            info, extract_self_calls(c, self_short, self_full, params, halved_vars));
    }
    return info;
}

void collect_halved_locals(const NodeList& body, std::set<std::string>& halved) {
    for (const auto& stmt : body) {
        if (!stmt) continue;
        if (stmt->get_type() == NODE_VARASSIGN) {
            std::shared_ptr<Node> rhs = stmt->get_child()[0];
            if (rhs->get_type() == NODE_BINOP && rhs->get_tok()->get_type() == TOKEN_DIV) {
                auto d = eval_const_int(rhs->get_child()[1]);
                if (d && *d >= 2) {
                    halved.insert(stmt->get_name());
                }
            } else if (rhs->get_type() == NODE_ALGOCALL) {
                auto* call = dynamic_cast<AlgorithmCallNode*>(rhs.get());
                if (call->get_call()->get_type() == NODE_MEMACCESS) {
                    std::string m = call->get_call()->get_child()[1]->get_name();
                    if (m == "slice" || m == "substr") {
                        halved.insert(stmt->get_name());
                    }
                }
            }
        } else if (stmt->get_type() == NODE_IF) {
            auto* if_node = dynamic_cast<IfNode*>(stmt.get());
            collect_halved_locals(if_node->get_expr(), halved);
            collect_halved_locals(if_node->get_else(), halved);
        }
    }
}

bool body_has_explicit_memo_guard(const NodeList& body) {
    for (const auto& stmt : body) {
        if (!stmt) continue;
        if (stmt->get_type() == NODE_IF) {
            auto* if_node = dynamic_cast<IfNode*>(stmt.get());
            std::string cond_text = if_node->get_condition()->get_node();
            if ((cond_text.find("memo") != std::string::npos ||
                 cond_text.find("cache") != std::string::npos ||
                 cond_text.find("dp") != std::string::npos) &&
                has_early_exit(if_node->get_expr(), false)) {
                return true;
            }
        }
    }
    return false;
}

struct KnownSummary {
    AsymptoticBound best_time{AsymptoticBound::constant()};
    AsymptoticBound worst_time{AsymptoticBound::constant()};
    AsymptoticBound space{AsymptoticBound::constant()};
    bool has_amortized{false};
    AsymptoticBound amortized_time{AsymptoticBound::constant()};
};

class StaticAnalyzerEngine {
   public:
    StaticAnalyzerEngine() { seed_builtin_summaries(); }

    void register_definitions(const NodeList& ast, int line_offset, int user_start_line) {
        for (const auto& node : ast) {
            if (!node) continue;
            if (node->get_type() == NODE_ALGODEF) {
                AlgoEntry entry;
                entry.full_name = node->get_name();
                std::size_t sep = entry.full_name.find("::");
                if (sep != std::string::npos) {
                    entry.struct_name = entry.full_name.substr(0, sep);
                    entry.short_name = entry.full_name.substr(sep + 2);
                } else {
                    entry.short_name = entry.full_name;
                }
                entry.node = node;
                for (const auto& tok : node->get_toks()) {
                    entry.params.push_back(tok->get_value());
                }
                int raw_line = node_line(node);
                entry.is_user = (raw_line >= user_start_line);
                entry.display_line = entry.is_user ? (raw_line - line_offset) : raw_line;
                algos.push_back(std::move(entry));
            } else if (node->get_type() == NODE_STRUCTDEF) {
                std::string sname = node->get_name();
                struct_names.insert(sname);
                for (const auto& mnode : node->get_child()) {
                    if (!mnode || mnode->get_type() != NODE_ALGODEF) continue;
                    AlgoEntry entry;
                    entry.struct_name = sname;
                    entry.short_name = mnode->get_name();
                    entry.full_name = sname + "::" + entry.short_name;
                    entry.node = mnode;
                    for (const auto& tok : mnode->get_toks()) {
                        entry.params.push_back(tok->get_value());
                    }
                    int raw_line = node_line(mnode);
                    entry.is_user = (raw_line >= user_start_line);
                    entry.display_line = entry.is_user ? (raw_line - line_offset) : raw_line;
                    algos.push_back(std::move(entry));
                }
            }
        }
    }

    ProgramComplexityReport run(const std::string& file_name, const NodeList& ast, int line_offset,
                                int user_start_line, const AnalysisOptions& options) {
        // Fixed-point propagation across call graph (3 passes resolves mutual/layered helpers).
        std::vector<AlgorithmComplexityReport> all_reports(algos.size());
        for (int pass = 0; pass < 3; ++pass) {
            for (std::size_t i = 0; i < algos.size(); ++i) {
                all_reports[i] = analyze_one_algo(algos[i], line_offset, pass == 2);
                summaries[algos[i].full_name] = {
                    all_reports[i].best_time, all_reports[i].worst_time, all_reports[i].total_space,
                    all_reports[i].has_amortized_note, all_reports[i].amortized_time};
                if (algos[i].struct_name.empty()) {
                    summaries[algos[i].short_name] = summaries[algos[i].full_name];
                } else {
                    method_summaries[algos[i].short_name] = AsymptoticBound::max_of(
                        method_summaries[algos[i].short_name], all_reports[i].worst_time);
                }
            }
        }

        ProgramComplexityReport report;
        report.file_name = file_name;

        for (std::size_t i = 0; i < algos.size(); ++i) {
            if (!options.include_imported_stdlib && !algos[i].is_user) {
                continue;
            }
            report.algorithms.push_back(std::move(all_reports[i]));
        }

        // Analyze top-level user statements.
        NodeList user_top_stmts;
        for (const auto& node : ast) {
            if (!node) continue;
            if (node->get_type() == NODE_ALGODEF || node->get_type() == NODE_STRUCTDEF) {
                continue;
            }
            int rl = node_line(node);
            if (!options.include_imported_stdlib && rl > 0 && rl < user_start_line) {
                continue;
            }
            user_top_stmts.push_back(node);
        }

        ScopeEnv top_env;
        StmtCost top_cost = analyze_block(user_top_stmts, "", "", top_env, line_offset, nullptr);
        report.top_level_time = top_cost.worst_time;
        report.top_level_space = top_cost.space;
        return report;
    }

   private:
    struct AlgoEntry {
        std::string full_name;
        std::string short_name;
        std::string struct_name;
        std::vector<std::string> params;
        std::shared_ptr<Node> node;
        int display_line{0};
        bool is_user{true};
    };

    struct ScopeEnv {
        std::unordered_map<std::string, std::string> var_types;
        std::unordered_set<std::string> linear_loop_vars;
        std::unordered_set<std::string> outer_pushed_containers;
        std::unordered_set<std::string> outer_initialized_vars;
    };

    struct StmtCost {
        AsymptoticBound best_time{AsymptoticBound::constant()};
        AsymptoticBound worst_time{AsymptoticBound::constant()};
        AsymptoticBound amortized_time{AsymptoticBound::constant()};
        bool has_amortized{false};
        AsymptoticBound space{AsymptoticBound::constant()};
    };

    std::vector<AlgoEntry> algos;
    std::unordered_set<std::string> struct_names;
    std::unordered_map<std::string, KnownSummary> summaries;
    std::unordered_map<std::string, AsymptoticBound> method_summaries;

    void seed_builtin_summaries() {
        summaries["print"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                              AsymptoticBound::constant()};
        summaries["int"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                            AsymptoticBound::constant()};
        summaries["float"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                              AsymptoticBound::constant()};
        summaries["string"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                               AsymptoticBound::constant()};
        summaries["abs"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                            AsymptoticBound::constant()};
        summaries["sqrt"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                             AsymptoticBound::constant()};
        summaries["ord"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                            AsymptoticBound::constant()};
        summaries["chr"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                            AsymptoticBound::constant()};
        summaries["len"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                            AsymptoticBound::constant()};
        summaries["HashTable"] = {AsymptoticBound::constant(), AsymptoticBound::constant(),
                                  AsymptoticBound::constant()};

        // Pre-seed well-known DSA complexities (refined dynamically when lib/dsa.ps is parsed).
        summaries["RBTree::insert"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                       AsymptoticBound::constant()};
        summaries["RBTree::contains"] = {AsymptoticBound::constant(),
                                         AsymptoticBound::logarithmic(),
                                         AsymptoticBound::constant()};
        summaries["RBTree::remove"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                       AsymptoticBound::constant()};
        summaries["RBTree::min"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                    AsymptoticBound::constant()};
        summaries["RBTree::max"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                    AsymptoticBound::constant()};
        summaries["BTree::insert"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                      AsymptoticBound::constant()};
        summaries["BTree::contains"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                        AsymptoticBound::constant()};
        summaries["BTree::remove"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                      AsymptoticBound::constant()};
        summaries["Heap::push"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                   AsymptoticBound::constant()};
        summaries["Heap::pop"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                  AsymptoticBound::constant()};
        summaries["MinHeap::push"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                      AsymptoticBound::constant()};
        summaries["MinHeap::pop"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                     AsymptoticBound::constant()};
        summaries["MaxHeap::push"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                      AsymptoticBound::constant()};
        summaries["MaxHeap::pop"] = {AsymptoticBound::constant(), AsymptoticBound::logarithmic(),
                                     AsymptoticBound::constant()};
    }

    AlgorithmComplexityReport analyze_one_algo(const AlgoEntry& entry, int line_offset,
                                               bool record_notes) {
        AlgorithmComplexityReport rep;
        rep.name = entry.full_name;
        rep.struct_name = entry.struct_name;
        rep.params = entry.params;
        rep.line = entry.display_line;

        auto* def = dynamic_cast<AlgorithmDefNode*>(entry.node.get());
        const NodeList& body = def->get_body();

        ScopeEnv env;
        if (!entry.struct_name.empty()) {
            env.var_types["self"] = entry.struct_name;
        }
        for (const auto& p : entry.params) {
            env.outer_initialized_vars.insert(p);
        }

        std::vector<ComplexityHotspot>* hotspot_sink = record_notes ? &rep.hotspots : nullptr;
        StmtCost body_cost = analyze_block(body, entry.short_name, entry.full_name, env,
                                           line_offset, hotspot_sink, &rep.insights);

        std::set<std::string> halved_vars;
        collect_halved_locals(body, halved_vars);
        SelfCallInfo rec = extract_self_calls(entry.node, entry.short_name, entry.full_name,
                                              entry.params, halved_vars);

        rep.aux_space = body_cost.space;
        rep.has_amortized_note = body_cost.has_amortized;
        rep.amortized_time = body_cost.amortized_time;

        if (rec.count == 0) {
            rep.is_recursive = false;
            rep.best_time =
                has_early_exit(body, false) ? AsymptoticBound::constant() : body_cost.best_time;
            rep.worst_time = body_cost.worst_time;
            rep.expected_time = rep.has_amortized_note ? rep.amortized_time : rep.worst_time;
            rep.stack_space = AsymptoticBound::constant();
            rep.total_space = rep.aux_space;
            rep.derivation = "Non-recursive control-flow composition across loop & call hierarchy.";
            return rep;
        }

        rep.is_recursive = true;
        bool auto_memo = entry.struct_name.empty() &&
                         is_memoizable_numeric_algo(entry.node, entry.short_name, entry.params);
        bool manual_memo = body_has_explicit_memo_guard(body);
        rep.is_auto_memoized = auto_memo;

        AsymptoticBound local_work =
            body_cost.has_amortized ? body_cost.amortized_time : body_cost.worst_time;

        if (rec.reduction == ReductionKind::RK_DIVIDE) {
            int a = std::max(1, rec.count);
            int b = std::max(2, rec.divide_factor);
            rep.recurrence = "T(n) = " + (a > 1 ? std::to_string(a) + " * " : "") + "T(n/" +
                             std::to_string(b) + ") + " + local_work.to_big_o();
            rep.stack_space = AsymptoticBound::logarithmic();

            double crit_exp = std::log(static_cast<double>(a)) / std::log(static_cast<double>(b));
            double work_exp = local_work.poly_exp;
            int work_log = local_work.log_exp;

            if (work_exp < crit_exp - 1e-3) {
                rep.worst_time = AsymptoticBound::polynomial(crit_exp, 0);
                rep.derivation = "Master Theorem Case 1: f(n) = " + local_work.to_big_o() +
                                 " is polynomially smaller than n^(log_" + std::to_string(b) + " " +
                                 std::to_string(a) + ") = n^" + format_exponent(crit_exp) + ".";
            } else if (std::abs(work_exp - crit_exp) <= 1e-3) {
                rep.worst_time = AsymptoticBound::polynomial(crit_exp, work_log + 1);
                rep.derivation = "Master Theorem Case 2: f(n) = " + local_work.to_big_o() +
                                 " matches n^(log_" + std::to_string(b) + " " + std::to_string(a) +
                                 ") -> multiply by log n.";
            } else {
                rep.worst_time = local_work;
                rep.derivation =
                    "Master Theorem Case 3: root work f(n) = " + local_work.to_big_o() +
                    " dominates leaf count n^" + format_exponent(crit_exp) + ".";
            }
            rep.unmemoized_time = rep.worst_time;
            rep.best_time =
                has_early_exit(body, false) ? AsymptoticBound::constant() : rep.worst_time;
            rep.expected_time = rep.worst_time;
        } else if (rec.reduction == ReductionKind::RK_PARTITION) {
            int a = std::max(1, rec.count);
            rep.recurrence = a >= 2 ? ("T(n) = T(k) + T(n - k) + " + local_work.to_big_o())
                                    : ("T(n) = T(k) + " + local_work.to_big_o());
            rep.worst_time = AsymptoticBound::multiply(AsymptoticBound::linear(), local_work);
            rep.unmemoized_time = rep.worst_time;
            rep.has_amortized_note = true;
            rep.amortized_time =
                a >= 2 ? AsymptoticBound::polynomial(local_work.poly_exp, local_work.log_exp + 1)
                       : local_work;
            rep.expected_time = rep.amortized_time;
            rep.best_time =
                has_early_exit(body, false) ? AsymptoticBound::constant() : rep.amortized_time;
            rep.stack_space = AsymptoticBound::linear();
            rep.derivation =
                a >= 2 ? ("Disjoint range-partition recursion (QuickSort-type): balanced split "
                          "T(n/2)+T(n/2)+" +
                          local_work.to_big_o() + " yields " + rep.amortized_time.to_theta() +
                          " average, degenerate pivot T(n-1)+" + local_work.to_big_o() +
                          " yields " + rep.worst_time.to_big_o() + " worst-case.")
                       : ("Single-branch range partition (QuickSelect-type): " +
                          rep.amortized_time.to_theta() + " average, " + rep.worst_time.to_big_o() +
                          " worst-case.");
        } else {
            // Subtract-and-Conquer or general tree recursion
            int a = std::max(1, rec.count);
            int c = std::max(1, rec.subtract_step);
            rep.stack_space = AsymptoticBound::linear();

            if (a == 1) {
                rep.recurrence =
                    "T(n) = T(n - " + std::to_string(c) + ") + " + local_work.to_big_o();
                rep.unmemoized_time =
                    AsymptoticBound::multiply(AsymptoticBound::linear(), local_work);
                rep.worst_time = rep.unmemoized_time;
                rep.derivation = "Linear decrement recurrence over O(n) depth, each frame doing " +
                                 local_work.to_big_o() + " work.";
            } else {
                // Multi-branching decrement: e.g. fib T(n-1) + T(n-2) or 2*T(n-1)
                bool is_fib_shape =
                    (a == 2 && entry.node->get_node().find("1") != std::string::npos &&
                     entry.node->get_node().find("2") != std::string::npos);
                double base = is_fib_shape ? 1.618 : static_cast<double>(a);
                rep.recurrence = is_fib_shape
                                     ? ("T(n) = T(n - 1) + T(n - 2) + " + local_work.to_big_o())
                                     : ("T(n) = " + std::to_string(a) + " * T(n - " +
                                        std::to_string(c) + ") + " + local_work.to_big_o());
                rep.unmemoized_time = AsymptoticBound::exponential(base);

                if (auto_memo || manual_memo) {
                    double state_dims =
                        static_cast<double>(std::max<std::size_t>(1, entry.params.size()));
                    AsymptoticBound states = AsymptoticBound::polynomial(state_dims, 0);
                    rep.worst_time = AsymptoticBound::multiply(states, local_work);
                    rep.aux_space = AsymptoticBound::max_of(rep.aux_space, states);
                    if (auto_memo) {
                        rep.derivation = "Unmemoized recursion tree is " +
                                         rep.unmemoized_time.to_big_o() +
                                         ", automatically reduced to " + rep.worst_time.to_big_o() +
                                         " by Pseudo runtime pure-numeric memoization (" +
                                         states.to_big_o() + " unique states).";
                        if (record_notes) {
                            rep.insights.push_back("Auto-memoized by Pseudo runtime: exponential " +
                                                   rep.unmemoized_time.to_big_o() +
                                                   " collapses to " + rep.worst_time.to_big_o() +
                                                   " time with " + states.to_big_o() +
                                                   " cache space.");
                        }
                    } else {
                        rep.derivation =
                            "Dynamic programming / explicit memoization table reduces " +
                            rep.unmemoized_time.to_big_o() + " recursion tree to " +
                            rep.worst_time.to_big_o() + ".";
                    }
                } else {
                    rep.worst_time = rep.unmemoized_time;
                    rep.derivation = "Branching factor " + std::to_string(a) +
                                     " with linear depth O(n) yields exponential " +
                                     rep.worst_time.to_big_o() + " recursion tree.";
                    if (record_notes) {
                        rep.insights.push_back(
                            "Exponential branching recursion detected without memoization; "
                            "consider caching subproblems in a HashTable or DP array.");
                    }
                }
            }
            rep.best_time = AsymptoticBound::constant();
            rep.expected_time = rep.worst_time;
        }

        rep.total_space = AsymptoticBound::max_of(rep.aux_space, rep.stack_space);
        return rep;
    }

    std::string infer_expr_type(const std::shared_ptr<Node>& expr, const ScopeEnv& env) {
        if (!expr) return "";
        std::string t = expr->get_type();
        if (t == NODE_ARRAY) return VALUE_ARRAY;
        if (t == NODE_VALUE) {
            std::string tt = expr->get_tok()->get_type();
            if (tt == TOKEN_STRING) return VALUE_STRING;
            if (tt == TOKEN_INT) return VALUE_INT;
            if (tt == TOKEN_FLOAT) return VALUE_FLOAT;
        }
        if (t == NODE_VARACCESS) {
            auto it = env.var_types.find(expr->get_name());
            if (it != env.var_types.end()) return it->second;
        }
        if (t == NODE_ALGOCALL) {
            std::string cname = expr->get_name();
            if (cname == "HashTable") return VALUE_HASH_TABLE;
            if (cname == "open") return VALUE_FILE;
            if (struct_names.count(cname)) return cname;
        }
        return "";
    }

    StmtCost analyze_block(const NodeList& stmts, const std::string& self_short,
                           const std::string& self_full, ScopeEnv& env, int line_offset,
                           std::vector<ComplexityHotspot>* hotspots,
                           std::vector<std::string>* insights = nullptr) {
        StmtCost acc;
        for (const auto& stmt : stmts) {
            StmtCost c =
                analyze_node(stmt, self_short, self_full, env, line_offset, hotspots, insights);
            AsymptoticBound prev_amort = acc.has_amortized ? acc.amortized_time : acc.worst_time;
            AsymptoticBound eff_amort = c.has_amortized ? c.amortized_time : c.worst_time;
            if (c.has_amortized || acc.has_amortized) {
                acc.has_amortized = true;
                acc.amortized_time = AsymptoticBound::max_of(prev_amort, eff_amort);
            }
            acc.best_time = AsymptoticBound::max_of(acc.best_time, c.best_time);
            acc.worst_time = AsymptoticBound::max_of(acc.worst_time, c.worst_time);
            acc.space = AsymptoticBound::max_of(acc.space, c.space);
        }
        return acc;
    }

    StmtCost analyze_node(const std::shared_ptr<Node>& node, const std::string& self_short,
                          const std::string& self_full, ScopeEnv& env, int line_offset,
                          std::vector<ComplexityHotspot>* hotspots,
                          std::vector<std::string>* insights) {
        StmtCost cost;
        if (!node) return cost;
        std::string t = node->get_type();

        if (t == NODE_VALUE || t == NODE_VARACCESS || t == NODE_BREAK || t == NODE_CONTINUE) {
            return cost;
        }

        if (t == NODE_VARASSIGN) {
            std::shared_ptr<Node> rhs = node->get_child()[0];
            std::string inferred = infer_expr_type(rhs, env);
            if (!inferred.empty()) {
                env.var_types[node->get_name()] = inferred;
            }
            env.outer_initialized_vars.insert(node->get_name());
            return analyze_node(rhs, self_short, self_full, env, line_offset, hotspots, insights);
        }

        if (t == NODE_RETURN || t == NODE_UNARYOP) {
            for (const auto& c : node->get_child()) {
                StmtCost sub =
                    analyze_node(c, self_short, self_full, env, line_offset, hotspots, insights);
                cost.best_time = AsymptoticBound::max_of(cost.best_time, sub.best_time);
                cost.worst_time = AsymptoticBound::max_of(cost.worst_time, sub.worst_time);
                cost.space = AsymptoticBound::max_of(cost.space, sub.space);
                if (sub.has_amortized) {
                    cost.has_amortized = true;
                    cost.amortized_time =
                        AsymptoticBound::max_of(cost.amortized_time, sub.amortized_time);
                }
            }
            return cost;
        }

        if (t == NODE_BINOP) {
            NodeList ch = node->get_child();
            StmtCost l =
                analyze_node(ch[0], self_short, self_full, env, line_offset, hotspots, insights);
            StmtCost r =
                analyze_node(ch[1], self_short, self_full, env, line_offset, hotspots, insights);
            cost.best_time = AsymptoticBound::max_of(l.best_time, r.best_time);
            cost.worst_time = AsymptoticBound::max_of(l.worst_time, r.worst_time);
            cost.space = AsymptoticBound::max_of(l.space, r.space);

            if (node->get_tok()->get_type() == TOKEN_KEYWORD &&
                node->get_tok()->get_value() == "in") {
                std::string rtype = infer_expr_type(ch[1], env);
                if (rtype == VALUE_HASH_TABLE) {
                    // O(1) expected lookup
                } else {
                    cost.worst_time =
                        AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linear());
                }
            }
            return cost;
        }

        if (t == NODE_ARRAY) {
            for (const auto& elem : node->get_child()) {
                StmtCost sub =
                    analyze_node(elem, self_short, self_full, env, line_offset, hotspots, insights);
                cost.worst_time = AsymptoticBound::max_of(cost.worst_time, sub.worst_time);
                cost.space = AsymptoticBound::max_of(cost.space, sub.space);
            }
            return cost;
        }

        if (t == NODE_ARRACCESS || t == NODE_ARRASSIGN || t == NODE_MEMACCESS) {
            for (const auto& c : node->get_child()) {
                StmtCost sub =
                    analyze_node(c, self_short, self_full, env, line_offset, hotspots, insights);
                cost.worst_time = AsymptoticBound::max_of(cost.worst_time, sub.worst_time);
                cost.space = AsymptoticBound::max_of(cost.space, sub.space);
            }
            return cost;
        }

        if (t == NODE_IF) {
            auto* if_node = dynamic_cast<IfNode*>(node.get());
            StmtCost cond_c = analyze_node(if_node->get_condition(), self_short, self_full, env,
                                           line_offset, hotspots, insights);
            ScopeEnv then_env = env;
            ScopeEnv else_env = env;
            StmtCost then_c = analyze_block(if_node->get_expr(), self_short, self_full, then_env,
                                            line_offset, hotspots, insights);
            StmtCost else_c = analyze_block(if_node->get_else(), self_short, self_full, else_env,
                                            line_offset, hotspots, insights);

            cost.worst_time = AsymptoticBound::max_of(
                cond_c.worst_time, AsymptoticBound::max_of(then_c.worst_time, else_c.worst_time));
            cost.best_time =
                if_node->get_else().empty()
                    ? cond_c.best_time
                    : AsymptoticBound::max_of(cond_c.best_time, (then_c.best_time < else_c.best_time
                                                                     ? then_c.best_time
                                                                     : else_c.best_time));
            cost.space = AsymptoticBound::max_of(
                cond_c.space, AsymptoticBound::max_of(then_c.space, else_c.space));
            return cost;
        }

        if (t == NODE_FOR) {
            auto* for_node = dynamic_cast<ForNode*>(node.get());
            std::string loop_var = for_node->get_var_assign()->get_name();
            auto start_const = eval_const_int(for_node->get_var_assign()->get_child()[0]);
            auto end_const = eval_const_int(for_node->get_end_value());
            auto step_const = eval_const_int(for_node->get_step_value());

            AsymptoticBound trip_count = AsymptoticBound::linear();
            std::string loop_note = "Linear loop over range";
            bool is_harmonic = false;

            if (start_const && end_const) {
                int64_t s = step_const ? std::abs(*step_const) : 1;
                if (s > 0 && std::abs(*end_const - *start_const) <= 256) {
                    trip_count = AsymptoticBound::constant();
                    loop_note = "Constant-bounded loop (" + std::to_string(*start_const) + ".." +
                                std::to_string(*end_const) + ")";
                }
            } else if (for_node->get_step_value() != nullptr &&
                       for_node->get_step_value()->get_type() == NODE_VARACCESS &&
                       env.linear_loop_vars.count(for_node->get_step_value()->get_name())) {
                // Sieve of Eratosthenes / Harmonic series: outer i=1..n, inner step i -> sum n/i =
                // n log n!
                is_harmonic = true;
                trip_count = AsymptoticBound::logarithmic();
                loop_note = "Harmonic step (step " + for_node->get_step_value()->get_name() +
                            "): ∑(n/i) contributes O(log n) amortized factor -> O(n log n) total";
            } else {
                for (const auto& outer_v : env.linear_loop_vars) {
                    if (expr_references_var(for_node->get_end_value(), outer_v) ||
                        expr_references_var(for_node->get_var_assign()->get_child()[0], outer_v)) {
                        loop_note = "Triangular nested bound depending on '" + outer_v + "': ∑_{" +
                                    outer_v + "=1..n} O(" + outer_v + ") = Θ(n^2)";
                        break;
                    }
                }
            }

            ScopeEnv body_env = env;
            if (trip_count.poly_exp >= 1.0 - EPSILON) {
                body_env.linear_loop_vars.insert(loop_var);
            }
            // Scan if outer body pushes to a stack/array once per iteration (for amortized
            // analysis)
            for (const auto& bstmt : for_node->get_body()) {
                if (bstmt && bstmt->get_type() == NODE_ALGOCALL) {
                    auto* bc = dynamic_cast<AlgorithmCallNode*>(bstmt.get());
                    if (bc->get_call()->get_type() == NODE_MEMACCESS) {
                        NodeList mc = bc->get_call()->get_child();
                        std::string mn = mc[1]->get_name();
                        if ((mn == "push" || mn == "push_back" || mn == "enqueue") &&
                            mc[0]->get_type() == NODE_VARACCESS) {
                            body_env.outer_pushed_containers.insert(mc[0]->get_name());
                        }
                    }
                }
            }

            StmtCost body_c = analyze_block(for_node->get_body(), self_short, self_full, body_env,
                                            line_offset, hotspots, insights);
            cost.worst_time = AsymptoticBound::multiply(trip_count, body_c.worst_time);
            cost.best_time = has_early_exit(for_node->get_body(), true)
                                 ? body_c.best_time
                                 : AsymptoticBound::multiply(trip_count, body_c.best_time);

            if (body_c.has_amortized) {
                cost.has_amortized = true;
                cost.amortized_time = AsymptoticBound::multiply(trip_count, body_c.amortized_time);
            }

            // Allocations inside a loop multiply auxiliary space!
            AsymptoticBound alloc_in_loop = scan_loop_allocations(for_node->get_body());
            cost.space = AsymptoticBound::max_of(
                body_c.space,
                alloc_in_loop.cls == ComplexityClass::CC_CONSTANT
                    ? AsymptoticBound::constant()
                    : AsymptoticBound::multiply(trip_count, AsymptoticBound::constant()));
            if (alloc_in_loop.poly_exp > 0.0 ||
                (trip_count.poly_exp > 0.0 && has_container_growth(for_node->get_body()))) {
                cost.space = AsymptoticBound::max_of(cost.space, trip_count);
            }

            if (hotspots != nullptr) {
                int dl = std::max(1, node_line(for_node->get_var_assign()) - line_offset);
                hotspots->push_back({dl, "for " + loop_var, cost.worst_time.to_big_o(), loop_note});
            }
            if (is_harmonic && insights != nullptr) {
                insights->push_back("Harmonic series pattern detected (`step " +
                                    for_node->get_step_value()->get_name() +
                                    "`): exact sum ∑_{i=1..n} (n/i) = O(n log n).");
            }
            return cost;
        }

        if (t == NODE_FOREACH) {
            auto* fe = dynamic_cast<ForEachNode*>(node.get());
            AsymptoticBound trip_count = AsymptoticBound::linear();
            if (fe->get_iterable()->get_type() == NODE_ARRAY &&
                fe->get_iterable()->get_child().size() <= 32) {
                trip_count = AsymptoticBound::constant();
            }
            ScopeEnv body_env = env;
            body_env.linear_loop_vars.insert(fe->get_name());
            StmtCost body_c = analyze_block(fe->get_body(), self_short, self_full, body_env,
                                            line_offset, hotspots, insights);
            cost.worst_time = AsymptoticBound::multiply(trip_count, body_c.worst_time);
            cost.best_time = has_early_exit(fe->get_body(), true)
                                 ? body_c.best_time
                                 : AsymptoticBound::multiply(trip_count, body_c.best_time);
            cost.space = body_c.space;
            if (trip_count.poly_exp > 0.0 && has_container_growth(fe->get_body())) {
                cost.space = AsymptoticBound::max_of(cost.space, trip_count);
            }
            if (hotspots != nullptr) {
                int dl = std::max(1, node_line(node) - line_offset);
                hotspots->push_back({dl, "for " + fe->get_name() + " in ...",
                                     cost.worst_time.to_big_o(), "Container element iteration"});
            }
            return cost;
        }

        if (t == NODE_WHILE || t == NODE_REPEAT) {
            NodeList ch = node->get_child();
            std::shared_ptr<Node> cond = ch[0];
            NodeList body(ch.begin() + 1, ch.end());

            LoopUpdateSummary upd;
            scan_while_updates(body, upd);

            AsymptoticBound trip_count = AsymptoticBound::linear();
            std::string note = "Linear condition loop";
            bool is_amortized_o1 = false;

            if (upd.has_multiplicative || upd.has_mid_halving) {
                trip_count = AsymptoticBound::logarithmic();
                note = upd.has_mid_halving
                           ? "Binary search interval halving -> O(log n) iterations"
                           : "Geometric / multiplicative step -> O(log n) iterations";
            } else if (upd.has_tree_advance) {
                auto self_it = env.var_types.find("self");
                bool balanced_tree = self_it != env.var_types.end() &&
                                     (self_it->second == "RBTree" || self_it->second == "BTree" ||
                                      self_it->second == "AVLTree" ||
                                      self_it->second.find("Heap") != std::string::npos);
                trip_count =
                    balanced_tree ? AsymptoticBound::logarithmic() : AsymptoticBound::logarithmic();
                note = "Tree height pointer traversal -> O(log n) on balanced tree";
            } else if (condition_is_sqrt_bound(cond)) {
                trip_count = AsymptoticBound::sqrt_n();
                note = "Square-root threshold condition (i^2 <= n) -> O(sqrt(n)) iterations";
            } else if (!env.linear_loop_vars.empty()) {
                // Check monotonic stack or sliding-window two-pointer amortization!
                for (const auto& popped : upd.popped_containers) {
                    if (env.outer_pushed_containers.count(popped)) {
                        is_amortized_o1 = true;
                        note = "Monotonic stack/queue drain on '" + popped +
                               "': each element pushed once -> O(1) amortized per outer step";
                        break;
                    }
                }
                if (!is_amortized_o1 && !upd.incremented_vars.empty()) {
                    for (const auto& iv : upd.incremented_vars) {
                        if (env.outer_initialized_vars.count(iv)) {
                            is_amortized_o1 = true;
                            note = "Two-pointer / Hoare partition advance on '" + iv +
                                   "': O(1) amortized per outer iteration";
                            break;
                        }
                    }
                }
            }

            ScopeEnv body_env = env;
            if (trip_count.poly_exp >= 1.0 - EPSILON) {
                body_env.linear_loop_vars.insert("$while");
            }
            StmtCost body_c = analyze_block(body, self_short, self_full, body_env, line_offset,
                                            hotspots, insights);
            cost.worst_time = AsymptoticBound::multiply(trip_count, body_c.worst_time);
            cost.best_time = AsymptoticBound::constant();
            if (is_amortized_o1) {
                cost.has_amortized = true;
                cost.amortized_time =
                    body_c.has_amortized ? body_c.amortized_time : body_c.worst_time;
                if (insights != nullptr) {
                    insights->push_back(note + " (Amortized O(n) total instead of naive O(n^2)).");
                }
            } else if (body_c.has_amortized) {
                cost.has_amortized = true;
                cost.amortized_time = AsymptoticBound::multiply(trip_count, body_c.amortized_time);
            }
            cost.space = body_c.space;
            if (trip_count.poly_exp > 0.0 && has_container_growth(body)) {
                cost.space = AsymptoticBound::max_of(cost.space, trip_count);
            }
            if (hotspots != nullptr) {
                int dl = std::max(1, node_line(cond) - line_offset);
                hotspots->push_back({dl, t == NODE_WHILE ? "while" : "repeat-until",
                                     cost.worst_time.to_big_o(), note});
            }
            return cost;
        }

        if (t == NODE_ALGOCALL) {
            auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
            for (const auto& arg : call->get_args()) {
                StmtCost sub =
                    analyze_node(arg, self_short, self_full, env, line_offset, hotspots, insights);
                cost.worst_time = AsymptoticBound::max_of(cost.worst_time, sub.worst_time);
                cost.space = AsymptoticBound::max_of(cost.space, sub.space);
            }

            std::shared_ptr<Node> callee = call->get_call();
            if (callee->get_type() == NODE_VARACCESS) {
                std::string cname = call->get_name();
                if (cname == self_short || cname == self_full) {
                    // Handled by recurrence solver!
                    return cost;
                }
                auto found = summaries.find(cname);
                if (found != summaries.end()) {
                    cost.worst_time =
                        AsymptoticBound::max_of(cost.worst_time, found->second.worst_time);
                    cost.best_time =
                        AsymptoticBound::max_of(cost.best_time, found->second.best_time);
                    cost.space = AsymptoticBound::max_of(cost.space, found->second.space);
                    if (found->second.has_amortized) {
                        cost.has_amortized = true;
                        cost.amortized_time = AsymptoticBound::max_of(cost.amortized_time,
                                                                      found->second.amortized_time);
                    }
                } else if (struct_names.count(cname)) {
                    auto ctor_it = summaries.find(cname + "::constructor");
                    if (ctor_it != summaries.end()) {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, ctor_it->second.worst_time);
                        cost.space = AsymptoticBound::max_of(cost.space, ctor_it->second.space);
                    }
                }
                return cost;
            }

            if (callee->get_type() == NODE_MEMACCESS) {
                NodeList mc = callee->get_child();
                StmtCost recv_c = analyze_node(mc[0], self_short, self_full, env, line_offset,
                                               hotspots, insights);
                cost.worst_time = AsymptoticBound::max_of(cost.worst_time, recv_c.worst_time);
                cost.space = AsymptoticBound::max_of(cost.space, recv_c.space);

                std::string mname = mc[1]->get_name();
                std::string rtype = infer_expr_type(mc[0], env);
                if (mc[0]->get_type() == NODE_VARACCESS && mc[0]->get_name() == "self" &&
                    mname == self_short) {
                    return cost;  // Self recursion handled by recurrence solver
                }

                if (!rtype.empty() && struct_names.count(rtype)) {
                    auto sfound = summaries.find(rtype + "::" + mname);
                    if (sfound != summaries.end()) {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, sfound->second.worst_time);
                        cost.space = AsymptoticBound::max_of(cost.space, sfound->second.space);
                        return cost;
                    }
                }

                // Builtin container / string method cost table
                if (mname == "sort") {
                    cost.worst_time =
                        AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linearithmic());
                } else if (mname == "reverse" || mname == "slice" || mname == "substr" ||
                           mname == "split" || mname == "replace" || mname == "trim" ||
                           mname == "upper" || mname == "lower" || mname == "keys" ||
                           mname == "values" || mname == "read_all" || mname == "read_lines") {
                    cost.worst_time =
                        AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linear());
                    cost.space = AsymptoticBound::max_of(cost.space, AsymptoticBound::linear());
                } else if (mname == "resize") {
                    auto const_sz = call->get_args().empty() ? std::nullopt
                                                             : eval_const_int(call->get_args()[0]);
                    if (!const_sz || *const_sz > 64) {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linear());
                        cost.space = AsymptoticBound::max_of(cost.space, AsymptoticBound::linear());
                    }
                } else if (mname == "insert" || mname == "remove" || mname == "contains" ||
                           mname == "index_of" || mname == "find") {
                    if (rtype == VALUE_HASH_TABLE) {
                        // O(1) expected on HashTable!
                    } else if (rtype == VALUE_ARRAY || rtype == VALUE_STRING || rtype == "Tree") {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linear());
                        if (!env.linear_loop_vars.empty() && insights != nullptr &&
                            (mname == "contains" || mname == "index_of")) {
                            insights->push_back(
                                "Linear `" + mname +
                                "()` inside a loop adds O(n) per iteration; consider `HashTable` "
                                "or `RBTree` for O(1) / O(log n) lookup.");
                        }
                    } else if (method_summaries.count(mname)) {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, method_summaries[mname]);
                    } else {
                        cost.worst_time =
                            AsymptoticBound::max_of(cost.worst_time, AsymptoticBound::linear());
                    }
                } else if (method_summaries.count(mname)) {
                    cost.worst_time =
                        AsymptoticBound::max_of(cost.worst_time, method_summaries[mname]);
                }
                return cost;
            }
        }

        return cost;
    }

    bool has_container_growth(const NodeList& body) {
        for (const auto& stmt : body) {
            if (!stmt) continue;
            if (stmt->get_type() == NODE_ALGOCALL) {
                auto* call = dynamic_cast<AlgorithmCallNode*>(stmt.get());
                if (call->get_call()->get_type() == NODE_MEMACCESS) {
                    std::string m = call->get_call()->get_child()[1]->get_name();
                    if (m == "push" || m == "push_back" || m == "insert" || m == "set" ||
                        m == "append" || m == "prepend" || m == "enqueue") {
                        return true;
                    }
                }
            }
            if (stmt->get_type() == NODE_ARRASSIGN) {
                NodeList ch = stmt->get_child();
                if (ch[0]->get_type() == NODE_ARRACCESS) return true;
            }
            if (stmt->get_type() == NODE_IF) {
                auto* if_node = dynamic_cast<IfNode*>(stmt.get());
                if (has_container_growth(if_node->get_expr()) ||
                    has_container_growth(if_node->get_else())) {
                    return true;
                }
            }
        }
        return false;
    }

    AsymptoticBound scan_loop_allocations(const NodeList& body) {
        if (has_container_growth(body)) return AsymptoticBound::linear();
        return AsymptoticBound::constant();
    }
};

// --------------------
// Empirical Profiler & Curve Fitter
// --------------------

struct NullBuffer : public std::streambuf {
    int overflow(int c) override { return c; }
};

class SilenceStdoutGuard {
   public:
    SilenceStdoutGuard() : old_buf(std::cout.rdbuf(&null_buf)) {}
    ~SilenceStdoutGuard() { std::cout.rdbuf(old_buf); }

   private:
    NullBuffer null_buf;
    std::streambuf* old_buf;
};

bool param_used_as_container(const std::shared_ptr<Node>& node, const std::string& param) {
    if (!node) return false;
    std::string t = node->get_type();
    if (t == NODE_ARRACCESS) {
        NodeList ch = node->get_child();
        if (ch[0]->get_type() == NODE_VARACCESS && ch[0]->get_name() == param) return true;
    }
    if (t == NODE_MEMACCESS) {
        NodeList ch = node->get_child();
        if (ch[0]->get_type() == NODE_VARACCESS && ch[0]->get_name() == param) return true;
    }
    if (t == NODE_FOREACH) {
        auto* fe = dynamic_cast<ForEachNode*>(node.get());
        if (fe->get_iterable()->get_type() == NODE_VARACCESS &&
            fe->get_iterable()->get_name() == param) {
            return true;
        }
    }
    if (t == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (node->get_name() == "len" && !call->get_args().empty() &&
            call->get_args()[0]->get_type() == NODE_VARACCESS &&
            call->get_args()[0]->get_name() == param) {
            return true;
        }
        if (param_used_as_container(call->get_call(), param)) return true;
    }
    if (t == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (param_used_as_container(if_node->get_condition(), param)) return true;
        for (const auto& e : if_node->get_expr()) {
            if (param_used_as_container(e, param)) return true;
        }
        for (const auto& e : if_node->get_else()) {
            if (param_used_as_container(e, param)) return true;
        }
        return false;
    }
    for (const auto& c : node->get_child()) {
        if (param_used_as_container(c, param)) return true;
    }
    return false;
}

bool param_used_as_string(const std::shared_ptr<Node>& node, const std::string& param) {
    if (!node) return false;
    std::string t = node->get_type();
    if (t == NODE_ALGOCALL) {
        auto* call = dynamic_cast<AlgorithmCallNode*>(node.get());
        if (call->get_call()->get_type() == NODE_MEMACCESS) {
            NodeList mc = call->get_call()->get_child();
            if (mc[0]->get_type() == NODE_VARACCESS && mc[0]->get_name() == param) {
                std::string mn = mc[1]->get_name();
                if (mn == "substr" || mn == "trim" || mn == "upper" || mn == "lower" ||
                    mn == "starts_with" || mn == "ends_with" || mn == "replace" || mn == "split" ||
                    mn == "find") {
                    return true;
                }
            }
        }
        if (param_used_as_string(call->get_call(), param)) return true;
    }
    if (t == NODE_IF) {
        auto* if_node = dynamic_cast<IfNode*>(node.get());
        if (param_used_as_string(if_node->get_condition(), param)) return true;
        for (const auto& e : if_node->get_expr()) {
            if (param_used_as_string(e, param)) return true;
        }
        for (const auto& e : if_node->get_else()) {
            if (param_used_as_string(e, param)) return true;
        }
        return false;
    }
    for (const auto& c : node->get_child()) {
        if (param_used_as_string(c, param)) return true;
    }
    return false;
}

bool is_low_bound_param(const std::string& name) {
    return name == "low" || name == "lo" || name == "left" || name == "l" || name == "start";
}

bool is_high_bound_param(const std::string& name) {
    return name == "high" || name == "hi" || name == "right" || name == "r" || name == "end";
}

std::shared_ptr<Value> make_probe_array(int64_t sz, bool sorted, int64_t seed_salt = 0) {
    auto arr = std::make_shared<ArrayValue>();
    for (int64_t k = 1; k <= sz; ++k) {
        if (sorted) {
            arr->push_i64(k * 3 + seed_salt);
        } else {
            arr->push_i64(((k * 7919) + 104729 + seed_salt * 997) % (sz * 4 + 7));
        }
    }
    return arr;
}

std::shared_ptr<Value> make_probe_string(int64_t sz, int64_t seed_salt = 0) {
    std::string out;
    out.reserve(static_cast<std::size_t>(std::max<int64_t>(0, sz)));
    for (int64_t k = 1; k <= sz; ++k) {
        int ch_idx = static_cast<int>(((k * 31) + seed_salt * 17) % 6);
        out.push_back(static_cast<char>('a' + ch_idx));
    }
    return std::make_shared<TypedValue<std::string>>(VALUE_STRING, ValueKind::VK_STRING,
                                                     std::move(out));
}

struct CandidateModel {
    std::string label;
    int complexity_penalty;
    double (*basis)(double n);
};

const std::vector<CandidateModel>& candidate_models() {
    static const std::vector<CandidateModel> MODELS{
        {"O(1)", 0, [](double) { return 1.0; }},
        {"O(log n)", 1, [](double n) { return std::log2(std::max(2.0, n)); }},
        {"O(sqrt(n))", 2, [](double n) { return std::sqrt(std::max(1.0, n)); }},
        {"O(n)", 3, [](double n) { return n; }},
        {"O(n log n)", 4, [](double n) { return n * std::log2(std::max(2.0, n)); }},
        {"O(n^2)", 5, [](double n) { return n * n; }},
        {"O(n^3)", 6, [](double n) { return n * n * n; }},
        {"O(2^n)", 7, [](double n) { return std::pow(2.0, std::min(40.0, n)); }},
    };
    return MODELS;
}

struct BivariateModel {
    std::string label;
    int complexity_penalty;
    double (*basis)(double n, double m);
};

const std::vector<BivariateModel>& bivariate_models() {
    static const std::vector<BivariateModel> MODELS{
        {"O(1)", 0, [](double, double) { return 1.0; }},
        {"O(log n)", 1, [](double n, double) { return std::log2(std::max(2.0, n)); }},
        {"O(log m)", 1, [](double, double m) { return std::log2(std::max(2.0, m)); }},
        {"O(log(n * m))", 2,
         [](double n, double m) {
             return std::log2(std::max(2.0, n)) + std::log2(std::max(2.0, m));
         }},
        {"O(n)", 2, [](double n, double) { return n; }},
        {"O(m)", 2, [](double, double m) { return m; }},
        {"O(n + m)", 3, [](double n, double m) { return n + m; }},
        {"O(n log n)", 4, [](double n, double) { return n * std::log2(std::max(2.0, n)); }},
        {"O(n log m)", 4, [](double n, double m) { return n * std::log2(std::max(2.0, m)); }},
        {"O(m log n)", 4, [](double n, double m) { return m * std::log2(std::max(2.0, n)); }},
        {"O((n + m) log(n + m))", 5,
         [](double n, double m) { return (n + m) * std::log2(std::max(2.0, n + m)); }},
        {"O(n * m)", 5, [](double n, double m) { return n * m; }},
        {"O(n^2)", 5, [](double n, double) { return n * n; }},
        {"O(m^2)", 5, [](double, double m) { return m * m; }},
        {"O(n^2 + m^2)", 6, [](double n, double m) { return n * n + m * m; }},
        {"O(n^2 * m)", 7, [](double n, double m) { return n * n * m; }},
        {"O(n * m^2)", 7, [](double n, double m) { return n * m * m; }},
        {"O(2^(n + m))", 8,
         [](double n, double m) { return std::pow(2.0, std::min(40.0, n + m)); }},
    };
    return MODELS;
}

std::pair<std::string, double> fit_empirical_curve(const std::vector<EmpiricalPoint>& pts) {
    if (pts.size() < 3) return {"", 0.0};

    double y_min = static_cast<double>(pts.front().steps);
    double y_max = y_min;
    double y_sum = 0.0;
    for (const auto& p : pts) {
        double y = static_cast<double>(p.steps);
        y_min = std::min(y_min, y);
        y_max = std::max(y_max, y);
        y_sum += y;
    }
    if (y_max - y_min <= 2.0) {
        return {"O(1)", 1.0};
    }

    double n_pts = static_cast<double>(pts.size());
    double y_mean = y_sum / n_pts;
    double ss_tot = 0.0;
    for (const auto& p : pts) {
        double d = static_cast<double>(p.steps) - y_mean;
        ss_tot += d * d;
    }
    if (ss_tot < EPSILON) {
        return {"O(1)", 1.0};
    }

    std::string best_label = "O(n)";
    double best_score = std::numeric_limits<double>::infinity();
    double best_r2 = 0.0;

    for (const auto& m : candidate_models()) {
        if (m.label == "O(1)") continue;
        if (m.label == "O(2^n)" && pts.back().input_n > 32) continue;

        double sum_x = 0.0;
        double sum_xx = 0.0;
        double sum_xy = 0.0;
        for (const auto& p : pts) {
            double x = m.basis(static_cast<double>(p.input_n));
            double y = static_cast<double>(p.steps);
            sum_x += x;
            sum_xx += x * x;
            sum_xy += x * y;
        }
        double denom = n_pts * sum_xx - sum_x * sum_x;
        if (std::abs(denom) < EPSILON) continue;
        double slope = (n_pts * sum_xy - sum_x * y_sum) / denom;
        double intercept = (y_sum - slope * sum_x) / n_pts;
        if (slope <= 0.0) continue;

        double ss_res = 0.0;
        double rel_err_sq = 0.0;
        for (const auto& p : pts) {
            double x = m.basis(static_cast<double>(p.input_n));
            double pred = intercept + slope * x;
            double y = static_cast<double>(p.steps);
            double diff = y - pred;
            ss_res += diff * diff;
            double rel = diff / std::max(1.0, y);
            rel_err_sq += rel * rel;
        }
        double r2 = std::max(0.0, 1.0 - ss_res / ss_tot);
        double nrmse = std::sqrt(rel_err_sq / n_pts);
        double score = nrmse + 0.015 * static_cast<double>(m.complexity_penalty);
        if (score < best_score) {
            best_score = score;
            best_label = m.label;
            best_r2 = r2;
        }
    }

    return {best_label, best_r2};
}

std::pair<std::string, double> fit_bivariate_surface(const std::vector<EmpiricalPoint>& pts) {
    if (pts.size() < 4) return {"", 0.0};

    double y_min = static_cast<double>(pts.front().steps);
    double y_max = y_min;
    double y_sum = 0.0;
    int64_t max_sum_nm = 0;
    for (const auto& p : pts) {
        double y = static_cast<double>(p.steps);
        y_min = std::min(y_min, y);
        y_max = std::max(y_max, y);
        y_sum += y;
        max_sum_nm = std::max(max_sum_nm, p.input_n + p.input_m);
    }
    if (y_max - y_min <= 2.0) {
        return {"O(1)", 1.0};
    }

    double n_pts = static_cast<double>(pts.size());
    double y_mean = y_sum / n_pts;
    double ss_tot = 0.0;
    for (const auto& p : pts) {
        double d = static_cast<double>(p.steps) - y_mean;
        ss_tot += d * d;
    }
    if (ss_tot < EPSILON) {
        return {"O(1)", 1.0};
    }

    std::string best_label = "O(n + m)";
    double best_score = std::numeric_limits<double>::infinity();
    double best_r2 = 0.0;

    for (const auto& m : bivariate_models()) {
        if (m.label == "O(1)") continue;
        if (m.label == "O(2^(n + m))" && max_sum_nm > 30) continue;

        double sum_x = 0.0;
        double sum_xx = 0.0;
        double sum_xy = 0.0;
        for (const auto& p : pts) {
            double x = m.basis(static_cast<double>(p.input_n), static_cast<double>(p.input_m));
            double y = static_cast<double>(p.steps);
            sum_x += x;
            sum_xx += x * x;
            sum_xy += x * y;
        }
        double denom = n_pts * sum_xx - sum_x * sum_x;
        if (std::abs(denom) < EPSILON) continue;
        double slope = (n_pts * sum_xy - sum_x * y_sum) / denom;
        double intercept = (y_sum - slope * sum_x) / n_pts;
        if (slope <= 0.0) continue;

        double ss_res = 0.0;
        double rel_err_sq = 0.0;
        for (const auto& p : pts) {
            double x = m.basis(static_cast<double>(p.input_n), static_cast<double>(p.input_m));
            double pred = intercept + slope * x;
            double y = static_cast<double>(p.steps);
            double diff = y - pred;
            ss_res += diff * diff;
            double rel = diff / std::max(1.0, y);
            rel_err_sq += rel * rel;
        }
        double r2 = std::max(0.0, 1.0 - ss_res / ss_tot);
        double nrmse = std::sqrt(rel_err_sq / n_pts);
        double score = nrmse + 0.012 * static_cast<double>(m.complexity_penalty);
        if (score < best_score) {
            best_score = score;
            best_label = m.label;
            best_r2 = r2;
        }
    }

    return {best_label, best_r2};
}

bool probe_once(AlgoValue* algo_val, SymbolTable* base_symbols, const ValueList& args,
                int64_t step_budget, bool disable_memo, int64_t in_n, int64_t in_m,
                EmpiricalPoint& out_pt) {
    AlgoValue::clear_memo_caches();
    ExecutionMetrics m;
    m.max_steps_limit = step_budget;
    m.disable_auto_memo = disable_memo;
    Interpreter::set_active_metrics(&m);
    std::shared_ptr<Value> res;
    try {
        res = algo_val->execute_evaluated(args, base_symbols, nullptr);
    } catch (const std::exception&) {
        Interpreter::set_active_metrics(nullptr);
        return false;
    }
    Interpreter::set_active_metrics(nullptr);
    if (m.step_limit_exceeded || res.get() == nullptr || res->kind() == ValueKind::VK_ERROR) {
        return false;
    }
    out_pt = {in_n,          in_m,
              m.steps,       m.comparisons,
              m.algo_calls,  m.loop_iterations,
              m.allocations, m.peak_recursion_depth};
    return true;
}

void run_empirical_profiles(const NodeList& ast, ProgramComplexityReport& report,
                            const AnalysisOptions& options) {
    if (!options.run_empirical || report.algorithms.empty()) return;

    SymbolTable base_symbols;
    {
        SilenceStdoutGuard silence;
        ExecutionMetrics init_metrics;
        init_metrics.max_steps_limit = 50000;
        Interpreter::set_active_metrics(&init_metrics);
        Interpreter init_interp(base_symbols, false);
        for (const auto& node : ast) {
            if (!node) continue;
            std::string t = node->get_type();
            if (t == NODE_ALGODEF || t == NODE_STRUCTDEF) {
                init_interp.visit(node);
            }
        }
        Interpreter::set_active_metrics(nullptr);
    }

    std::unordered_map<std::string, std::shared_ptr<Node>> algo_nodes;
    for (const auto& node : ast) {
        if (!node) continue;
        if (node->get_type() == NODE_ALGODEF) {
            algo_nodes[node->get_name()] = node;
        }
    }

    for (auto& alg_rep : report.algorithms) {
        if (!alg_rep.struct_name.empty() || alg_rep.params.empty() || alg_rep.params.size() > 3) {
            continue;
        }
        auto nfound = algo_nodes.find(alg_rep.name);
        if (nfound == algo_nodes.end()) continue;
        std::shared_ptr<Node> def_node = nfound->second;
        if (body_has_interactive_io(def_node)) continue;

        std::shared_ptr<Value> callee = base_symbols.get(alg_rep.name);
        auto* algo_val = dynamic_cast<AlgoValue*>(callee.get());
        if (algo_val == nullptr) continue;

        SilenceStdoutGuard silence;
        std::size_t arity = alg_rep.params.size();
        bool likely_exp = (alg_rep.worst_time.cls == ComplexityClass::CC_EXPONENTIAL ||
                           alg_rep.worst_time.cls == ComplexityClass::CC_FACTORIAL);

        if (arity == 1) {
            bool is_str = param_used_as_string(def_node, alg_rep.params[0]);
            bool is_arr = !is_str && param_used_as_container(def_node, alg_rep.params[0]);
            std::vector<int64_t> sizes = likely_exp ? std::vector<int64_t>{5, 7, 9, 11, 13, 15}
                                                    : std::vector<int64_t>{16, 32, 64, 128, 256};
            std::vector<EmpiricalPoint> samples;
            for (int64_t sz : sizes) {
                std::shared_ptr<Value> arg_val = is_str   ? make_probe_string(sz)
                                                 : is_arr ? make_probe_array(sz, false)
                                                          : make_int_value(sz);
                EmpiricalPoint pt;
                if (!probe_once(algo_val, &base_symbols, {arg_val}, options.max_steps_per_sample,
                                false, sz, 0, pt)) {
                    break;
                }
                samples.push_back(pt);
            }

            if (samples.size() >= 3) {
                auto [fitted, r2] = fit_empirical_curve(samples);
                alg_rep.empirical.executed = true;
                alg_rep.empirical.is_bivariate = false;
                alg_rep.empirical.input_kind = is_str ? "string" : (is_arr ? "array" : "int");
                alg_rep.empirical.fitted_big_o = fitted;
                alg_rep.empirical.r_squared = r2;
                alg_rep.empirical.samples = std::move(samples);

                if (alg_rep.is_auto_memoized && !is_arr && !is_str) {
                    std::vector<EmpiricalPoint> unmemo_samples;
                    for (int64_t sz : {5, 7, 9, 11, 13}) {
                        EmpiricalPoint pt;
                        if (!probe_once(algo_val, &base_symbols, {make_int_value(sz)}, 120000, true,
                                        sz, 0, pt)) {
                            break;
                        }
                        unmemo_samples.push_back(pt);
                    }
                    if (unmemo_samples.size() >= 3) {
                        alg_rep.empirical.unmemoized_fitted_big_o =
                            fit_empirical_curve(unmemo_samples).first;
                    }
                }
            }
        } else if (arity == 2) {
            bool p0_str = param_used_as_string(def_node, alg_rep.params[0]);
            bool p1_str = param_used_as_string(def_node, alg_rep.params[1]);
            bool p0_cont = p0_str || param_used_as_container(def_node, alg_rep.params[0]);
            bool p1_cont = p1_str || param_used_as_container(def_node, alg_rep.params[1]);

            // Heuristic: string-like names (s1, s2, str1, str2) used as containers
            auto looks_str_name = [](const std::string& nm) {
                return nm == "s1" || nm == "s2" || nm.rfind("str", 0) == 0 ||
                       nm.rfind("text", 0) == 0;
            };
            if (p0_cont && p1_cont && looks_str_name(alg_rep.params[0]) &&
                looks_str_name(alg_rep.params[1])) {
                p0_str = true;
                p1_str = true;
            }

            if (p0_cont && !p1_cont) {
                // Container + target scalar (e.g. binary_search(arr, target))
                std::vector<EmpiricalPoint> samples;
                for (int64_t sz : {16, 32, 64, 128, 256}) {
                    std::shared_ptr<Value> a0 =
                        p0_str ? make_probe_string(sz) : make_probe_array(sz, true);
                    std::shared_ptr<Value> a1 =
                        p0_str ? make_probe_string(2, 99) : make_int_value(sz * 3 + 1);
                    EmpiricalPoint pt;
                    if (!probe_once(algo_val, &base_symbols, {a0, a1}, options.max_steps_per_sample,
                                    false, sz, 0, pt)) {
                        break;
                    }
                    samples.push_back(pt);
                }
                if (samples.size() >= 3) {
                    auto [fitted, r2] = fit_empirical_curve(samples);
                    alg_rep.empirical.executed = true;
                    alg_rep.empirical.is_bivariate = false;
                    alg_rep.empirical.input_kind = p0_str ? "(string, pattern)" : "(array, target)";
                    alg_rep.empirical.fitted_big_o = fitted;
                    alg_rep.empirical.r_squared = r2;
                    alg_rep.empirical.samples = std::move(samples);
                }
            } else if (!p0_cont && !p1_cont && (alg_rep.name == "gcd" || alg_rep.name == "lcm")) {
                // Euclidean worst-case Fibonacci ladder (Lamé's theorem)
                std::vector<std::pair<int64_t, int64_t>> fib_pairs{
                    {34, 21},      {233, 144},     {1597, 987},
                    {10946, 6765}, {75025, 46368}, {514229, 317811}};
                std::vector<EmpiricalPoint> samples;
                for (const auto& [fa, fb] : fib_pairs) {
                    EmpiricalPoint pt;
                    if (!probe_once(algo_val, &base_symbols,
                                    {make_int_value(fa), make_int_value(fb)},
                                    options.max_steps_per_sample, false, fa, fb, pt)) {
                        break;
                    }
                    samples.push_back(pt);
                }
                if (samples.size() >= 3) {
                    auto [fitted, r2] = fit_empirical_curve(samples);
                    alg_rep.empirical.executed = true;
                    alg_rep.empirical.is_bivariate = false;
                    alg_rep.empirical.input_kind = "Fibonacci (a, b)";
                    alg_rep.empirical.fitted_big_o = fitted;
                    alg_rep.empirical.r_squared = r2;
                    alg_rep.empirical.samples = std::move(samples);
                }
            } else {
                // True 2D Bivariate Surface Fitting across asymmetric (N, M) grid!
                bool triangular_nk = (!p0_cont && !p1_cont &&
                                      (alg_rep.params[1] == "r" || alg_rep.params[1] == "k") &&
                                      alg_rep.name != "dp");
                std::vector<std::pair<int64_t, int64_t>> grid;
                if (likely_exp) {
                    grid = {{2, 2}, {2, 3}, {3, 2}, {3, 3}, {3, 4}, {4, 3}, {4, 4}, {5, 5}};
                } else if (triangular_nk) {
                    grid = {{16, 4}, {16, 8},  {32, 4},  {32, 8},   {32, 16},
                            {64, 8}, {64, 16}, {64, 32}, {128, 16}, {128, 32}};
                } else {
                    grid = {{8, 8},   {8, 16},  {16, 8},  {16, 16}, {16, 32},
                            {32, 16}, {32, 32}, {16, 48}, {48, 16}, {48, 48}};
                }

                std::vector<EmpiricalPoint> samples;
                for (const auto& [gn, gm] : grid) {
                    std::shared_ptr<Value> a0 = p0_str    ? make_probe_string(gn, 1)
                                                : p0_cont ? make_probe_array(gn, true, 1)
                                                          : make_int_value(gn);
                    std::shared_ptr<Value> a1 = p1_str    ? make_probe_string(gm, 2)
                                                : p1_cont ? make_probe_array(gm, true, 2)
                                                          : make_int_value(gm);
                    EmpiricalPoint pt;
                    if (!probe_once(algo_val, &base_symbols, {a0, a1}, options.max_steps_per_sample,
                                    false, gn, gm, pt)) {
                        break;
                    }
                    samples.push_back(pt);
                }

                if (samples.size() >= 5) {
                    auto [fitted, r2] = fit_bivariate_surface(samples);
                    alg_rep.empirical.executed = true;
                    alg_rep.empirical.is_bivariate = true;
                    alg_rep.empirical.input_kind =
                        p0_str ? "2D (string, string)"
                               : (p0_cont ? "2D (array, array)" : "2D (int, int)");
                    alg_rep.empirical.fitted_big_o = fitted;
                    alg_rep.empirical.r_squared = r2;
                    alg_rep.empirical.samples = std::move(samples);

                    if (alg_rep.is_auto_memoized && !p0_cont && !p1_cont) {
                        std::vector<EmpiricalPoint> unmemo_samples;
                        std::vector<std::pair<int64_t, int64_t>> small_grid{
                            {2, 2}, {2, 3}, {3, 2}, {3, 3}, {3, 4}, {4, 3}, {4, 4}};
                        for (const auto& [gn, gm] : small_grid) {
                            EmpiricalPoint pt;
                            if (!probe_once(algo_val, &base_symbols,
                                            {make_int_value(gn), make_int_value(gm)}, 120000, true,
                                            gn, gm, pt)) {
                                break;
                            }
                            unmemo_samples.push_back(pt);
                        }
                        if (unmemo_samples.size() >= 5) {
                            alg_rep.empirical.unmemoized_fitted_big_o =
                                fit_bivariate_surface(unmemo_samples).first;
                        }
                    }
                }
            }
        } else if (arity == 3) {
            bool p0_cont = param_used_as_container(def_node, alg_rep.params[0]);
            if (p0_cont && is_low_bound_param(alg_rep.params[1]) &&
                is_high_bound_param(alg_rep.params[2])) {
                // Range-partition helper such as quick_sort_range(arr, low, high)
                std::vector<EmpiricalPoint> samples;
                for (int64_t sz : {16, 32, 64, 128, 256}) {
                    std::shared_ptr<Value> arr = make_probe_array(sz, false);
                    EmpiricalPoint pt;
                    if (!probe_once(algo_val, &base_symbols,
                                    {arr, make_int_value(1), make_int_value(sz)},
                                    options.max_steps_per_sample, false, sz, 0, pt)) {
                        break;
                    }
                    samples.push_back(pt);
                }
                if (samples.size() >= 3) {
                    auto [fitted, r2] = fit_empirical_curve(samples);
                    alg_rep.empirical.executed = true;
                    alg_rep.empirical.is_bivariate = false;
                    alg_rep.empirical.input_kind = "(array, 1, n)";
                    alg_rep.empirical.fitted_big_o = fitted;
                    alg_rep.empirical.r_squared = r2;
                    alg_rep.empirical.samples = std::move(samples);
                }
            } else if (!p0_cont && (alg_rep.params[1] == "exp" || alg_rep.params[1] == "e" ||
                                    alg_rep.params[1] == "power")) {
                // Modular exponentiation such as mod_pow(base, exp, mod)
                std::vector<EmpiricalPoint> samples;
                for (int64_t sz : {16, 256, 4096, 65536, 1048576}) {
                    EmpiricalPoint pt;
                    if (!probe_once(
                            algo_val, &base_symbols,
                            {make_int_value(7), make_int_value(sz), make_int_value(1000000007)},
                            options.max_steps_per_sample, false, sz, 0, pt)) {
                        break;
                    }
                    samples.push_back(pt);
                }
                if (samples.size() >= 3) {
                    auto [fitted, r2] = fit_empirical_curve(samples);
                    alg_rep.empirical.executed = true;
                    alg_rep.empirical.is_bivariate = false;
                    alg_rep.empirical.input_kind = "exponent n";
                    alg_rep.empirical.fitted_big_o = fitted;
                    alg_rep.empirical.r_squared = r2;
                    alg_rep.empirical.samples = std::move(samples);
                }
            }
        }

        if (alg_rep.empirical.executed) {
            std::ostringstream sum;
            sum << (alg_rep.empirical.is_bivariate ? "Empirical 2D surface fit: "
                                                   : "Empirical fit: ")
                << alg_rep.empirical.fitted_big_o << " (R^2 = " << std::fixed
                << std::setprecision(4) << alg_rep.empirical.r_squared << " across "
                << alg_rep.empirical.samples.size() << " " << alg_rep.empirical.input_kind
                << (alg_rep.empirical.is_bivariate ? " grid points)" : " scales)");
            if (!alg_rep.empirical.unmemoized_fitted_big_o.empty()) {
                sum << "; unmemoized fit: " << alg_rep.empirical.unmemoized_fitted_big_o;
            }
            alg_rep.empirical.summary = sum.str();
        }
    }
}

int count_lines(const std::string& text) {
    int count = 0;
    for (char ch : text) {
        if (ch == '\n') ++count;
    }
    return count;
}

}  // namespace

ProgramComplexityReport ComplexityAnalyzer::analyze_ast(const std::string& file_name,
                                                        const std::string&, const NodeList& ast,
                                                        const AnalysisOptions& options) {
    StaticAnalyzerEngine engine;
    engine.register_definitions(ast, 0, 1);
    ProgramComplexityReport rep = engine.run(file_name, ast, 0, 1, options);
    run_empirical_profiles(ast, rep, options);
    return rep;
}

ProgramComplexityReport ComplexityAnalyzer::analyze_source(const std::string& file_name,
                                                           const std::string& source_text,
                                                           const AnalysisOptions& options) {
    ImportState import_state;
    std::string expanded_text;
    std::string import_error;

    // Separate import preamble from user source so we know exact user line numbers!
    std::string import_only_text;
    std::string user_body_with_blank_imports;
    {
        std::istringstream iss(source_text);
        std::string line;
        while (std::getline(iss, line)) {
            std::string trimmed = line;
            std::size_t b = 0;
            while (b < trimmed.size() && std::isspace(static_cast<unsigned char>(trimmed[b]))) ++b;
            trimmed = trimmed.substr(b);
            if (trimmed.rfind("import ", 0) == 0 || trimmed.rfind("import\t", 0) == 0) {
                import_only_text += line + "\n";
                user_body_with_blank_imports += "\n";
            } else {
                user_body_with_blank_imports += line + "\n";
            }
        }
    }

    std::string imported_prefix;
    if (!import_only_text.empty()) {
        if (!expand_imports(file_name, import_only_text, import_state, imported_prefix,
                            import_error)) {
            ProgramComplexityReport err_rep;
            err_rep.file_name = file_name;
            err_rep.warnings.push_back(import_error);
            return err_rep;
        }
    }

    int prefix_lines = count_lines(imported_prefix);
    int user_start_line = prefix_lines + 1;
    expanded_text = imported_prefix + user_body_with_blank_imports;

    Lexer lexer(file_name, expanded_text);
    TokenList tokens = lexer.make_tokens();
    for (const auto& tok : tokens) {
        if (tok->get_type() == TOKEN_ERROR) {
            ProgramComplexityReport err_rep;
            err_rep.file_name = file_name;
            err_rep.warnings.push_back("Lexer error: " + tok->get_value());
            return err_rep;
        }
    }

    Parser parser(tokens);
    NodeList ast = parser.parse();
    for (const auto& node : ast) {
        if (node && node->get_type() == NODE_ERROR) {
            ProgramComplexityReport err_rep;
            err_rep.file_name = file_name;
            err_rep.warnings.push_back("Parse error: " + (node->get_tok()
                                                              ? node->get_tok()->get_value()
                                                              : node->get_node()));
            return err_rep;
        }
    }

    StaticAnalyzerEngine engine;
    engine.register_definitions(ast, prefix_lines, user_start_line);
    ProgramComplexityReport rep =
        engine.run(file_name, ast, prefix_lines, user_start_line, options);
    run_empirical_profiles(ast, rep, options);
    return rep;
}

ProgramComplexityReport ComplexityAnalyzer::analyze_file(const std::string& file_path,
                                                         const AnalysisOptions& options) {
    std::ifstream input(file_path);
    if (!input) {
        ProgramComplexityReport err_rep;
        err_rep.file_name = file_path;
        err_rep.warnings.push_back("Cannot open file: " + file_path);
        return err_rep;
    }
    std::ostringstream buf;
    buf << input.rdbuf();
    return analyze_source(file_path, buf.str(), options);
}

std::string ComplexityAnalyzer::format_text(const ProgramComplexityReport& report, bool use_color) {
    std::string c_cyan = use_color ? Color(0x34, 0xD3, 0xDE).get() : "";
    std::string c_green = use_color ? Color(0x4A, 0xDE, 0x80).get() : "";
    std::string c_yellow = use_color ? Color(0xFB, 0xBF, 0x24).get() : "";
    std::string c_pink = use_color ? Color(0xFF, 0x39, 0x6E).get() : "";
    std::string c_dim = use_color ? "\033[2m" : "";
    std::string c_bold = use_color ? "\033[1m" : "";
    std::string c_reset = use_color ? RESET : "";

    std::ostringstream out;
    out << c_bold << c_cyan << "=== Pseudo Complexity Analysis: " << report.file_name
        << " ===" << c_reset << "\n";

    for (const auto& w : report.warnings) {
        out << c_pink << "Warning: " << w << c_reset << "\n";
    }

    out << "Top-Level Script : " << c_green << "Time " << report.top_level_time.to_big_o()
        << c_reset << " | " << c_yellow << "Aux Space " << report.top_level_space.to_big_o()
        << c_reset << "\n";

    if (report.algorithms.empty()) {
        return out.str();
    }

    out << "\n";
    for (const auto& alg : report.algorithms) {
        std::string sig = alg.name + "(";
        for (std::size_t i = 0; i < alg.params.size(); ++i) {
            if (i > 0) sig += ", ";
            sig += alg.params[i];
        }
        sig += ")";

        out << c_bold << "Algorithm " << sig << c_reset << c_dim << "  [line " << alg.line << "]"
            << c_reset << "\n";
        out << "  Time   : Worst " << c_green << alg.worst_time.to_big_o() << c_reset << " | Best "
            << alg.best_time.to_omega();
        if (alg.has_amortized_note) {
            out << " | Amortized " << c_green << alg.amortized_time.to_big_o() << c_reset;
        }
        out << "\n";
        out << "  Space  : Total " << c_yellow << alg.total_space.to_big_o() << c_reset
            << " (Aux Heap " << alg.aux_space.to_big_o() << ", Call Stack "
            << alg.stack_space.to_big_o() << ")\n";
        if (alg.is_recursive) {
            out << "  Recur  : " << alg.recurrence << "\n";
        }
        out << "  Method : " << alg.derivation << "\n";

        for (const auto& h : alg.hotspots) {
            out << "  Hotspot: [L" << h.line << "] " << h.construct << " -> " << h.local_bound
                << " (" << h.note << ")\n";
        }
        for (const auto& hint : alg.insights) {
            out << "  Insight: " << c_cyan << hint << c_reset << "\n";
        }
        if (alg.empirical.executed) {
            out << "  Profile: " << c_green << alg.empirical.summary << c_reset << "\n";
            out << "           ";
            for (std::size_t i = 0; i < alg.empirical.samples.size(); ++i) {
                if (i > 0) out << ", ";
                if (alg.empirical.is_bivariate) {
                    out << "(" << alg.empirical.samples[i].input_n << ","
                        << alg.empirical.samples[i].input_m
                        << "):" << alg.empirical.samples[i].steps;
                } else {
                    out << "N=" << alg.empirical.samples[i].input_n << ":"
                        << alg.empirical.samples[i].steps << " steps";
                }
            }
            if (alg.empirical.is_bivariate) out << " steps";
            out << "\n";
        }
        out << "\n";
    }
    return out.str();
}

std::string ComplexityAnalyzer::format_json(const ProgramComplexityReport& report) {
    std::ostringstream out;
    out << "{\"file\":\"" << json_escape_str(report.file_name) << "\","
        << "\"topLevelTime\":\"" << json_escape_str(report.top_level_time.to_big_o()) << "\","
        << "\"topLevelSpace\":\"" << json_escape_str(report.top_level_space.to_big_o()) << "\","
        << "\"warnings\":[";
    for (std::size_t i = 0; i < report.warnings.size(); ++i) {
        if (i > 0) out << ",";
        out << "\"" << json_escape_str(report.warnings[i]) << "\"";
    }
    out << "],\"algorithms\":[";
    for (std::size_t i = 0; i < report.algorithms.size(); ++i) {
        if (i > 0) out << ",";
        const auto& a = report.algorithms[i];
        out << "{"
            << "\"name\":\"" << json_escape_str(a.name) << "\","
            << "\"structName\":\"" << json_escape_str(a.struct_name) << "\","
            << "\"line\":" << a.line << ","
            << "\"params\":[";
        for (std::size_t p = 0; p < a.params.size(); ++p) {
            if (p > 0) out << ",";
            out << "\"" << json_escape_str(a.params[p]) << "\"";
        }
        out << "],"
            << "\"bestTime\":\"" << json_escape_str(a.best_time.to_omega()) << "\","
            << "\"expectedTime\":\"" << json_escape_str(a.expected_time.to_theta()) << "\","
            << "\"worstTime\":\"" << json_escape_str(a.worst_time.to_big_o()) << "\","
            << "\"hasAmortized\":" << (a.has_amortized_note ? "true" : "false") << ","
            << "\"amortizedTime\":\"" << json_escape_str(a.amortized_time.to_big_o()) << "\","
            << "\"auxSpace\":\"" << json_escape_str(a.aux_space.to_big_o()) << "\","
            << "\"stackSpace\":\"" << json_escape_str(a.stack_space.to_big_o()) << "\","
            << "\"totalSpace\":\"" << json_escape_str(a.total_space.to_big_o()) << "\","
            << "\"isRecursive\":" << (a.is_recursive ? "true" : "false") << ","
            << "\"isAutoMemoized\":" << (a.is_auto_memoized ? "true" : "false") << ","
            << "\"unmemoizedTime\":\"" << json_escape_str(a.unmemoized_time.to_big_o()) << "\","
            << "\"recurrence\":\"" << json_escape_str(a.recurrence) << "\","
            << "\"derivation\":\"" << json_escape_str(a.derivation) << "\","
            << "\"hotspots\":[";
        for (std::size_t h = 0; h < a.hotspots.size(); ++h) {
            if (h > 0) out << ",";
            out << "{\"line\":" << a.hotspots[h].line << ",\"construct\":\""
                << json_escape_str(a.hotspots[h].construct) << "\",\"bound\":\""
                << json_escape_str(a.hotspots[h].local_bound) << "\",\"note\":\""
                << json_escape_str(a.hotspots[h].note) << "\"}";
        }
        out << "],\"insights\":[";
        for (std::size_t k = 0; k < a.insights.size(); ++k) {
            if (k > 0) out << ",";
            out << "\"" << json_escape_str(a.insights[k]) << "\"";
        }
        out << "],\"empirical\":{"
            << "\"executed\":" << (a.empirical.executed ? "true" : "false") << ","
            << "\"isBivariate\":" << (a.empirical.is_bivariate ? "true" : "false") << ","
            << "\"inputKind\":\"" << json_escape_str(a.empirical.input_kind) << "\","
            << "\"fittedBigO\":\"" << json_escape_str(a.empirical.fitted_big_o) << "\","
            << "\"unmemoizedFittedBigO\":\"" << json_escape_str(a.empirical.unmemoized_fitted_big_o)
            << "\","
            << "\"rSquared\":" << std::fixed << std::setprecision(5) << a.empirical.r_squared
            << ",\"summary\":\"" << json_escape_str(a.empirical.summary) << "\","
            << "\"samples\":[";
        for (std::size_t s = 0; s < a.empirical.samples.size(); ++s) {
            if (s > 0) out << ",";
            const auto& sp = a.empirical.samples[s];
            out << "{\"n\":" << sp.input_n << ",\"m\":" << sp.input_m << ",\"steps\":" << sp.steps
                << ",\"comparisons\":" << sp.comparisons << ",\"calls\":" << sp.calls
                << ",\"loopIterations\":" << sp.loop_iterations
                << ",\"allocations\":" << sp.allocations << ",\"peakDepth\":" << sp.peak_depth
                << "}";
        }
        out << "]}}";
    }
    out << "]}";
    return out.str();
}

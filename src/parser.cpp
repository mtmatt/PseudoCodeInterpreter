/// --------------------
/// Parser
/// --------------------

#include "parser.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "lexer.h"
#include "node.h"
#include "token.h"

namespace {
const Grammar CFG{
    {GrammarProduction::STATEMENT, "statement -> NEWLINE* expr (separator expr)*"},
    {GrammarProduction::EXPR, "expr -> comp-expr ((and | or) comp-expr)*"},
    {GrammarProduction::COMP_EXPR,
     "comp-expr -> not comp-expr | arith-expr ((= | != | < | > | <= | >= | in) arith-expr)*"},
    {GrammarProduction::ARITH_EXPR, "arith-expr -> term ((+ | -) term)*"},
    {GrammarProduction::TERM, "term -> factor ((* | / | %) factor)*"},
    {GrammarProduction::FACTOR, "factor -> (+ | -) factor | power"},
    {GrammarProduction::POWER, "power -> call (^ factor)*"},
    {GrammarProduction::CALL, "call -> atom (member-access | call-args | index | assignment)*"},
    {GrammarProduction::ATOM,
     "atom -> literal | identifier | group | array | if | for | while | repeat | algorithm | "
     "struct | return | break | continue"},
    {GrammarProduction::ARRAY_EXPR, "array -> { (expr (, expr)*)? }"},
    {GrammarProduction::IF_EXPR, "if -> if expr then block (else (if | block))?"},
    {GrammarProduction::FOR_EXPR,
     "for -> for identifier <- expr to expr (step expr)? do block | for identifier in expr do "
     "block"},
    {GrammarProduction::WHILE_EXPR, "while -> while expr do block"},
    {GrammarProduction::REPEAT_EXPR, "repeat -> repeat block until expr"},
    {GrammarProduction::ALGO_DEF, "algorithm -> Algorithm name? (args?) : block"},
    {GrammarProduction::STRUCT_DEF, "struct -> Struct identifier : struct-body"},
};
}  // namespace

const Grammar& Parser::grammar() { return CFG; }

bool Parser::match_type(const std::string& token_type) const {
    return current_tok->get_type() == token_type;
}

bool Parser::match_value(const std::string& token_value) const {
    return current_tok->get_value() == token_value;
}

bool Parser::match_keyword(const std::string& keyword) const {
    return match_type(TOKEN_KEYWORD) && match_value(keyword);
}

std::shared_ptr<Node> Parser::parse_error(const std::string& message) {
    std::shared_ptr<Token> error_token =
        std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), message);
    return std::make_shared<ErrorNode>(error_token);
}

std::shared_ptr<Token> Parser::advance() {
    tok_index++;
    if (tok_index >= 0 && static_cast<std::size_t>(tok_index) < tokens.size()) {
        current_tok = tokens[static_cast<std::size_t>(tok_index)];
    } else {
        current_tok = std::make_shared<Token>();
    }
    return current_tok;
}

std::shared_ptr<Token> Parser::back() {
    tok_index--;
    if (tok_index >= 0 && static_cast<std::size_t>(tok_index) < tokens.size()) {
        current_tok = tokens[static_cast<std::size_t>(tok_index)];
    } else {
        current_tok = std::make_shared<Token>();
    }
    return current_tok;
}

std::shared_ptr<Node> Parser::atom(int tab_expect) {
    std::shared_ptr<Token> tok = current_tok;
    std::string error_msg{"Not an atom, found \""};
    if (tok->isnumber()) {
        advance();
        return std::make_shared<ValueNode>(tok);
    }
    if (tok->get_type() == TOKEN_STRING) {
        advance();
        return std::make_shared<ValueNode>(tok);
    }
    if (tok->get_type() == TOKEN_BUILTIN_CONST) {
        advance();
        std::shared_ptr<Token> ret{std::make_shared<TypedToken<std::int64_t>>(
            TOKEN_INT, tok->get_pos(), BUILTIN_CONST.at(tok->get_value()))};
        return std::make_shared<ValueNode>(ret);
    }
    if (tok->get_type() == TOKEN_BUILTIN_ALGO) {
        advance();
        return std::make_shared<VarAccessNode>(tok);
    }
    if (tok->get_type() == TOKEN_LEFT_PAREN) {
        advance();
        std::shared_ptr<Node> e{expr(tab_expect)};
        if (current_tok->get_type() == TOKEN_RIGHT_PAREN) {
            advance();
            return e;
        }
        error_msg += "Expected \')\'";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    if (tok->get_type() == TOKEN_IDENTIFIER) {
        advance();
        if (current_tok->get_type() == TOKEN_ASSIGN) {
            advance();
            std::shared_ptr<Node> ret = expr(tab_expect);
            if (ret->get_type() == NODE_ERROR) return ret;
            return std::make_shared<VarAssignNode>(tok->get_value(), ret, tok);
        }
        return std::make_shared<VarAccessNode>(tok);
    }
    if (match_keyword("self")) {
        advance();
        return std::make_shared<VarAccessNode>(tok);
    }
    if (match_keyword("if")) {
        advance();
        return if_expr(tab_expect);
    }
    if (match_keyword("for")) {
        advance();
        return for_expr(tab_expect);
    }
    if (match_keyword("while")) {
        advance();
        return while_expr(tab_expect);
    }
    if (match_keyword("repeat")) {
        advance();
        return repeat_expr(tab_expect);
    }
    if (match_keyword("Algorithm")) {
        advance();
        return algo_def(tab_expect);
    }
    if (match_keyword("Struct")) {
        advance();
        return struct_def(tab_expect);
    }
    if (tok->get_type() == TOKEN_LEFT_BRACE) {
        advance();
        return array_expr(tab_expect, TOKEN_RIGHT_BRACE);
    }
    if (tok->get_type() == TOKEN_LEFT_SQUARE) {
        advance();
        return array_expr(tab_expect, TOKEN_RIGHT_SQUARE);
    }
    if (match_keyword("return")) {
        advance();
        if (current_tok->get_type() == TOKEN_NEWLINE ||
            current_tok->get_type() == TOKEN_SEMICOLON) {
            return std::make_shared<ReturnNode>(std::make_shared<ValueNode>(
                std::make_shared<Token>(TOKEN_BUILTIN_CONST, tok->get_pos())));
        }
        std::shared_ptr<Node> ret_val = expr(tab_expect);
        if (ret_val->get_type() == NODE_ERROR) return ret_val;
        return std::make_shared<ReturnNode>(ret_val);
    }
    if (match_keyword("break")) {
        advance();
        return std::make_shared<ControlNode>(NODE_BREAK);
    }
    if (match_keyword("continue")) {
        advance();
        return std::make_shared<ControlNode>(NODE_CONTINUE);
    }

    error_msg += "\"";
    std::shared_ptr<Token> error_token =
        std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
    return std::make_shared<ErrorNode>(error_token);
}

std::shared_ptr<Node> Parser::factor(int tab_expect) {
    std::shared_ptr<Token> tok = current_tok;
    if (tok->get_type() == TOKEN_ADD || tok->get_type() == TOKEN_SUB) {
        advance();
        return std::make_shared<UnaryOpNode>(factor(tab_expect), tok);
    }
    return pow(tab_expect);
}

std::shared_ptr<Node> Parser::term(int tab_expect) {
    return bin_op(tab_expect, std::bind(&Parser::factor, this, tab_expect),
                  {TOKEN_MUL, TOKEN_DIV, TOKEN_MOD}, std::bind(&Parser::factor, this, tab_expect));
}

std::shared_ptr<Node> Parser::expr(int tab_expect) {
    return bin_op(tab_expect, std::bind(&Parser::comp_expr, this, tab_expect), {"and", "or"},
                  std::bind(&Parser::comp_expr, this, tab_expect));
}

std::shared_ptr<Node> Parser::comp_expr(int tab_expect) {
    std::shared_ptr<Token> tok = current_tok;
    if (match_keyword("not")) {
        advance();
        std::shared_ptr<Node> ret = comp_expr(tab_expect);
        if (ret->get_type() == NODE_ERROR) return ret;
        return std::make_shared<UnaryOpNode>(ret, tok);
    }
    return bin_op(tab_expect, std::bind(&Parser::arith_expr, this, tab_expect),
                  {TOKEN_EQUAL, TOKEN_NEQ, TOKEN_LESS, TOKEN_GREATER, TOKEN_LEQ, TOKEN_GEQ, "in"},
                  std::bind(&Parser::arith_expr, this, tab_expect));
}

std::shared_ptr<Node> Parser::arith_expr(int tab_expect) {
    return bin_op(tab_expect, std::bind(&Parser::term, this, tab_expect), {TOKEN_ADD, TOKEN_SUB},
                  std::bind(&Parser::term, this, tab_expect));
}

std::shared_ptr<Node> Parser::array_expr(int tab_expect, const std::string& closing_token) {
    NodeList ret;
    if (current_tok->get_type() == closing_token) {
        advance();
        return std::make_shared<ArrayNode>(ret);
    }
    ret.push_back(expr(tab_expect));
    if (ret.back()->get_type() == NODE_ERROR) return ret.back();
    while (current_tok->get_type() == TOKEN_COMMA) {
        advance();
        ret.push_back(expr(tab_expect));
        if (ret.back()->get_type() == NODE_ERROR) return ret.back();
    }
    if (current_tok->get_type() != closing_token) {
        std::string expected = closing_token == TOKEN_RIGHT_SQUARE ? "]" : "}";
        std::string error_msg = "Expected a \"" + expected + "\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    return std::make_shared<ArrayNode>(ret);
}

std::shared_ptr<Node> Parser::if_expr(int tab_expect) {
    std::shared_ptr<Node> condition = expr(tab_expect);
    if (condition->get_type() == NODE_ERROR) return condition;
    if (!match_keyword("then")) {
        std::string error_msg = "Expected \"then\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    NodeList exp;
    if (current_tok->get_type() == TOKEN_NEWLINE) {
        exp = statement(tab_expect + 1);
    } else {
        exp = NodeList{expr(tab_expect)};
    }
    for (const auto& node : exp) {
        if (node->get_type() == NODE_ERROR) return node;
    }
    NodeList els;
    int saved_index = tok_index;
    std::shared_ptr<Token> saved_tok = current_tok;
    bool can_match_else = true;
    if (current_tok->get_type() == TOKEN_NEWLINE) {
        advance();
        int tab_count = 0;
        while (current_tok->get_type() == TOKEN_TAB) {
            ++tab_count;
            advance();
        }
        can_match_else = (tab_count == tab_expect);
    }
    if (can_match_else && match_keyword("else")) {
        advance();
        if (match_keyword("if")) {
            advance();
            els = NodeList{if_expr(tab_expect)};
        } else if (current_tok->get_type() == TOKEN_NEWLINE) {
            els = statement(tab_expect + 1);
        } else {
            els = NodeList{expr(tab_expect)};
        }
        for (const auto& node : els) {
            if (node->get_type() == NODE_ERROR) return node;
        }
    } else {
        tok_index = saved_index;
        current_tok = saved_tok;
    }
    return std::make_shared<IfNode>(condition, exp, els);
}

std::shared_ptr<Node> Parser::for_expr(int tab_expect) {
    std::shared_ptr<Token> var_name = current_tok;
    if (current_tok->get_type() != TOKEN_IDENTIFIER) {
        std::string error_msg = "Expected \"an identifier\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    if (match_keyword("in")) {
        advance();
        std::shared_ptr<Node> iterable = expr(tab_expect);
        if (iterable->get_type() == NODE_ERROR) return iterable;
        if (!match_keyword("do")) {
            std::string error_msg = "Expected \"do\"";
            std::shared_ptr<Token> error_token =
                std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
            return std::make_shared<ErrorNode>(error_token);
        }
        advance();
        NodeList body_node = statement(tab_expect + 1);
        for (const auto& node : body_node) {
            if (node->get_type() == NODE_ERROR) return node;
        }
        return std::make_shared<ForEachNode>(var_name, iterable, body_node);
    }
    if (current_tok->get_type() != TOKEN_ASSIGN) {
        std::string error_msg = "Expected \"<-\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    std::shared_ptr<Node> start_value = expr(tab_expect);
    if (start_value->get_type() == NODE_ERROR) return start_value;
    std::shared_ptr<Node> var_assign =
        std::make_shared<VarAssignNode>(var_name->get_value(), start_value, var_name);

    if (!match_keyword("to")) {
        std::string error_msg = "Expected \"to\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    std::shared_ptr<Node> end_value = expr(tab_expect);
    if (end_value->get_type() == NODE_ERROR) return end_value;

    std::shared_ptr<Node> step_value = nullptr;
    if (match_keyword("step")) {
        advance();
        step_value = expr(tab_expect);
        if (step_value->get_type() == NODE_ERROR) return step_value;
    }
    if (!match_keyword("do")) {
        std::string error_msg = "Expected \"do\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    NodeList body_node = statement(tab_expect + 1);
    for (const auto& node : body_node) {
        if (node->get_type() == NODE_ERROR) return node;
    }
    return std::make_shared<ForNode>(var_assign, end_value, step_value, body_node);
}

std::shared_ptr<Node> Parser::while_expr(int tab_expect) {
    std::shared_ptr<Node> condition = expr(tab_expect);
    if (condition->get_type() == NODE_ERROR) return condition;
    if (!match_keyword("do")) {
        std::string error_msg = "Expected \"do\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    NodeList body_node = statement(tab_expect + 1);
    for (const auto& node : body_node) {
        if (node->get_type() == NODE_ERROR) return node;
    }
    return std::make_shared<WhileNode>(condition, body_node);
}

std::shared_ptr<Node> Parser::repeat_expr(int tab_expect) {
    NodeList body_node = statement(tab_expect + 1);
    for (const auto& node : body_node) {
        if (node->get_type() == NODE_ERROR) return node;
    }
    if (!match_keyword("until")) {
        std::string error_msg = "Expected \"until\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    std::shared_ptr<Node> condition = expr(tab_expect);
    if (condition->get_type() == NODE_ERROR) return condition;
    return std::make_shared<RepeatNode>(body_node, condition);
}

std::shared_ptr<Node> Parser::algo_def(int tab_expect) {
    std::shared_ptr<Token> algo_name = current_tok;
    if (current_tok->get_type() == TOKEN_IDENTIFIER ||
        current_tok->get_type() == TOKEN_BUILTIN_ALGO) {
        advance();
        if (current_tok->get_type() == TOKEN_SCOPE_RES) {
            std::shared_ptr<Token> struct_name = algo_name;
            advance();
            if (current_tok->get_type() != TOKEN_IDENTIFIER &&
                current_tok->get_type() != TOKEN_KEYWORD &&
                current_tok->get_type() != TOKEN_BUILTIN_ALGO) {
                std::string error_msg = "Expected method name after ::";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
                return std::make_shared<ErrorNode>(error_token);
            }
            std::string full_name = struct_name->get_value() + "::" + current_tok->get_value();
            algo_name = std::make_shared<TypedToken<std::string>>(
                TOKEN_IDENTIFIER, struct_name->get_pos(), full_name);
            advance();
        } else if (current_tok->get_type() == TOKEN_IDENTIFIER ||
                   current_tok->get_type() == TOKEN_BUILTIN_ALGO) {
            algo_name = current_tok;
            advance();
        } else if (current_tok->get_type() != TOKEN_LEFT_PAREN) {
            std::string error_msg = "Expected a \"(\"";
            std::shared_ptr<Token> error_token =
                std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
            return std::make_shared<ErrorNode>(error_token);
        }
    } else if (match_keyword("operator")) {
        advance();
        std::string op_name = "operator " + current_tok->get_value();
        algo_name = std::make_shared<TypedToken<std::string>>(TOKEN_IDENTIFIER,
                                                              current_tok->get_pos(), op_name);
        advance();
    } else if (current_tok->get_type() == TOKEN_LEFT_PAREN) {
        algo_name = std::make_shared<TypedToken<std::string>>(TOKEN_IDENTIFIER,
                                                              current_tok->get_pos(), "Anonymous");
    } else {
        std::string error_msg = "Expected an \"identifier\" or \"(\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    TokenList args_name;
    if (current_tok->get_type() == TOKEN_IDENTIFIER) {
        args_name.push_back(current_tok);
        advance();
        while (current_tok->get_type() == TOKEN_COMMA) {
            advance();
            if (current_tok->get_type() != TOKEN_IDENTIFIER) {
                std::string error_msg = "Expected an \"identifier\" or a \"(\"";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
                return std::make_shared<ErrorNode>(error_token);
            }
            args_name.push_back(current_tok);
            advance();
        }
    }

    if (current_tok->get_type() != TOKEN_RIGHT_PAREN) {
        std::string error_msg = "Expected a \")\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    if (current_tok->get_type() != TOKEN_COLON) {
        std::string error_msg = "Expected a \":\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();
    NodeList body_node = statement(tab_expect + 1);
    for (const auto& node : body_node) {
        if (node->get_type() == NODE_ERROR) return node;
    }
    return std::make_shared<AlgorithmDefNode>(algo_name, args_name, body_node);
}

std::shared_ptr<Node> Parser::pow(int tab_expect) {
    return bin_op(tab_expect, std::bind(&Parser::call, this, tab_expect), {TOKEN_POW},
                  std::bind(&Parser::factor, this, tab_expect));
}

std::shared_ptr<Node> Parser::call(int tab_expect) {
    std::shared_ptr<Node> at{atom(tab_expect)};
    if (at->get_type() == NODE_ERROR) return at;
    while (true) {
        if (current_tok->get_type() == TOKEN_DOT) {
            advance();
            if (current_tok->get_type() != TOKEN_IDENTIFIER &&
                current_tok->get_type() != TOKEN_BUILTIN_ALGO) {
                std::string error_msg = "Expected an identifier after \".\"";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
                return std::make_shared<ErrorNode>(error_token);
            }
            std::shared_ptr<Node> member = std::make_shared<VarAccessNode>(current_tok);
            advance();
            at = std::make_shared<MemberAccessNode>(at, member);
            continue;
        }

        if (current_tok->get_type() == TOKEN_LEFT_PAREN) {
            advance();
            NodeList args;
            if (current_tok->get_type() != TOKEN_RIGHT_PAREN) {
                args.push_back(expr(tab_expect));
                if (args.back()->get_type() == NODE_ERROR) return args.back();
                while (current_tok->get_type() == TOKEN_COMMA) {
                    advance();
                    args.push_back(expr(tab_expect));
                    if (args.back()->get_type() == NODE_ERROR) return args.back();
                }
                if (current_tok->get_type() != TOKEN_RIGHT_PAREN) {
                    std::string error_msg = "Expected a \")\"";
                    std::shared_ptr<Token> error_token = std::make_shared<ErrorToken>(
                        TOKEN_ERROR, current_tok->get_pos(), error_msg);
                    return std::make_shared<ErrorNode>(error_token);
                }
            }
            advance();
            at = std::make_shared<AlgorithmCallNode>(at, args);
            continue;
        }

        if (current_tok->get_type() == TOKEN_LEFT_SQUARE) {
            advance();
            std::shared_ptr<Node> index{expr(tab_expect)};
            if (index->get_type() == NODE_ERROR) return index;
            if (current_tok->get_type() != TOKEN_RIGHT_SQUARE) {
                std::string error_msg = "Expected a \"]\"";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
                return std::make_shared<ErrorNode>(error_token);
            }
            advance();
            at = std::make_shared<ArrayAccessNode>(at, index);
            continue;
        }

        if (current_tok->get_type() == TOKEN_ASSIGN) {
            advance();
            std::shared_ptr<Node> val = expr(tab_expect);
            if (val->get_type() == NODE_ERROR) return val;
            return std::make_shared<ArrayAssignNode>(at, val);
        }

        break;
    }
    return at;
}

std::shared_ptr<Node> Parser::bin_op(int tab_expect,
                                     std::function<std::shared_ptr<Node>(int tab_expect)> lfunc,
                                     std::vector<std::string> allowed_types,
                                     std::function<std::shared_ptr<Node>(int tab_expect)> rfunc) {
    std::shared_ptr<Node> left = lfunc(tab_expect);
    if (left->get_type() == NODE_ERROR) return left;
    while (std::find(allowed_types.begin(), allowed_types.end(), current_tok->get_type()) !=
               allowed_types.end() ||
           std::find(allowed_types.begin(), allowed_types.end(), current_tok->get_value()) !=
               allowed_types.end()) {
        std::shared_ptr<Token> op_tok = current_tok;
        advance();
        std::shared_ptr<Node> right = rfunc(tab_expect);
        if (right->get_type() == NODE_ERROR) return right;
        left = std::make_shared<BinOpNode>(left, right, op_tok);
    }
    return left;
}

NodeList Parser::statement(int tab_expect) {
    NodeList ret;
    do {
        while (current_tok->get_type() == TOKEN_NEWLINE) {
            std::shared_ptr<Token> tok = current_tok;
            advance();

            int tab_count = 0;
            while (current_tok->get_type() == TOKEN_TAB) {
                tab_count++;
                advance();
            }

            if (current_tok->get_type() == TOKEN_NEWLINE) {
                continue;
            }

            if (tab_count < tab_expect) {
                for (int i = 0; i < tab_count + 1; ++i) back();
                return ret;
            }
            if (tab_count > tab_expect) {
                std::string error_msg = "Expected " + std::to_string(tab_expect) + " tabs";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, tok->get_pos(), error_msg);
                ret.clear();
                ret.push_back(std::make_shared<ErrorNode>(error_token));
                return ret;
            }
        }

        while (current_tok->get_type() == TOKEN_SEMICOLON) advance();

        if (current_tok->get_type() != TOKEN_NONE && current_tok->get_type() != TOKEN_NEWLINE) {
            std::shared_ptr<Node> val = expr(tab_expect);
            if (val->get_type() == NODE_ERROR) {
                ret.clear();
                ret.push_back(val);
                return ret;
            }
            ret.push_back(val);
        }

    } while (current_tok->get_type() == TOKEN_NEWLINE ||
             current_tok->get_type() == TOKEN_SEMICOLON);
    return ret;
}

NodeList Parser::parse() {
    NodeList ret = statement(0);
    return ret;
}

std::shared_ptr<Node> Parser::struct_def(int tab_expect) {
    std::shared_ptr<Token> struct_name = current_tok;
    if (current_tok->get_type() != TOKEN_IDENTIFIER) {
        std::string error_msg = "Expected an identifier";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();

    if (current_tok->get_type() != TOKEN_COLON) {
        std::string error_msg = "Expected a \":\"";
        std::shared_ptr<Token> error_token =
            std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
        return std::make_shared<ErrorNode>(error_token);
    }
    advance();

    TokenList members;
    NodeList methods;

    while (current_tok->get_type() == TOKEN_NEWLINE) {
        std::shared_ptr<Token> tok_newline = current_tok;
        advance();

        int tab_count = 0;
        while (current_tok->get_type() == TOKEN_TAB) {
            tab_count++;
            advance();
        }

        if (current_tok->get_type() == TOKEN_NEWLINE) {
            continue;
        }

        if (tab_count < tab_expect + 1) {
            while (current_tok != tok_newline) back();
            return std::make_shared<StructDefNode>(struct_name, members, methods);
        }

        if (tab_count > tab_expect + 1) {
            std::string error_msg = "Expected " + std::to_string(tab_expect + 1) + " tabs";
            std::shared_ptr<Token> error_token =
                std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
            return std::make_shared<ErrorNode>(error_token);
        }

        if (current_tok->get_type() == TOKEN_IDENTIFIER) {
            members.push_back(current_tok);
            advance();
        } else if (match_keyword("Algorithm")) {
            advance();
            methods.push_back(algo_def(tab_expect + 1));
            if (methods.back()->get_type() == NODE_ERROR) return methods.back();
        } else {
            if (current_tok->get_type() != TOKEN_NEWLINE && current_tok->get_type() != TOKEN_NONE) {
                std::string error_msg = "Expected identifier or Algorithm inside struct";
                std::shared_ptr<Token> error_token =
                    std::make_shared<ErrorToken>(TOKEN_ERROR, current_tok->get_pos(), error_msg);
                return std::make_shared<ErrorNode>(error_token);
            }
        }
    }
    return std::make_shared<StructDefNode>(struct_name, members, methods);
}

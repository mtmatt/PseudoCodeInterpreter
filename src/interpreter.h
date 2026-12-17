/// --------------------
/// Interpreter
/// --------------------

#ifndef INTERPRETER_H
#define INTERPRETER_H

#include <cstdint>
#include <memory>
#include <optional>

#include "jit.h"
#include "node.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

struct ExecutionMetrics {
    int64_t steps{0};
    int64_t comparisons{0};
    int64_t algo_calls{0};
    int64_t loop_iterations{0};
    int64_t allocations{0};
    int64_t current_recursion_depth{0};
    int64_t peak_recursion_depth{0};
    int64_t max_steps_limit{0};
    bool step_limit_exceeded{false};
    bool disable_auto_memo{false};
};

class Interpreter {
   public:
    Interpreter(SymbolTable& symbols, bool _collect_loop_results = true)
        : symbol_table(symbols), collect_loop_results(_collect_loop_results) {}
    std::shared_ptr<Value> visit(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_number(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_var_access(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_var_assign(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_bin_op(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_unary_op(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_array(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_if(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_for(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_foreach(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_while(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_repeat(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_algo_def(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_struct_def(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_algo_call(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_array_access(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_array_assign(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_member_access(std::shared_ptr<Node>);
    std::shared_ptr<Value> visit_return(std::shared_ptr<Node>);

    std::shared_ptr<Value> bin_op(std::shared_ptr<Value>, std::shared_ptr<Value>,
                                  std::shared_ptr<Token>);
    std::shared_ptr<Value> unary_op(std::shared_ptr<Value>, std::shared_ptr<Token>);

    static ExecutionMetrics* active_metrics();
    static void set_active_metrics(ExecutionMetrics* metrics);

   protected:
    struct JitCacheEntry {
        int hits{0};
        bool disabled{false};
        std::optional<JitProgram> program;
    };

    std::optional<std::shared_ptr<Value>> try_visit_jit(const std::shared_ptr<Node>& node);
    std::optional<std::shared_ptr<Value>> try_visit_direct_method_call(
        const std::shared_ptr<Node>& node);

    SymbolTable& symbol_table;
    bool collect_loop_results;
};

#endif

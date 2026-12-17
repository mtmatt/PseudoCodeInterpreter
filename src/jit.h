/// --------------------
/// Adaptive expression JIT
/// --------------------

#ifndef JIT_H
#define JIT_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "node.h"
#include "symboltable.h"
#include "value.h"

enum class JitOp {
    PUSH_INT,
    PUSH_FLOAT,
    LOAD_VAR,
    LOAD_ARRAY,
    PUSH_ARRAY,
    POP_ARRAY,
    ADD,
    SUB,
    MUL,
    DIV,
    MOD,
    POW,
    EQUAL,
    NOT_EQUAL,
    LESS,
    GREATER,
    LESS_EQUAL,
    GREATER_EQUAL,
    AND,
    OR,
    NEGATE,
    NOT,
};

struct JitInstruction {
    JitOp op;
    int64_t int_value{0};
    double float_value{0.0};
    std::string name;
};

class JitProgram {
   public:
    explicit JitProgram(std::vector<JitInstruction> _instructions)
        : instructions(std::move(_instructions)) {}

    std::optional<std::shared_ptr<Value>> execute(SymbolTable& symbols) const;

   private:
    std::vector<JitInstruction> instructions;
};

class ExpressionJit {
   public:
    static std::optional<JitProgram> compile(const std::shared_ptr<Node>& node);
};

#endif

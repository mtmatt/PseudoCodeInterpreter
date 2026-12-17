#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>

#include "complexity.h"
#include "interpreter.h"
#include "lexer.h"
#include "node.h"
#include "parser.h"
#include "pseudo.h"
#include "symboltable.h"
#include "token.h"
#include "value.h"

// Token Tests
TEST(TokenTest, EmptyTokenInTypeNone) {
    Token token;
    EXPECT_EQ(token.get_type(), TOKEN_NONE);
}

// Lexer Tests
TEST(LexerTest, TestIntegerToken) {
    Lexer lexer("test", "123");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_INT);

    // Check value
    auto int_token = std::dynamic_pointer_cast<TypedToken<int64_t>>(tokens[0]);
    // Use .get() to avoid overloaded operator! on shared_ptr<Value> (or related types)
    ASSERT_NE(int_token.get(), nullptr);
    // Note: get_value() returns std::string representation of the value in this codebase
    EXPECT_EQ(int_token->get_value(), "123");
}

TEST(LexerTest, TestFloatToken) {
    Lexer lexer("test", "123.456");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_FLOAT);

    auto float_token = std::dynamic_pointer_cast<TypedToken<double>>(tokens[0]);
    ASSERT_NE(float_token.get(), nullptr);
    EXPECT_EQ(float_token->get_value(), "123.456");
}

TEST(LexerTest, TestIdentifierToken) {
    Lexer lexer("test", "myVar");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_IDENTIFIER);

    auto id_token = std::dynamic_pointer_cast<TypedToken<std::string>>(tokens[0]);
    ASSERT_NE(id_token.get(), nullptr);
    EXPECT_EQ(id_token->get_value(), "myVar");
}

TEST(LexerTest, TestKeywordToken) {
    Lexer lexer("test", "if");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_KEYWORD);

    auto keyword_token = std::dynamic_pointer_cast<TypedToken<std::string>>(tokens[0]);
    ASSERT_NE(keyword_token.get(), nullptr);
    EXPECT_EQ(keyword_token->get_value(), "if");
}

TEST(LexerTest, TestOperators) {
    Lexer lexer("test", "+ - * /");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 4);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_ADD);
    EXPECT_EQ(tokens[1]->get_type(), TOKEN_SUB);
    EXPECT_EQ(tokens[2]->get_type(), TOKEN_MUL);
    EXPECT_EQ(tokens[3]->get_type(), TOKEN_DIV);
}

TEST(LexerTest, TestLineComments) {
    Lexer lexer("test", "x <- 1 // ignored\n// whole line\nx / 2");
    TokenList tokens = lexer.make_tokens();
    ASSERT_EQ(tokens.size(), 8);
    EXPECT_EQ(tokens[0]->get_type(), TOKEN_IDENTIFIER);
    EXPECT_EQ(tokens[1]->get_type(), TOKEN_ASSIGN);
    EXPECT_EQ(tokens[2]->get_type(), TOKEN_INT);
    EXPECT_EQ(tokens[3]->get_type(), TOKEN_NEWLINE);
    EXPECT_EQ(tokens[4]->get_type(), TOKEN_NEWLINE);
    EXPECT_EQ(tokens[5]->get_type(), TOKEN_IDENTIFIER);
    EXPECT_EQ(tokens[6]->get_type(), TOKEN_DIV);
    EXPECT_EQ(tokens[7]->get_type(), TOKEN_INT);
}

TEST(LexerTest, TestIndentedCommentLinesIgnoreTabSize) {
    Lexer lexer("test", "x <- 1\n                     // 21 spaces before comment\nx <- 2");
    TokenList tokens = lexer.make_tokens();
    ASSERT_FALSE(tokens.empty());
    EXPECT_NE(tokens[0]->get_type(), TOKEN_ERROR);
}

// SymbolTable Tests
TEST(SymbolTableTest, TestSetAndGet) {
    SymbolTable st;
    auto val = std::make_shared<TypedValue<int64_t>>(VALUE_INT, 42);
    st.set("x", val);

    auto retrieved = st.get("x");
    ASSERT_NE(retrieved.get(), nullptr);

    auto int_val = std::dynamic_pointer_cast<TypedValue<int64_t>>(retrieved);
    ASSERT_NE(int_val.get(), nullptr);
    EXPECT_EQ(int_val->get_num(), "42");
}

TEST(SymbolTableTest, TestGetNonExistent) {
    SymbolTable st;
    auto retrieved = st.get("y");
    ASSERT_NE(retrieved.get(), nullptr);
    EXPECT_EQ(retrieved->get_type(), VALUE_ERROR);
}

TEST(SymbolTableTest, TestScope) {
    SymbolTable parent;
    auto val_parent = std::make_shared<TypedValue<int64_t>>(VALUE_INT, 100);
    parent.set("x", val_parent);

    SymbolTable child(&parent);

    // Should be able to access parent's variable
    auto retrieved = child.get("x");
    ASSERT_NE(retrieved.get(), nullptr);
    EXPECT_EQ(retrieved->get_num(), "100");

    // Shadowing
    auto val_child = std::make_shared<TypedValue<int64_t>>(VALUE_INT, 200);
    child.set("x", val_child);

    retrieved = child.get("x");
    EXPECT_EQ(retrieved->get_num(), "200");

    // Parent should remain unchanged
    auto parent_retrieved = parent.get("x");
    EXPECT_EQ(parent_retrieved->get_num(), "100");
}

TEST(SymbolTableTest, TestErase) {
    SymbolTable st;
    auto val = std::make_shared<TypedValue<int64_t>>(VALUE_INT, 42);
    st.set("x", val);

    st.erase("x");

    // After erase, it should not be found (return ERROR)
    auto retrieved = st.get("x");
    ASSERT_NE(retrieved.get(), nullptr);
    EXPECT_EQ(retrieved->get_type(), VALUE_ERROR);
}

// Interpreter and Parser Tests - Expanded

void check_interpreter(std::string text, std::string expected_val,
                       std::string expected_type = VALUE_INT) {
    Lexer lexer("test", text);
    TokenList tokens = lexer.make_tokens();
    Parser parser(tokens);
    NodeList ast = parser.parse();
    ASSERT_FALSE(ast.empty()) << "Parsing failed for: " << text;

    SymbolTable st;
    Interpreter interpreter(st);

    std::shared_ptr<Value> result;
    for (auto node : ast) {
        result = interpreter.visit(node);
    }

    ASSERT_NE(result.get(), nullptr);
    if (expected_type != "ANY")
        EXPECT_EQ(result->get_type(), expected_type) << "Type mismatch for: " << text;
    if (expected_val != "IGNORE")
        EXPECT_EQ(result->get_num(), expected_val) << "Value mismatch for: " << text;
}

TEST(InterpreterTest, TestArithmeticFull) {
    check_interpreter("1 + 2", "3");
    check_interpreter("10 - 4", "6");
    check_interpreter("3 * 5", "15");
    check_interpreter("20 / 4", "5");
    check_interpreter("10 % 3", "1");
    check_interpreter("2 ^ 3", "8");
    check_interpreter("(2 + 3) * 4", "20");
    check_interpreter("2 + 3 * 4", "14");
    check_interpreter("-5", "-5");
    check_interpreter("--5", "5");
}

TEST(InterpreterTest, TestLogicAndComparison) {
    // Note: Equality uses '=', Assignment uses '<-'
    check_interpreter("10 > 5", "1");
    check_interpreter("10 < 5", "0");
    check_interpreter("10 >= 10", "1");
    check_interpreter("10 <= 5", "0");
    check_interpreter("10 = 10", "1");
    check_interpreter("10 != 5", "1");
    check_interpreter("1 and 1", "1");
    check_interpreter("1 and 0", "0");
    check_interpreter("1 or 0", "1");
    check_interpreter("0 or 0", "0");
    check_interpreter("not 0", "1");
    check_interpreter("not 1", "0");
}

TEST(InterpreterTest, TestControlFlowIf) {
    // If Then
    // Returns result of body execution
    check_interpreter("a <- 0; if 1 then a <- 5", "5");
    // Returns 0 if condition false and no else
    check_interpreter("a <- 0; if 0 then a <- 5", "0");

    // If Then Else
    check_interpreter("a <- 0; if 1 then a <- 5 else a <- 10", "5");
    check_interpreter("a <- 0; if 0 then a <- 5 else a <- 10", "10");

    // Else If (Nested)
    check_interpreter("a <- 0; if 0 then a <- 5 else if 1 then a <- 10 else a <- 15", "10");
}

TEST(InterpreterTest, TestControlFlowFor) {
    // For loop returns ArrayValue of results
    // for i <- 1 to 5 step 1 do s <- s + i
    // s starts 0. s becomes 1, 3, 6, 10, 15.
    // Returns {1, 3, 6, 10, 15}
    check_interpreter("s <- 0; for i <- 1 to 5 step 1 do s <- s + i", "{1, 3, 6, 10, 15}",
                      VALUE_ARRAY);

    // Default step
    check_interpreter("s <- 0; for i <- 1 to 5 do s <- s + i", "{1, 3, 6, 10, 15}", VALUE_ARRAY);
}

TEST(InterpreterTest, TestControlFlowWhile) {
    // While loop
    // i <- 0; while i < 5 do i <- i + 1
    // Returns {1, 2, 3, 4, 5}
    check_interpreter("i <- 0; while i < 5 do i <- i + 1", "{1, 2, 3, 4, 5}", VALUE_ARRAY);
}

TEST(InterpreterTest, TestHotNumericLoop) {
    check_interpreter(
        "i <- 0\n"
        "acc <- 0\n"
        "while i < 25 do\n"
        "    i <- i + 1\n"
        "    acc <- (acc + (i * 7) % 11) % 1000\n"
        "acc",
        "130");
}

TEST(InterpreterTest, TestControlFlowRepeat) {
    // Repeat Until
    // i <- 0; repeat i <- i + 1 until i = 5
    // Returns {1, 2, 3, 4, 5}
    check_interpreter("i <- 0; repeat i <- i + 1 until i = 5", "{1, 2, 3, 4, 5}", VALUE_ARRAY);
}

TEST(InterpreterTest, TestArray) {
    check_interpreter("a <- []; a.size()", "0");
    check_interpreter("a <- [1, 2, 3]; a[2]", "2");
    check_interpreter("a <- {1, 2, 3}; a[1]", "1");
    check_interpreter("a <- {1, 2, 3}; a[2]", "2");
    check_interpreter("a <- {1, 2, 3}; a.size()", "3");
    // push/pop modify array and return something
    // push returns back() -> 4
    check_interpreter("a <- {1, 2, 3}; a.push(4)", "4");
    // pop returns popped value -> 3
    check_interpreter("a <- {1, 2, 3}; a.pop()", "3");
    // Array method arguments are evaluated in a call-local scope.
    check_interpreter("x <- 1; a <- {}; a.push(x <- 2); x", "1");
    check_interpreter("a <- {}; a.pop()", "NONE", VALUE_NONE);
    check_interpreter("a <- {1, 2}; a.resize(-1); a.size()", "2");
    check_interpreter("a <- {1, 2}; a.resize(\"abc\"); a.size()", "2");
}

TEST(InterpreterTest, TestStringIndexAndSize) {
    check_interpreter("\"abc\".size()", "3");
    check_interpreter("\"abc\"[2]", "b", VALUE_STRING);
    check_interpreter(
        "Algorithm IsValidParentheses(str):\n"
        "    stack <- {}\n"
        "    for i <- 1 to str.size() do\n"
        "        char <- str[i]\n"
        "        if char = \"(\" then\n"
        "            stack.push(char)\n"
        "        else\n"
        "            if stack.size() = 0 then\n"
        "                return false\n"
        "            stack.pop()\n"
        "    return stack.size() = 0\n"
        "IsValidParentheses(\"()\")",
        "1");
}

TEST(InterpreterTest, TestBuiltin) {
    check_interpreter("int(\"123\")", "123", VALUE_INT);
    check_interpreter("float(\"12.34\")", "12.34", VALUE_FLOAT);
    check_interpreter("string(123)", "123", VALUE_STRING);
    check_interpreter("print(\"x\", 1)", "NONE", VALUE_NONE);
}

TEST(InterpreterTest, TestHashTable) {
    check_interpreter("h <- HashTable(); h.size()", "0");
    check_interpreter("h <- HashTable(); h.set(\"a\", 1); h.get(\"a\")", "1");
    check_interpreter("h <- HashTable(); h[\"a\"] <- 1; h[\"a\"] <- h[\"a\"] + 1; h[\"a\"]", "2");
    check_interpreter("h <- HashTable(); h.contains(\"missing\")", "0");
    check_interpreter("h <- HashTable(); h.set(\"a\", 1); h.contains(\"a\")", "1");
    check_interpreter("h <- HashTable(); h.set(\"a\", 1); h.remove(\"a\")", "1");
    check_interpreter("h <- HashTable(); h.get(\"missing\")", "NONE", VALUE_NONE);
    check_interpreter("h <- HashTable(); h[1] <- \"one\"; h[1]", "one", VALUE_STRING);
    check_interpreter("h <- HashTable(); h.is_empty()", "1");
    check_interpreter("h <- HashTable(); h.set(\"a\", 1); h.clear(); h.is_empty()", "1");
}

TEST(InterpreterTest, TestInvalidNumericString) {
    EXPECT_THROW(check_interpreter("\"\" + 1.0", "IGNORE", "ANY"), std::invalid_argument);
}

TEST(InterpreterTest, TestAssignment) {
    check_interpreter("x <- 10", "10");
    check_interpreter("x <- 10; x <- x + 5", "15");
}

TEST(ImportTest, TestImportDsaStack) {
    SymbolTable st;
    std::string result = run("test/import_dsa.ps",
                             "import dsa\n"
                             "stack <- Stack()\n"
                             "stack.push(4)\n"
                             "result <- stack.pop()\n",
                             st);

    EXPECT_EQ(result, "");
    std::shared_ptr<Value> imported_result = st.get("result");
    ASSERT_NE(imported_result.get(), nullptr);
    EXPECT_EQ(imported_result->get_num(), "4");
}

TEST(ImportTest, TestOptimizedDsaCollections) {
    SymbolTable st;
    std::string result = run("test/import_dsa_optimized.ps",
                             "import dsa\n"
                             "queue <- Queue()\n"
                             "queue.enqueue(1)\n"
                             "queue.enqueue(2)\n"
                             "first <- queue.dequeue()\n"
                             "front <- queue.front()\n"
                             "list <- LinkedList()\n"
                             "list.append(2)\n"
                             "list.prepend(1)\n"
                             "list.append(3)\n"
                             "second <- list.get(2)\n"
                             "list.set(2, 20)\n"
                             "updated <- list.get(2)\n"
                             "popped <- list.pop_front()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("first")->get_num(), "1");
    EXPECT_EQ(st.get("front")->get_num(), "2");
    EXPECT_EQ(st.get("second")->get_num(), "2");
    EXPECT_EQ(st.get("updated")->get_num(), "20");
    EXPECT_EQ(st.get("popped")->get_num(), "1");
}

TEST(ImportTest, TestDsaTree) {
    SymbolTable st;
    std::string result = run("test/import_dsa_tree.ps",
                             "import dsa\n"
                             "tree <- Tree()\n"
                             "empty <- tree.is_empty()\n"
                             "tree.insert(5)\n"
                             "tree.insert(3)\n"
                             "tree.insert(7)\n"
                             "tree.insert(5)\n"
                             "has_three <- tree.contains(3)\n"
                             "missing <- tree.contains(4)\n"
                             "min_value <- tree.min()\n"
                             "max_value <- tree.max()\n"
                             "tree_size <- tree.size()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("empty")->get_num(), "1");
    EXPECT_EQ(st.get("has_three")->get_num(), "1");
    EXPECT_EQ(st.get("missing")->get_num(), "0");
    EXPECT_EQ(st.get("min_value")->get_num(), "3");
    EXPECT_EQ(st.get("max_value")->get_num(), "7");
    EXPECT_EQ(st.get("tree_size")->get_num(), "3");
}

TEST(ImportTest, TestDsaDsu) {
    SymbolTable st;
    std::string result = run("test/import_dsa_dsu.ps",
                             "import dsa\n"
                             "dsu <- DSU()\n"
                             "dsu.make_set(1)\n"
                             "dsu.make_set(2)\n"
                             "dsu.make_set(3)\n"
                             "before <- dsu.connected(1, 3)\n"
                             "dsu.merge(1, 2)\n"
                             "dsu.merge(2, 3)\n"
                             "after <- dsu.connected(1, 3)\n"
                             "root <- dsu.find(3)\n"
                             "set_count <- dsu.size()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("before")->get_num(), "0");
    EXPECT_EQ(st.get("after")->get_num(), "1");
    EXPECT_EQ(st.get("root")->get_num(), "1");
    EXPECT_EQ(st.get("set_count")->get_num(), "1");
}

TEST(ParserTest, TestMixedMemberIndexChain) {
    check_interpreter(
        "Struct Box:\n"
        "    items\n"
        "    Algorithm Box constructor():\n"
        "        self.items <- {}\n"
        "box <- Box()\n"
        "box.items.push(Box())\n"
        "box.items[1].items <- {7}\n"
        "box.items[1].items[1]",
        "7", VALUE_INT);
}

TEST(InterpreterTest, TestBreakContinueAndShortCircuit) {
    SymbolTable st;
    std::string result = run("test/control_flow.ps",
                             "sum <- 0\n"
                             "i <- 0\n"
                             "while i < 10 do\n"
                             "    i <- i + 1\n"
                             "    if i = 3 then continue\n"
                             "    if i = 6 then break\n"
                             "    sum <- sum + i\n"
                             "empty <- {}\n"
                             "guarded <- false and empty[1]\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("sum")->get_num(), "12");
    EXPECT_EQ(st.get("guarded")->get_num(), "0");
}

TEST(InterpreterTest, TestArrayInsertRemove) {
    SymbolTable st;
    std::string result = run("test/array_insert_remove.ps",
                             "arr <- {1, 3}\n"
                             "arr.insert(2, 2)\n"
                             "removed <- arr.remove(1)\n"
                             "first <- arr[1]\n"
                             "second <- arr[2]\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("removed")->get_num(), "1");
    EXPECT_EQ(st.get("first")->get_num(), "2");
    EXPECT_EQ(st.get("second")->get_num(), "3");
}

TEST(ImportTest, TestOptimizedRbTree) {
    SymbolTable st;
    std::string result = run("test/import_dsa_rbtree.ps",
                             "import dsa\n"
                             "tree <- RBTree()\n"
                             "tree.insert(10)\n"
                             "tree.insert(5)\n"
                             "tree.insert(15)\n"
                             "tree.insert(3)\n"
                             "tree.insert(7)\n"
                             "tree.insert(12)\n"
                             "tree.insert(18)\n"
                             "tree.insert(7)\n"
                             "has_seven <- tree.contains(7)\n"
                             "missing <- tree.contains(9)\n"
                             "min_value <- tree.min()\n"
                             "max_value <- tree.max()\n"
                             "tree_size <- tree.size()\n"
                             "root_color <- tree.root_color()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("has_seven")->get_num(), "1");
    EXPECT_EQ(st.get("missing")->get_num(), "0");
    EXPECT_EQ(st.get("min_value")->get_num(), "3");
    EXPECT_EQ(st.get("max_value")->get_num(), "18");
    EXPECT_EQ(st.get("tree_size")->get_num(), "7");
    EXPECT_EQ(st.get("root_color")->get_num(), "black");
}

TEST(ImportTest, TestOptimizedBTree) {
    SymbolTable st;
    std::string result = run("test/import_dsa_btree.ps",
                             "import dsa\n"
                             "tree <- BTree(2)\n"
                             "for i <- 1 to 20 do\n"
                             "    tree.insert(i)\n"
                             "tree.insert(10)\n"
                             "has_fifteen <- tree.contains(15)\n"
                             "missing <- tree.contains(21)\n"
                             "min_value <- tree.min()\n"
                             "max_value <- tree.max()\n"
                             "tree_size <- tree.size()\n"
                             "tree_height <- tree.height()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("has_fifteen")->get_num(), "1");
    EXPECT_EQ(st.get("missing")->get_num(), "0");
    EXPECT_EQ(st.get("min_value")->get_num(), "1");
    EXPECT_EQ(st.get("max_value")->get_num(), "20");
    EXPECT_EQ(st.get("tree_size")->get_num(), "20");
    EXPECT_EQ(st.get("tree_height")->get_num(), "4");
}

TEST(ModernFeaturesTest, TestForEachAndInOperator) {
    SymbolTable st;
    std::string result = run("test/modern_foreach.ps",
                             "arr <- {10, 20, 30}\n"
                             "arr_sum <- 0\n"
                             "for v in arr do\n"
                             "    arr_sum <- arr_sum + v\n"
                             "has_twenty <- 20 in arr\n"
                             "no_fifty <- 50 in arr\n"
                             "chars <- \"\"\n"
                             "for ch in \"abc\" do\n"
                             "    chars <- chars + ch + \"-\"\n"
                             "has_sub <- \"bc\" in \"abcd\"\n"
                             "ht <- HashTable()\n"
                             "ht[\"x\"] <- 7\n"
                             "ht[\"y\"] <- 8\n"
                             "key_sum <- 0\n"
                             "for k in ht do\n"
                             "    key_sum <- key_sum + ht[k]\n"
                             "has_key <- \"x\" in ht\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("arr_sum")->get_num(), "60");
    EXPECT_EQ(st.get("has_twenty")->get_num(), "1");
    EXPECT_EQ(st.get("no_fifty")->get_num(), "0");
    EXPECT_EQ(st.get("chars")->get_num(), "a-b-c-");
    EXPECT_EQ(st.get("has_sub")->get_num(), "1");
    EXPECT_EQ(st.get("key_sum")->get_num(), "15");
    EXPECT_EQ(st.get("has_key")->get_num(), "1");
}

TEST(ModernFeaturesTest, TestExtendedStringAndArrayMethods) {
    SymbolTable st;
    std::string result = run("test/modern_methods.ps",
                             "arr <- {5, 1, 4, 2, 3}\n"
                             "arr.sort()\n"
                             "sorted_first <- arr.front()\n"
                             "sorted_idx <- arr.index_of(4)\n"
                             "sub_arr <- arr.slice(2, 4)\n"
                             "sub_arr.reverse()\n"
                             "rev_front <- sub_arr[1]\n"
                             "s <- \"  Hello, Pseudo World!  \"\n"
                             "trimmed <- s.trim()\n"
                             "up <- trimmed.upper()\n"
                             "lo <- trimmed.lower()\n"
                             "sw <- trimmed.starts_with(\"Hello\")\n"
                             "ew <- trimmed.ends_with(\"World!\")\n"
                             "pos <- trimmed.find(\"Pseudo\")\n"
                             "rep <- trimmed.replace(\"Pseudo\", \"Fast\")\n"
                             "parts <- \"a,b,c\".split(\",\")\n"
                             "part_count <- parts.size()\n"
                             "part_mid <- parts[2]\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("sorted_first")->get_num(), "1");
    EXPECT_EQ(st.get("sorted_idx")->get_num(), "4");
    EXPECT_EQ(st.get("rev_front")->get_num(), "4");
    EXPECT_EQ(st.get("trimmed")->get_num(), "Hello, Pseudo World!");
    EXPECT_EQ(st.get("up")->get_num(), "HELLO, PSEUDO WORLD!");
    EXPECT_EQ(st.get("lo")->get_num(), "hello, pseudo world!");
    EXPECT_EQ(st.get("sw")->get_num(), "1");
    EXPECT_EQ(st.get("ew")->get_num(), "1");
    EXPECT_EQ(st.get("pos")->get_num(), "8");
    EXPECT_EQ(st.get("rep")->get_num(), "Hello, Fast World!");
    EXPECT_EQ(st.get("part_count")->get_num(), "3");
    EXPECT_EQ(st.get("part_mid")->get_num(), "b");
}

TEST(ModernFeaturesTest, TestNewBuiltinsAndFileIo) {
    std::filesystem::path tmp_path =
        std::filesystem::temp_directory_path() / "pseudo_unit_io_test.txt";
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);

    SymbolTable st;
    std::string script =
        "neg_i <- int(\"-42\")\n"
        "abs_i <- abs(neg_i)\n"
        "mn <- min(9, -3, 4)\n"
        "mx <- max({2, 19, 7})\n"
        "ln <- len(\"hello\")\n"
        "ch_code <- ord(\"A\")\n"
        "ch_str <- chr(66)\n"
        "root_val <- int(sqrt(81))\n"
        "tp <- type({1, 2})\n"
        "fw <- open(\"" +
        tmp_path.string() +
        "\", \"w\")\n"
        "fw.write_line(\"alpha\")\n"
        "fw.write_line(\"beta\")\n"
        "fw.close()\n"
        "fr <- open(\"" +
        tmp_path.string() +
        "\", \"r\")\n"
        "lines <- fr.read_lines()\n"
        "fr.close()\n"
        "line_cnt <- lines.size()\n"
        "second_line <- lines[2]\n";

    std::string result = run("test/modern_builtins_io.ps", script, st);
    std::filesystem::remove(tmp_path, ec);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("neg_i")->get_num(), "-42");
    EXPECT_EQ(st.get("abs_i")->get_num(), "42");
    EXPECT_EQ(st.get("mn")->get_num(), "-3");
    EXPECT_EQ(st.get("mx")->get_num(), "19");
    EXPECT_EQ(st.get("ln")->get_num(), "5");
    EXPECT_EQ(st.get("ch_code")->get_num(), "65");
    EXPECT_EQ(st.get("ch_str")->get_num(), "B");
    EXPECT_EQ(st.get("root_val")->get_num(), "9");
    EXPECT_EQ(st.get("tp")->get_num(), VALUE_ARRAY);
    EXPECT_EQ(st.get("line_cnt")->get_num(), "2");
    EXPECT_EQ(st.get("second_line")->get_num(), "beta");
}

TEST(ImportTest, TestDsaDequeHeapAndTreeRemovals) {
    SymbolTable st;
    std::string result = run("test/import_dsa_advanced.ps",
                             "import dsa\n"
                             "dq <- Deque()\n"
                             "dq.push_back(2)\n"
                             "dq.push_front(1)\n"
                             "dq.push_back(3)\n"
                             "dq_f <- dq.pop_front()\n"
                             "dq_b <- dq.pop_back()\n"
                             "min_h <- MinHeap()\n"
                             "for x in {7, 2, 9, 1, 5} do\n"
                             "    min_h.push(x)\n"
                             "h_min1 <- min_h.pop()\n"
                             "h_min2 <- min_h.pop()\n"
                             "max_h <- MaxHeap()\n"
                             "for x in {7, 2, 9, 1, 5} do\n"
                             "    max_h.push(x)\n"
                             "h_max1 <- max_h.pop()\n"
                             "bst <- Tree()\n"
                             "for x in {5, 3, 7, 2, 4, 6, 8} do\n"
                             "    bst.insert(x)\n"
                             "bst.remove(5)\n"
                             "bst_ok <- (not bst.contains(5)) and bst.contains(4) and "
                             "bst.contains(6) and bst.size() = 6\n"
                             "rbt <- RBTree()\n"
                             "for i <- 1 to 15 do\n"
                             "    rbt.insert(i)\n"
                             "for x in {4, 8, 1, 15, 7} do\n"
                             "    rbt.remove(x)\n"
                             "rbt_ok <- (not rbt.contains(8)) and rbt.contains(9) and rbt.min() = "
                             "2 and rbt.max() = 14 and rbt.size() = 10\n"
                             "bt <- BTree(2)\n"
                             "for i <- 1 to 20 do\n"
                             "    bt.insert(i)\n"
                             "for x in {1, 10, 15, 20, 6, 7} do\n"
                             "    bt.remove(x)\n"
                             "bt_ok <- (not bt.contains(10)) and bt.contains(11) and bt.min() = 2 "
                             "and bt.max() = 19 and bt.size() = 14\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("dq_f")->get_num(), "1");
    EXPECT_EQ(st.get("dq_b")->get_num(), "3");
    EXPECT_EQ(st.get("h_min1")->get_num(), "1");
    EXPECT_EQ(st.get("h_min2")->get_num(), "2");
    EXPECT_EQ(st.get("h_max1")->get_num(), "9");
    EXPECT_EQ(st.get("bst_ok")->get_num(), "1");
    EXPECT_EQ(st.get("rbt_ok")->get_num(), "1");
    EXPECT_EQ(st.get("bt_ok")->get_num(), "1");
}

TEST(ImportTest, TestStdlibMathAlgoAndGraph) {
    SymbolTable st;
    std::string result = run("test/import_stdlib_all.ps",
                             "import math\n"
                             "import algo\n"
                             "import graph\n"
                             "g_val <- gcd(48, 18)\n"
                             "l_val <- lcm(12, 18)\n"
                             "mp_val <- mod_pow(2, 10, 1000)\n"
                             "pr_ok <- is_prime(97) and (not is_prime(91))\n"
                             "primes <- sieve(20)\n"
                             "prime_cnt <- primes.size()\n"
                             "comb <- nCr(10, 3)\n"
                             "ms <- merge_sort({9, 3, 7, 1, 5})\n"
                             "qs <- quick_sort({8, 4, 6, 2})\n"
                             "bs_idx <- binary_search(ms, 7)\n"
                             "kad <- kadane_max_subarray({-2, 1, -3, 4, -1, 2, 1, -5, 4})\n"
                             "lis <- lis_length({10, 9, 2, 5, 3, 7, 101, 18})\n"
                             "gr <- Graph(4, true)\n"
                             "gr.add_edge(1, 2, 4)\n"
                             "gr.add_edge(1, 3, 1)\n"
                             "gr.add_edge(3, 2, 2)\n"
                             "gr.add_edge(2, 4, 1)\n"
                             "gr.add_edge(3, 4, 5)\n"
                             "dist <- gr.dijkstra(1)\n"
                             "d4 <- dist[4]\n"
                             "topo <- gr.topological_sort()\n"
                             "topo_first <- topo[1]\n"
                             "ug <- Graph(4, false)\n"
                             "ug.add_edge(1, 2, 1)\n"
                             "ug.add_edge(2, 3, 2)\n"
                             "ug.add_edge(1, 3, 5)\n"
                             "ug.add_edge(3, 4, 3)\n"
                             "mst_w <- ug.kruskal_mst()\n",
                             st);

    EXPECT_EQ(result, "");
    EXPECT_EQ(st.get("g_val")->get_num(), "6");
    EXPECT_EQ(st.get("l_val")->get_num(), "36");
    EXPECT_EQ(st.get("mp_val")->get_num(), "24");
    EXPECT_EQ(st.get("pr_ok")->get_num(), "1");
    EXPECT_EQ(st.get("prime_cnt")->get_num(), "8");
    EXPECT_EQ(st.get("comb")->get_num(), "120");
    EXPECT_EQ(st.get("bs_idx")->get_num(), "4");
    EXPECT_EQ(st.get("qs")->get_num(), "{2, 4, 6, 8}");
    EXPECT_EQ(st.get("kad")->get_num(), "6");
    EXPECT_EQ(st.get("lis")->get_num(), "4");
    EXPECT_EQ(st.get("d4")->get_num(), "4");
    EXPECT_EQ(st.get("topo_first")->get_num(), "1");
    EXPECT_EQ(st.get("mst_w")->get_num(), "6");
}

TEST(ComplexityAnalyzerTest, TestHybridStaticAndEmpiricalAnalysis) {
    std::string src =
        "Algorithm const_fn(n):\n"
        "    return n * 2 + 1\n"
        "\n"
        "Algorithm bin_search(arr, target):\n"
        "    low <- 1\n"
        "    high <- arr.size()\n"
        "    while low <= high do\n"
        "        mid <- (low + high) / 2\n"
        "        if arr[mid] = target then return mid\n"
        "        if arr[mid] < target then low <- mid + 1 else high <- mid - 1\n"
        "    return 0\n"
        "\n"
        "Algorithm auto_fib(n):\n"
        "    if n <= 1 then return n\n"
        "    return auto_fib(n - 1) + auto_fib(n - 2)\n"
        "\n"
        "Algorithm harmonic_sieve(n):\n"
        "    cnt <- 0\n"
        "    for i <- 1 to n do\n"
        "        for j <- i to n step i do\n"
        "            cnt <- cnt + 1\n"
        "    return cnt\n"
        "\n"
        "Algorithm mono_stack(arr):\n"
        "    st <- {}\n"
        "    for i <- 1 to arr.size() do\n"
        "        while st.size() > 0 and st.back() < arr[i] do\n"
        "            st.pop()\n"
        "        st.push(arr[i])\n"
        "    return st.size()\n";

    AnalysisOptions opts;
    opts.run_empirical = true;
    ProgramComplexityReport rep = ComplexityAnalyzer::analyze_source("test/cx.ps", src, opts);
    ASSERT_EQ(rep.algorithms.size(), 5U);

    EXPECT_EQ(rep.algorithms[0].worst_time.to_big_o(), "O(1)");
    EXPECT_TRUE(rep.algorithms[0].empirical.executed);
    EXPECT_EQ(rep.algorithms[0].empirical.fitted_big_o, "O(1)");

    EXPECT_EQ(rep.algorithms[1].worst_time.to_big_o(), "O(log n)");

    EXPECT_TRUE(rep.algorithms[2].is_auto_memoized);
    EXPECT_EQ(rep.algorithms[2].unmemoized_time.to_big_o(), "O(1.618^n)");
    EXPECT_EQ(rep.algorithms[2].worst_time.to_big_o(), "O(n)");
    EXPECT_TRUE(rep.algorithms[2].empirical.executed);
    EXPECT_EQ(rep.algorithms[2].empirical.fitted_big_o, "O(n)");
    EXPECT_EQ(rep.algorithms[2].empirical.unmemoized_fitted_big_o, "O(2^n)");

    EXPECT_EQ(rep.algorithms[3].worst_time.to_big_o(), "O(n log n)");

    EXPECT_TRUE(rep.algorithms[4].has_amortized_note);
    EXPECT_EQ(rep.algorithms[4].amortized_time.to_big_o(), "O(n)");

    std::string json_out = ComplexityAnalyzer::format_json(rep);
    EXPECT_NE(json_out.find("\"name\":\"auto_fib\""), std::string::npos);
}

TEST(ComplexityAnalyzerTest, TestMultiParamAndBivariateSurfaceFitting) {
    std::string src =
        "Algorithm bin_search(arr, target):\n"
        "    low <- 1\n"
        "    high <- arr.size()\n"
        "    while low <= high do\n"
        "        mid <- (low + high) / 2\n"
        "        if arr[mid] = target then return mid\n"
        "        if arr[mid] < target then low <- mid + 1 else high <- mid - 1\n"
        "    return 0\n"
        "\n"
        "Algorithm merge_two(a, b):\n"
        "    out <- {}\n"
        "    for x in a do\n"
        "        out.push(x)\n"
        "    for y in b do\n"
        "        out.push(y)\n"
        "    return out\n"
        "\n"
        "Algorithm dp_table(n, m):\n"
        "    acc <- 0\n"
        "    for i <- 1 to n do\n"
        "        for j <- 1 to m do\n"
        "            acc <- acc + i * j\n"
        "    return acc\n"
        "\n"
        "Algorithm grid_paths(n, m):\n"
        "    if n <= 1 or m <= 1 then return 1\n"
        "    return grid_paths(n - 1, m) + grid_paths(n, m - 1)\n";

    AnalysisOptions opts;
    opts.run_empirical = true;
    ProgramComplexityReport rep = ComplexityAnalyzer::analyze_source("test/cx2d.ps", src, opts);
    ASSERT_EQ(rep.algorithms.size(), 4U);

    EXPECT_TRUE(rep.algorithms[0].empirical.executed);
    EXPECT_FALSE(rep.algorithms[0].empirical.is_bivariate);
    EXPECT_EQ(rep.algorithms[0].empirical.fitted_big_o, "O(log n)");

    EXPECT_TRUE(rep.algorithms[1].empirical.executed);
    EXPECT_TRUE(rep.algorithms[1].empirical.is_bivariate);
    EXPECT_EQ(rep.algorithms[1].empirical.fitted_big_o, "O(n + m)");

    EXPECT_TRUE(rep.algorithms[2].empirical.executed);
    EXPECT_TRUE(rep.algorithms[2].empirical.is_bivariate);
    EXPECT_EQ(rep.algorithms[2].empirical.fitted_big_o, "O(n * m)");
    EXPECT_GT(rep.algorithms[2].empirical.r_squared, 0.99);

    EXPECT_TRUE(rep.algorithms[3].is_auto_memoized);
    EXPECT_TRUE(rep.algorithms[3].empirical.executed);
    EXPECT_TRUE(rep.algorithms[3].empirical.is_bivariate);
    EXPECT_EQ(rep.algorithms[3].empirical.fitted_big_o, "O(n * m)");
    EXPECT_EQ(rep.algorithms[3].empirical.unmemoized_fitted_big_o, "O(2^(n + m))");
}

int main(int argc, char* argv[]) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

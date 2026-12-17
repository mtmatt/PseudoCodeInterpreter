#include <termios.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "color.h"
#include "complexity.h"
#include "pseudo.h"
#include "symboltable.h"
#include "value.h"

namespace {

using TimePoint = std::chrono::steady_clock::time_point;

std::string rtrim(const std::string& s) {
    std::size_t end = s.size();
    while (end > 0 && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(0, end);
}

std::string ltrim(const std::string& s) {
    std::size_t begin = 0;
    while (begin < s.size() && std::isspace(static_cast<unsigned char>(s[begin]))) {
        ++begin;
    }
    return s.substr(begin);
}

int leading_spaces(const std::string& s) {
    int count = 0;
    while (static_cast<std::size_t>(count) < s.size() &&
           s[static_cast<std::size_t>(count)] == ' ') {
        ++count;
    }
    return count;
}

bool opens_indented_block(const std::string& line) {
    std::string clean = rtrim(line);
    auto comment_pos = clean.find("//");
    if (comment_pos != std::string::npos) {
        clean = rtrim(clean.substr(0, comment_pos));
    }
    if (clean.empty()) return false;
    if (clean.back() == ':') return true;
    auto ends_with_kw = [&clean](const std::string& kw) {
        if (clean.size() < kw.size()) return false;
        if (clean.compare(clean.size() - kw.size(), kw.size(), kw) != 0) return false;
        if (clean.size() == kw.size()) return true;
        char prev = clean[clean.size() - kw.size() - 1];
        return std::isspace(static_cast<unsigned char>(prev)) != 0;
    };
    return ends_with_kw("then") || ends_with_kw("do") || ends_with_kw("else") ||
           ends_with_kw("repeat");
}

bool read_tty_line(const std::string& prompt, const std::string& initial_indent,
                   std::vector<std::string>& history, std::string& out_line) {
    if (!isatty(STDIN_FILENO)) {
        std::cout << prompt;
        std::cout.flush();
        if (!std::getline(std::cin, out_line)) return false;
        return true;
    }

    struct termios orig_termios{};
    if (tcgetattr(STDIN_FILENO, &orig_termios) == -1) {
        std::cout << prompt;
        std::cout.flush();
        return static_cast<bool>(std::getline(std::cin, out_line));
    }

    struct termios raw = orig_termios;
    raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    std::string buf = initial_indent;
    std::size_t cursor = buf.size();
    std::size_t hist_idx = history.size();
    std::string saved_edit;

    auto redraw = [&]() {
        std::cout << "\r\033[K" << prompt << buf;
        if (cursor < buf.size()) {
            std::cout << "\033[" << (buf.size() - cursor) << "D";
        }
        std::cout.flush();
    };

    redraw();

    bool eof = false;
    while (true) {
        char ch = 0;
        auto nread = ::read(STDIN_FILENO, &ch, 1);
        if (nread <= 0) {
            eof = true;
            break;
        }
        if (ch == '\r' || ch == '\n') {
            std::cout << "\r\n";
            break;
        }
        if (ch == 4) {  // Ctrl-D
            if (buf.empty()) {
                eof = true;
                std::cout << "\r\n";
                break;
            }
            if (cursor < buf.size()) {
                buf.erase(cursor, 1);
                redraw();
            }
            continue;
        }
        if (ch == 3) {  // Ctrl-C
            buf.clear();
            cursor = 0;
            std::cout << "^C\r\n";
            break;
        }
        if (ch == 127 || ch == 8) {  // Backspace
            if (cursor > 0) {
                if (cursor >= 4 && buf.substr(0, cursor) == std::string(cursor, ' ') &&
                    cursor % 4 == 0) {
                    buf.erase(cursor - 4, 4);
                    cursor -= 4;
                } else {
                    buf.erase(cursor - 1, 1);
                    --cursor;
                }
                redraw();
            }
            continue;
        }
        if (ch == '\t') {
            std::size_t spaces = 4 - (cursor % 4);
            buf.insert(cursor, spaces, ' ');
            cursor += spaces;
            redraw();
            continue;
        }
        if (ch == 1) {  // Ctrl-A
            cursor = 0;
            redraw();
            continue;
        }
        if (ch == 5) {  // Ctrl-E
            cursor = buf.size();
            redraw();
            continue;
        }
        if (ch == 21) {  // Ctrl-U
            buf.erase(0, cursor);
            cursor = 0;
            redraw();
            continue;
        }
        if (ch == 27) {  // Escape sequence
            char seq[3] = {0, 0, 0};
            if (::read(STDIN_FILENO, &seq[0], 1) <= 0) continue;
            if (::read(STDIN_FILENO, &seq[1], 1) <= 0) continue;
            if (seq[0] == '[') {
                if (seq[1] == 'A') {  // Up arrow
                    if (hist_idx > 0) {
                        if (hist_idx == history.size()) saved_edit = buf;
                        --hist_idx;
                        buf = history[hist_idx];
                        cursor = buf.size();
                        redraw();
                    }
                } else if (seq[1] == 'B') {  // Down arrow
                    if (hist_idx < history.size()) {
                        ++hist_idx;
                        buf = (hist_idx == history.size()) ? saved_edit : history[hist_idx];
                        cursor = buf.size();
                        redraw();
                    }
                } else if (seq[1] == 'C') {  // Right arrow
                    if (cursor < buf.size()) {
                        ++cursor;
                        redraw();
                    }
                } else if (seq[1] == 'D') {  // Left arrow
                    if (cursor > 0) {
                        --cursor;
                        redraw();
                    }
                } else if (seq[1] == '3') {  // Delete key
                    (void)::read(STDIN_FILENO, &seq[2], 1);
                    if (cursor < buf.size()) {
                        buf.erase(cursor, 1);
                        redraw();
                    }
                }
            }
            continue;
        }
        if (static_cast<unsigned char>(ch) >= 32) {
            buf.insert(cursor, 1, ch);
            ++cursor;
            redraw();
        }
    }

    tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
    if (eof) return false;
    out_line = buf;
    return true;
}

void print_repl_help() {
    std::cout << Color(0x34, 0xD3, 0xDE) << "Pseudo REPL Commands:\n" RESET
              << "  :help                Show this help message\n"
              << "  :analyze <code>      Analyze time & space complexity of snippet or file\n"
              << "  :symbols             List user-defined variables, algorithms & structs\n"
              << "  quit() / Ctrl-D      Exit interactive shell\n"
              << "  (Multi-line blocks open automatically after ':', 'then', 'do', 'else', "
                 "'repeat'; submit with an empty line)\n";
}

void run_shell(const std::string& file_name) {
    SymbolTable global_symbol_table;
    std::vector<std::string> history;
    std::string session_definitions;

    std::string main_prompt = std::string(Color(0x34, 0xD3, 0xDE).get()) + "Pseudo >> " RESET;
    std::string cont_prompt = std::string(Color(0x34, 0xD3, 0xDE).get()) + "     ...  " RESET;

    while (true) {
        std::string line;
        if (!read_tty_line(main_prompt, "", history, line)) {
            break;
        }

        std::string trimmed = ltrim(rtrim(line));
        if (trimmed.empty()) {
            continue;
        }
        history.push_back(line);

        if (trimmed == ":help") {
            print_repl_help();
            continue;
        }
        if (trimmed == ":symbols") {
            for (const auto& [name, val] : global_symbol_table.get_symbols()) {
                std::cout << "  " << name << " : " << val->get_type() << " = " << val->repr()
                          << "\n";
            }
            continue;
        }
        if (trimmed.rfind(":analyze", 0) == 0) {
            std::string target = ltrim(rtrim(trimmed.substr(8)));
            AnalysisOptions opts;
            ProgramComplexityReport rep =
                target.empty()
                    ? ComplexityAnalyzer::analyze_source("repl", session_definitions, opts)
                    : (std::ifstream(target).good()
                           ? ComplexityAnalyzer::analyze_file(target, opts)
                           : ComplexityAnalyzer::analyze_source(
                                 "repl", session_definitions + "\n" + target, opts));
            std::cout << ComplexityAnalyzer::format_text(rep, true);
            continue;
        }

        std::string full_block = line;
        if (opens_indented_block(line)) {
            int next_indent = ((leading_spaces(line) / 4) + 1) * 4;
            while (true) {
                std::string sub_line;
                if (!read_tty_line(cont_prompt,
                                   std::string(static_cast<std::size_t>(next_indent), ' '), history,
                                   sub_line)) {
                    break;
                }
                if (ltrim(rtrim(sub_line)).empty()) {
                    break;
                }
                history.push_back(sub_line);
                full_block += "\n" + sub_line;
                int cur_spaces = leading_spaces(sub_line);
                if (opens_indented_block(sub_line)) {
                    next_indent = ((cur_spaces / 4) + 1) * 4;
                } else {
                    next_indent = (cur_spaces / 4) * 4;
                }
            }
        }

        if (trimmed.rfind("Algorithm ", 0) == 0 || trimmed.rfind("Struct ", 0) == 0 ||
            trimmed.rfind("import ", 0) == 0) {
            session_definitions += full_block + "\n";
        }

        TimePoint start{std::chrono::steady_clock::now()};
        std::string status = run(file_name, full_block, global_symbol_table);
        if (!status.empty() && status != "ABORT") {
            std::cout << status << "\n";
        }
        TimePoint end{std::chrono::steady_clock::now()};
        int64_t time_cost{
            std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count()};
        std::cout << "Execution time: " << time_cost << " ms\n";
    }
}

int run_code(const std::string& file_name) {
    std::ifstream input(file_name);
    if (!input) {
        std::cerr << "Cannot open file: " << file_name << "\n";
        return 1;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    SymbolTable global_symbol_table;
    std::string res = run(file_name, buffer.str(), global_symbol_table);
    return res == "ABORT" ? 1 : 0;
}

void print_cli_usage() {
    std::cout << "usage:\n"
              << "  pseudo                          Start interactive REPL\n"
              << "  pseudo <file.ps>                Execute pseudocode file\n"
              << "  pseudo --analyze <file.ps>      Hybrid static + empirical complexity report\n"
              << "  pseudo --analyze-json <file.ps> Machine-readable JSON complexity report\n"
              << "  pseudo --analyze-static <file>  Fast static-only complexity report\n";
}

}  // namespace

int main(int argc, char* args[]) {
    if (argc == 1) {
        run_shell("stdin");
        return 0;
    }

    std::string first_arg = args[1];
    if (first_arg == "-h" || first_arg == "--help") {
        print_cli_usage();
        return 0;
    }

    if (first_arg == "--analyze" || first_arg == "--analyze-json" ||
        first_arg == "--analyze-static") {
        if (argc < 3) {
            print_cli_usage();
            return 1;
        }
        AnalysisOptions options;
        options.run_empirical = (first_arg != "--analyze-static");
        for (int i = 3; i < argc; ++i) {
            std::string flag = args[i];
            if (flag == "--include-stdlib") {
                options.include_imported_stdlib = true;
            } else if (flag == "--no-empirical") {
                options.run_empirical = false;
            }
        }
        ProgramComplexityReport report = ComplexityAnalyzer::analyze_file(args[2], options);
        if (first_arg == "--analyze-json") {
            std::cout << ComplexityAnalyzer::format_json(report) << "\n";
        } else {
            std::cout << ComplexityAnalyzer::format_text(report, isatty(STDOUT_FILENO) != 0);
        }
        return 0;
    }

    return run_code(first_arg);
}

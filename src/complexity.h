/// --------------------
/// Advanced Hybrid Complexity Analyzer (Static Symbolic + Empirical 1D/2D Curve & Surface Fitting)
/// --------------------

#ifndef COMPLEXITY_H
#define COMPLEXITY_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "node.h"

enum class ComplexityClass {
    CC_CONSTANT,
    CC_LOGARITHMIC,
    CC_POLY_LOGARITHMIC,
    CC_SQRT,
    CC_LINEAR,
    CC_LINEARITHMIC,
    CC_POLY_LINEARITHMIC,
    CC_SUB_QUADRATIC,
    CC_QUADRATIC,
    CC_POLYNOMIAL,
    CC_EXPONENTIAL,
    CC_FACTORIAL,
    CC_UNKNOWN
};

struct AsymptoticBound {
    ComplexityClass cls{ComplexityClass::CC_CONSTANT};
    double poly_exp{0.0};
    int log_exp{0};
    double exp_base{1.0};

    static AsymptoticBound constant();
    static AsymptoticBound logarithmic(int power = 1);
    static AsymptoticBound sqrt_n();
    static AsymptoticBound linear();
    static AsymptoticBound linearithmic(int log_power = 1);
    static AsymptoticBound polynomial(double degree, int log_power = 0);
    static AsymptoticBound exponential(double base = 2.0);
    static AsymptoticBound factorial();
    static AsymptoticBound unknown();

    static AsymptoticBound max_of(const AsymptoticBound& a, const AsymptoticBound& b);
    static AsymptoticBound multiply(const AsymptoticBound& a, const AsymptoticBound& b);

    int rank_score() const;
    bool operator<(const AsymptoticBound& other) const;
    bool operator==(const AsymptoticBound& other) const;

    std::string to_big_o() const;
    std::string to_omega() const;
    std::string to_theta() const;
};

struct EmpiricalPoint {
    int64_t input_n{0};
    int64_t input_m{0};
    int64_t steps{0};
    int64_t comparisons{0};
    int64_t calls{0};
    int64_t loop_iterations{0};
    int64_t allocations{0};
    int64_t peak_depth{0};
};

struct EmpiricalProfile {
    bool executed{false};
    bool is_bivariate{false};
    std::string input_kind;
    std::string fitted_big_o;
    std::string unmemoized_fitted_big_o;
    double r_squared{0.0};
    std::vector<EmpiricalPoint> samples;
    std::string summary;
};

struct ComplexityHotspot {
    int line{0};
    std::string construct;
    std::string local_bound;
    std::string note;
};

struct AlgorithmComplexityReport {
    std::string name;
    std::string struct_name;
    std::vector<std::string> params;
    int line{0};

    AsymptoticBound best_time;
    AsymptoticBound expected_time;
    AsymptoticBound worst_time;
    bool has_amortized_note{false};
    AsymptoticBound amortized_time;

    AsymptoticBound aux_space;
    AsymptoticBound stack_space;
    AsymptoticBound total_space;

    bool is_recursive{false};
    bool is_auto_memoized{false};
    AsymptoticBound unmemoized_time;
    std::string recurrence;
    std::string derivation;

    std::vector<ComplexityHotspot> hotspots;
    std::vector<std::string> insights;
    EmpiricalProfile empirical;
};

struct ProgramComplexityReport {
    std::string file_name;
    AsymptoticBound top_level_time;
    AsymptoticBound top_level_space;
    std::vector<AlgorithmComplexityReport> algorithms;
    std::vector<std::string> warnings;
};

struct AnalysisOptions {
    bool run_empirical{true};
    bool include_imported_stdlib{false};
    int64_t max_steps_per_sample{250000};
};

class ComplexityAnalyzer {
   public:
    static ProgramComplexityReport analyze_ast(const std::string& file_name,
                                               const std::string& source_text, const NodeList& ast,
                                               const AnalysisOptions& options = {});

    static ProgramComplexityReport analyze_file(const std::string& file_path,
                                                const AnalysisOptions& options = {});

    static ProgramComplexityReport analyze_source(const std::string& file_name,
                                                  const std::string& source_text,
                                                  const AnalysisOptions& options = {});

    static std::string format_text(const ProgramComplexityReport& report, bool use_color = true);
    static std::string format_json(const ProgramComplexityReport& report);
};

#endif

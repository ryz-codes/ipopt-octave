// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace bridge {
using Index = int;
using Number = double;
using Vec = std::vector<double>;
struct Error : std::runtime_error {
    std::string id;
    Error(std::string code, std::string message) : std::runtime_error(message), id(code) {}
};
struct Option {
    std::string name, text;
    double number = 0;
    bool string = false;
};
enum class Eval { objective, gradient, constraints, jacobian, hessian, iteration };
struct Metrics {
    int mode, iter, trials;
    double objective, primal, dual, mu, norm, reg, alpha_du, alpha_pr;
};
struct Iteration : Metrics {
    Vec x, constraint_violation;
};
struct Job {
    bool has_iterfunc = false;
    Vec solution, lb, ub, cl, cu, zl, zu, lambda, constraints;
    std::vector<int> jr, jc, hr, hc;
    std::vector<Option> options;
    double objective = std::numeric_limits<double>::quiet_NaN();
    int status = -199;
};
struct Callbacks {
    virtual bool eval(Eval kind, const double* x, double sigma, const double* lambda, double* values,
                      const Iteration* iter) = 0;
    virtual ~Callbacks() = default;
};
} // namespace bridge

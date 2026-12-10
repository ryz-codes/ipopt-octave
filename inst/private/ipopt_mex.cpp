// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

#include "mex.h"
#include "solver.hpp"
#if defined(__APPLE__) || defined(IPOPT_TEST_WORKER)
#define IPOPT_WORKER_CLIENT
#include "worker_client.hpp"
#else
#include "ipopt_c.hpp"
#endif
#include <chrono>
#include <map>
#include <cctype>

namespace {
using namespace bridge;
struct Destroy { void operator()(mxArray* p) const { mxDestroyArray(p); } };
using Array = std::unique_ptr<mxArray, Destroy>;

void require(bool condition, const std::string& message) {
    if (!condition) throw Error("ipopt:invalidInput", message);
}

mxArray* field(const mxArray* s, const char* name) {
    return s ? mxGetField(s, 0, name) : nullptr;
}

void check_struct(const mxArray* a, const char* name) {
    require(mxIsStruct(a) && mxGetNumberOfElements(a) == 1,
            std::string(name) + " must be a scalar struct");
}

std::string string_value(const mxArray* a) {
    std::unique_ptr<char, decltype(&mxFree)> s(mxArrayToString(a), mxFree);
    require(s != nullptr, "Could not read string");
    return s.get();
}

Array invoke(const char* function, std::vector<mxArray*> args, const char* label) {
    mxArray* output = nullptr;
    // GNU Octave propagates interpreter errors as C++ exceptions here.
    // Its WithTrap variant discards the original callback diagnostic.
    int status;
    try {
        status = mexCallMATLAB(1, &output, args.size(), args.data(), function);
    } catch (const std::exception& e) {
        Array cleanup(output);
        throw Error("ipopt:callback", std::string(label) + ": " + e.what());
    }
    Array result(output);
    if (status || !result)
        throw Error("ipopt:callback", std::string(label) + " returned no value");
    return result;
}

bool real_numeric(const mxArray* a) { return a && mxIsNumeric(a) && !mxIsComplex(a); }

// Keep sparse matrices sparse, including logical patterns produced by comparisons.
struct Matrix {
    Array converted;
    const mxArray* a;
    Matrix(const mxArray* input, const char* label, bool logical = false) : a(input) {
        require(a && (real_numeric(a) || (logical && mxIsLogical(a))) &&
                mxGetNumberOfDimensions(a) == 2, std::string(label) + " must be a real matrix");
        if (!mxIsDouble(a)) {
            converted = invoke("double", {const_cast<mxArray*>(a)}, label);
            a = converted.get();
        }
    }
};

Index checked_size(size_t n) {
    require(n <= static_cast<size_t>(std::numeric_limits<Index>::max()), "IPOPT index overflow");
    return static_cast<Index>(n);
}

Vec vector_value(const mxArray* a, Index length, const char* name) {
    Matrix matrix(a, name);
    a = matrix.a;
    const mwSize rows = mxGetM(a), cols = mxGetN(a);
    require((rows == 1 || cols == 1 || (rows == 0 && cols == 0)) &&
            mxGetNumberOfElements(a) == static_cast<size_t>(length),
            std::string(name) + " must be a vector of length " + std::to_string(length));
    Vec v(length, 0);
    const double* p = mxGetPr(a);
    if (mxIsSparse(a)) {
        const mwIndex *jc = mxGetJc(a), *ir = mxGetIr(a);
        for (mwSize j = 0; j < cols; ++j)
            for (mwIndex k = jc[j]; k < jc[j+1]; ++k) v[ir[k] + j*rows] = p[k];
    } else if (length) {
        std::copy(p, p + length, v.begin());
    }
    return v;
}

Array column(const Number* p, Index n) {
    Array a(mxCreateDoubleMatrix(n, 1, mxREAL));
    if (n) std::copy(p, p + n, mxGetPr(a.get()));
    return a;
}

Array scalar(double value) { return Array(mxCreateDoubleScalar(value)); }

struct Pattern {
    std::vector<mwIndex> jc, ir;
    mwSize rows = 0, cols = 0;
    bool lower = false;

    void read(const mxArray* input, Index m, Index n, bool triangle) {
        rows = m; cols = n; lower = triangle;
        Matrix mat(input, "Derivative structure", true);
        auto a = mat.a;
        dimensions(a);
        bool upper_entry = false, lower_entry = false;
        const bool sparse = mxIsSparse(a);
        const double* p = mxGetPr(a);
        auto col = sparse ? mxGetJc(a) : nullptr;
        auto row = sparse ? mxGetIr(a) : nullptr;
        for (mwIndex j = 0; j < cols; ++j) {
            jc.push_back(ir.size());
            for (mwIndex k = sparse ? col[j] : 0; k < (sparse ? col[j+1] : rows); ++k) {
                if (!sparse && p[k+j*rows] == 0) continue;
                mwIndex r = sparse ? row[k] : k;
                if (lower && r < j) upper_entry = true;
                else {
                    lower_entry |= r > j;
                    ir.push_back(r);
                }
            }
        }
        jc.push_back(ir.size());
        checked_size(ir.size());
        if (upper_entry && !lower_entry)
            throw Error("ipopt:hessianNotLowerTriangular",
                        "IPOPT expects the lower triangle of the Hessian. Use tril.");
    }

    void dimensions(const mxArray* a) const {
        require(mxGetM(a) == static_cast<size_t>(rows) && mxGetN(a) == static_cast<size_t>(cols), "Incorrect derivative matrix dimensions");
    }

    void indices(Index* iRow, Index* jCol) const {
        for (mwIndex j = 0; j < cols; ++j)
            for (mwIndex k = jc[j]; k < jc[j+1]; ++k) {
                iRow[k] = ir[k];
                jCol[k] = j;
            }
    }

    void values(const mxArray* input, Number* out) const {
        Matrix mat(input, lower ? "hessian" : "jacobian");
        auto a = mat.a;
        dimensions(a);
        std::fill(out, out + ir.size(), 0.);
        const double* p = mxGetPr(a);
        if (!mxIsSparse(a)) {
            for (mwIndex j = 0; j < cols; ++j)
                for (mwIndex k = jc[j]; k < jc[j+1]; ++k) out[k] = p[ir[k] + rows*j];
            return;
        }
        auto ret_jc = mxGetJc(a), ret_ir = mxGetIr(a);
        for (mwIndex j = 0; j < cols; ++j) {
            mwIndex k = jc[j];
            for (mwIndex t = ret_jc[j]; t < ret_jc[j+1]; ++t) {
                mwIndex r = ret_ir[t];
                if (lower && r < j) continue;
                while (k < jc[j+1] && ir[k] < r) ++k;
                if (k == jc[j+1] || ir[k] != r)
                    throw Error("ipopt:unexpectedSparsity", std::string(lower ? "hessian" : "jacobian") +
                                " returned an entry outside its declared pattern or in unsorted order");
                out[k++] = p[t];
            }
        }
    }
};

mxArray* callback(const mxArray* funcs, const char* key, bool required = false) {
    auto fn = field(funcs, key);
    if (fn && !mxIsEmpty(fn)) {
        require(mxIsClass(fn, "function_handle"), std::string(key) + " must be a function handle");
        return fn;
    }
    require(!required, std::string("Missing callback: ") + key);
    return nullptr;
}

Vec option_vector(const mxArray* opts, const char* key, Index n, Number fallback) {
    auto a = field(opts, key);
    return a ? vector_value(a, n, key) : Vec(n, fallback);
}

void bounds(Vec& lo, Vec& hi, Number minus_inf, Number plus_inf) {
    for (size_t k = 0; k < lo.size(); ++k) {
        require(lo[k] <= hi[k] && lo[k] != INFINITY && hi[k] != -INFINITY,
                "Bounds must be ordered and may only be infinite on an open side");
        if (std::isinf(lo[k])) lo[k] = minus_inf;
        if (std::isinf(hi[k])) hi[k] = plus_inf;
    }
}

class Problem : public Job, public Callbacks {
    const mxArray* funcs_;
    Pattern jac_, hess_;
    int print_level_ = 5;
    Array call(const char* key, std::initializer_list<mxArray*> args = {}) {
        std::vector<mxArray*> inputs{field(funcs_, key)};
        inputs.insert(inputs.end(), args);
        return invoke("feval", inputs, key);
    }

  public:
    Index n, m, iterations = 0;
    double counts[5] = {};

    Problem(const mxArray* x, const mxArray* funcs, const mxArray* opts) : funcs_(funcs) {
        auto native = field(opts, "ipopt");
        auto hessian = field(funcs, "hessian");
        bool exact = hessian && !mxIsEmpty(hessian);
        if (native) {
            check_struct(native, "options.ipopt");
            for (int i = 0; i < mxGetNumberOfFields(native); ++i) {
                Option opt;
                opt.name = mxGetFieldNameByNumber(native, i);
                auto a = mxGetFieldByNumber(native, 0, i);
                if (mxIsChar(a)) {
                    opt.string = true;
                    opt.text = string_value(a);
                } else if (real_numeric(a) && mxGetNumberOfElements(a) == 1 &&
                           std::isfinite(mxGetScalar(a)))
                    opt.number = mxGetScalar(a);
                else
                    throw Error("ipopt:invalidOption", "Invalid IPOPT option value: " + opt.name);
                if (opt.name == "hessian_approximation") {
                    std::transform(opt.text.begin(), opt.text.end(), opt.text.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                    if (!opt.string || (opt.text != "exact" && opt.text != "limited-memory"))
                        throw Error("ipopt:invalidOption", "Invalid hessian_approximation");
                    exact = opt.text == "exact";
                }
                if (opt.name == "print_level" && !opt.string && opt.number >= 0 && opt.number <= 12)
                    print_level_ = static_cast<int>(opt.number);
                options.push_back(opt);
            }
        }
        if (!exact && !field(native, "hessian_approximation")) {
            Option opt;
            opt.name = "hessian_approximation";
            opt.string = true;
            opt.text = "limited-memory";
            options.push_back(opt);
        }
        n = checked_size(mxGetNumberOfElements(x));
        require(n && !mxIsSparse(x), "x0 must be a nonempty dense vector");
        solution = vector_value(x, n, "x0");
        for (double v : solution)
            require(std::isfinite(v), "x0 must be finite");
        callback(funcs, "objective", true);
        callback(funcs, "gradient", true);
        has_iterfunc = callback(funcs, "iterfunc") != nullptr;
        auto lower = field(opts, "cl"), upper = field(opts, "cu");
        bool constrained = callback(funcs, "constraints") != nullptr;
        require((!constrained && !lower && !upper) || (lower && upper),
                "Supply both cl and cu for constraints");
        m = lower ? checked_size(mxGetNumberOfElements(lower)) : 0;
        require(!m || constrained, "Nonempty constraint bounds require a constraints callback");
        lb = option_vector(opts, "lb", n, -INFINITY);
        ub = option_vector(opts, "ub", n, INFINITY);
        cl = option_vector(opts, "cl", m, -INFINITY);
        cu = option_vector(opts, "cu", m, INFINITY);
        bounds(lb, ub, std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max());
        bounds(cl, cu, std::numeric_limits<double>::lowest(), std::numeric_limits<double>::max());
        zl = option_vector(opts, "zl", n, 1);
        zu = option_vector(opts, "zu", n, 1);
        lambda = option_vector(opts, "lambda", m, 0);
        constraints.assign(m, mxGetNaN());
        if (m) {
            callback(funcs, "jacobian", true);
            callback(funcs, "jacobianstructure", true);
            jac_.read(call("jacobianstructure").get(), m, n, false);
        }
        if (exact) {
            callback(funcs, "hessian", true);
            callback(funcs, "hessianstructure", true);
            hess_.read(call("hessianstructure").get(), n, n, true);
        }
        jr.resize(jac_.ir.size());
        jc.resize(jr.size());
        jac_.indices(jr.data(), jc.data());
        hr.resize(hess_.ir.size());
        hc.resize(hr.size());
        hess_.indices(hr.data(), hc.data());
        // The C interface requires at least one Jacobian slot when m > 0.
        if (m && jr.empty()) {
            jr.push_back(0);
            jc.push_back(0);
        }
    }

    bool eval(Eval op, const double* x, double sigma, const double* lam, double* out,
              const Iteration* it) override {
        if (op == Eval::iteration) {
            iterations = it->iter;
            if (print_level_ >= 3) {
                if (!iterations) mexPrintf(" iter       objective       inf_pr       inf_du\n");
                mexPrintf("%5d  %14.7g  %11.3g  %11.3g\n", iterations, it->objective, it->primal, it->dual);
            }
            if (!has_iterfunc) return true;
            const char* keys[] = {"alg_mod",  "inf_pr",   "inf_du",   "mu", "d_norm", "regularization_size",
                                  "alpha_du", "alpha_pr", "ls_trials"};
            const double values[] = {double(it->mode), it->primal,   it->dual,
                                     it->mu,           it->norm,     it->reg,
                                     it->alpha_du,     it->alpha_pr, double(it->trials)};
            Array data(mxCreateStructMatrix(1, 1, 9, keys));
            for (int i = 0; i < 9; ++i)
                mxSetFieldByNumber(data.get(), 0, i, mxCreateDoubleScalar(values[i]));
            if (!it->x.empty())
                mxSetFieldByNumber(data.get(), 0, mxAddField(data.get(), "x"),
                                   column(it->x.data(), n).release());
            if (!it->constraint_violation.empty())
                mxSetFieldByNumber(data.get(), 0, mxAddField(data.get(), "constraint_violation"),
                                   column(it->constraint_violation.data(), m).release());
            Array a = call("iterfunc", {scalar(iterations).get(), scalar(it->objective).get(), data.get()});
            require((mxIsLogical(a.get()) || real_numeric(a.get())) && mxGetNumberOfElements(a.get()) == 1,
                    "iterfunc must return a scalar continuation flag");
            return mxGetScalar(a.get()) != 0;
        }
        ++counts[static_cast<int>(op)];
        auto point = column(x, n);
        if (op == Eval::objective) {
            auto a = call("objective", {point.get()});
            require(real_numeric(a.get()) && mxGetNumberOfElements(a.get()) == 1,
                    "objective must return a real scalar");
            *out = mxGetScalar(a.get());
        } else if (op == Eval::gradient || op == Eval::constraints) {
            const char* key = op == Eval::gradient ? "gradient" : "constraints";
            auto v = vector_value(call(key, {point.get()}).get(), op == Eval::gradient ? n : m, key);
            std::copy(v.begin(), v.end(), out);
        } else if (op == Eval::jacobian) {
            if (jac_.ir.empty()) *out = 0;
            jac_.values(call("jacobian", {point.get()}).get(), out);
        } else {
            hess_.values(call("hessian", {point.get(), scalar(sigma).get(), column(lam, m).get()}).get(),
                         out);
        }
        return true;
    }

    void finish() const {
        if (print_level_) mexPrintf("EXIT: IPOPT status %d, objective %.12g\n", status, objective);
    }
    Array info(double seconds) const {
        const char* keys[] = {"status", "zl",        "zu",          "lambda", "iter",
                              "cpu",    "objective", "constraints", "eval"};
        Array result(mxCreateStructMatrix(1, 1, 9, keys));
        mxSetField(result.get(), 0, "status", mxCreateDoubleScalar(status));
        mxSetField(result.get(), 0, "zl", column(zl.data(), n).release());
        mxSetField(result.get(), 0, "zu", column(zu.data(), n).release());
        mxSetField(result.get(), 0, "lambda", column(lambda.data(), m).release());
        mxSetField(result.get(), 0, "iter", mxCreateDoubleScalar(iterations));
        mxSetField(result.get(), 0, "cpu", mxCreateDoubleScalar(seconds));
        mxSetField(result.get(), 0, "objective", mxCreateDoubleScalar(objective));
        mxSetField(result.get(), 0, "constraints", column(constraints.data(), m).release());
        const char* eval_keys[] = {"objective", "gradient", "constraints", "jacobian", "hessian"};
        Array eval(mxCreateStructMatrix(1, 1, 5, eval_keys));
        for (int i = 0; i < 5; ++i)
            mxSetFieldByNumber(eval.get(), 0, i, mxCreateDoubleScalar(counts[i]));
        mxSetField(result.get(), 0, "eval", eval.release());
        return result;
    }
};

void run(int nlhs, mxArray** out, int nrhs, const mxArray** in) {
    static const bool locked = [] {
        mexLock();
        return true;
    }();
    (void)locked;
    require(nrhs >= 2 && mxIsChar(in[0]), "Missing runtime library path");
    std::string path = string_value(in[0]);
#ifdef IPOPT_WORKER_CLIENT
    require(mxIsChar(in[1]), "Missing worker path");
    Worker worker(string_value(in[1]), path);
    Packet request;
#else
    // A successful load is pinned; a failed library selection can be retried.
    static std::map<std::string, std::unique_ptr<Library>> libraries;
    auto& runtime = libraries[path];
    if (!runtime) runtime.reset(new Library(path));
#endif
    if (nrhs >= 3 && mxIsChar(in[2])) {
        auto command = string_value(in[2]);
        if (nrhs == 3 && command == "version") {
#ifdef IPOPT_WORKER_CLIENT
            request.put(Message::version);
            auto response = worker.transact(request);
            std::string version;
            response.read(version);
#else
            std::string version = runtime->version();
#endif
            if (nlhs) out[0] = mxCreateString(version.c_str());
            return;
        }
#ifdef IPOPT_WORKER_CLIENT
        if (nrhs == 4 && command == "ipc_latency") {
            check_struct(in[3], "benchmark callbacks");
            Problem model(scalar(1).get(), in[3], nullptr);
            request.put(Message::ping);
            auto response = worker.transact(request, &model, &model);
            if (nlhs) out[0] = mxCreateDoubleScalar(response.get<double>());
            return;
        }
#endif
    }
    require((nrhs == 4 || nrhs == 5) && nlhs <= 2, "Expected [x, info] = ipopt(x0, funcs, options)");
    check_struct(in[3], "funcs");
    auto opts = nrhs == 5 ? in[4] : nullptr;
    if (opts) check_struct(opts, "options");
    Problem model(in[2], in[3], opts);
    auto start = std::chrono::steady_clock::now();
#ifdef IPOPT_WORKER_CLIENT
    request.put(Message::solve);
    problem(request, model, true);
    auto response = worker.transact(request, &model, &model);
    results(response, model, false);
#else
    optimize(*runtime, model, model);
#endif
    model.finish();
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    if (nlhs) out[0] = column(model.solution.data(), model.n).release();
    if (nlhs > 1) out[1] = model.info(elapsed.count()).release();
}
} // namespace

void mexFunction(int nlhs, mxArray** out, int nrhs, const mxArray** in) {
    try {
        run(nlhs, out, nrhs, in);
    } catch (const Error& e) {
        mexErrMsgIdAndTxt(e.id.c_str(), "%s", e.what());
    } catch (const std::exception& e) {
        mexErrMsgIdAndTxt("ipopt:error", "%s", e.what());
    }
}

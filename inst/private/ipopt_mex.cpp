// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "mex.h"
#include "IpoptConfig.h"
#include "IpIpoptApplication.hpp"
#include "IpTNLP.hpp"
#include "IpRegOptions.hpp"
#include "IpSolveStatistics.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace Ipopt;
using Vec = std::vector<Number>;
struct Destroy { void operator()(mxArray* p) const { mxDestroyArray(p); } };
using Array = std::unique_ptr<mxArray, Destroy>;

struct Error : std::runtime_error {
    const char* id;
    Error(const char* id_, const std::string& message) : std::runtime_error(message), id(id_) {}
};

// Keep one loader reference for the lifetime of the process. IPOPT's
// dependencies and our callback vtables can be needed during Octave teardown.
void pin_module(const void* address, const char* name) {
#ifdef _WIN32
    HMODULE module;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                           static_cast<LPCSTR>(address), &module)) return;
#else
    Dl_info info;
    if (dladdr(address, &info) && info.dli_fname) {
        int flags = RTLD_NOW;
#ifdef RTLD_NODELETE
        flags |= RTLD_NODELETE;
#endif
#ifdef RTLD_NOLOAD
        if (dlopen(info.dli_fname, flags | RTLD_NOLOAD)) return;
#endif
        if (dlopen(info.dli_fname, flags)) return;
    }
#endif
    throw Error("ipopt:pinModule", std::string("Could not pin ") + name);
}

#ifndef _WIN32
template<class Fn> Fn mpi_symbol(void* ipopt, const void* mpi_base, const char* name) {
    void* symbol = dlsym(ipopt, name);
    Dl_info info;
    if (!mpi_base || !symbol || !dladdr(symbol, &info) || info.dli_fbase != mpi_base)
        return nullptr;
    return reinterpret_cast<Fn>(symbol);
}

#ifdef __APPLE__
// Homebrew's sequential MUMPS 5.6.2 leaves its Fortran MPI calls to dyld's
// flat lookup. A sibling libmpiseq in IPOPT's dependencies does not bind them.
bool unbound_sequential_mumps(void* ipopt) {
    Dl_info mumps, seq;
    void* dmumps = dlsym(ipopt, "dmumps_c");
    void* bcast = dlsym(ipopt, "mpi_bcast_");
    if (!dmumps || !bcast || !dladdr(dmumps, &mumps) || !dladdr(bcast, &seq)) return false;
    const std::string path(seq.dli_fname);
    if (path.substr(path.find_last_of('/') + 1) != "libmpiseq.dylib") return false;

    void* handle = dlopen(mumps.dli_fname, RTLD_LAZY | RTLD_LOCAL | RTLD_NOLOAD);
    if (!handle) return true;
    bool unbound = dlsym(handle, "mpi_bcast_") != bcast;
    dlclose(handle);
    return unbound;
}
#endif

// The function-local instance lives until process exit. Its destructor runs
// before exit handlers installed by MPI_Init and while the MEX is still pinned.
class MpiSession {
    using State = int (*)(int*);
    using Init = int (*)(int*, char***);
    using Finalize = int (*)();
    State finalized_ = nullptr;
    Finalize owned_finalize_ = nullptr;

public:
#ifdef __APPLE__
    bool unbound_mumps = false;
#endif
    MpiSession() {
        // An ordinary library handle searches IPOPT and its transitive dependencies.
        // Octave itself can bring in an unrelated MPI through HDF5.
        Dl_info library;
        if (!dladdr(reinterpret_cast<const void*>(&IpoptApplicationFactory), &library) || !library.dli_fname)
            throw Error("ipopt:mpi", "Could not locate the loaded IPOPT library");
        void* ipopt = dlopen(library.dli_fname, RTLD_LAZY | RTLD_LOCAL | RTLD_NOLOAD);
        if (!ipopt) throw Error("ipopt:mpi", "Could not reopen the loaded IPOPT library");
#ifdef __APPLE__
        unbound_mumps = unbound_sequential_mumps(ipopt);
#endif

        // Real MPI exports the profiling interface. MUMPS's sequential stubs
        // can export MPI_Init too. Require all four functions in the PMPI_Init image.
        void* profile_init = dlsym(ipopt, "PMPI_Init");
        Dl_info provider;
        const void* base = profile_init && dladdr(profile_init, &provider) ? provider.dli_fbase : nullptr;
        auto init = mpi_symbol<Init>(ipopt, base, "MPI_Init");
        auto initialized = mpi_symbol<State>(ipopt, base, "MPI_Initialized");
        auto finalized = mpi_symbol<State>(ipopt, base, "MPI_Finalized");
        auto finalize = mpi_symbol<Finalize>(ipopt, base, "MPI_Finalize");
        dlclose(ipopt);  // pin_module retains the original reference.
        if (!init || !initialized || !finalized || !finalize) return;

        finalized_ = finalized;
        int active = 0;
        if (initialized(&active) != 0) throw Error("ipopt:mpi", "MPI_Initialized failed");
        if (active) return;  // The host owns MPI.

        int argc = 1;
        char program[] = "octave";
        char* arguments[] = {program, nullptr};
        char** argv = arguments;
        if (init(&argc, &argv) != 0) throw Error("ipopt:mpi", "MPI_Init failed");
        owned_finalize_ = finalize;
    }

    void check_active() const {
        int done = 0;
        if (finalized_ && (finalized_(&done) != 0 || done))
            throw Error("ipopt:mpi", "MPI is unavailable or has already been finalized");
    }

    ~MpiSession() {
        int done = 0;
        if (owned_finalize_ && finalized_ && finalized_(&done) == 0 && !done)
            owned_finalize_();
    }
};
#endif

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

class OctaveJournal : public Journal {
public:
    OctaveJournal() : Journal("console", J_ITERSUMMARY) {}
protected:
    void PrintImpl(EJournalCategory, EJournalLevel, const char* str) override {
        mexPrintf("%s", str);
    }
    void PrintfImpl(EJournalCategory, EJournalLevel, const char* fmt, va_list ap) override {
        va_list copy;
        va_copy(copy, ap);
        int n = std::vsnprintf(nullptr, 0, fmt, copy);
        va_end(copy);
        if (n < 0) return;
        std::vector<char> buf(static_cast<size_t>(n) + 1);
        std::vsnprintf(buf.data(), buf.size(), fmt, ap);
        mexPrintf("%s", buf.data());
    }
    void FlushBufferImpl() override { mexEvalString("fflush (stdout);"); }
};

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

void set_options(IpoptApplication& app, const mxArray* opts) {
    if (!opts) return;
    check_struct(opts, "options.ipopt");
    for (int i = 0; i < mxGetNumberOfFields(opts); ++i) {
        const char* key = mxGetFieldNameByNumber(opts, i);
        auto reg = app.RegOptions()->GetOption(key);
        if (!IsValid(reg)) throw Error("ipopt:invalidOption", std::string("Unknown IPOPT option: ") + key);
        auto a = field(opts, key);
        bool ok = false;
        if (reg->Type() == OT_String) {
            if (a && mxIsChar(a)) {
                std::string value = string_value(a);
                ok = reg->IsValidStringSetting(value) && app.Options()->SetStringValue(key, value);
            }
        } else if (real_numeric(a) && mxGetNumberOfElements(a) == 1) {
            double d = mxGetScalar(a);
            if (std::isfinite(d)) {
                if (reg->Type() == OT_Number)
                    ok = reg->IsValidNumberSetting(d) && app.Options()->SetNumericValue(key, d);
                else if (reg->Type() == OT_Integer && std::trunc(d) == d &&
                         d >= std::numeric_limits<Index>::min() &&
                         d < -static_cast<double>(std::numeric_limits<Index>::min())) {
                    Index integer = static_cast<Index>(d);
                    ok = reg->IsValidIntegerSetting(integer) && app.Options()->SetIntegerValue(key, integer);
                }
            }
        }
        if (!ok) throw Error("ipopt:invalidOption", std::string("Invalid type or value for IPOPT option: ") + key);
    }
}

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

class Problem : public TNLP {
    const mxArray* funcs_;
    Vec lb_, ub_, cl_, cu_;
    Pattern jac_, hess_;
    bool exact_;
    std::exception_ptr failure_;

    Array call(const char* key, std::initializer_list<mxArray*> args = {}) {
        std::vector<mxArray*> inputs{field(funcs_, key)};
        inputs.insert(inputs.end(), args);
        return invoke("feval", inputs, key);
    }

    // IPOPT versions differ in which exceptions cross OptimizeTNLP. Preserve
    // the first callback error and report it after the solver has unwound.
    template<class F> bool evaluate(F f) {
        if (failure_) return false;
        try { f(); return true; }
        catch (...) { failure_ = std::current_exception(); return false; }
    }

public:
    Index n, m, iterations = 0;
    Vec solution, zl, zu, lambda, constraints;
    Number objective = mxGetNaN();
    double counts[5] = {};

    Problem(const mxArray* x, const mxArray* funcs, const mxArray* opts,
            bool exact, Number minus_inf, Number plus_inf) : funcs_(funcs), exact_(exact) {
        n = checked_size(mxGetNumberOfElements(x));
        require(n && !mxIsSparse(x), "x0 must be a nonempty dense vector");
        solution = vector_value(x, n, "x0");
        for (double v : solution) require(std::isfinite(v), "x0 must be finite");
        callback(funcs, "objective", true);
        callback(funcs, "gradient", true);
        callback(funcs, "iterfunc");
        auto cl = field(opts, "cl"), cu = field(opts, "cu");
        bool constrained = callback(funcs, "constraints") != nullptr;
        require((!constrained && !cl && !cu) || (cl && cu), "Supply both cl and cu for constraints");
        m = cl ? checked_size(mxGetNumberOfElements(cl)) : 0;
        require(!m || constrained, "Nonempty constraint bounds require a constraints callback");
        lb_ = option_vector(opts, "lb", n, -INFINITY);
        ub_ = option_vector(opts, "ub", n, INFINITY);
        cl_ = option_vector(opts, "cl", m, -INFINITY);
        cu_ = option_vector(opts, "cu", m, INFINITY);
        bounds(lb_, ub_, minus_inf, plus_inf);
        bounds(cl_, cu_, minus_inf, plus_inf);
        zl = option_vector(opts, "zl", n, 1);
        zu = option_vector(opts, "zu", n, 1);
        lambda = option_vector(opts, "lambda", m, 0);
        constraints.assign(m, mxGetNaN());
        if (m) {
            callback(funcs, "jacobian", true);
            callback(funcs, "jacobianstructure", true);
            jac_.read(call("jacobianstructure").get(), m, n, false);
        }
        if (exact_) {
            callback(funcs, "hessian", true);
            callback(funcs, "hessianstructure", true);
            hess_.read(call("hessianstructure").get(), n, n, true);
        }
    }

    void check_callbacks() const { if (failure_) std::rethrow_exception(failure_); }

    bool get_nlp_info(Index& nx, Index& ng, Index& nj, Index& nh, IndexStyleEnum& style) override {
        nx = n; ng = m; nj = jac_.ir.size(); nh = hess_.ir.size(); style = C_STYLE;
        return true;
    }
    bool get_bounds_info(Index, Number* xl, Number* xu, Index, Number* gl, Number* gu) override {
        std::copy(lb_.begin(), lb_.end(), xl);
        std::copy(ub_.begin(), ub_.end(), xu);
        if (m) {
            std::copy(cl_.begin(), cl_.end(), gl);
            std::copy(cu_.begin(), cu_.end(), gu);
        }
        return true;
    }
    bool get_starting_point(Index, bool init_x, Number* x, bool init_z, Number* zlo, Number* zup,
                            Index, bool init_lambda, Number* lam) override {
        if (init_x) std::copy(solution.begin(), solution.end(), x);
        if (init_z) {
            std::copy(zl.begin(), zl.end(), zlo);
            std::copy(zu.begin(), zu.end(), zup);
        }
        if (init_lambda && m) std::copy(lambda.begin(), lambda.end(), lam);
        return true;
    }

    bool eval_f(Index, const Number* x, bool, Number& value) override {
        return evaluate([&] {
            ++counts[0];
            Array a = call("objective", {column(x,n).get()});
            require(real_numeric(a.get()) && mxGetNumberOfElements(a.get()) == 1,
                    "objective must return a real scalar");
            value = mxGetScalar(a.get());
        });
    }

    bool eval_grad_f(Index, const Number* x, bool, Number* df) override {
        return evaluate([&] {
            ++counts[1];
            Vec grad = vector_value(call("gradient", {column(x,n).get()}).get(), n, "gradient");
            std::copy(grad.begin(), grad.end(), df);
        });
    }

    bool eval_g(Index, const Number* x, bool, Index, Number* g) override {
        if (!m) return true;
        return evaluate([&] {
            ++counts[2];
            Vec v = vector_value(call("constraints", {column(x,n).get()}).get(), m, "constraints");
            std::copy(v.begin(), v.end(), g);
        });
    }

    bool eval_jac_g(Index, const Number* x, bool, Index, Index, Index* row, Index* col, Number* v) override {
        if (!v) { jac_.indices(row, col); return true; }
        if (!m) return true;
        return evaluate([&] {
            ++counts[3];
            jac_.values(call("jacobian", {column(x,n).get()}).get(), v);
        });
    }

    bool eval_h(Index, const Number* x, bool, Number sigma, Index, const Number* lam,
                bool, Index, Index* row, Index* col, Number* v) override {
        if (!exact_) return true;
        if (!v) { hess_.indices(row, col); return true; }
        return evaluate([&] {
            ++counts[4];
            hess_.values(call("hessian", {column(x,n).get(), scalar(sigma).get(),
                                          column(lam,m).get()}).get(), v);
        });
    }

    bool intermediate_callback(AlgorithmMode mode, Index iter, Number f, Number inf_pr, Number inf_du,
                               Number mu, Number d_norm, Number reg, Number alpha_du, Number alpha_pr,
                               Index trials, const IpoptData*, IpoptCalculatedQuantities*) override {
        iterations = iter;
        if (!callback(funcs_, "iterfunc")) return !failure_;
        bool proceed = false;
        return evaluate([&] {
            const char* keys[] = {"alg_mod","inf_pr","inf_du","mu","d_norm","regularization_size",
                                  "alpha_du","alpha_pr","ls_trials"};
            const double values[] = {double(mode),inf_pr,inf_du,mu,d_norm,reg,alpha_du,alpha_pr,double(trials)};
            Array data(mxCreateStructMatrix(1,1,9,keys));
            for (int i=0; i<9; ++i) mxSetFieldByNumber(data.get(),0,i,mxCreateDoubleScalar(values[i]));
            Array a = call("iterfunc", {scalar(iter).get(), scalar(f).get(), data.get()});
            require((mxIsLogical(a.get()) || real_numeric(a.get())) && mxGetNumberOfElements(a.get()) == 1,
                    "iterfunc must return a scalar continuation flag");
            proceed = mxGetScalar(a.get()) != 0;
        }) && proceed;
    }

    void finalize_solution(SolverReturn, Index, const Number* x, const Number* lo, const Number* hi,
                           Index, const Number* g, const Number* lam, Number obj,
                           const IpoptData*, IpoptCalculatedQuantities*) override {
        if (x) solution.assign(x, x+n);
        if (lo) zl.assign(lo, lo+n);
        if (hi) zu.assign(hi, hi+n);
        if (m && lam) lambda.assign(lam, lam+m);
        if (m && g) constraints.assign(g, g+m);
        objective = obj;
    }

    Array info(ApplicationReturnStatus status, double seconds) const {
        const char* keys[] = {"status","zl","zu","lambda","iter","cpu","objective","constraints","eval"};
        Array result(mxCreateStructMatrix(1,1,9,keys));
        mxSetField(result.get(),0,"status",mxCreateDoubleScalar(status));
        mxSetField(result.get(),0,"zl",column(zl.data(),n).release());
        mxSetField(result.get(),0,"zu",column(zu.data(),n).release());
        mxSetField(result.get(),0,"lambda",column(lambda.data(),m).release());
        mxSetField(result.get(),0,"iter",mxCreateDoubleScalar(iterations));
        mxSetField(result.get(),0,"cpu",mxCreateDoubleScalar(seconds));
        mxSetField(result.get(),0,"objective",mxCreateDoubleScalar(objective));
        mxSetField(result.get(),0,"constraints",column(constraints.data(),m).release());
        const char* eval_keys[] = {"objective","gradient","constraints","jacobian","hessian"};
        Array eval(mxCreateStructMatrix(1,1,5,eval_keys));
        for (int i=0; i<5; ++i) mxSetFieldByNumber(eval.get(),0,i,mxCreateDoubleScalar(counts[i]));
        mxSetField(result.get(),0,"eval",eval.release());
        return result;
    }
};

void run(int nlhs, mxArray** out, int nrhs, const mxArray** in) {
    static const bool pinned = [] {
        pin_module(reinterpret_cast<const void*>(&IpoptApplicationFactory), "libipopt");
        pin_module(reinterpret_cast<const void*>(&mexFunction), "the IPOPT MEX");
        mexLock();
        return true;
    }();
    (void)pinned;

    if (nrhs == 1 && mxIsChar(in[0]) && string_value(in[0]) == "version") {
        require(nlhs <= 1, "The version query returns one string");
        if (nlhs) out[0] = mxCreateString(IPOPT_VERSION);
        return;
    }
    require((nrhs == 2 || nrhs == 3) && nlhs <= 2, "Expected [x, info] = ipopt(x0, funcs, options)");
    check_struct(in[1], "funcs");
    auto opts = nrhs == 3 ? in[2] : nullptr;
    if (opts) check_struct(opts, "options");
#ifndef _WIN32
    static const MpiSession mpi;
    mpi.check_active();
#endif
    SmartPtr<IpoptApplication> app = IpoptApplicationFactory();
    app->Jnlst()->DeleteAllJournals();
    app->Jnlst()->AddJournal(new OctaveJournal());
    auto native = field(opts, "ipopt");
    set_options(*app, native);
    if (!field(native, "hessian_approximation") && !callback(in[1], "hessian"))
        app->Options()->SetStringValue("hessian_approximation", "limited-memory");

    Index print_level;
    app->Options()->GetIntegerValue("print_level", print_level, "");
    if (print_level == 0) app->Options()->SetStringValue("sb", "yes");

    // Read an options file only when the caller selected one.
    auto status = field(native, "option_file_name") ? app->Initialize() : app->Initialize(std::string());
    if (status != Solve_Succeeded) throw Error("ipopt:initialize", "IPOPT initialization failed, status " +
                                              std::to_string(status));
#ifdef __APPLE__
    if (mpi.unbound_mumps) {
        std::string solver, detector;
        app->Options()->GetStringValue("linear_solver", solver, "");
        app->Options()->GetStringValue("dependency_detector", detector, "");
        if (solver == "mumps" || detector == "mumps")
            throw Error("ipopt:mumpsLinkage", "This sequential MUMPS build leaves its MPI calls unbound. "
                        "Rebuild the MEX with ipopt_build(prefix) against a correctly linked IPOPT/MUMPS "
                        "installation (see the macOS instructions in README.md), then restart Octave.");
    }
#endif
    Number lower, upper;
    std::string approximation;
    app->Options()->GetNumericValue("nlp_lower_bound_inf", lower, "");
    app->Options()->GetNumericValue("nlp_upper_bound_inf", upper, "");
    app->Options()->GetStringValue("hessian_approximation", approximation, "");
    SmartPtr<Problem> problem = new Problem(in[0], in[1], opts, approximation != "limited-memory", lower, upper);
    auto start = std::chrono::steady_clock::now();
    status = app->OptimizeTNLP(problem);
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    problem->check_callbacks();
    if (IsValid(app->Statistics())) problem->iterations = app->Statistics()->IterationCount();
    if (nlhs) out[0] = column(problem->solution.data(), problem->n).release();
    if (nlhs > 1) out[1] = problem->info(status, elapsed.count()).release();
}
} // namespace

void mexFunction(int nlhs, mxArray** out, int nrhs, const mxArray** in) {
    try { run(nlhs, out, nrhs, in); }
    catch (const Error& e) { mexErrMsgIdAndTxt(e.id, "%s", e.what()); }
    catch (const Ipopt::IpoptException& e) { mexErrMsgIdAndTxt("ipopt:solver", "%s", e.Message().c_str()); }
    catch (const std::exception& e) { mexErrMsgIdAndTxt("ipopt:error", "%s", e.what()); }
}

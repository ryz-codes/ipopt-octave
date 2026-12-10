// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
#pragma once
#include "solver.hpp"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace bridge {
class Library {
#ifdef _WIN32
    HMODULE lib_;
#else
    void* lib_;
    using State = int (*)(int*);
    State finalized_ = nullptr;
    int (*finalize_)() = nullptr;
#endif
public:
    explicit Library(const std::string& path) {
#ifdef _WIN32
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path.c_str(), -1, nullptr, 0);
        std::vector<wchar_t> wide(n);
        if (!n || !MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), n))
            throw Error("ipopt:library", "Invalid UTF-8 DLL path");
        // Use the DLL's own directory for its MSVC/Fortran runtime dependencies.
        DWORD flags = path.find_first_of("/\\") == std::string::npos ? 0 : LOAD_WITH_ALTERED_SEARCH_PATH;
        lib_ = LoadLibraryExW(wide.data(), nullptr, flags);
        if (!lib_) throw Error("ipopt:library", "Cannot load " + path + " (Windows error " + std::to_string(GetLastError()) + ")");
#else
#ifdef __APPLE__
        // Only the standalone worker uses this loader on macOS. Make the
        // bottle's sibling libraries visible to its flat Fortran imports.
        int flags = RTLD_LAZY | RTLD_GLOBAL;
#else
        int flags = RTLD_NOW | RTLD_LOCAL;
#endif
        lib_ = dlopen(path.c_str(), flags);
        if (!lib_) throw Error("ipopt:library", dlerror());
#endif
    }
    Library(const Library&) = delete;
    template<class T> T symbol(const char* name, bool required = true) const {
#ifdef _WIN32
        auto raw = GetProcAddress(lib_, name);
#else
        auto raw = dlsym(lib_, name);
#endif
        T result;
        static_assert(sizeof(result) == sizeof(raw), "Unsupported function pointer ABI");
        std::memcpy(&result, &raw, sizeof(result));
        if (!result && required) throw Error("ipopt:library", std::string("Missing IPOPT export ") + name);
        return result;
    }
    std::string version() const {
        auto version = symbol<void(*)(int*,int*,int*)>("GetIpoptVersion", false);
        if (!version) return modern() ? "3.14 (before 3.14.18)" : "3.x (legacy C interface)";
        int a,b,c;
        version(&a,&b,&c);
        return std::to_string(a)+"."+std::to_string(b)+"."+std::to_string(c);
    }
    bool modern() const { return symbol<void*>("GetIpoptCurrentIterate", false) != nullptr; }
    void prepare() {
#ifndef _WIN32
        void* profile = symbol<void*>("PMPI_Init", false);
        if (!profile) return;
        Dl_info provider;
        if (!dladdr(profile, &provider)) return;
        // The sequential stubs also export some MPI_* names.
        for (auto name : {"MPI_Init","MPI_Initialized","MPI_Finalized","MPI_Finalize"}) {
            Dl_info origin;
            auto ptr = symbol<void*>(name, false);
            if (!ptr || !dladdr(ptr, &origin) || origin.dli_fbase != provider.dli_fbase) return;
        }
        int done = 0, active = 0;
        finalized_ = symbol<State>("MPI_Finalized");
        if (finalized_(&done) || done || symbol<State>("MPI_Initialized")(&active))
            throw Error("ipopt:mpi", "Solver MPI is unavailable or finalized");
        if (!active) {
            int argc = 1;
            char program[] = "ipopt-octave";
            char* args[] = {program, nullptr};
            char** argv = args;
            if (symbol<int(*)(int*,char***)>("MPI_Init")(&argc,&argv)) throw Error("ipopt:mpi","MPI_Init failed");
            finalize_ = symbol<int(*)()>("MPI_Finalize");
        }
#endif
    }
    ~Library() {
#ifndef _WIN32
        int done = 0;
        if (finalize_ && finalized_(&done) == 0 && !done) finalize_();
#endif
        // Keep the loader reference until process exit (Fortran runtime teardown).
    }
};

// IpStdCInterface.h used int for Bool up to 3.13 and C bool from 3.14.
// Select matching callback and option setter signatures before making any calls.
template<class B> class Native {
    using P = void*;
    using F = B(*)(int,double*,B,double*,void*);
    using G = B(*)(int,double*,B,int,double*,void*);
    using J = B(*)(int,double*,B,int,int,int*,int*,double*,void*);
    using H = B(*)(int,double*,B,double,int,double*,B,int,int*,int*,double*,void*);
    using I = B(*)(int,int,double,double,double,double,double,double,double,double,int,void*);
    Job& job;
    Callbacks& callbacks;
    std::exception_ptr failure;

    B call(Eval op, double* x, double* out, double sigma = 0, double* lam = nullptr, const Iteration* it = nullptr) {
        try { return !failure && callbacks.eval(op,x,sigma,lam,out,it); }
        catch (...) { failure = std::current_exception(); return false; }
    }
    static Native& self(void* p) { return *static_cast<Native*>(p); }
    static B f(int,double* x,B,double* v,void* p) { return self(p).call(Eval::objective,x,v); }
    static B grad(int,double* x,B,double* v,void* p) { return self(p).call(Eval::gradient,x,v); }
    static B g(int,double* x,B,int m,double* v,void* p) { return !m || self(p).call(Eval::constraints,x,v); }
    static B jac(int,double* x,B,int,int nz,int* r,int* c,double* v,void* p) {
        auto& s = self(p);
        if (!nz) return true;
        if (v) return s.call(Eval::jacobian,x,v);
        std::copy(s.job.jr.begin(),s.job.jr.end(),r);
        std::copy(s.job.jc.begin(),s.job.jc.end(),c);
        return true;
    }
    static B hess(int,double* x,B,double sigma,int,double* lam,B,int nz,int* r,int* c,double* v,void* p) {
        auto& s = self(p);
        if (!nz) return true;
        if (v) return s.call(Eval::hessian,x,v,sigma,lam);
        std::copy(s.job.hr.begin(),s.job.hr.end(),r);
        std::copy(s.job.hc.begin(),s.job.hc.end(),c);
        return true;
    }
    static B intermediate(int mode,int iter,double f,double pr,double du,double mu,double norm,
                          double reg,double ad,double ap,int trials,void* p) {
        Iteration it{mode,iter,trials,f,pr,du,mu,norm,reg,ad,ap};
        return self(p).call(Eval::iteration,nullptr,nullptr,0,nullptr,&it);
    }
public:
    Native(Job& j, Callbacks& cb) : job(j), callbacks(cb) {}
    void solve(Library& lib) {
        auto create = lib.symbol<P(*)(int,double*,double*,int,double*,double*,int,int,int,F,G,F,J,H)>("CreateIpoptProblem");
        auto free = lib.symbol<void(*)(P)>("FreeIpoptProblem");
        auto str = lib.symbol<B(*)(P,char*,char*)>("AddIpoptStrOption");
        auto num = lib.symbol<B(*)(P,char*,double)>("AddIpoptNumOption");
        auto integer = lib.symbol<B(*)(P,char*,int)>("AddIpoptIntOption");
        auto set_cb = lib.symbol<B(*)(P,I)>("SetIntermediateCallback");
        auto solve = lib.symbol<int(*)(P,double*,double*,double*,double*,double*,double*,void*)>("IpoptSolve");
        P p = create(job.solution.size(),job.lb.data(),job.ub.data(),job.cl.size(),job.cl.data(),job.cu.data(),
                     job.jr.size(),job.hr.size(),0,f,g,grad,jac,hess);
        if (!p) throw Error("ipopt:initialize","CreateIpoptProblem rejected the problem dimensions");
        std::unique_ptr<void,decltype(free)> release(p,free);
        char file[] = "option_file_name", empty[] = "", level[] = "print_level", sb[] = "sb", yes[] = "yes";
        str(p,file,empty);
        for (auto& opt : job.options) {
            char* key = const_cast<char*>(opt.name.c_str());
            bool ok;
            if (opt.string) ok = str(p,key,const_cast<char*>(opt.text.c_str()));
            else {
                double d = opt.number;
                ok = std::trunc(d) == d && d >= std::numeric_limits<int>::min() && d <= std::numeric_limits<int>::max()
                     && integer(p,key,static_cast<int>(d));
                if (!ok) ok = num(p,key,d);
            }
            if (!ok) throw Error("ipopt:invalidOption","Invalid IPOPT option or value: " + opt.name);
        }
        integer(p,level,0);
        str(p,sb,yes);
        if (!set_cb(p,intermediate)) throw Error("ipopt:initialize","Cannot install iteration callback");
        job.status = solve(p,job.solution.data(),job.constraints.data(),&job.objective,job.lambda.data(),
                           job.zl.data(),job.zu.data(),this);
        if (failure) std::rethrow_exception(failure);
    }
};
inline void optimize(Library& lib, Job& job, Callbacks& cb) {
    lib.prepare();
    if (lib.modern()) Native<bool>(job,cb).solve(lib);
    else Native<int>(job,cb).solve(lib);
}
}

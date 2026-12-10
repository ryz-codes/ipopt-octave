// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
#include "ipopt_c.hpp"
#include "worker_protocol.hpp"
#include <chrono>

using namespace bridge;
namespace {
struct RemoteCallbacks : Callbacks {
    const Job& job;
    explicit RemoteCallbacks(const Job& j) : job(j) {}
    bool eval(Eval op, const double* x, double sigma, const double* lam, double* out,
              const Iteration* it) override {
        Packet p;
        p.put(Message::callback);
        p.put(op);
        if (it) {
            p.put(static_cast<const Metrics&>(*it));
            p.write(it->x);
            p.write(it->constraint_violation);
        } else {
            p.put(x, job.solution.size() * sizeof(double));
            if (op == Eval::hessian) {
                p.put(sigma);
                p.put(lam, job.cl.size() * sizeof(double));
            }
        }
        send_packet(0, p);
        auto reply = receive(0);
        if (reply.get<Message>() != Message::reply) throw Error("ipopt:worker", "Expected callback reply");
        bool proceed = reply.get<bool>();
        reply.take(out, output_size(job, op) * sizeof(double));
        return proceed;
    }
};
} // namespace
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    Packet reply;
    try {
        Library lib(argv[1]);
#ifdef __APPLE__
        // A user-injected MPI could still contaminate a newly exec'd process.
        auto stub = lib.symbol<void*>("mpi_bcast_", false);
        Dl_info owner;
        if (stub && dladdr(stub, &owner) && std::strstr(owner.dli_fname, "/libmpiseq.") &&
            dlsym(RTLD_DEFAULT, "mpi_bcast_") != stub)
            throw Error("ipopt:mumpsLinkage",
                        "Another MPI provider precedes sequential MUMPS in the worker");
#endif
        auto request = receive(0);
        auto op = request.get<Message>();
        reply.put(Message::result);
        if (op == Message::version)
            reply.write(lib.version());
        else if (op == Message::ping) {
            Job scalar_job;
            scalar_job.solution = {1.0};
            RemoteCallbacks cb(scalar_job);
            double output = 0;
            const int samples = 1000;
            cb.eval(Eval::objective, scalar_job.solution.data(), 0, nullptr, &output, nullptr);
            auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < samples; ++i)
                cb.eval(Eval::objective, scalar_job.solution.data(), 0, nullptr, &output, nullptr);
            std::chrono::duration<double, std::micro> elapsed = std::chrono::steady_clock::now() - start;
            reply.put(elapsed.count() / samples);
        } else if (op == Message::solve) {
            Job job;
            problem(request, job, false);
            RemoteCallbacks remote(job);
            optimize(lib, job, remote);
            results(reply, job, true);
        } else
            throw Error("ipopt:worker", "Unknown solver request");
    } catch (const std::exception& e) {
        reply = Packet();
        reply.put(Message::error);
        auto err = dynamic_cast<const Error*>(&e);
        reply.write(err ? err->id : std::string("ipopt:worker"));
        reply.write(std::string(e.what()));
    }
    try {
        send_packet(0, reply);
    } catch (...) {
        return 1;
    }
}

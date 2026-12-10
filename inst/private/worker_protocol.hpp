// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
#pragma once
#include "solver.hpp"
#include <cerrno>
#include <cstdint>
#include <type_traits>
#include <sys/socket.h>
#include <unistd.h>

namespace bridge {
enum class Message { version, solve, result, callback, reply, error, ping };
struct Packet {
    std::vector<char> data;
    size_t pos = 0;
    void put(const void* p, size_t n) {
        if (n) data.insert(data.end(), static_cast<const char*>(p), static_cast<const char*>(p) + n);
    }
    template <class T> void put(T value) {
        static_assert(std::is_trivially_copyable<T>::value, "Only plain values cross the socket");
        put(&value, sizeof(value));
    }
    void take(void* p, size_t n) {
        if (n > data.size() - pos) throw Error("ipopt:worker", "Incomplete worker message");
        if (n) std::memcpy(p, data.data() + pos, n);
        pos += n;
    }
    template <class T> T get() {
        T v;
        take(&v, sizeof(v));
        return v;
    }
    template <class V> void write(const V& v) {
        put<uint64_t>(v.size());
        put(v.data(), v.size() * sizeof(typename V::value_type));
    }
    template <class V> void read(V& v) {
        auto n = get<uint64_t>();
        if (n > (data.size() - pos) / sizeof(typename V::value_type))
            throw Error("ipopt:worker", "Invalid array length");
        v.resize(n);
        if (n) take(&v[0], n * sizeof(typename V::value_type));
    }
};
inline void transfer(int fd, void* p, size_t n, bool sending) {
    auto bytes = static_cast<char*>(p);
    while (n) {
#ifdef MSG_NOSIGNAL
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0; // macOS sets SO_NOSIGPIPE on both endpoints.
#endif
        ssize_t count = sending ? send(fd, bytes, n, flags) : recv(fd, bytes, n, 0);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0)
            throw Error(
                "ipopt:mumpsLinkage",
                "Solver worker disconnected. Check the IPOPT library and its MUMPS/MPI dependencies.");
        bytes += count;
        n -= count;
    }
}
inline void send_packet(int fd, Packet& p) {
    uint64_t size = p.data.size();
    transfer(fd, &size, sizeof(size), true);
    transfer(fd, p.data.data(), size, true);
}
inline Packet receive(int fd) {
    uint64_t size;
    transfer(fd, &size, sizeof(size), false);
    Packet p;
    if (size > p.data.max_size()) throw Error("ipopt:worker", "Invalid worker frame");
    p.data.resize(size);
    transfer(fd, p.data.data(), size, false);
    return p;
}
inline void results(Packet& p, Job& j, bool write) {
    for (auto v : {&j.solution, &j.zl, &j.zu, &j.lambda, &j.constraints}) {
        if (write)
            p.write(*v);
        else
            p.read(*v);
    }
    if (write) {
        p.put(j.objective);
        p.put(j.status);
    } else {
        j.objective = p.get<double>();
        j.status = p.get<int>();
    }
}
inline void problem(Packet& p, Job& j, bool write) {
    results(p, j, write);
    if (write)
        p.put(j.has_iterfunc);
    else
        j.has_iterfunc = p.get<bool>();
    for (auto v : {&j.lb, &j.ub, &j.cl, &j.cu}) {
        if (write)
            p.write(*v);
        else
            p.read(*v);
    }
    for (auto v : {&j.jr, &j.jc, &j.hr, &j.hc}) {
        if (write)
            p.write(*v);
        else
            p.read(*v);
    }
    if (write)
        p.put<uint32_t>(j.options.size());
    else
        j.options.resize(p.get<uint32_t>());
    for (auto& o : j.options) {
        if (write) {
            p.write(o.name);
            p.write(o.text);
            p.put(o.number);
            p.put(o.string);
        } else {
            p.read(o.name);
            p.read(o.text);
            o.number = p.get<double>();
            o.string = p.get<bool>();
        }
    }
}
inline size_t output_size(const Job& j, Eval op) {
    switch (op) {
    case Eval::objective:
        return 1;
    case Eval::gradient:
        return j.solution.size();
    case Eval::constraints:
        return j.cl.size();
    case Eval::jacobian:
        return j.jr.size();
    case Eval::hessian:
        return j.hr.size();
    case Eval::iteration:
        return 0;
    }
    throw Error("ipopt:worker", "Invalid callback number");
}
} // namespace bridge

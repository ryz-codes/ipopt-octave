// Copyright (c) 2026, Richard Y. Zhang
// SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
#pragma once
#include "worker_protocol.hpp"
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <chrono>
#ifdef __APPLE__
#include <crt_externs.h>
#else
extern char** environ;
#endif

namespace bridge {
class Worker {
    int socket_ = -1;
    pid_t pid_ = -1;
public:
    Worker(const std::string& exe,const std::string& lib) {
        int fd[2];
        if (socketpair(AF_UNIX,SOCK_STREAM,0,fd)) throw Error("ipopt:worker","Cannot create solver socket");
        for (int s : fd) {
            fcntl(s,F_SETFD,FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
            int yes=1;
            setsockopt(s,SOL_SOCKET,SO_NOSIGPIPE,&yes,sizeof(yes));
#endif
        }
        posix_spawn_file_actions_t actions;
        int rc = posix_spawn_file_actions_init(&actions);
        if (!rc) {
            rc = posix_spawn_file_actions_adddup2(&actions,fd[1],STDIN_FILENO);
            char* args[] = {const_cast<char*>(exe.c_str()),const_cast<char*>(lib.c_str()),nullptr};
#ifdef __APPLE__
            char** environment = *_NSGetEnviron();
#else
            char** environment = environ;
#endif
            if (!rc) rc = posix_spawn(&pid_,exe.c_str(),&actions,nullptr,args,environment);
            posix_spawn_file_actions_destroy(&actions);
        }
        close(fd[1]);
        if (rc) { close(fd[0]); throw Error("ipopt:worker","Cannot start " + exe + ": " + std::strerror(rc)); }
        socket_ = fd[0];
    }
    ~Worker() {
        close(socket_);
        if (pid_ > 0) {
            kill(pid_,SIGKILL); // callback threw or user interrupted
            while (waitpid(pid_,nullptr,0) < 0 && errno == EINTR) {}
        }
    }
    Packet transact(Packet& request, Job* job=nullptr, Callbacks* cb=nullptr, int pings=0, double* latency=nullptr) {
        send_packet(socket_,request);
        // Warm the process before timing the empty request/reply exchanges.
        for (int i=0;i<pings;++i) {
            auto echo=receive(socket_);
            if (echo.get<Message>() != Message::result) throw Error("ipopt:worker","Worker ping failed");
            auto start=std::chrono::steady_clock::now();
            send_packet(socket_,request);
            if (i==0 && latency) *latency=std::chrono::duration<double>(start.time_since_epoch()).count();
        }
        for (;;) {
            auto p = receive(socket_);
            Message message = p.get<Message>();
            if (message == Message::callback && cb && job) {
                Eval op = p.get<Eval>();
                Vec x, lam, out(output_size(*job,op));
                double sigma=0;
                Iteration it{};
                if (op == Eval::iteration) it=p.get<Iteration>();
                else {
                    x.resize(job->solution.size()); p.take(x.data(),x.size()*sizeof(double));
                    if (op == Eval::hessian) {
                        sigma=p.get<double>(); lam.resize(job->cl.size()); p.take(lam.data(),lam.size()*sizeof(double));
                    }
                }
                bool proceed=cb->eval(op,x.data(),sigma,lam.data(),out.data(),op==Eval::iteration ? &it : nullptr);
                Packet reply; reply.put(Message::reply); reply.put(proceed); reply.put(out.data(),out.size()*sizeof(double));
                send_packet(socket_,reply);
                continue;
            }
            if (latency && pings) *latency = 1e6*(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count()-*latency)/pings;
            int status=0;
            pid_t waited;
            do { waited=waitpid(pid_,&status,0); } while (waited<0 && errno==EINTR);
            pid_=-1;
            if (message==Message::error) {
                std::string id,why; p.read(id); p.read(why); throw Error(id,why);
            }
            if (message!=Message::result || waited<0 || !WIFEXITED(status) || WEXITSTATUS(status))
                throw Error("ipopt:mumpsLinkage","IPOPT worker exited abnormally");
            return p;
        }
    }
};
}

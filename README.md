# IPOPT for GNU Octave

[![CI](https://github.com/ryz-codes/ipopt-octave/actions/workflows/ci.yml/badge.svg)](https://github.com/ryz-codes/ipopt-octave/actions/workflows/ci.yml)
[![EPL-2.0 OR GPL-3.0-or-later](https://img.shields.io/badge/license-EPL--2.0%20OR%20GPL--3.0--or--later-blue.svg)](COPYING)

Solve smooth nonlinear programs in GNU Octave with COIN-OR IPOPT. The interface
accepts MATLAB-style callbacks, including those used by YALMIP. For example,
the closest point to `[3; 4]` in the unit disk is `[0.6; 0.8]`.

```octave
f.objective = @(x) sum ((x - [3; 4]).^2);
f.gradient = @(x) 2 * (x - [3; 4]);
f.constraints = @(x) x' * x;
f.jacobian = @(x) 2 * x';
f.jacobianstructure = @() [1 1];
o.cl = -inf;
o.cu = 1;
o.ipopt.print_level = 0;
[x, info] = ipopt ([0; 0], f, o);
```

## Install

Download the binary package for your platform. [Release downloads](https://github.com/ryz-codes/ipopt-octave/releases)
The package contains the Octave MEX. Install a double-precision IPOPT
shared library with 32-bit indices and its solver dependencies.

| Platform | IPOPT runtime | Package suffix |
|---|---|---|
| Linux x86_64 | `sudo apt install octave coinor-libipopt-dev`, or install Octave with the runtime package providing `libipopt.so.3` or `libipopt.so.1` | `linux-x86_64.tar.gz` |
| macOS Apple Silicon (deployment target 14.0) | `brew install octave ipopt` | `macos-arm64.tar.gz` |
| Windows x86_64 | Extract the official `Ipopt-*-win64-msvs*-md.zip`. Set `IPOPT_DIR` to the extracted directory containing `bin`. CI uses 64-bit MSYS2 UCRT64 Octave. [IPOPT ZIP downloads](https://github.com/coin-or/Ipopt/releases) | `windows-x86_64.tar.gz` |
| conda-forge on Linux x86_64 | `conda create -n solver -c conda-forge octave ipopt`, then `conda activate solver` and start Octave. | `linux-x86_64.tar.gz` |

In Octave, substitute the downloaded archive's filename for the example below.

```octave
pkg install ipopt-0.2.0-linux-x86_64.tar.gz
pkg load ipopt
ipopt ('version')
ipopt_test ()       % expect 0 failures
```

Restart Octave after upgrading a package already used in the current session.
The Linux x86_64 archive requires glibc 2.34 or newer and a C++ runtime
providing `GLIBCXX_3.4.29`. macOS CI runs on macOS 15 and macOS Latest.

Set `IPOPT_LIBRARY` to the full path of the shared library to select a source
build or a particular installation. It takes precedence over `IPOPT_DIR`,
`IPOPT_HOME`, the active conda environment and system locations. Keep the
Windows DLLs together in the extracted `bin` directory.
IPOPT 3.14.18 and later report their exact version. Older libraries report
the C interface generation. Custom IPOPT builds using single precision or
64-bit IPOPT indices have a different C ABI.

The release archive requires no compiler or IPOPT headers. For a source
checkout or another architecture, add `inst/` to the Octave path and run
`ipopt_build ()` once with Octave's development tools and a C++ compiler.
The source build also loads IPOPT at runtime.

On macOS, the package starts a native solver worker for each solve. It loads
Homebrew's IPOPT and sequential MUMPS together. Octave evaluates callbacks
and exchanges vectors with the worker over a local socket. This keeps
Octave's OpenMPI and MUMPS's sequential MPI in separate processes. Linux
and Windows call IPOPT in process. Iteration summaries go through the Octave
console and respect `options.ipopt.print_level`.

## Callbacks and results

`[x, info] = ipopt(x0, funcs, options)` minimizes `objective(x)` subject to
`lb <= x <= ub` and `cl <= constraints(x) <= cu`. Supply a finite starting
vector and an objective gradient. Omitted variable bounds default to infinity
on the corresponding side. When supplying constraint callbacks, provide both
constraint bound vectors. Equal bounds specify an equality.

Jacobians have one row per constraint. Structure callbacks declare all possible
nonzeros, including entries that vanish at the starting point. Sparse numerical
callbacks may drop zeros. For exact second derivatives, supply
`hessian(x, sigma, lambda)` and `hessianstructure()`. The Hessian is the lower
triangle of the second derivative of `sigma*objective(x) + lambda'*constraints(x)`.
A symmetric Hessian also works. Omitting the Hessian selects limited memory
unless the caller explicitly requests exact derivatives.

Set solver parameters in `options.ipopt`. Set `warm_start_init_point` there to
`'yes'` to supply initial duals in `options.zl`, `options.zu` and
`options.lambda`. Missing bound multipliers start at one and missing constraint
multipliers at zero. To stop early, return false from `iterfunc(iter,fval,data)`.
Both `ipopt` and `ipopt_auxdata` pass `options.auxdata` as the last callback
argument. Structure callbacks may take zero arguments or accept the data.

`info.status` is IPOPT's application return code. Common values are 0 for
success, 1 for acceptable accuracy, 2 for local infeasibility, 5 for a
callback stop and −1 for the iteration limit. The result includes final
objective and constraint values, multipliers, iteration and evaluation counts,
and elapsed wall time in seconds (`info.cpu`). With Jacobian `J`, the
stationarity residual is `gradient(x) + J'*info.lambda - info.zl + info.zu`.
See `help ipopt` for callback signatures.

## YALMIP and testing

With YALMIP and this package on the Octave path:

```octave
x = sdpvar (2,1);
d = optimize ([x'*x <= 1], -x(1), sdpsettings ('solver','ipopt','verbose',0));
assert (d.problem == 0);
value (x)           % approximately [1; 0]
```

`ipopt_test()` checks primal and dual solutions, HS071 with both Hessian modes,
sparse derivatives that drop structural zeros, dense callbacks, warm starts,
user stops, error handling and console output. It also runs the QCQP above
when YALMIP is on the path. CI runs the solver suite and checks MEX reuse in
a fresh Octave process on Linux, macOS and Windows.

## License

Copyright (c) 2026, Richard Y. Zhang. Distributed under
**EPL-2.0 OR GPL-3.0-or-later**. The license text and Secondary License
notice are in [COPYING](COPYING).

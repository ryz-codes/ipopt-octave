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

Use GNU Octave 6 or later with its development files, a C++11 compiler for
`mkoctfile`, and a double-precision IPOPT development installation with a
linear solver such as MUMPS.

| Platform | Build dependencies |
|---|---|
| Debian / Ubuntu | `octave octave-dev coinor-libipopt-dev pkg-config` |
| macOS with Homebrew | `brew install octave gcc openblas pkgconf`, then build the solver as shown below. |
| Windows | Octave, IPOPT and its linear solver built for the same MinGW toolchain. The Windows CI workflow builds IPOPT and sequential MUMPS under MSYS2. |

From a checkout on macOS, the following commands build IPOPT with sequential
MUMPS in a private prefix and select it for Octave. Homebrew's IPOPT 3.14.20
bottle leaves Fortran MPI calls in MUMPS unresolved. Homebrew Octave also
loads OpenMPI through ARPACK, which gives those calls incompatible handles.

```sh
export IPOPT_DIR="$HOME/.local/ipopt-octave"
bash ci/build-macos-ipopt.sh "$IPOPT_DIR"
octave-cli
```

If a MEX was previously built against the bottle, run
`ipopt_build (getenv ("IPOPT_DIR"))` in a fresh Octave session with the
package on the path before calling `ipopt`.

In Octave, install and load the package, or add the repository's `inst/` directory
to your path with `addpath('/path/to/ipopt-octave/inst')`.

```octave
pkg install https://github.com/ryz-codes/ipopt-octave/archive/refs/heads/main.tar.gz
pkg load ipopt
ipopt ('version')
ipopt_test ()       % expect 0 failures
```

The first call compiles the MEX. Subsequent Octave sessions reuse it. The
binary lives in `inst/build/<octave-version>-<host>/` in a checkout, or in the
corresponding `build/` directory of the installed package. A read-only
installation uses `$XDG_CACHE_HOME/ipopt-octave/` (by default
`~/.cache/ipopt-octave/`, or `%LOCALAPPDATA%\ipopt-octave\` on Windows).
Updating the C++ source triggers a rebuild. Linux and macOS builds record an
rpath. Windows builds record the DLL directory in `ipopt_bin.txt`.

Automatic discovery checks `IPOPT_DIR`, `IPOPT_HOME`, `pkg-config ipopt`,
then system, Homebrew, MacPorts, conda and MSYS2 prefixes. Both
`include/coin/IpTNLP.hpp` and `include/coin-or/IpTNLP.hpp` are supported.
To choose an installation or rebuild after upgrading the library in place:

```octave
ipopt_build ('/opt/ipopt')
% Alternatively, supply the header directory, library directory and linker flags.
ipopt_build (struct ('incdir', '/opt/ipopt/include/coin-or', ...
                     'libdir', '/opt/ipopt/lib', 'libs', '-lipopt'))
```

Restart Octave after replacing a binary already loaded in the current process.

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

## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## -*- texinfo -*-
## @deftypefn {} {[@var{x}, @var{info}] =} ipopt (@var{x0}, @var{funcs}, @var{options})
## @deftypefnx {} {@var{x} =} ipopt (@var{x0}, @var{funcs})
## @deftypefnx {} {@var{version} =} ipopt ("version")
## Minimize a smooth scalar objective subject to variable and constraint bounds.
## Start at the finite real vector @var{x0}. Callbacks receive column vectors.
## The version query returns the loaded IPOPT version as a string.
##
## Supply function handles in the scalar structure @var{funcs}:
## @table @code
## @item objective(x), gradient(x)
## Return the objective and its gradient (one entry per variable).
## @item constraints(x), jacobian(x), jacobianstructure()
## For constrained problems, return constraint values, their Jacobian (one
## constraint per row), and a constant pattern covering every possible nonzero.
## @item hessian(x, sigma, lambda), hessianstructure()
## Return the lower triangle of the Hessian of sigma times the objective plus
## lambda' times the constraints, and its constant pattern. Matrices may be
## sparse or dense. Structural zeros may disappear from sparse evaluations.
## Omitting the Hessian selects the limited-memory approximation by default.
## @item iterfunc(iter, fval, data)
## Optional callback. Return false to stop. The structure contains alg_mod,
## inf_pr, inf_du, mu, d_norm, regularization_size, alpha_du, alpha_pr and ls_trials.
## IPOPT 3.14 and later also supply the current unscaled x and, for constrained
## problems, constraint_violation when these vectors are available.
## @end table
##
## In @var{options}, @code{lb} and @code{ub} bound the variables (default
## unbounded). Supply @code{cl} and @code{cu} for constraint bounds. Use
## infinities for missing sides and equal bounds for equalities. Set native
## solver options in @code{options.ipopt}. With warm_start_init_point set
## to 'yes', supply initial multipliers in zl, zu and lambda. If auxdata is
## present, callbacks receive it as a final argument. Zero-argument structure
## callbacks are also accepted.
##
## @var{info} contains the IPOPT application status (0 for success, 1 for
## acceptable accuracy, 2 for local infeasibility, 5 for a requested stop),
## multipliers zl, zu and lambda, iter, elapsed seconds cpu, objective,
## constraints and per-callback evaluation counts in eval.
##
## @example
## funcs.objective = @@(x) (x-3)^2;
## funcs.gradient = @@(x) 2*(x-3);
## [x, info] = ipopt (0, funcs, struct ("ub", 2));
## @end example
## The binary package loads the installed IPOPT shared library at runtime.
## @seealso{ipopt_build, ipopt_auxdata, ipopt_test}
## @end deftypefn

function varargout = ipopt (x0, funcs, options)
  if (nargin == 1 && ischar (x0) && strcmpi (x0, "version"))
    args = {"version"};
  elseif (nargin >= 2)
    if (nargin < 3), options = struct (); endif
    if (isscalar (options) && isstruct (options) && isfield (options, "auxdata"))
      aux = options.auxdata;
      options = rmfield (options, "auxdata");
      for name = {"objective", "gradient", "constraints", "jacobian", "hessian", ...
                  "iterfunc", "jacobianstructure", "hessianstructure"}
        key = name{1};
        if (isfield (funcs, key) && ! isempty (funcs.(key)))
          fn = funcs.(key);
          if (! any (strcmp (key, {"jacobianstructure", "hessianstructure"})) || nargin (fn) != 0)
            funcs.(key) = @(varargin) fn (varargin{:}, aux);
          endif
        endif
      endfor
    endif
    args = {x0, funcs, options};
  else
    print_usage ();
  endif
  persistent worker;
  if (isempty (worker) || exist ("__ipopt__", "file") != 3)
    if (exist ("__ipopt__", "file") != 3)
      for dir = __ipopt_dirs__ ()
        if (isfile (fullfile (dir{1}, "__ipopt__.mex")))
          addpath (dir{1});
          break;
        endif
      endfor
    endif
    if (exist ("__ipopt__", "file") != 3)
      error ("ipopt:binary", "Install the binary package for your platform, or run ipopt_build in a source checkout.");
    endif
    worker = fullfile (fileparts (which ("__ipopt__")), "ipopt-worker");
    if (! isfile (worker))
      worker = fullfile (fileparts (mfilename ("fullpath")), "private", "ipopt-worker");
    endif
  endif
  [varargout{1:max(nargout,1)}] = __ipopt__ (__ipopt_library__ (), worker, args{:});
endfunction

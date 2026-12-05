## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## -*- texinfo -*-
## @deftypefn {} {[@var{x}, @var{info}] =} ipopt_auxdata (@var{x0}, @var{funcs}, @var{options})
## Call @code{ipopt} with @code{options.auxdata} bound to the callbacks.
## @seealso{ipopt}
## @end deftypefn

function [x, info] = ipopt_auxdata (x0, funcs, options)
  [x, info] = ipopt (x0, funcs, options);
endfunction

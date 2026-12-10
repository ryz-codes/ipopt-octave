## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
## Test the release tarball without a checkout on Octave's path.
pkg load ipopt
printf ("Octave %s (%s), IPOPT %s\n", OCTAVE_VERSION, computer (), ipopt ("version"));
assert (ipopt_test () == 0);
if (ismac ())
  helper = fullfile (fileparts (which ("ipopt")), "private", "ipopt-worker");
  [rc, prefix] = system ("brew --prefix ipopt");
  assert (rc == 0);
  lib = fullfile (strtrim (prefix), "lib", "libipopt.dylib");
  funcs.objective = @(x) x*x; funcs.gradient = @(x) 2*x;
  latency = __ipopt__ (lib, helper, "ipc_latency", funcs);
  printf ("Worker callback round trip (1000 scalar Octave objective evaluations): %.1f us\n", latency);
endif

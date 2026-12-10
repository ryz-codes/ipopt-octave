## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

if (any (strcmp (argv (), "--installed")))
  pkg load ipopt
else
  addpath (fullfile (fileparts (mfilename ("fullpath")), "..", "inst"));
endif
if (any (strcmp (argv (), "--reuse")))
  ## A fresh process must load the existing binary without invoking the builder.
  transcript = evalc ('v = ipopt ("version");');
  assert (isempty (strfind (transcript, "compiling")));
  assert (exist ("__ipopt__", "file") == 3);
  clear __ipopt__
  assert (mislocked ("__ipopt__"));
  f.objective = @(x) (x-1)^2;
  f.gradient = @(x) 2*(x-1);
  o.ipopt.print_level = 0;
  transcript = evalc ("[x, info] = ipopt (0, f, o);");
  assert (isempty (strtrim (transcript)) && info.status == 0);
  assert (x, 1, 1e-6);
else
  v = ipopt ("version");
  assert (ischar (v) && ! isempty (v));
  printf ("IPOPT %s, GNU Octave %s\n", v, OCTAVE_VERSION);
  assert (ipopt_test () == 0);
endif

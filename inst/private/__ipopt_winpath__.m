## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## __ipopt_winpath__ (builddir)
## Windows has no rpath: put the IPOPT bin directory recorded at build time (ipopt_bin.txt in
## builddir) at the front of PATH, so that the MEX file finds the IPOPT DLLs when it loads.
function __ipopt_winpath__ (builddir)
  if (! ispc ())
    return;
  endif
  f = fullfile (builddir, "ipopt_bin.txt");
  if (! exist (f, "file"))
    return;
  endif
  bin = strtrim (fileread (f));
  entries = strsplit (getenv ("PATH"), pathsep ());
  if (! isempty (bin) && ! strcmpi (entries{1}, bin))
    entries = entries(! strcmpi (entries, bin));
    setenv ("PATH", strjoin ([{bin}, entries], pathsep ()));
  endif
endfunction

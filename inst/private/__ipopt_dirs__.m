## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## dirs = __ipopt_dirs__ ()
## Candidate directories for the compiled __ipopt__.mex of this Octave version, in order
## of preference: inside the package (next to ipopt.m), then the user's cache.
function dirs = __ipopt_dirs__ ()
  tag = [OCTAVE_VERSION "-" __octave_config_info__("canonical_host_type")];
  here = fileparts (fileparts (mfilename ("fullpath")));
  cache = getenv ("XDG_CACHE_HOME");
  if (isempty (cache) && ispc ())
    cache = getenv ("LOCALAPPDATA");
  endif
  if (isempty (cache))
    cache = fullfile (getenv ("HOME"), ".cache");
  endif
  dirs = {fullfile(here, "build", tag), fullfile(cache, "ipopt-octave", tag)};
endfunction

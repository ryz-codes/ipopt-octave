## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
function lib = __ipopt_library__ ()
  lib = getenv ("IPOPT_LIBRARY");
  if (! isempty (lib))
    if (! isfile (lib)), error ("ipopt:library", "IPOPT_LIBRARY does not exist: %s", lib); endif
    lib = canonicalize_file_name (lib);
    return;
  endif
  if (ispc ())
    names = {"ipopt-3.dll", "libipopt-3.dll", "ipopt.dll", "libipopt.dll"};
  elseif (ismac ())
    names = {"libipopt.3.dylib", "libipopt.dylib", "libipopt.1.dylib"};
  else
    names = {"libipopt.so.3", "libipopt.so.1", "libipopt.so"};
  endif
  prefix = getenv ("IPOPT_DIR");
  if (isempty (prefix)), prefix = getenv ("IPOPT_HOME"); endif
  if (! isempty (prefix))
    roots = {prefix};
  else
    roots = {getenv("CONDA_PREFIX"), "/opt/homebrew/opt/ipopt", "/usr/local/opt/ipopt", "/usr/local"};
  endif
  for k = 1:numel (roots)
    root = roots{k};
    if (isempty (root)), continue; endif
    dirs = {fullfile(root,"lib"), fullfile(root,"bin"), fullfile(root,"Library","bin"), root};
    if (isunix () && ! ismac ())
      dirs = [dirs, glob(fullfile(root,"lib","*-linux-gnu*"))(:)'];
    endif
    lib = find_library (strjoin (dirs, pathsep ()), names);
    if (! isempty (lib)), lib = canonicalize_file_name (lib); return; endif
  endfor
  if (! isempty (prefix)), error ("ipopt:library", "No IPOPT shared library under %s", prefix); endif
  if (ispc ())
    lib = find_library (getenv ("PATH"), names);
    if (! isempty (lib)), lib = canonicalize_file_name (lib); return; endif
  elseif (! ismac ())
    ## Runtime-only distro packages can have just a versioned SONAME.
    dirs = [glob("/usr/lib/*-linux-gnu*")(:)', {"/usr/lib64", "/usr/lib"}];
    lib = find_library (strjoin(dirs,pathsep()), names);
    if (! isempty (lib)), return; endif
  endif
  lib = names{1};  # delegate the final search to the platform loader
endfunction

function lib = find_library (dirs, names)
  for k = 1:numel (names)
    lib = file_in_path (dirs, names{k});
    if (! isempty (lib)), return; endif
  endfor
endfunction

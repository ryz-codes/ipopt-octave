## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## -*- texinfo -*-
## @deftypefn {} {@var{mexfile} =} ipopt_build ()
## @deftypefnx {} {@var{mexfile} =} ipopt_build (@var{ipopt_prefix})
## Build the MEX used by @code{ipopt} and return its full path.
## Developers can compile the bridge using only Octave's development tools.
## No IPOPT headers or import libraries are used. An optional library path
## or installation prefix selects the runtime for the current session.
## @seealso{ipopt}
## @end deftypefn

function mexfile = ipopt_build (ipopt_prefix)
  if (nargin == 0), ipopt_prefix = []; endif
  if (! isempty (ipopt_prefix))
    if (isstruct (ipopt_prefix)), ipopt_prefix = ipopt_prefix.libdir; endif
    if (isfile (ipopt_prefix)), setenv ("IPOPT_LIBRARY", canonicalize_file_name (ipopt_prefix));
    else
      unsetenv ("IPOPT_LIBRARY");
      setenv ("IPOPT_DIR", make_absolute_filename (ipopt_prefix));
    endif
  endif
  libs = {};
  if (isunix () && ! ismac ()), libs = {"-ldl"}; endif
  here = fileparts (mfilename ("fullpath"));
  srcfile = fullfile (here, "private", "ipopt_mex.cpp");
  dirs = __ipopt_dirs__ ();
  outdir = "";
  for k = 1:numel (dirs)
    [~, ~] = mkdir (dirs{k});
    if (is_writable_dir (dirs{k}))
      outdir = dirs{k};
      break;
    endif
  endfor
  if (isempty (outdir))
    error ("ipopt_build: no writable build directory (tried %s)", strjoin (dirs, ", "));
  endif

  printf ("ipopt: compiling the runtime C interface ...\n");
  fflush (stdout);
  tmp = tempname (outdir, "build-");
  mkdir (tmp);
  cleaned = {};
  unwind_protect
    tmpmex = fullfile (tmp, "__ipopt__.mex");
    ## Octave 8 mkoctfile does not quote an absolute output path with spaces.
    ## Keep the output basename relative to the temporary directory.
    args = [{"--mex", "-O2"}, {srcfile, "-o", "__ipopt__.mex"}, libs];
    cleaned = clean_build_flags ();
    exe = fullfile (__octave_config_info__ ("bindir"), ["mkoctfile" __octave_config_info__("EXEEXT")]);
    cmd = strjoin (cellfun (@shell_arg, [{exe}, args], "uniformoutput", false), " ");
    change_dir = "cd ";
    if (ispc ()), change_dir = "cd /d "; endif
    [status, out] = system ([change_dir shell_arg(tmp) " && " cmd " 2>&1"]);
    if (status != 0 || ! exist (tmpmex, "file"))
      error ("ipopt_build: compilation failed:\n%s", out);
    endif
    mexfile = fullfile (outdir, "__ipopt__.mex");
    if (ismac ())
      cxx = strtrim (mkoctfile ("-p", "CXX"));
      source = fullfile (here, "private", "ipopt_worker.cpp");
      [status, out] = system ([change_dir shell_arg(tmp) " && " cxx " -std=c++11 -O2 " ...
                               shell_arg(source) " -o ipopt-worker 2>&1"]);
      if (status != 0), error ("ipopt_build: worker compilation failed: %s", out); endif
      [ok, msg] = rename (fullfile (tmp, "ipopt-worker"), fullfile (outdir, "ipopt-worker"));
      if (ok != 0), error ("ipopt_build: %s", msg); endif
    endif
    if (ispc () && isfile (mexfile)), unlink (mexfile); endif
    ## rename into place, so that a concurrent session never sees a half-written file
    [ok, msg] = rename (tmpmex, mexfile);
    if (ok != 0)
      error (["ipopt_build: cannot write %s: %s\n" ...
              "(If it is in use, restart Octave and run ipopt_build again.)"], mexfile, msg);
    endif
  unwind_protect_cleanup
    cellfun (@unsetenv, cleaned);
    confirm_recursive_rmdir (false, "local");
    if (exist (tmp, "dir"))
      rmdir (tmp, "s");
    endif
  end_unwind_protect
  printf ("ipopt: built %s\n", mexfile);
  if (nargout == 0)
    clear mexfile
  endif
endfunction

## Quote one argument for the shell used by Octave's system().
function q = shell_arg (arg)
  if (ispc ())
    q = ['"' arg '"'];
  else
    q = ["'" strrep(arg, "'", "'\"'\"'") "'"];
  endif
endfunction

## conda-forge's Octave stores some of mkoctfile's build flags with NUL bytes in them, which
## makes the compiler fail ("clang: error: no input files").  Pass NUL-free copies of those
## flags through the environment, which mkoctfile reads first.  Returns the variables set.
function cleaned = clean_build_flags ()
  vars = {"ALL_CFLAGS", "ALL_CXXFLAGS", "ALL_FFLAGS", "ALL_LDFLAGS", "BLAS_LIBS", "CC", ...
          "CFLAGS", "CPICFLAG", "CPPFLAGS", "CXX", "CXXFLAGS", "CXXLD", "CXXPICFLAG", ...
          "DL_LDFLAGS", "F77", "F77_INTEGER8_FLAG", "FFLAGS", "FPICFLAG", "INCFLAGS", ...
          "INCLUDEDIR", "LAPACK_LIBS", "LDFLAGS", "LD_STATIC_FLAG", "LIBDIR", "LIBOCTAVE", ...
          "LIBOCTINTERP", "OCTAVE_LINK_DEPS", "OCTAVE_LINK_OPTS", "OCTAVE_LIBS", ...
          "OCTINCLUDEDIR", "OCTLIBDIR", "OCT_LINK_DEPS", "OCT_LINK_OPTS", "RDYNAMIC_FLAG", ...
          "SPECIAL_MATH_LIB", "XTRA_CFLAGS", "XTRA_CXXFLAGS"};
  cleaned = {};
  for k = 1:numel (vars)
    if (! isempty (getenv (vars{k})))
      continue;   # set by the user: leave it alone
    endif
    try
      v = mkoctfile ("-p", vars{k});
    catch
      continue;
    end_try_catch
    if (any (v == char (0)))
      v = strtrim (regexprep (strrep (v, char (0), " "), '\s+', " "));
      setenv (vars{k}, v);
      cleaned{end+1} = vars{k};
    endif
  endfor
endfunction

function tf = is_writable_dir (d)
  tf = false;
  if (! exist (d, "dir"))
    return;
  endif
  f = [tempname(d, "w-") ".tmp"];
  fid = fopen (f, "w");
  if (fid >= 0)
    fclose (fid);
    delete (f);
    tf = true;
  endif
endfunction


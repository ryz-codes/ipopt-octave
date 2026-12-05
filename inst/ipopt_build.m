## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## -*- texinfo -*-
## @deftypefn {} {@var{mexfile} =} ipopt_build ()
## @deftypefnx {} {@var{mexfile} =} ipopt_build (@var{ipopt_prefix})
## Build the MEX used by @code{ipopt} and return its full path.
## Supply an installation prefix or a scalar structure with incdir, libdir
## and optional libs (a cell array of linker arguments or a flag string).
## Automatic discovery checks IPOPT_DIR, IPOPT_HOME, pkg-config, then common
## system, conda and MSYS2 prefixes. See @code{help ipopt} for usage.
## @seealso{ipopt}
## @end deftypefn

function mexfile = ipopt_build (ipopt_prefix)
  if (nargin == 0), ipopt_prefix = []; endif
  [flags, libs, libdir] = discover (ipopt_prefix);
  bindir = fullfile (fileparts (libdir), "bin");
  if (! exist (bindir, "dir")), bindir = libdir; endif
  if (! ispc ())
    libs{end+1} = ["-Wl,-rpath," libdir];
    if (! isempty (strfind (computer (), "linux")))
      libs{end+1} = "-ldl";
    endif
  endif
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

  printf ("ipopt: compiling the MEX file against IPOPT in %s ...\n", libdir);
  fflush (stdout);
  tmp = tempname (outdir, "build-");
  mkdir (tmp);
  cleaned = {};
  unwind_protect
    tmpmex = fullfile (tmp, "__ipopt__.mex");
    ## Octave 8 mkoctfile does not quote an absolute output path with spaces.
    ## Keep the output basename relative to the temporary directory.
    args = [{"--mex", "-O2"}, flags, {srcfile, "-o", "__ipopt__.mex"}, libs];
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
    if (ispc ())
      ## no rpath on Windows: ipopt puts this directory on PATH before loading the MEX
      fid = fopen (fullfile (tmp, "ipopt_bin.txt"), "w");
      if (fid < 0), error ("ipopt_build: cannot record the IPOPT DLL directory"); endif
      fprintf (fid, "%s\n", bindir);
      fclose (fid);
      [ok, msg] = movefile (fullfile (tmp, "ipopt_bin.txt"), outdir, "f");
      if (! ok), error ("ipopt_build: %s", msg); endif
      __ipopt_winpath__ (outdir);
      if (exist (mexfile, "file"))
        [~, ~] = unlink (mexfile);   # Windows cannot rename over an existing file
      endif
    endif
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

## Native Octave and the Windows DLL loader need drive-qualified MSYS2 paths.
function p = native_path (p)
  if (! ispc () || ! strncmp (p, "/", 1) || strncmp (p, "//", 2)), return; endif
  if (! isempty (file_in_path (getenv ("PATH"), "cygpath.exe")))
    [status, converted] = system (["cygpath -am " shell_arg(p)]);
    if (status != 0), error ("ipopt_build: cannot convert MSYS2 path %s", p); endif
    p = strtrim (converted);
  elseif (! isempty (regexp (p, '^/(ucrt64|mingw64)(/|$)', "once")))
    ## Outside an MSYS2 shell, Octave may see only the native bin directory.
    prefix = fileparts (__octave_config_info__ ("bindir"));
    [root, envname] = fileparts (prefix);
    if (! any (strcmpi (envname, {"ucrt64", "mingw64"}))), root = "C:/msys64"; endif
    p = fullfile (root, p(2:end));
  endif
endfunction

function [flags, libs, libdir] = discover (prefix)
  libs = {"-lipopt"};
  if (isstruct (prefix) && isscalar (prefix))
    incdir = header_dir (make_absolute_filename (native_path (prefix.incdir)));
    libdir = make_absolute_filename (native_path (prefix.libdir));
    if (isfield (prefix, "libs"))
      libs = prefix.libs;
      if (ischar (libs)), libs = split_flags (libs); endif
    endif
  elseif (! isempty (prefix))
    [incdir, libdir] = prefix_dirs ({prefix});
  else
    [incdir, libdir] = prefix_dirs ({getenv("IPOPT_DIR"), getenv("IPOPT_HOME")});
    if (isempty (libdir))
      [flags, libs_pc, libdir] = pc_flags ("ipopt");
      if (! isempty (libdir))
        libs = libs_pc;
        return;
      endif
      if (ispc ())
        roots = {"/ucrt64", "C:/msys64/ucrt64", "/mingw64", "C:/msys64/mingw64", getenv("CONDA_PREFIX")};
      else
        roots = {"/usr/local", "/usr", "/opt/homebrew", "/opt/local", getenv("CONDA_PREFIX")};
      endif
      [incdir, libdir] = prefix_dirs (roots);
    endif
  endif
  if (isempty (incdir) || isempty (libdir) || ! exist (libdir, "dir"))
    error ("ipopt_build: IPOPT headers and library not found. Supply an IPOPT prefix or set IPOPT_DIR.");
  endif
  ## Legacy shared builds can leave BLAS/MUMPS for the final consumer to
  ## link. Use this installation's metadata if it accompanies the library.
  pc = fullfile (libdir, "pkgconfig", "ipopt.pc");
  extra = {};
  if (! isstruct (prefix) && exist (pc, "file"))
    [extra, libs_pc, pcdir] = pc_flags (pc);
    if (! isempty (pcdir)), libs = libs_pc; endif
  endif
  ## Older distro headers require HAVE_CSTDDEF from ipopt.pc.
  flags = [{["-I" incdir], "-DHAVE_CSTDDEF"}, extra];
  for mumps = {fullfile(incdir, "mumps"), fullfile(fileparts (incdir), "mumps"), ...
               fullfile(fileparts (incdir), "coin-or", "mumps")}
    if (exist (mumps{1}, "dir")), flags{end+1} = ["-I" mumps{1}]; endif
  endfor
  libs = [{["-L" libdir]}, libs];
endfunction

function [flags, libs, libdir] = pc_flags (package)
  flags = {}; libs = {}; libdir = "";
  exe = "pkg-config";
  if (ispc ()), exe = "pkg-config.exe"; endif
  if (isempty (file_in_path (getenv ("PATH"), exe))), return; endif
  [status, pc] = system (["pkg-config --cflags --libs " shell_arg(package)]);
  if (status != 0), return; endif
  [status, d] = system (["pkg-config --variable=libdir " shell_arg(package)]);
  if (status != 0 || isempty (strtrim (d))), return; endif
  libdir = native_path (strtrim (d));
  args = split_flags (pc);
  if (ispc ())
    for k = find (strncmp (args, "-I/", 3) | strncmp (args, "-L/", 3))
      args{k} = [args{k}(1:2) native_path(args{k}(3:end))];
    endfor
  endif
  compile = strncmp (args, "-I", 2) | strncmp (args, "-D", 2);
  flags = args(compile);
  libs = [{["-L" libdir]}, args(! compile)];
endfunction

function [incdir, libdir] = prefix_dirs (roots)
  incdir = "";
  libdir = "";
  for k = 1:numel (roots)
    if (isempty (roots{k})), continue; endif
    root = make_absolute_filename (native_path (roots{k}));
    incdir = header_dir (fullfile (root, "include"));
    if (isempty (incdir)), continue; endif
    candidates = [glob(fullfile (root, "lib", "*-linux-gnu*"))(:)', ...
                  {fullfile(root, "lib"), fullfile(root, "lib64")}];
    for d = candidates
      if (! isempty (glob (fullfile (d{1}, "libipopt.*"))))
        libdir = d{1};
        return;
      endif
    endfor
  endfor
endfunction

function d = header_dir (base)
  for candidate = {base, fullfile(base, "coin-or"), fullfile(base, "coin")}
    if (exist (fullfile (candidate{1}, "IpTNLP.hpp"), "file"))
      d = candidate{1};
      return;
    endif
  endfor
  d = "";
endfunction

function args = split_flags (s)
  args = regexp (strtrim (s), '(?:\\.|[^\s])+', "match");
  args = strrep (args, '\ ', ' ');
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


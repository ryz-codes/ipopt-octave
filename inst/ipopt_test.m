## Copyright (c) 2026, Richard Y. Zhang
## SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later

## -*- texinfo -*-
## @deftypefn {} {@var{nfail} =} ipopt_test ()
## Run the interface regression tests and return the number of failures.
## The YALMIP solve runs when sdpvar is on the path.
## @seealso{ipopt}
## @end deftypefn

function nfail = ipopt_test ()
  ipopt ("version");
  tests = {@quadratic, @linear_program, @() hs071(true), @() hs071(false), ...
           @dropped_zeros, @range_bounds, @warm_start, @stop_early, @auxdata, ...
           @infeasible, @dense_derivatives, @option_checks, @error_checks};
  if (exist ("sdpvar", "file"))
    tests{end+1} = @yalmip_qcqp;
  else
    printf ("  SKIP  YALMIP (sdpvar is absent)\n");
  endif
  nfail = 0;
  for k = 1:numel (tests)
    name = func2str (tests{k});
    try
      tests{k} ();
      printf ("  PASS  %s\n", name);
    catch err
      nfail += 1;
      fprintf (2, "  FAIL  %s: %s\n", name, err.message);
    end_try_catch
  endfor
  printf ("%d failure(s)\n", nfail);
endfunction

function o = quiet ()
  o.ipopt.print_level = 0;
  o.ipopt.tol = 1e-9;
endfunction

function quadratic ()
  f.objective = @(x) sum ((x-[2;3]).^2);
  f.gradient = @(x) sparse (2*(x-[2;3]));
  txt = evalc ("[x,i] = ipopt (int16 ([0,1]), f, quiet ());");
  assert (isempty (strtrim (txt)));
  assert (x, [2;3], 1e-6);
  assert (i.status == 0 && i.objective < 1e-12 && i.cpu >= 0 && i.iter > 0);
  assert (size (i.lambda), [0 1]);
  assert (size (i.constraints), [0 1]);
  assert (i.eval.gradient > 0 && i.eval.objective > 0 && i.eval.hessian == 0);
  f.constraints = @(x) error ("empty constraints evaluated");
  o = quiet (); o.cl = []; o.cu = [];
  assert (ipopt ([0;1], f, o), x, 1e-6);
endfunction

function [f,o] = lp ()
  ## Minimize x1 + 3*x2 - x3 with x1+x2 >= 2, x >= 0, x3 <= 1.
  c = [1;3;-1]; A = sparse ([1 1 0]);
  f.objective = @(x) c'*x; f.gradient = @(x) c;
  f.constraints = @(x) A*x; f.jacobian = @(x) A; f.jacobianstructure = @() A;
  o = quiet (); o.cl = 2; o.cu = inf;
  o.lb = zeros (3,1); o.ub = [inf;inf;1];
endfunction

function kkt (x, i, f, o)
  tol = 3e-5;
  assert (i.status == 0);
  g = f.constraints (x);
  assert (i.constraints, g, tol);
  assert (all (o.lb-tol <= x & x <= o.ub+tol));
  assert (all (o.cl-tol <= g & g <= o.cu+tol));
  stat = f.gradient(x) + f.jacobian(x)'*i.lambda - i.zl + i.zu;
  assert (norm (stat, inf) < tol);
  assert (all (i.zl >= -tol & i.zu >= -tol));
  complement (i.zl, x-o.lb, tol);
  complement (i.zu, o.ub-x, tol);
  complement (max (-i.lambda,0), g-o.cl, tol);
  complement (max (i.lambda,0), o.cu-g, tol);
endfunction

function complement (dual, slack, tol)
  finite = isfinite (slack);
  assert (all (abs (dual(finite).*slack(finite)) < tol));
  assert (all (abs (dual(!finite)) < tol));
endfunction

function linear_program ()
  [f,o] = lp ();
  [x,i] = ipopt (ones (3,1), f, o);
  assert (x, [2;0;1], 1e-6);
  assert (i.lambda, -1, 1e-6);
  assert (i.zl, [0;2;0], 1e-6);
  assert (i.zu, [0;0;1], 1e-6);
  kkt (x,i,f,o);
endfunction

function [f,o,x0] = hs_problem ()
  f.objective = @(x) x(1)*x(4)*sum(x(1:3))+x(3);
  f.gradient = @(x) [x(4)*(2*x(1)+x(2)+x(3)); x(1)*x(4); x(1)*x(4)+1; x(1)*sum(x(1:3))];
  f.constraints = @(x) [prod(x); x'*x];
  f.jacobian = @(x) sparse ([(prod(x)./x)'; 2*x']);
  f.jacobianstructure = @() sparse (ones (2,4));
  o = quiet (); o.lb = ones (4,1); o.ub = 5*o.lb;
  o.cl = [25;40]; o.cu = [inf;40]; x0 = [1;5;5;1];
endfunction

function H = hs_hessian (x,s,l)
  F = [2*x(4),0,0,0; x(4),0,0,0; x(4),0,0,0; ...
       2*x(1)+x(2)+x(3),x(1),x(1),0];
  P = zeros (4);
  for j = 1:4
    for r = j+1:4
      P(r,j) = prod (x(setdiff (1:4, [r,j])));
    endfor
  endfor
  H = sparse (s*F + l(1)*P + 2*l(2)*eye(4));
endfunction

function hs071 (exact)
  [f,o,x0] = hs_problem ();
  if (exact)
    f.hessian = @hs_hessian;
    f.hessianstructure = @() tril (sparse (ones (4)));
  endif
  [x,i] = ipopt (x0,f,o);
  assert (i.status == 0);
  assert (x, [1;4.74299964;3.82114998;1.37940829], 1e-5);
  assert (i.objective, 17.014017, 2e-6);
  assert ((i.eval.hessian > 0) == exact);
  kkt (x,i,f,o);
endfunction

function [f,o] = zero_problem ()
  a = [1;-1]; Q = diag ([2 5]);
  f.objective = @(x) (x-a)'*Q*(x-a)/2 + sum(x)^4/4;
  f.gradient = @(x) Q*(x-a) + sum(x)^3;
  f.constraints = @(x) [x(1)^2+x(2); x(1)+x(2)^2];
  f.jacobianstructure = @() sparse (ones (2));
  f.jacobian = @(x) sparse ([2*x(1),1;1,2*x(2)]);
  f.hessianstructure = @() sparse (ones (2));  # symmetric pattern is accepted
  f.hessian = @(x,s,l) sparse (s*(Q+3*sum(x)^2*ones(2)) + 2*diag(l));
  o = quiet (); o.cl = [-3;-3]; o.cu = [3;3];
endfunction

function dropped_zeros ()
  [f,o] = zero_problem ();
  x0 = zeros (2,1);
  assert (nnz (f.jacobian(x0)) == 2 && nnz (f.hessian(x0,1,[0;0])) == 2);
  [x,i] = ipopt (x0,f,o);
  assert (i.status == 0 && i.eval.hessian > 0 && i.eval.jacobian > 0);
  assert (x, [1;-1], 1e-6);
  assert (i.objective < 1e-12);
endfunction

function range_bounds ()
  a = [5;5;-4;-3;0];
  A = sparse ([1 0 0 0 0; 0 1 0 0 1; 0 0 1 0 0; 0 0 0 1 0]);
  f.objective = @(x) sum ((x-a).^2)/2; f.gradient = @(x) x-a;
  f.constraints = @(x) A*x; f.jacobian = @(x) A; f.jacobianstructure = @() A;
  o = quiet (); o.cl = [-1;2;0;-inf]; o.cu = [2;2;inf;-4];
  o.lb = [-inf;0;-inf;-inf;0]; o.ub = [inf;inf;4;inf;1];
  [x,i] = ipopt (zeros (5,1),f,o);
  assert (x, [2;2;0;-4;0], 2e-6);
  kkt (x,i,f,o);
endfunction

function warm_start ()
  [f,o] = lp ();
  [x,i] = ipopt ([1;1;1],f,o);
  o.ipopt.warm_start_init_point = "yes";
  o.zl = i.zl; o.zu = i.zu; o.lambda = i.lambda;
  [y,j] = ipopt (x,f,o);
  assert (y, x, 1e-6); kkt (y,j,f,o);
  [y,j] = ipopt (x,f,rmfield (o,"zu")); kkt (y,j,f,o);
endfunction

function stop_early ()
  [f,o,x0] = hs_problem ();
  f.iterfunc = @until_two;
  [~,i] = ipopt (x0,f,o);
  assert (i.status == 5 && i.iter == 2);
endfunction

function cont = until_two (iter, fval, d)
  assert (isscalar (fval) && isstruct (d));
  assert (all (isfield (d, {"alg_mod","inf_pr","inf_du","mu","d_norm", ...
                            "regularization_size","alpha_du","alpha_pr","ls_trials"})));
  if (isfield (d, "x"))
    assert (size (d.x), [4 1]);
    assert (size (d.constraint_violation), [2 1]);
    assert (all (d.constraint_violation >= 0));
  endif
  cont = iter < 2;
endfunction

function auxdata ()
  o = quiet (); o.auxdata = 3; o.cl = 0; o.cu = 10;
  f.objective = @(x,a) (x-a)^2; f.gradient = @(x,a) 2*(x-a);
  f.constraints = @(x,a) a*x; f.jacobian = @(x,a) a;
  f.jacobianstructure = @() 1;
  f.hessian = @(x,s,l,a) 2*s + 0*a; f.hessianstructure = @(a) a;
  f.iterfunc = @(iter,fval,data,a) a == 3;
  for solver = {@ipopt, @ipopt_auxdata}
    [x,i] = solver{1} (1,f,o);
    assert (i.status == 0); assert (x, 3, 1e-6);
  endfor
endfunction

function infeasible ()
  [f,o] = lp (); o.ub = [0.5;0.5;1];
  [~,i] = ipopt ([0;0;0],f,o);
  assert (i.status == 2);
endfunction

function dense_derivatives ()
  [f,o] = zero_problem ();
  J = f.jacobian; H = f.hessian;
  f.jacobian = @(x) full (J(x)); f.jacobianstructure = @() ones (2);
  f.hessian = @(x,s,l) full (H(x,s,l)); f.hessianstructure = @() tril (ones (2));
  [x,i] = ipopt ([0;0],f,o);
  assert (i.status == 0); assert (x, [1;-1], 1e-6);
endfunction

function expect_error (fn,id,message = "")
  try
    fn ();
  catch err
    assert (strcmp (err.identifier,id), sprintf ("Expected %s, got %s (%s)",id,err.identifier,err.message));
    if (! isempty (message)), assert (! isempty (strfind (err.message,message))); endif
    return;
  end_try_catch
  error ("Expected %s",id);
endfunction

function option_checks ()
  [f,o] = lp ();
  for pair = {{"no_such_option",1}, {"tol","bad"}, {"print_level",0.25}, ...
              {"hessian_approximation",1}, {"max_iter",-1}}
    p = o; p.ipopt.(pair{1}{1}) = pair{1}{2};
    expect_error (@() ipopt ([0;0;0],f,p), "ipopt:invalidOption");
  endfor
  txt = evalc ("[x,i] = ipopt ([1;1;1],f,o);");
  assert (isempty (strtrim (txt)) && i.status == 0);
  o.ipopt.print_level = 5;
  txt = evalc ("[x,i] = ipopt ([1;1;1],f,o);");
  assert (! isempty (strfind (txt, "EXIT:")));
endfunction

function error_checks ()
  [f,o] = zero_problem (); x = [0;0];
  f.hessianstructure = @() triu (ones(2));
  expect_error (@() ipopt (x,f,o), "ipopt:hessianNotLowerTriangular");
  o.ipopt.hessian_approximation = "limited-memory";
  f.jacobianstructure = @() eye (2);
  expect_error (@() ipopt (x,f,o), "ipopt:unexpectedSparsity");
  [f,o] = zero_problem (); f.hessianstructure = @() eye (2);
  expect_error (@() ipopt ([1;1],f,o), "ipopt:unexpectedSparsity");
  f.objective = @(x) error ("test callback exception");
  expect_error (@() ipopt (x,f,o), "ipopt:callback", "test callback exception");
endfunction

function yalmip_qcqp ()
  x = sdpvar (2,1);
  d = optimize ([x'*x <= 1], -x(1), sdpsettings ("solver","ipopt","verbose",0));
  assert (d.problem == 0, d.info);
  assert (value (x), [1;0], 1e-4);
endfunction

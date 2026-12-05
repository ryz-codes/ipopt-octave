#!/bin/bash
# Copyright (c) 2026, Richard Y. Zhang
# SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
set -euo pipefail

# Keep MUMPS and its sequential MPI implementation in the same dylib.
prefix=${1:?supply an absolute installation prefix}
[[ "$prefix" = /* ]] || { echo "The installation prefix must be absolute." >&2; exit 1; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
lapack="-L$(brew --prefix openblas)/lib -lopenblas"
threads=$(sysctl -n hw.ncpu)

git clone --quiet --depth 1 --branch "releases/${THIRDPARTY_MUMPS_VERSION:-3.0.15}" \
  https://github.com/coin-or-tools/ThirdParty-Mumps.git mumps
cd mumps
sed 's|http://|https://|g' get.Mumps | bash -e
grep -Fx "MUMPS ${MUMPS_VERSION:-5.9.2}" MUMPS/VERSION
./configure --prefix="$prefix" --with-lapack-lflags="$lapack"
make -j"$threads"
make install

cd "$work"
git clone --quiet --depth 1 --branch "releases/${IPOPT_VERSION:-3.14.20}" \
  https://github.com/coin-or/Ipopt.git ipopt
cd ipopt
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
./configure --prefix="$prefix" --with-lapack-lflags="$lapack" --with-mumps --without-asl
make -j"$threads"
make install

otool -L "$prefix/lib/libipopt.dylib" | grep -F 'libcoinmumps.'
nm -uj "$prefix/lib/libcoinmumps.dylib" > "$work/mumps-imports"
if grep -Ei '^_p?mpi_' "$work/mumps-imports"; then
  echo "Sequential MUMPS still imports MPI symbols." >&2
  exit 1
fi

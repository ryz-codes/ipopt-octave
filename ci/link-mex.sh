#!/usr/bin/env bash
# Copyright (c) 2026, Richard Y. Zhang
# SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
# mkoctfile supplies the objects, including its own MEX SOVERSION marker.
# Resolve the MEX C API from the running Octave. An installed Homebrew or
# conda liboctmex can have the build host's absolute prefix in its load name.
set -eu
args=()
for arg do
  [[ $arg == -loctmex ]] || args+=("$arg")
done
if [[ $(uname -s) == Darwin ]]; then
  args+=(-Wl,-undefined,dynamic_lookup)
fi
exec "${args[@]}"

#!/usr/bin/env bash
# Copyright (c) 2026, Richard Y. Zhang
# SPDX-License-Identifier: EPL-2.0 OR GPL-3.0-or-later
set -euo pipefail
platform=${1:?supply the release platform}
version=$(awk '/^Version:/ {print $2}' DESCRIPTION)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
name=ipopt-$version
mkdir -p "$stage/$name/inst/private" dist
cp DESCRIPTION COPYING NEWS README.md "$stage/$name"
cp inst/*.m "$stage/$name/inst/"
cp inst/private/*.m inst/private/*.hpp inst/private/*.cpp "$stage/$name/inst/private/"
binaries=(inst/build/*/__ipopt__.mex)
[[ ${#binaries[@]} == 1 && -f "${binaries[0]}" ]]
cp "${binaries[0]}" "$stage/$name/inst/"
if [[ $platform == macos-* ]]; then
  install -m 755 "$(dirname "${binaries[0]}")/ipopt-worker" "$stage/$name/inst/private/"
fi
tar -C "$stage" -czf "dist/$name-$platform.tar.gz" "$name"

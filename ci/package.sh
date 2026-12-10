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
case $platform in
  linux-x86_64) readelf -d "${binaries[0]}" > "$stage/dependencies" ;;
  macos-*) otool -L "${binaries[0]}" > "$stage/dependencies" ;;
esac
if [[ -f "$stage/dependencies" ]]; then
  cat "$stage/dependencies"
  if grep -E '(NEEDED|compatibility version).*lib(ipopt|octmex)|lib(ipopt|octmex).*compatibility version' "$stage/dependencies"; then
    echo "Release MEX links a build-time IPOPT or Octave library." >&2
    exit 1
  fi
fi
if [[ $platform == macos-* ]]; then
  install -m 755 "$(dirname "${binaries[0]}")/ipopt-worker" "$stage/$name/inst/private/"
  for binary in "$stage/$name/inst/__ipopt__.mex" "$stage/$name/inst/private/ipopt-worker"; do
    xcrun vtool -show-build "$binary" > "$stage/deployment"
    cat "$stage/deployment"
    awk '$1 == "minos" && $2 ~ /^14\.0(\.0)?$/ {found=1} END {exit !found}' "$stage/deployment"
  done
fi
tar -C "$stage" -czf "dist/$name-$platform.tar.gz" "$name"

#!/usr/bin/env bash
# Builds a Release install tree (headers, static libraries, CMake package
# config and the lobster-replay CLI) and archives it into dist/.
#   scripts/package-release.sh v0.3.0
# Used by .github/workflows/release.yml; runnable locally for a dry run.
set -euo pipefail

version=${1:?usage: package-release.sh <version tag>}

# The tag must match project(VERSION) so find_package(lobster X.Y) agrees
# with the archive name.
project_version=$(sed -n 's/^  VERSION \([0-9.]*\)$/\1/p' CMakeLists.txt)
[[ "v$project_version" == "$version" ]] || {
  echo "tag $version does not match CMakeLists.txt VERSION ($project_version)" >&2
  exit 1
}

name="lobster-${version}-linux-x86_64"
rm -rf build/release-pkg dist
cmake -S . -B build/release-pkg -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DLOBSTER_BUILD_TESTS=OFF -DLOBSTER_BUILD_TOOLS=ON -DLOBSTER_WARNINGS_AS_ERRORS=ON
cmake --build build/release-pkg --parallel
cmake --install build/release-pkg --prefix "dist/$name"
cp README.md CHANGELOG.md LICENSE "dist/$name/"
tar -C dist -czf "dist/$name.tar.gz" "$name"
rm -rf "dist/$name"
(cd dist && sha256sum "$name.tar.gz" > SHA256SUMS)
ls -l dist

#!/bin/bash
# Homebrew has built no Intel bottles since September 2026
# (https://docs.brew.sh/Support-Tiers), so on the Intel runner `brew install` builds
# every formula without one from source. This script installs the last Sonoma bottles
# of ccache and of the libraries Mudlet needs, by digest, from Homebrew's package
# registry on ghcr.io.
#
# Only the macos (x86_64) job runs it. Homebrew stops running on Intel in September
# 2027 and GitHub retires the macos-15-intel runner on 2027-11-29, so this script goes
# when that job goes.

set -euo pipefail

export HOMEBREW_NO_AUTO_UPDATE=1
export HOMEBREW_NO_INSTALL_UPGRADE=1
export HOMEBREW_NO_INSTALLED_DEPENDENTS_CHECK=1
export HOMEBREW_NO_INSTALL_CLEANUP=1
export HOMEBREW_NO_ANALYTICS=1

# Each line has the name, version and sonoma bottle sha256 of one formula, and
# dependencies come first. A digest is on the `sonoma:` line of the formula file at that
# version in homebrew-core's history.
BOTTLES=(
  "blake3   1.8.7    c7611f7cd8e93ecbcf1b9e325e6dfdf2a7b5e2d451321b5e97d9028d17d6b854"
  "fmt      12.2.0   125d40bb96aec4f198a16252ec5358ba1c96243003e2f05d74826d867e012ddd"
  "hiredis  1.4.1    b14620a2482fbb380412ace6d8f86a6632e359beed6ed22b5305ce0be77268b9"
  "xxhash   0.8.3    e2355ea12831286d6858820e7fedcc3a044904f510ecc47d988698cd629a7ab0"
  "ccache   4.14     7de841855e44972bf8ab43408b7996d6dbfb15de7b08042e783d6d400538ac27"
  "assimp   6.0.5    7a60edb6511ace111a3275f7edf765f7c8bfa1f91d0ff86066ccb308d496f4de"
  "hunspell 1.7.3    f9e25acf39a97417f787b787f8c871484a3e97ae21941f4680fff26c5984dc27"
  "yajl     2.1.0_1  cfc578e373be609adcc6d3e66fcc062c2210113fd0a03bfb258921d2f6f227a5"
  "boost    1.92.0   325c74a0d2fa3f71a83e89c4d26cf7a75de061061c26480d1ed1bbadc355bd0e"
)

BOTTLE_DIR="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/intel-bottles.XXXXXX")"
NAMES=()

for entry in "${BOTTLES[@]}"; do
  read -r name version sha256 <<<"${entry}"
  NAMES+=("${name}")

  installed="$(brew list --versions "${name}" || true)"
  if [ -n "${installed}" ]; then
    echo "${installed} is already installed"
    continue
  fi

  bottle="${BOTTLE_DIR}/${name}--${version}.sonoma.bottle.tar.gz"
  echo "Downloading ${name} ${version}"
  curl --fail --location --silent --show-error --retry 5 --retry-all-errors --max-time 300 \
    --header "Authorization: Bearer QQ==" \
    --output "${bottle}" \
    "https://ghcr.io/v2/homebrew/core/${name}/blobs/sha256:${sha256}"

  if ! echo "${sha256}  ${bottle}" | shasum -a 256 --check; then
    echo "::error::The ${name} ${version} bottle does not match its pinned sha256"
    exit 1
  fi

  # Without --ignore-dependencies Homebrew would upgrade the bottle's dependencies, or
  # build them from source, from the runner image's formula index.
  brew install --ignore-dependencies "${bottle}"
done

# Every Homebrew library that a pinned bottle links has to be on the runner. boost is left
# out because Mudlet uses only its headers, and ccache's helper libraries because the
# ccache check covers what ccache loads. `brew linkage --test` is not used here. It also
# fails for a library that is present but that the image's newer formula of the same name
# no longer declares, as with ccache and openssl@3.
PREFIX="$(brew --prefix)"
missing=0
for name in ccache assimp hunspell yajl; do
  while IFS= read -r file; do
    while IFS= read -r library; do
      if [ ! -e "${library}" ]; then
        echo "::error::${file} links ${library}, which the runner image does not have"
        missing=1
      fi
    done < <(otool -L "${file}" 2>/dev/null \
      | awk -v prefix="${PREFIX}/" 'NR > 1 && index($1, prefix) == 1 { print $1 }')
  done < <(find -L "${PREFIX}/opt/${name}/bin" "${PREFIX}/opt/${name}/lib" -maxdepth 1 -type f \
    \( -perm -u+x -o -name '*.dylib' \) 2>/dev/null)
done
if [ "${missing}" -ne 0 ]; then
  exit 1
fi

brew list --versions "${NAMES[@]}"

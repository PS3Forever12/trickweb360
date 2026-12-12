#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
script_dir=$(cd "$(dirname "$0")" && pwd)
deps_dir=${DEPS:-"$script_dir/../deps"}
mkdir -p "$deps_dir"
while IFS=$'\t' read -r name url commit; do
    dest="$deps_dir/$name"
    if [[ ! -d "$dest/.git" ]]; then
        git init -q "$dest"
        git -C "$dest" remote add origin "$url"
    fi
    if ! git -C "$dest" cat-file -e "$commit^{commit}" 2>/dev/null; then
        git -C "$dest" fetch --depth 1 origin "$commit"
    fi
    git -C "$dest" checkout --detach "$commit"
done < "$script_dir/deps.tsv"
git -C "$deps_dir/mbedtls-xenon" submodule update --init --recursive

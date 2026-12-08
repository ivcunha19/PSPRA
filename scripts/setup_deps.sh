#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
EXT_DIR="$ROOT_DIR/external"
PATCH_DIR="$ROOT_DIR/patches"

mkdir -p "$EXT_DIR"

apply_patch_idempotent() {
    local repo_dir="$1"
    local patch_file="$2"

    if git -C "$repo_dir" apply --reverse --check "$patch_file" 2>/dev/null; then
        echo "[setup_deps] Patch $(basename "$patch_file") already applied in $(basename "$repo_dir")."
    else
        echo "[setup_deps] Applying $(basename "$patch_file") to $(basename "$repo_dir")..."
        git -C "$repo_dir" apply "$patch_file"
    fi
}

setup_repo() {
    local name="$1"
    local url="$2"
    local commit="$3"
    local patch_file="$4"
    local repo_dir="$EXT_DIR/$name"

    if [ ! -d "$repo_dir/.git" ]; then
        echo "[setup_deps] Cloning $name ($url)..."
        git clone "$url" "$repo_dir"
        git -C "$repo_dir" checkout "$commit"
    else
        echo "[setup_deps] $name already exists at $repo_dir."
    fi

    apply_patch_idempotent "$repo_dir" "$patch_file"
}

echo "[setup_deps] Initializing rcheevos submodule..."
git -C "$ROOT_DIR" submodule update --init --recursive

setup_repo "bearssl" \
    "https://www.bearssl.org/git/BearSSL" \
    "7bea48e5e850ab4cafbe68d3765cdaba13a86d6f" \
    "$PATCH_DIR/bearssl.patch"

cp "$PATCH_DIR/bearssl/Makefile.psp" "$EXT_DIR/bearssl/Makefile.psp"

setup_repo "gpsp" \
    "https://github.com/libretro/gpsp.git" \
    "5819380c2ffb0900219d700a382ee68c464ebb99" \
    "$PATCH_DIR/gpsp.patch"

setup_repo "snes9x2005" \
    "https://github.com/libretro/snes9x2005.git" \
    "a79dfe9047e7fec58808aefe48ad2bf499c7af11" \
    "$PATCH_DIR/snes9x2005.patch"

echo "[setup_deps] All external dependencies are ready."

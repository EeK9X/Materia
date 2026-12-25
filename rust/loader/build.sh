#!/bin/bash
# Builds materia_loader.dll for the game without this machine's folders in it. Extra arguments go to cargo.
set -e
cd "$(dirname "$0")"
sep=$'\x1f'
flags="--remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo"
flags+="${sep}--remap-path-prefix=$(rustc --print sysroot)=rust"
flags+="${sep}--remap-path-prefix=$PWD=."
flags+="${sep}--remap-path-prefix=$HOME=home"
export CARGO_ENCODED_RUSTFLAGS="$flags"
cargo build --profile ingame --locked "$@"

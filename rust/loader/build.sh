#!/bin/bash
# Builds materia_loader.dll for the game without this machine's folders in it. Extra arguments go to cargo.
set -e
cd "$(dirname "$0")"
sep=$'\x1f'
# The last match counts, so the widest folder comes first. Slim errors: no error texts from oleaut32.dll, which the game
# would have to load for them.
flags="--cfg=windows_slim_errors"
flags+="${sep}--remap-path-prefix=$HOME=home"
flags+="${sep}--remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo"
flags+="${sep}--remap-path-prefix=$(rustc --print sysroot)=rust"
flags+="${sep}--remap-path-prefix=$PWD=."
export CARGO_ENCODED_RUSTFLAGS="$flags"
cargo build --profile ingame --locked "$@"

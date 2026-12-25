#!/bin/bash
# Builds the release files without this machine's folders in them. Extra arguments go to cargo.
set -e
cd "$(dirname "$0")"
sep=$'\x1f'
flags="-Ctarget-feature=+crt-static"
flags+="${sep}--remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo"
flags+="${sep}--remap-path-prefix=$(rustc --print sysroot)=rust"
flags+="${sep}--remap-path-prefix=$PWD=."
flags+="${sep}--remap-path-prefix=$HOME=home"
export CARGO_ENCODED_RUSTFLAGS="$flags"
cargo build --release --locked "$@"

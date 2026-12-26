#!/bin/bash
# The Rust version's checks without its window: lint, shared parts unchanged, clippy, unit tests, scenario tests.
#   bash rust/check.sh <fixtures folder>     made by tests/fixtures.sh
set -euo pipefail
cd "$(dirname "$0")"
FX=${1:?"the fixtures folder"}
[ "$(uname)" = Linux ] && export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_RUNNER=${WINE:-wine}
bash ../tools/lint.sh
sh appkit/kit.sh check
cargo fmt -p materia --check
cargo clippy --locked -p materia --all-targets -- -D warnings
(cd loader && cargo fmt --check && cargo clippy --locked --all-targets -- -D warnings)
cargo test --locked -p materia
bash loader/build.sh
cargo build --locked -p materia
B=$(mktemp -d); trap 'rm -rf "$B"' EXIT
cp "${CARGO_TARGET_DIR:-target}/x86_64-pc-windows-gnu/debug/Materia-Rust.exe" "$B/"
cp "${CARGO_TARGET_DIR:-loader/target}/x86_64-pc-windows-gnu/ingame/materia_loader.dll" "$B/"
bash tests/app_tests.sh "$B" "$FX" | grep -v '^PASS'

#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
sdk=${CHAOS_SDK_INCLUDE:-../../sdk/include}
cargo test --locked
mkdir -p target
rustc --edition=2021 --crate-type=staticlib src/model.rs -C panic=abort -o target/model.a
clang -std=c11 -Wall -Wextra -Werror -I "$sdk" tests/pages.c target/model.a -o target/pages
target/pages

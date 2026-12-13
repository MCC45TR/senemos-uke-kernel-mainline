#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check that an empty partition image can be registered without a block device.
set -Eeuo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd)
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
state=72f23620-8105-4fc2-8c51-aced3443df24
fedora=72f23620-8105-4fc2-8c51-aced3443df25
android=72f23620-8105-4fc2-8c51-aced3443df26
super=72f23620-8105-4fc2-8c51-aced3443df27
epoch=72f23620-8105-4fc2-8c51-aced3443df28
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Wconversion -pedantic)
"${CXX:-c++}" "${flags[@]}" "$here/boot-state-image.cpp" -o "$work/seed"
"$work/seed" "$state" "$fedora" "$android" "$super" - "$epoch" > "$work/state.img"
[[ $(stat -c %s "$work/state.img") == 4194304 ]]
if "$work/seed" "$state" "$fedora" "$fedora" "$super" - "$epoch" > "$work/refused.img"; then
    exit 1
fi
[[ ! -s $work/refused.img ]]
if "$work/seed" "${state^^}" "$fedora" "$android" "$super" - "$epoch" > "$work/refused.img"; then
    exit 1
fi
[[ ! -s $work/refused.img ]]
cat > "$work/readback.cpp" <<'CPP'
#include "state.hpp"
#include <cassert>
#include <fcntl.h>
using namespace uke::boot_selector;

int main(int argc, char **argv) {
    assert(argc == 7);
    const int fd = open(argv[1], O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    assert(fd >= 0);
    const auto installation = parse_id(argv[2]);
    const auto both = read_state(fd, installation);
    assert(both && both->offset == 0 && both->state.generation == 1);
    const auto &state = both->state;
    assert(state.registration.fedora == parse_id(argv[3]));
    assert(state.registration.userdata == parse_id(argv[4]));
    assert(state.registration.super == parse_id(argv[5]));
    assert(state.registration.rescue == InstallId{});
    assert(state.epoch == parse_id(argv[6]) && state.probes == 0);
    assert(!read_state(fd, state.registration.fedora));
    const char damaged = 0;
    assert(pwrite(fd, &damaged, 1, 0) == 1);
    const auto backup = read_state(fd, installation);
    assert(backup && backup->offset == second_record && backup->state.epoch == state.epoch);
    assert(close(fd) == 0);
}
CPP
"${CXX:-c++}" "${flags[@]}" -I"$here/../../boot/image/boot-selector" "$work/readback.cpp" -o "$work/readback"
"$work/readback" "$work/state.img" "$state" "$fedora" "$android" "$super" "$epoch"
printf '%s\n' 'Boot state image registration and redundant record readback passed.'

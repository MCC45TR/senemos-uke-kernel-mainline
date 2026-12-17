// SPDX-License-Identifier: MIT
// Synthetic PC fixture, using the same on-disk encoding as the boot selector.
#include "../../boot/image/boot-selector/state.hpp"
#include <fcntl.h>

int main(int argc, char **argv) {
    using namespace uke::boot_selector;
    if (argc != 6) return 2;
    State state;
    state.installation = parse_id(argv[1]);
    state.registration = {parse_id(argv[2]), parse_id(argv[3]), parse_id(argv[4]), {}};
    state.epoch = parse_id(argv[5]);
    state.preferred = Target::android;
    if (!state.registration.valid(state.installation)) return 3;
    const int fd = open("state", O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 || ftruncate(fd, partition_bytes)) return 4;
    // Exercise both redundant records and re-read the preference.
    state = save(fd, state);
    state = save(fd, state);
    auto current = read_state(fd, state.installation);
    if (!current || current->state.generation != 2 ||
        current->state.preferred != Target::android ||
        !current->state.registration.valid(state.installation)) return 5;
    return close(fd) == 0 ? 0 : 6;
}

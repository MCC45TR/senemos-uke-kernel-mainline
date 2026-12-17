// SPDX-License-Identifier: MIT
// Apply the production Uke property parser to real AVB descriptors.
// No compatibility header and no security level borrowed from another ROM.
#include "../../boot/image/boot-avb-core.hpp"

int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    using namespace uke_boot_avb;
    const auto policy = primary_policy(read(argv[1], 256, 8192));
    if (policy.flags || policy.direct_boot_chain ||
        uke_boot_version_source(policy) != UkeBootVersionSource::PrimaryVbmeta) {
        std::cerr << "Missing or invalid primary boot version or security patch\n";
        return 1;
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

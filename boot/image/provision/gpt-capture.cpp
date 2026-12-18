// SPDX-License-Identifier: MIT
// Capture GPT metadata and the verified Android slot in the provisioning profile.
#include "android-capture.hpp"

#include <iostream>

namespace {
using namespace uke::provision;

void capture(int fd, std::uint64_t capacity, unsigned sector, const std::string &unit) {
    const auto disk = geometry(capacity, sector);
    const auto ranges = read_snapshot(fd, disk);
    check_snapshot(ranges, disk);
    require(matches_snapshot(fd, ranges), "GPT changed during capture");
    std::cout << "UKE-GPT-CAPTURE 1\n" << sector << ' ' << capacity << ' ' << unit << '\n';
    for (const auto &region : ranges)
        std::cout << region.name << ' ' << region.offset << ' ' << region.bytes.size() << ' ' << digest(region.bytes) << '\n';
    for (const auto &region : ranges)
        std::cout.write(reinterpret_cast<const char *>(region.bytes.data()), static_cast<std::streamsize>(region.bytes.size()));
    require(static_cast<bool>(std::cout.flush()), "Could not send GPT capture");
}

void capture_live() {
    const auto parent = userdata_lun();
    const File input(fs::path("/dev") / parent.filename());
    const auto disk = verify_lun(input.fd, parent);
    capture(input.fd, disk.capacity, disk.sector, ufs_unit(parent));
}

std::string receive_request() {
    std::string request;
    for (char next; std::cin.get(next);) {
        if (next == '\n') return request;
        require(request.size() < 256 && next >= ' ' && next <= '~', "Invalid capture request");
        request += next;
    }
    throw std::runtime_error("Incomplete capture request");
}

struct BootBackup {
    std::string_view role;
    int fd;
    std::uint64_t capacity;
};

constexpr std::uint64_t max_vbmeta = 1024 * 1024;
constexpr std::array<std::string_view, 3> boot_roles{"boot", "vbmeta", "vbmeta_system"};

void verify_boot_partition(const BootBackup &image) {
    require(image.role == "boot" ? image.capacity == 96 * max_vbmeta :
            (image.capacity >= 4096 && image.capacity <= max_vbmeta && image.capacity % 4096 == 0),
            "Unexpected Android boot partition geometry");
    const std::string_view magic = image.role == "boot" ? "ANDROID!" : "AVB0";
    const auto bytes = read_at(image.fd, 0, magic.size());
    require(std::equal(bytes.begin(), bytes.end(), magic.begin()), "Expected an installed Android boot chain");
}

void report_boot_partition(std::ostream &output, const BootBackup &image, std::uint64_t length) {
    verify_boot_partition(image);
    require(image.role == "boot" ? length == image.capacity : (length >= 256 && length <= image.capacity),
            "Invalid boot chain verification length");
    output << image.role << ' ' << length << ' '
           << hash_android_prefix(image.fd, {{0, image.capacity, false}}, length) << '\n';
}

void send_boot_backup(std::ostream &output, const BootBackup &image) {
    for (std::uint64_t offset = 0; offset < image.capacity;) {
        const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(256 * 1024, image.capacity - offset));
        const auto bytes = read_at(image.fd, offset, length);
        output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(output), "Could not send Android boot backup");
        offset += bytes.size();
    }
}

struct AndroidStorage {
    const fs::path parent = userdata_lun();
    const File disk{fs::path("/dev") / parent.filename()};
    const Geometry geometry = verify_lun(disk.fd, parent);
    const Snapshot ranges = read_snapshot(disk.fd, geometry);
    const std::string unit = ufs_unit(parent);
    const AndroidBlock misc{"misc", parent};

    AndroidStorage() {
        check_snapshot(ranges, geometry);
        require(misc.capacity == 4 * 1024 * 1024, "Unexpected Android misc length");
        verify_misc(misc.input.fd, {0, misc.capacity});
    }

    void check(std::string_view slot) const {
        verify_misc(misc.input.fd, {0, misc.capacity});
        verify_capture_slot(slot);
        const auto current = verify_lun(disk.fd, parent);
        require(current.capacity == geometry.capacity && current.sector == geometry.sector &&
                ufs_unit(parent) == unit && matches_snapshot(disk.fd, ranges), "Android storage changed during capture");
    }

    void report_gpt(std::ostream &output, std::string_view slot, std::string_view nonce) const {
        output << slot << ' ' << unit << ' ' << nonce << '\n';
        for (const auto &region : ranges)
            output << region.name << ' ' << digest(region.bytes) << '\n';
    }
};

void capture_android(std::string_view request, bool backup) {
    const auto slot = token(request, ' ');
    const auto nonce = token(request, ' ');
    require((slot == "a" || slot == "b") && valid_digest(nonce), "Invalid Android capture slot or challenge");
    std::array<std::uint64_t, android_physical.size() + android_logical.size()> lengths{};
    auto remaining = max_disk;
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        lengths[i] = number(i + 1 == lengths.size() ? request : token(request, ' '));
        require(lengths[i] && lengths[i] <= remaining, "Invalid Android capture image length");
        remaining -= lengths[i];
    }

    verify_capture_slot(slot);
    const AndroidStorage storage;
    const AndroidBlock super("super", storage.parent);
    const auto suffix = "_" + std::string(slot);
    const auto layout = read_super(super.input.fd, super.capacity, slot == "a" ? 0 : 1);
    std::ostringstream report;
    report << (backup ? "UKE-ANDROID-CAPTURE 2\n" : "UKE-ANDROID-CAPTURE 1\n");
    storage.report_gpt(report, slot, nonce);
    std::size_t index = 0;
    std::vector<std::unique_ptr<AndroidBlock>> physical;
    const AndroidBlock *child = nullptr;
    for (const auto role : android_physical) {
        const auto &device = physical.emplace_back(std::make_unique<AndroidBlock>(std::string(role) + suffix, storage.parent));
        if (role == "vbmeta_system") child = device.get();
        const auto length = lengths[index++];
        report << role << ' ' << length << ' '
               << hash_android_prefix(device->input.fd, {{0, device->capacity, false}}, length) << '\n';
    }
    for (const auto role : android_logical) {
        const auto part = layout.partitions.find(std::string(role) + suffix);
        require(part != layout.partitions.end(), "Required Android logical image is missing");
        const auto length = lengths[index++];
        report << role << ' ' << length << ' ' << hash_android_prefix(super.input.fd, part->second, length) << '\n';
    }
    const auto verify_same_slot = [&] {
        storage.check(slot);
        require(layout.unchanged(super.input.fd, read_at), "Android super metadata changed during capture");
    };
    if (backup) {
        require(child, "Android system metadata partition is missing");
        const AndroidBlock boot("boot" + suffix, storage.parent), root("vbmeta" + suffix, storage.parent);
        const std::array<BootBackup, 3> images{{
            {"boot", boot.input.fd, boot.capacity},
            {"vbmeta", root.input.fd, root.capacity},
            {"vbmeta_system", child->input.fd, child->capacity},
        }};
        for (const auto &image : images) report_boot_partition(report, image, image.capacity);
        verify_same_slot();
        std::cout << report.str() << std::flush;
        require(static_cast<bool>(std::cout), "Could not send Android boot backup headers");
        for (const auto &image : images) send_boot_backup(std::cout, image);
        verify_same_slot();
        std::cout << "END ANDROID2\n";
    } else {
        verify_same_slot();
        std::cout << report.str() << "END ANDROID1\n";
    }
    require(static_cast<bool>(std::cout.flush()), "Cannot send Android slot capture");
}

void capture_bootchain(std::string_view request) {
    const auto slot = token(request, ' '), nonce = token(request, ' ');
    require((slot == "a" || slot == "b") && valid_digest(nonce), "Invalid boot chain slot or challenge");
    std::array<std::uint64_t, boot_roles.size()> lengths{};
    for (std::size_t i = 0; i < lengths.size(); ++i)
        lengths[i] = number(i + 1 == lengths.size() ? request : token(request, ' '));
    require(lengths[0] == 96 * max_vbmeta && lengths[1] >= 256 && lengths[1] <= max_vbmeta &&
            lengths[2] >= 256 && lengths[2] <= max_vbmeta, "Invalid boot chain verification lengths");

    verify_capture_slot(slot);
    const AndroidStorage storage;
    const auto suffix = "_" + std::string(slot);
    std::ostringstream report;
    report << "UKE-BOOTCHAIN-CAPTURE 1\n";
    storage.report_gpt(report, slot, nonce);
    std::array<std::unique_ptr<AndroidBlock>, boot_roles.size()> devices;
    for (std::size_t i = 0; i < boot_roles.size(); ++i) {
        auto &device = devices[i] = std::make_unique<AndroidBlock>(std::string(boot_roles[i]) + suffix, storage.parent);
        report_boot_partition(report, {boot_roles[i], device->input.fd, device->capacity}, lengths[i]);
    }
    storage.check(slot);
    std::cout << report.str() << "END BOOTCHAIN1\n";
    require(static_cast<bool>(std::cout.flush()), "Cannot send boot chain verification");
}

} // namespace

int main(int argc, char **argv) {
    try {
#ifdef UKE_GPT_CAPTURE_TEST
        if (argc == 6 && std::string_view(argv[1]) == "--super-fixture") {
            const File input(argv[2]);
            struct stat info{};
            const std::string_view slot(argv[3]);
            require(fstat(input.fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
                    (slot == "a" || slot == "b"), "A regular Android super fixture and slot are required");
            const auto layout = read_super(input.fd, static_cast<std::uint64_t>(info.st_size), slot == "a" ? 0 : 1);
            const auto part = layout.partitions.find(std::string(argv[4]) + "_" + std::string(slot));
            require(part != layout.partitions.end(), "Android fixture logical image is missing");
            std::cout << hash_android_prefix(input.fd, part->second, number(argv[5])) << '\n';
            return 0;
        }
        if (argc == 3) {
            require(receive_request() == "GET GPT1", "Invalid GPT capture request");
            const File input(argv[1]);
            struct stat info{};
            const std::string_view sector(argv[2]);
            require(fstat(input.fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
                    (sector == "512" || sector == "4096"), "A regular GPT image is required");
            capture(input.fd, static_cast<std::uint64_t>(info.st_size), sector == "512" ? 512U : 4096U, "-");
            return 0;
        }
#else
        (void)argv;
#endif
        require(argc == 1, "Invalid capture arguments");
        verify_profile("senemos.boot=provision-v1");
        raw_serial();
        const auto request = receive_request();
        constexpr std::string_view android = "GET ANDROID1 ";
        constexpr std::string_view backup = "GET ANDROID2 ";
        constexpr std::string_view bootchain = "GET BOOTCHAIN1 ";
        if (request == "GET GPT1") {
            capture_live();
        } else if (request.compare(0, backup.size(), backup) == 0) {
            capture_android(std::string_view(request).substr(backup.size()), true);
        } else if (request.compare(0, bootchain.size(), bootchain) == 0) {
            capture_bootchain(std::string_view(request).substr(bootchain.size()));
        } else {
            require(request.compare(0, android.size(), android) == 0, "Invalid capture request");
            capture_android(std::string_view(request).substr(android.size()), false);
        }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

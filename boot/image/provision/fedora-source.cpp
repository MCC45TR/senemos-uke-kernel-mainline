// SPDX-License-Identifier: MIT
// Offline Fedora source for a dedicated RAM-only boot. No device writes.
#include "fedora-channel.hpp"
#include "android-capture.hpp"

#include <iostream>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <zstd.h>

namespace {
using namespace uke::provision;
using uke::transfer::Channel;

// Keep the original exclusive descriptor open through both reads. The
// children receive only this file and their pipe, never the serial line.
template<class Consume>
void run(int fd, bool inspect, Consume consume) {
    int pipefd[2];
    require(pipe2(pipefd, O_CLOEXEC) == 0, "Cannot create source pipe");
    const File reader(pipefd[0]);
    const File nullfd("/dev/null", O_RDWR);
    const auto parent = getpid();
    const auto pid = fork();
    if (pid == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent ||
            dup2(nullfd.fd, STDIN_FILENO) < 0 || dup2(nullfd.fd, STDERR_FILENO) < 0 ||
            dup2(inspect ? nullfd.fd : pipefd[1], STDOUT_FILENO) < 0 ||
            dup2(fd, 3) < 0 || fcntl(3, F_SETFD, 0) || close_range(4, ~0U, 0)) _exit(125);
        if (inspect) execl("/usr/bin/e2fsck", "e2fsck", "-fn", "/proc/self/fd/3", nullptr);
        else execl("/usr/bin/e2image", "e2image", "-ra", "/proc/self/fd/3", "-", nullptr);
        _exit(126);
    }
    close(pipefd[1]);
    require(pid > 0, "Cannot start offline tool");
    try {
        std::array<unsigned char, 131072> buffer{};
        while (true) {
            const auto n = read(reader.fd, buffer.data(), buffer.size());
            if (n < 0 && errno == EINTR) continue;
            require(n >= 0, "Cannot read offline image");
            if (!n) break;
            consume(buffer.data(), static_cast<std::size_t>(n));
        }
    } catch (...) {
        kill(pid, SIGKILL);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        throw;
    }
    int status = 0;
    pid_t result;
    do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
    require(result == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            inspect ? "Read-only filesystem check failed" : "Allocated image read failed");
}

std::string measure(int fd, std::uint64_t bytes) {
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    require(hash && EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) == 1, "SHA-256 unavailable");
    run(fd, false, [&](const void* data, std::size_t n) {
        require(n <= bytes && EVP_DigestUpdate(hash.get(), data, n) == 1, "Invalid first pass");
        bytes -= n;
    });
    std::array<unsigned char, 32> result{};
    unsigned size = 0;
    require(!bytes && EVP_DigestFinal_ex(hash.get(), result.data(), &size) == 1 &&
            size == result.size(), "Incomplete first pass");
    std::string encoded;
    for (auto byte : result) {
        constexpr char digits[] = "0123456789abcdef";
        encoded += digits[byte >> 4];
        encoded += digits[byte & 15];
    }
    return encoded;
}

void transmit(Channel& link, int fd, std::uint64_t bytes) {
    std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> encoder(ZSTD_createCCtx(), ZSTD_freeCCtx);
    require(encoder && !ZSTD_isError(ZSTD_CCtx_setParameter(encoder.get(), ZSTD_c_compressionLevel, 1)) &&
            !ZSTD_isError(ZSTD_CCtx_setPledgedSrcSize(encoder.get(), bytes)), "Compression setup failed");
    auto compress = [&](const void* data, std::size_t size) {
        require(size <= bytes, "Source grew during backup");
        bytes -= size;
        ZSTD_inBuffer in{data, size, 0};
        std::array<char, 131072> buffer{};
        std::size_t left = 0;
        do {
            ZSTD_outBuffer out{buffer.data(), buffer.size(), 0};
            left = ZSTD_compressStream2(encoder.get(), &out, &in, size ? ZSTD_e_continue : ZSTD_e_end);
            require(!ZSTD_isError(left), "Compression failed");
            if (out.pos) link.send({buffer.data(), out.pos});
        } while (in.pos != size || (!size && left));
    };
    run(fd, false, compress);
    require(!bytes, "Incomplete second pass");
    compress(nullptr, 0);
}

void check_root(int fd, std::uint64_t bytes) {
    const auto sb = read_at(fd, 1024, 1024);
    constexpr char label[16] = "UKE_LINUX";
    require(little(sb, 56, 2) == 0xef53 && little(sb, 58, 2) == 1 && !(sb[96] & 4) &&
            little(sb, 24, 4) == 2 && little(sb, 4, 4) * 4096 == bytes && !little(sb, 0x150, 4) &&
            std::equal(label, label + 16, sb.begin() + 120), "Offline Fedora ext4 required");
}

template<class Verify>
void serve(Channel& link, int fd, std::uint64_t bytes, const std::string& pin, Verify verify) {
    require(valid_digest(pin) && link.line() == "UKE-FEDORA-1 " + std::to_string(bytes) + " " + pin,
            "Unexpected backup request");
    verify();
    check_root(fd, bytes);
    run(fd, true, [](const void*, std::size_t) {});
    const auto hash = measure(fd, bytes);
    verify();
    link.send(hash + "\n");
    transmit(link, fd, bytes);
    verify();
    link.finish();
}
} // namespace

int main(int argc, char** argv) try {
    using namespace uke::provision;
#ifdef UKE_FEDORA_TRANSFER_TEST
    require(argc == 4 && geteuid() != 0, "Fixture needs PAIR REGULAR_FILE GPT_SHA256");
    Channel link(argv[1], true);
    const File source(argv[2]);
    struct stat initial{};
    require(fstat(source.fd, &initial) == 0 && S_ISREG(initial.st_mode) && initial.st_size > 0 &&
            initial.st_uid == geteuid(), "Private regular fixture required");
    serve(link, source.fd, static_cast<std::uint64_t>(initial.st_size), argv[3], [&] {
        struct stat observed{};
        require(fstat(source.fd, &observed) == 0 && observed.st_size == initial.st_size &&
                observed.st_ctim.tv_sec == initial.st_ctim.tv_sec &&
                observed.st_ctim.tv_nsec == initial.st_ctim.tv_nsec, "Fixture changed");
    });
#else
    (void)argv;
    require(argc == 1, "No arguments accepted");
    verify_profile("senemos.boot=fedora-backup-v1");
    std::istringstream cmdline(uke::offline::read("/proc/cmdline"));
    unsigned targets = 0;
    for (std::string word; cmdline >> word && word != "--";) {
        if (word.rfind("rd.systemd.unit=", 0) == 0)
            require(word == "rd.systemd.unit=uke-fedora-backup.target" && ++targets == 1,
                    "Unexpected backup target");
        require(word.rfind("senemos.debug=", 0) != 0 && word.rfind("systemd.unit=", 0) != 0,
                "Conflicting backup command line");
    }
    require(targets == 1, "Dedicated offline backup target required");
    require(fs::canonical("/dev/ttyGS0") == "/dev/ttyGS0" && isatty(STDIN_FILENO) &&
            fs::equivalent("/proc/self/fd/0", "/dev/ttyGS0"), "Expected the Uke USB serial line");
    Channel link("/etc/uke-backup-pair", true);
    const auto parent = userdata_lun();
    const File disk(fs::path("/dev") / parent.filename());
    const auto geometry = verify_lun(disk.fd, parent);
    require(geometry.sector == 4096, "Expected a Uke 4K device");
    const auto ranges = read_snapshot(disk.fd, geometry);
    const auto header = check_snapshot(ranges, geometry);
    check_entries(ranges, header, geometry);
    Bytes snapshot;
    for (const auto& part : ranges)
        snapshot.insert(snapshot.end(), part.bytes.begin(), part.bytes.end());
    const AndroidBlock misc("misc", parent);
    require(misc.capacity == 4194304, "Unexpected misc size");
    const AndroidBlock data("userdata", parent);
    const auto sys = fs::canonical(fs::path("/sys/class/block") / data.device.filename());
    require(sys.parent_path() == parent, "Unexpected userdata unit");
    const auto index = number(uke::offline::trim(uke::offline::read((sys / "partition").string())));
    require(index && index <= header.entries, "Invalid userdata number");
    const auto entry = entry_at(ranges, static_cast<unsigned>(index - 1));
    const auto first = entry_value(entry, 32), last = entry_value(entry, 40);
    require(has_name(entry, "userdata") && data.capacity == (last - first + 1) * geometry.sector &&
            number(uke::offline::trim(uke::offline::read((sys / "start").string()))) == first * 8,
            "GPT and userdata mapping disagree");
    for (unsigned i = 0; i < header.entries; ++i) {
        const auto part = entry_at(ranges, i);
        require(!has_name(part, "linux") && !has_name(part, "uke_boot_state"),
                "Only a Fedora-only userdata layout is supported");
    }
    serve(link, data.input.fd, data.capacity, digest(snapshot), [&] {
        verify_misc(misc.input.fd, {0, misc.capacity});
        require(matches_snapshot(disk.fd, ranges) && userdata_lun() == parent &&
                fs::is_empty(sys / "holders"), "Storage changed or in use");
    });
#endif
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}

// SPDX-License-Identifier: MIT
// Offline PC comparison only. No changes to the running kernel policy.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sepol/sepol.h>
#include <sepol/policydb/services.h>

using Sid = sepol_security_id_t;
static Sid lookup(const char* context) {
    Sid id{};
    if (sepol_context_to_sid(context, std::strlen(context) + 1, &id) || !id) {
        std::fprintf(stderr, "Unresolved context %s\n", context);
        std::exit(2);
    }
    return id;
}

static bool allowed(Sid from, Sid to, const char* type, const char* permission) {
    sepol_security_class_t cls{};
    sepol_access_vector_t request{};
    sepol_av_decision decision{};
    if (sepol_string_to_security_class(type, &cls) ||
        sepol_string_to_av_perm(cls, permission, &request) || !request ||
        sepol_compute_av(from, to, cls, request, &decision)) {
        std::fprintf(stderr, "Cannot evaluate %s.%s\n", type, permission);
        std::exit(2);
    }
    bool ok = (decision.allowed & request) == request;
    std::printf("  %s.%s %s\n", type, permission, ok ? "allow" : "deny");
    return ok;
}

static bool service(Sid init, Sid binary, const char* name) {
    sepol_security_class_t process{};
    Sid next{};
    char* context = nullptr;
    size_t bytes{};
    if (sepol_string_to_security_class("process", &process) ||
        sepol_transition_sid(init, binary, process, &next) || !next ||
        sepol_sid_to_context(next, &context, &bytes) || !context) {
        std::fprintf(stderr, "Cannot compute transition for %s\n", name);
        std::exit(2);
    }
    std::printf("%s -> %s\n", name, context);
    std::free(context);
    bool ok = next != init;
    ok &= allowed(init, next, "process", "transition");
    ok &= allowed(init, next, "process2", "nnp_transition");
    ok &= allowed(init, next, "process2", "nosuid_transition");
    ok &= allowed(next, init, "fd", "use");
    ok &= allowed(init, binary, "file", "execute");
    ok &= allowed(next, binary, "file", "entrypoint");
    return ok;
}

int main(int argc, char** argv) {
    if (argc != 5) {
        std::fprintf(stderr, "Usage: %s POLICY INIT_CONTEXT APEXD_FILE SERVICEMANAGER_FILE\n", argv[0]);
        return 2;
    }
    auto* file = std::fopen(argv[1], "re");
    if (!file) return 2;
    int status = sepol_set_policydb_from_file(file);
    std::fclose(file);
    if (status) return 2;
    const auto init = lookup(argv[2]);
    bool ok = service(init, lookup(argv[3]), "apexd");
    ok &= service(init, lookup(argv[4]), "servicemanager");
    return ok ? 0 : 1;
}

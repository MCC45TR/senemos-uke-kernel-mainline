// SPDX-License-Identifier: GPL-2.0-only
// Linked only into the disposable ARM64 VM. No guest or host hardware operations.
#include "uke-luks.h"
#include <openssl/hmac.h>
#include <sys/random.h>
#include <cstring>
#include <cstdlib>
extern "C" void dm_udev_set_sync_support(int);

int hwkm_request(uke_luks& w, bool create) {
    dm_udev_set_sync_support(0);
    if (create && getrandom(w.wrapped, sizeof(w.wrapped), 0) != sizeof(w.wrapped)) return -1;
    const unsigned char info[] = "uke/hwkm/luks2/slot/v1\x01";
    unsigned char mock_secret[32], prk[32];
    const char* device = getenv("FIXTURE_WRONG") ? "other" : "local";
    return HMAC(EVP_sha256(), device, 5, w.wrapped, sizeof(w.wrapped), mock_secret, nullptr) &&
        HMAC(EVP_sha256(), w.uuid, sizeof(w.uuid), mock_secret, sizeof(mock_secret), prk, nullptr) &&
        HMAC(EVP_sha256(), prk, sizeof(prk), info, sizeof(info)-1, w.slot_key, nullptr) ? 0 : -1;
}

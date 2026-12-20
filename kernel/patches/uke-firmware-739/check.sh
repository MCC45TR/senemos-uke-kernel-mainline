#!/bin/bash
set -eu
# SPDX-License-Identifier: GPL-2.0-only
src=$(realpath "$1")
tmp=$(mktemp -d)
trap 'rm -f "$tmp/ssc-unit.c" "$tmp/ssc-unit.o" "$tmp/ssc-unit"; rmdir "$tmp"' EXIT
cd "$tmp"
driver="$src"/drivers/iio/common/uke-ssc/uke-ssc-iio.c
{
cat <<'C'
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <errno.h>
typedef uint32_t u32;
typedef int64_t s64;
typedef uint8_t u8;
struct uke_ssc_view { const u8 *data; size_t size; };
struct uke_ssc_event { u32 message; uint64_t ticks; struct uke_ssc_view payload; };
C
sed -n '/^enum ssc_kind {/,/};$/p;/^static int ssc_feature_event(/,/^}/p' "$driver"
cat <<'C'
#define CHECK(k, msg, bytes, want) do { \
 const struct uke_ssc_event e = {msg, 1, {(const u8 *)(bytes),sizeof(bytes)-1}}; \
 s64 value = -99; int ret = ssc_feature_event(k, &e, &value); \
 s64 goal = (want); assert(goal<0 ? ret == goal && value == -99 : !ret && value == (s64)(want)); \
} while(0)
int main(void) {
 CHECK(SSC_STEPS,775,"\010\0",0);
 CHECK(SSC_STEPS,1028,"\010\x80\1",128);
 CHECK(SSC_STEPS,1028,"\010\xff\xff\xff\xff\x0f",4294967295LL);
 CHECK(SSC_STEPS,1028,"\010\xff\xff\xff\xff\x10",-EBADMSG);
 CHECK(SSC_STEPS,1028,"\010\x81\0",-EBADMSG);
 CHECK(SSC_STEPS,1028,"\010\1\010\1",-EBADMSG);
 CHECK(SSC_STEPS,1028,"\010\x81",-EBADMSG);
 CHECK(SSC_STEPS,1028,"",-EBADMSG);
 CHECK(SSC_ORIENT,776,"\010\3",3);
 CHECK(SSC_ORIENT,776,"\010\4",-ERANGE);
 CHECK(SSC_ORIENT,775,"\010\1",-ENOMSG);
 CHECK(SSC_TILT,774,"",1);
 CHECK(SSC_SIGNIFICANT,772,"",1);
 CHECK(SSC_PERSIST_MOTION,769,"",1);
 CHECK(SSC_PERSIST_STILL,770,"",1);
 CHECK(SSC_TILT,772,"",-ENOMSG);
 CHECK(SSC_PERSIST_STILL,770,"\0",-EBADMSG);
 return 0;
}
C
} >ssc-unit.c
for cc in gcc clang; do
  "$cc" -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover -c ssc-unit.c -o ssc-unit.o
  gcc -fsanitize=undefined -o ssc-unit ssc-unit.o
  ./ssc-unit
  echo "PASS $cc"
done

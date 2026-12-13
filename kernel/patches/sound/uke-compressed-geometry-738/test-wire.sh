#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 || $# == 2 ]]
d=$(realpath -e -- "$1")/sound/soc/qcom/qdsp6
uapi=$(realpath -e -- "${2:-$1}")/include/uapi/sound/compress_params.h
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
{
    printf '#include <stdint.h>\n#define __packed __attribute__((packed))\n'
    cat "$uapi"
    awk '/^#define (APM_CMD_SET_CFG|PCM_LSB_ALIGNED|PCM_LITTLE_ENDIAN|MEDIA_FMT_ID_(AAC|FLAC|OPUS|PCM|MP3)|DATA_FORMAT_(FIXED_POINT|RAW_COMPRESSED)|PARAM_ID_MEDIA_FORMAT|APM_CMD_HDR_SIZE|APM_MODULE_PARAM_DATA_SIZE|AR_PCM_MAX_NUM_CHANNEL)[[:space:]]/ {print}
         /^struct (apm_cmd_header|apm_module_param_data|media_format|payload_media_fmt_(pcm|flac_t|opus_t|aac_t))[[:space:]]+[{]$/ {keep=1}
         keep {print}
         keep && /^}/ {keep=0; n++}
         END {if (n!=7) exit 1}' "$d/audioreach.h"
    awk '/^struct apm_sh_module_media_fmt_cmd [{]/ {keep=1}
         keep && /^$/ {if(++blocks==2)exit}
         keep {print}
         END {if(blocks!=2)exit 1}' "$d/audioreach.c"
    cat transport.h
    awk '/^static (int|bool) audioreach_(set_compr_media_format|pcm_word_size|pcm_channels_valid|shmem_set_media_format)\(/ {keep=1}
         keep {print}
         keep && /^}/ {keep=0; n++}
         END {if(n!=4)exit 1}' "$d/audioreach.c"
    cat tests.inc
} > "$tmp/check.c"
"${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
    -fno-sanitize-recover=all "$tmp/check.c" -o "$tmp/check"
"$tmp/check"

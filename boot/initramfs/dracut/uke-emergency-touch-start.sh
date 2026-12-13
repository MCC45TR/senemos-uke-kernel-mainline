#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail

compatible=/sys/firmware/devicetree/base/compatible
if [[ -r /etc/initrd-release && -r $compatible ]] &&
   tr '\000' '\n' < "$compatible" | grep -Fxq xiaomi,uke &&
   tr '\000' '\n' < "$compatible" | grep -Fxq qcom,sm7675 &&
   ! grep -Eq '(^|[[:space:]])senemos[.]debug=cdc-acm([[:space:]]|$)' /proc/cmdline; then
    # Early display handoff uses the normal signed DRM and touch drivers.
    if timeout 8s modprobe --ignore-install msm &&
       timeout 4s modprobe --ignore-install panel_xiaomi_o82 &&
       timeout 4s modprobe --ignore-install nt36532_uke_touch; then
        exec /usr/libexec/senemos-uke/uke-emergency-terminal "$@"
    fi
    printf '%s\n' 'Uke recovery terminal: the native display or touchscreen did not become available' >&2
fi
exec /usr/bin/sulogin "$@"

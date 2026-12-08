#!/usr/bin/bash
# Opt-in: for the wrapped command, also trust the public "Uke test module
# signing 2026" certificate in the built-in key list, then restore the source.
# The pinned certificate list (certs/x509_certificate_list) is unchanged.
set -Eeuo pipefail
[[ $# -ge 3 ]] || { echo "usage: $0 KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]" >&2; exit 2; }
kernel=$(realpath "$1"); layer=$(realpath "$2"); shift 2
src=$kernel/certs/system_certificates.S
cert=$layer/uke-test-cert.der
line=$'\t.incbin "certs/x509_certificate_list"'
(cd "$layer"; sha256sum -c --strict --quiet SHA256SUMS)
openssl x509 -inform DER -in "$cert" -noout -subject | grep -Fq 'Uke test module signing 2026'
[[ $(grep -Fxc "$line" "$src") == 1 ]]
saved=$(mktemp)
cp -p "$src" "$saved"
trap 'cp -p "$saved" "$src"; rm -f "$saved"' EXIT
awk -v line="$line" -v cert="$cert" '{print} $0==line {printf "\t.incbin \"%s\"\n", cert}' "$saved" > "$src"
[[ $(grep -Fxc $'\t.incbin "'"$cert"'"' "$src") == 1 ]]
printf 'Uke test module certificate layer: built-in key list extended for this build only.\n'
"$@"

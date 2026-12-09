#!/usr/bin/bash
# Opt-in: for the wrapped command, also trust the public "Uke test module
# signing 2026" certificate in the built-in key list, then restore the source.
# The pinned certificate list (certs/x509_certificate_list) is unchanged.
set -Eeuo pipefail
[[ $# -ge 3 ]] || { echo "usage: $0 KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]" >&2; exit 2; }
kernel=$(realpath -e -- "$1")
layer=$(realpath -e -- "$2")
shift 2
src=$kernel/certs/system_certificates.S
cert=$layer/uke-test-cert.der
line=$'\t.incbin "certs/x509_certificate_list"'
(cd "$layer"; sha256sum -c --strict --quiet SHA256SUMS)
[[ $(openssl x509 -inform DER -in "$cert" -noout -subject -nameopt RFC2253) == \
    'subject=CN=Uke test module signing 2026' ]]
[[ -f $src && ! -L $src && $cert != *$'\n'* && $cert != *$'\r'* ]]

exec {source_lock}<"${src%/*}"
flock -n "$source_lock" || { echo 'Another test certificate build is using this source tree.' >&2; exit 1; }
[[ $(grep -Fxc -- "$line" "$src") == 1 ]]
work=$(mktemp -d -- "${src%/*}/.uke-test-cert.XXXXXXXX")
restore_source=0
cleanup() {
    if (( restore_source )); then
        # A newer source timestamp makes an incremental build replace the test object.
        if ! touch -m -- "$work/original" || ! mv -f -- "$work/original" "$src"; then
            printf 'Could not restore %s. Original source saved at %s.\n' "$src" "$work/original" >&2
            exit 1
        fi
    fi
    rm -rf -- "$work"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
cp -p -- "$src" "$work/original"
cp -p -- "$src" "$work/modified"
cert=${cert//\\/\\\\}
cert=${cert//\"/\\\"}
UKE_TEST_CERT_PATH=$cert awk -v line="$line" '
    { print }
    $0 == line { printf "\t.incbin \"%s\"\n", ENVIRON["UKE_TEST_CERT_PATH"] }
' "$work/original" > "$work/modified"
restore_source=1
mv -f -- "$work/modified" "$src"
printf 'Uke test module certificate layer: built-in key list extended for this build only.\n'
"$@"

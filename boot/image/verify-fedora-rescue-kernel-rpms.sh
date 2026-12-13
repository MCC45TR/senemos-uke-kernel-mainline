#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Verify and extract the kernel inputs for the separate Fedora rescue producer.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# -ge 8 && $# -le 10 ]] || {
    echo "Usage: ${0##*/} CORE_RPM SOURCE_RPM RPM_TRUST_DB SIGNER_FINGERPRINT CORE_SHA256 SOURCE_SHA256 KERNEL_SOURCE_COMMIT NEW_OUTPUT [--with-removable-module-inputs] [--with-source-build-inputs]" >&2
    exit 2
}
core=$(realpath -e -- "$1")
source=$(realpath -e -- "$2")
trust=$(realpath -e -- "$3")
fingerprint=${4,,}
core_sha=$5
source_sha=$6
source_commit=$7
output=$(realpath -m -- "$8")
removable=false
source_build=false
for option in "${@:9}"; do
    case $option in
        --with-removable-module-inputs) [[ $removable == false ]]; removable=true ;;
        --with-source-build-inputs) [[ $source_build == false ]]; source_build=true ;;
        *) printf 'Unknown input option %s\n' "$option" >&2; exit 2 ;;
    esac
done
[[ -f $core && ! -L $1 && -f $source && ! -L $2 && -d $trust &&
   $fingerprint =~ ^[a-f0-9]{40}$ && $core_sha =~ ^[a-f0-9]{64}$ &&
   $source_sha =~ ^[a-f0-9]{64}$ && $source_commit =~ ^[a-f0-9]{40}$ &&
   ! -e $8 && ! -L $8 ]]

printf '%s  %s\n%s  %s\n' "$core_sha" "$core" "$source_sha" "$source" | sha256sum -c --strict --quiet
family=senemos-uke-linux-kernel-mainline-unstable
work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
for package in "$core" "$source"; do
    rpmkeys --dbpath "$trust" -Kv "$package" > "$work/signature"
    grep -Eiq "Header OpenPGP .*signature, key fingerprint: ${fingerprint}: OK$" "$work/signature"
done
query=(rpm -qp --dbpath "$trust")
metadata_format='%{NAME} %{VERSION} %{RELEASE} %{ARCH} %{EPOCHNUM} %{SOURCEPACKAGE} %{SOURCERPM} %{FILEDIGESTALGO}'
core_metadata=$("${query[@]}" --qf "$metadata_format" "$core")
read -r name version revision architecture epoch source_type origin digest_algorithm <<< "$core_metadata"
[[ $name == "$family-core" && $architecture == aarch64 && $epoch == 0 &&
   $source_type == '(none)' && $digest_algorithm == 8 &&
   $version =~ ^[1-9][0-9]*\.[0-9]+\.[0-9]+$ && $revision =~ ^[1-9][0-9]*\.fc[0-9]+$ &&
   $origin == "$family-$version-$revision.src.rpm" ]]
source_metadata=$("${query[@]}" --qf "$metadata_format" "$source")
[[ $source_metadata == "$family $version $revision aarch64 0 1 (none) 8" ]]

release=$version-${revision%%.*}-unstable
modules=usr/lib/modules/$release
updates=usr/lib/senemos/kernel-updates/$release
share=usr/share/senemos/uke/$release
certificate=$share/module-signing.x509
config=$modules/config
inventory=$updates/modules.sha256
codec=$updates/boot-image
stamp=$share/source-commit
paths=("$certificate" "$config" "$inventory" "$codec" "$stamp"
       "$modules/"{modules.dep,modules.alias,modules.softdep})
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
module_lists=("$here/../initramfs/dracut/unified/rescue-modules.list")
if [[ $removable == true ]]; then
    module_lists+=("$here/../initramfs/dracut/unified/rescue-usb-host-modules.list")
fi
cat -- "${module_lists[@]}" > "$work/module-load"
mapfile -t first_stage < "$work/module-load"
for path in "${first_stage[@]}"; do paths+=("$modules/$path"); done
printf './%s\n' "${paths[@]}" > "$work/selected"
"${query[@]}" --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "$core" > "$work/header-digests"

result=$work/result
mkdir -- "$result"
(
    cd -- "$result"
    rpm2cpio "$core" | cpio -id --quiet --no-absolute-filenames --pattern-file="$work/selected"
    for path in "${paths[@]}"; do
        [[ -f $path && ! -L $path && $(realpath -e -- "$path") == "$result/$path" ]]
        awk -F '\t' -v name="/$path" '
            $1 == name && NF == 2 && length($2) == 64 { print $2 "  " substr($1,2); count++ }
            END { exit count != 1 }
        ' "$work/header-digests"
    done > "$work/payload.sha256"
    sha256sum -c --strict --quiet "$work/payload.sha256"
    printf '%s\n' "$source_commit" | cmp - "$stamp"
    for flag in ARM64_4K_PAGES INITRAMFS_FORCE CMDLINE_FORCE MODULE_SIG_FORCE SYSTEM_TRUSTED_KEYRING; do
        grep -Fxq "CONFIG_$flag=y" "$config"
    done
    if [[ $removable == true ]]; then
        for flag in BLK_DEV_SD USB_XHCI_HCD USB_XHCI_PLATFORM USB_STORAGE USB_ROLE_SWITCH EXT4_FS XFS_FS; do
            grep -Fxq "CONFIG_$flag=y" "$config"
        done
        awk '
            NR == FNR { if (order[$1]) exit 1; order[$1] = FNR; next }
            { sub(/:$/, "", $1) }
            $1 in order {
                if (seen[$1]++) exit 1
                for (i = 2; i <= NF; i++)
                    if (!order[$i] || order[$i] >= order[$1]) exit 1
            }
            END { if (length(seen) != length(order)) exit 1 }
        ' "$work/module-load" "$modules/modules.dep"
    fi
    openssl x509 -inform DER -in "$certificate" -noout
    readelf -hW "$codec" | grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$'
    for path in "${first_stage[@]}"; do
        awk -v path="$path" '
            $2 == path && NF == 2 { print $1 "  " path; count++ }
            END { exit count != 1 }
        ' "$inventory"
    done > "$work/rescue-modules.sha256"
    (cd -- "$modules"; sha256sum -c --strict --quiet "$work/rescue-modules.sha256")
)

manifest_hash=$(sha256sum < "$work/payload.sha256")
cert_hash=$(sha256sum < "$result/$certificate")
jq -n --arg release "$release" --arg evr "$version-$revision" --arg source "$source_commit" \
    --arg signing_fingerprint "$fingerprint" --arg source_rpm_sha256 "$source_sha" \
    --arg core_rpm_sha256 "$core_sha" --arg core_payload_sha256 "${manifest_hash%% *}" \
    --arg module_certificate_sha256 "${cert_hash%% *}" '
    {schema_version:1, architecture:"aarch64", kernel_release:$release, kernel_rpm_evr:$evr,
     kernel_source_commit:$source, $signing_fingerprint, $source_rpm_sha256, $core_rpm_sha256,
     $core_payload_sha256, $module_certificate_sha256}
' > "$result/kernel-inputs.json"
install -m0444 -- "$work/payload.sha256" "$result/kernel-inputs.sha256"

if [[ $source_build == true ]]; then
    spec=$family.spec
    source_top=$result/source-build
    mkdir -p -- "$source_top/SPECS" "$source_top/SOURCES"
    "${query[@]}" --qf '[%{FILENAMES}\t%{FILEDIGESTS}\t%{FILEMODES:perms}\t%{FILEFLAGS:fflags}\n]' "$source" > "$work/source-header"
    awk -F '\t' -v spec="$spec" '
        NF != 4 || $1 !~ /^[a-zA-Z0-9][a-zA-Z0-9_.+-]*$/ || length($2) != 64 ||
            $2 !~ /^[a-f0-9]+$/ || $3 !~ /^-/ || seen[$1]++ { exit 1 }
        $1 == spec { if ($4 != "s") exit 1; main++; next }
        $4 != "" { exit 1 }
        END { if (main != 1 || NR < 2) exit 1 }
    ' "$work/source-header"
    (
        cd -- "$source_top/SOURCES"
        rpm2cpio "$source" | cpio -id --quiet --no-absolute-filenames
        find . -mindepth 1 -printf '%f\n' | sort > "$work/extracted-source-names"
        cut -f1 "$work/source-header" | sort | cmp -- - "$work/extracted-source-names"
        while IFS=$'\t' read -r asset digest _; do
            [[ -f $asset && ! -L $asset ]]
            printf '%s  %s\n' "$digest" "$asset"
        done < "$work/source-header" | sha256sum -c --strict --quiet
        mv -T -- "$spec" "../SPECS/$spec"
    )
    awk -F '\t' -v spec="$spec" '$1 == spec {print $2 "  SPECS/" $1; next}
        {print $2 "  SOURCES/" $1}' "$work/source-header" > "$source_top/SHA256SUMS"
    (cd -- "$source_top"; sha256sum -c --strict --quiet SHA256SUMS)
fi

mv -T --no-clobber -- "$result" "$output"
[[ ! -e $result ]]

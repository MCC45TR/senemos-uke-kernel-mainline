#!/usr/bin/bash
set -Eeuo pipefail
[[ $# == 4 ]]
spec=$1 root=$2 release=$3 normal_parent=$4
[[ $normal_parent =~ ^[1-9][0-9]*$ ]]
family=senemos-uke-linux-kernel-mainline-unstable
evr=$(rpmspec --target aarch64 -q --srpm --qf '%{VERSION}-%{RELEASE}' "$spec")
packages=$(rpmspec --target aarch64 -q --qf '%{NAME} %{ARCH}\n' "$spec")
[[ $packages == "$(printf '%s\n' "$family aarch64" "$family-core aarch64" "$family-singleboot aarch64" "$family-devel noarch")" ]]
parsed=$(rpmspec --target aarch64 --parse "$spec")
grep -Fxq "Provides: kernel-uname-r($release)" <<< "$parsed"
grep -Fxq "Provides: uke-kernel-devel-uname-r($release)" <<< "$parsed"
grep -Fxq 'Provides: uke-kernel(merged-layout-v1) = 1' <<< "$parsed"
grep -Fxq 'Requires: uke-control >= 2.17.0-60' <<< "$parsed"
for alias in modules dtbs boot; do
    grep -Fxq "Requires: $family-$alias = $evr" <<< "$parsed"
    grep -Fxq "Provides: $family-$alias = $evr" <<< "$parsed"
done
if grep -Eq "^Conflicts: $family(-core|-singleboot)?$|^%(pre|post|preun|postun|pretrans|posttrans|trigger[a-z]*)($|[[:space:]])" <<< "$parsed"; then
    exit 1
fi
obsoletes=$(awk '
    /^%package([[:space:]]|$)/ { package=$0 }
    /^Obsoletes:/ { print package "\t" $0 }
' <<< "$parsed")
dist=$(rpm --eval '%{?dist}')
read -r version packaged_release < <(rpmspec --target aarch64 -q --srpm --qf '%{VERSION} %{RELEASE}\n' "$spec")
revision=${packaged_release%$dist}
[[ $revision =~ ^[1-9][0-9]*$ && $release == "$version-$revision-unstable" ]]
[[ $dist == .fc46 ]]
[[ $obsoletes == "$(printf '%s\t%s' '%package singleboot' "Obsoletes: uke-senemos-dtbo <= 1.0-1$dist")" ]]
grep -Fxq "Provides: uke-senemos-dtbo = 1.0-1$dist" <<< "$parsed"
grep -Fxq 'Provides: uke-dtbo(recovered-source-cohort-v1) = 1' <<< "$parsed"
identity=$root/usr/share/senemos/uke/$release
bundle=$root/usr/lib/senemos/kernel-updates/$release
[[ -s $root/usr/src/kernels/$release/Module.symvers && -x $root/usr/src/kernels/$release/prepare-host ]]
[[ $(readlink "$root/usr/lib/senemos/default-boot.img") == "kernel-updates/$release/userdata.img" ]]
[[ -s $root/usr/lib/modules/$release/vmlinuz && -s $bundle/linux.img && -s $bundle/userdata.img ]]
grep -Fxq "kernel_release=$release" "$bundle/manifest"
jq -e --arg release "$release" --arg name "$family-singleboot" '
    .kernel_release==$release and .package==$name and .automatic_kernel_activation==false
' "$root/usr/share/senemos/uke/singleboot.json" >/dev/null
jq -e --argjson normal_parent "$normal_parent" --arg release "$release" --arg source "$(< "$identity/source-commit")" --arg family "$family" --arg version "$version" --arg revision "$revision" '
    .kernel_release==$release and .source_commit==$source and .upstream_version==$version and .rpm_revision==$revision and
    .publication.family==$family and .publication.parent_copr_build==11360575 and
    .publication.source_kernel_release=="7.3.5-13-unstable" and .publication.source_rpm_revision=="13" and
    .publication.usb_type_archive_sha256=="38341d486c2e5d369bcf9548b4b76f11aae34072710c4d6967a8508372c62da6" and
    .publication.normal_parent_copr_build==$normal_parent and
    .publication.fcc_observation_check_copr==11367029 and .publication.rproc_wakeup_check_copr==11367147 and
    .publication.fcc_rproc_archive_sha256=="deaac33f3aea860085447177864d8c136b1abc314d099c0e97557bd47290f150" and
    .publication.battery_status_burst_check_copr==11366742 and
    .publication.battery_status_burst_archive_sha256=="23686f0c6ddcc0d5780fef26ad04b10a35a9727c2e88bf8cfea784ea7240790f" and
    .publication.gpi_combined_archive_sha256=="9a78ae2eb6a1b8d5ebf179cc53e7aa1d3cebd348c8b182699e7453aeea5c93f7" and
    .publication.pstore_layout_check_copr==11366271 and .publication.backlight_minimum_check_copr==11362478 and
    .publication.pstore_header_sha256=="a356b29e812917478125d512bc9740f0f95ad96131bc2eb0d2dd39137989a545" and
    .publication.ktz_oem_minimum_archive_sha256=="a867c77b9e0541c26fb44b0fdc4d6bd10b2e8339b62f7075803752f3fbe60c04" and
    .publication.feedback_layout_check_copr==11366032 and .publication.geni_cleanup_check_copr==11365942 and
    .publication.feedback_geni_archive_sha256=="e7842ecb237472c4df8a67db6111a95ff7cc3c9686ee62235210cc800f41aecf" and
    .publication.audio_transport_check_copr==11365888 and
    .publication.charge_policy_check_copr==11365780 and
    .publication.transport_charge_archive_sha256=="60094e1242e5295e529535522ce2bf022043a5ffe788cd987c70c6a797bded1c" and
    .publication.recovered_dtbo_rpm_sha256=="549a5827f2cab21b45a4be5bb740bffb35a2306a1bc4f5dcdbcdc5e414bbab9b" and .publication.recovered_dtbo_qualification_copr==11365790 and
    .publication.root_probe_archive_sha256=="ec8089f869207cffa482a66f94c936070cffce9a566f95a93da9fb61e2112f92" and
    .publication.observation_archive_sha256=="6a83498907f2c772b5222ba6edbacc611e766a1070b3d336a1a76183dcc849a0" and .publication.display_archive_sha256=="f93e2bef07dae46800cd2729ace96ebb9cacc8db34b171988b57d48fb0c544b1" and
    .publication.charge_band_epoch_archive_sha256=="997925be73a2539ec0b05c3cae5e7cfe01ffbabc43cb6c42cc11a4f3803816d5" and
    .publication.vi_diagnostic_archive_sha256=="b8e5f7f4e475f2d70ca3e0ab01883249dc471daee5eb670a04edd15d2510a46f" and
    .publication.charge_observation_archive_sha256=="e402a1b6969008f8525947cb1e2d77efe37460673396ad3a5938213ad73c8be2" and .speaker_gain_ceiling==223
' "$identity/source-composition.json" >/dev/null
audio_release=7.3.5-13u
driver=uke${audio_release//./_}
[[ ${#driver} -lt 16 ]]
[[ -d $root/usr/share/alsa/ucm2/Qualcomm/$driver && -d $root/usr/share/alsa/ucm2/conf.d/$driver ]]
topology=$root/usr/lib/firmware/$release/qcom/uke$audio_release/POCO-Pad-X1-tplg.bin
[[ -L $topology && -r $topology ]]
grep -Fq "kernel:$release" "$root/usr/share/wireplumber/wireplumber.conf.d/95-uke-microphone-array-$release.conf"
printf 'Unstable merged family, runtime ABI, boot pairing and audio identity passed\n'

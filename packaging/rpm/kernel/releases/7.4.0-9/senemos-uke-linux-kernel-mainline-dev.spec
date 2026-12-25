%global _binary_payload w5T32.zstdio
%global debug_package %{nil}
%global _build_id_links none
%global __os_install_post %{nil}
%global _uke_out %{_topdir}/native-kernel-out
%global _uke_devel %{_topdir}/native-kernel-devel
%global uke_dock_followup_dir native-generated/uke-dock-journal-followups
%global uke_reliability_followup_dir native-generated/uke-post31-reliability
%global uke_boot_userspace %{_topdir}/boot-userspace

Name: senemos-uke-linux-kernel-mainline-dev
Requires: uke-kernel-update >= 1.8.101
Requires: uke-kernel-update(alternating-checkpoint-v2) >= 1
Provides: uke-kernel(cdsp-pogo-candidate-v1) = 1
Version: 7.4.0
%global uke_seed_version 7.3.5
%if "%{version}" == "7.3.4"
%global senemos_build_release 13
%else
%global senemos_build_release 13
%endif
%global source_krel %{uke_seed_version}-%{senemos_build_release}-unstable
%global normal_rpm_release 9
%global normal_parent_copr 11386885
%global krel %{version}-%{normal_rpm_release}-unstable
%global uke_audio_driver %(printf 'uke%%s' '%{uke_seed_version}-%{senemos_build_release}u' | tr '.' '_')
Release: %{normal_rpm_release}%{?dist}
Provides: senemos-uke-linux-kernel-mainline-unstable = %{version}-%{release}
Summary: Mainline Linux 7.4.0 Uke kernel with O82 display and Cliffs video
License: GPL-2.0-only AND MIT AND BSD-3-Clause AND OFL-1.1
SourceLicense: GPL-2.0-only AND MIT AND BSD-3-Clause AND GPL-3.0-or-later AND Apache-2.0 AND LGPL-2.0-or-later AND OFL-1.1
URL: https://github.com/MCC45TR/senemos-uke-kernel-mainline
Source0: linux-%{uke_seed_version}.tar.xz
Source1: senemos-uke-adaptation-%{uke_seed_version}.tar.xz
Source2: linux-%{uke_seed_version}.tar.sign
Source3: linux-stable.asc
Source4: senemos-native-profile-%{uke_seed_version}.tar.xz
Source5: senemos-uke-boot-recipe.tar.xz
Source6: boot-payload.json
Source7: SINGLEBOOT.md
Source8: singleboot-LICENSE
Source190: uke-native-hardware-delivery.tar.xz
Source191: uke-ssc-time-reference-delivery.tar.xz
Source192: uke-hwkm-early.tar.xz
Source193: uke-qtee-information.tar.xz
Source200: uke-crm-passive.tar.xz
ExclusiveArch: aarch64
BuildRequires: dt-schema = 2026.09-1.fc46
BuildRequires: bash bc bison flex clang llvm lld make gcc gcc-c++ perl
BuildRequires: ncurses-base pkgconf-pkg-config pkgconfig(libtsm) pkgconfig(libevdev)
BuildRequires: compiler-rt
BuildRequires: libasan libubsan
BuildRequires: nodejs
BuildRequires: elfutils-libelf-devel openssl-devel openssl ncurses-devel
BuildRequires: pkgconfig(libsystemd)
BuildRequires: alsa-topology-utils
BuildRequires: alsa-lib-devel alsa-utils dt-schema
BuildRequires: rsync tar xz zstd kmod git-core jq gnupg2 dtc
BuildRequires: libfdt-devel
BuildRequires: python3
BuildRequires: dracut systemd systemd-udev util-linux coreutils grep sed findutils binutils ripgrep gzip cpio f2fs-tools
Requires: %{name}-core = %{version}-%{release}
Requires: %{name}-modules = %{version}-%{release}
Requires: %{name}-dtbs = %{version}-%{release}
Requires: %{name}-boot = %{version}-%{release}
Requires: uke-control >= 2.17.0-60
Requires: uke-control(super-root-boot-v1) >= 1
Requires: uke-control(offline-target-generator-v1) >= 1
Requires: uke-kernel-update(o82-private-color-v5) >= 1
Requires: uke-o82-color-profile >= 0.7.0-1
Requires: uke-installation-profile(rtc-secure-offset-v1) >= 1
Requires: uke-nfc-ir >= 1.0.0-1
Requires: uke-kernel-update(inactive-slot-no-image-backup-v1) >= 1
Requires: uke-kernel-update(device-local-video-import-v1) >= 1
Requires: uke-kernel-update(guarded-automatic) >= 1
Requires: uke-kernel-update(transaction-v1) >= 1
Requires: uke-kernel-update(final-transaction-v2) >= 1
Requires: uke-boot-integration(kernel-touch-input-v2) >= 1
Requires: (uke-power-profile-backend(native-handoff-v1) >= 1 if uke-power-profile-backend)
Provides: installonlypkg(kernel)

Requires: uke-speaker-runtime >= 0.4-2
BuildRequires: clang = 23.1.7-1.fc46
BuildRequires: llvm = 23.1.7-1.fc46
BuildRequires: lld = 23.1.7-1.fc46
BuildRequires: rust = 1.100.1-1.fc46
BuildRequires: rust-src = 1.100.1-1.fc46
BuildRequires: bindgen-cli = 0.72.1-4.fc46
BuildRequires: clang-libs = 23.1.7-1.fc46
Requires: uke-control(critical-rollback-v1) >= 1
Requires: uke-control(critical-crash-count-v1) >= 1
# UKE_STABLE734_FULL_SOURCES_BEGIN
Source201: uke-stable734.tar.xz
Source202: stable734-full-qualification.json
Source203: stable734-native-proof.rpm
Source204: stable734-copr-public-key.asc
# UKE_STABLE734_FULL_SOURCES_END
# UKE_RGB_CLIENT_DEPENDENCY_BEGIN
Requires: uke-control(rgb-charge-status-v1) >= 1
# UKE_RGB_CLIENT_DEPENDENCY_END
# UKE_ABM_FULL7343_HEADER_BEGIN
Source205: uke-native-abm734.tar.xz
Source206: abm734-native-proof.rpm
Source207: abm734-full-qualification.json
# UKE_ABM_FULL7343_HEADER_END
# UKE_SUPER_FULL7344_HEADER_BEGIN
BuildRequires: android-tools e2fsprogs device-mapper
Source208: uke-super-full734.tar.xz
Source209: super734-native-proof.rpm
Source210: super734-initrd-proof.rpm
Source211: super734-full-qualification.json
# UKE_SUPER_FULL7344_HEADER_END
# UKE_DISPLAY_FULL7345_HEADER_BEGIN
Source212: uke-display-full7345.tar.xz
Source213: display-handoff-native-proof.rpm
Source214: display-full7345-qualification.json
# UKE_DISPLAY_FULL7345_HEADER_END
# UKE_CAMERA_FULL7346_HEADER_BEGIN
Source215: uke-camera-full7346.tar.xz
Source216: camera-native22-proof.rpm
Source217: camera-full7346-qualification.json
# UKE_CAMERA_FULL7346_HEADER_END
# UKE_CAMERA_FULL7347_HEADER_BEGIN
Source218: uke-camera-full7347.tar.xz
Source219: camera-native23-proof.rpm
Source220: camera-full7347-qualification.json
# UKE_CAMERA_FULL7347_HEADER_END
# UKE_CAMERA_FULL7348_HEADER_BEGIN
Source221: uke-camera-full7348.tar.xz
Source222: camera-native26-proof.rpm
Source223: camera-full7348-qualification.json
# UKE_CAMERA_FULL7348_HEADER_END
# UKE_CAMERA_FULL7349_HEADER_BEGIN
Source224: uke-camera-full7349.tar.xz
Source225: camera-native32-proof.rpm
Source226: camera-full7349-qualification.json
# UKE_CAMERA_FULL7349_HEADER_END
# UKE_CAMERA_FULL73410_HEADER_BEGIN
Source227: uke-camera-full73410.tar.xz
Source228: camera-native33-proof.rpm
Source229: camera-full73410-qualification.json
# UKE_CAMERA_FULL73410_HEADER_END
# UKE_CAMERA_ICC_HF_FULL734_HEADER_BEGIN
Source230: uke-camera-icc-hf734.tar.xz
Source231: camera-icc-hf-native34-proof.rpm
# UKE_CAMERA_ICC_HF_FULL734_HEADER_END
# UKE_EARLY_PLYMOUTH734_HEADER_BEGIN
Source232: uke-early-plymouth-source.tar.xz
Source233: early-plymouth734-proof.rpm
Source234: prepare-early-plymouth-full734.sh
BuildRequires: plymouth-scripts plymouth-graphics-libs plymouth-plugin-label fontconfig
# Match the standalone build input used by the signed early-boot proof.
BuildRequires: (uke-plymonth = 1.1.0-3.fc46 without uke-core-meta)
Source551: meta-signed.rpm
Source552: plymouth-initramfs-theme.sh
# UKE_EARLY_PLYMOUTH734_HEADER_END
# UKE_GUNYAH_WATCHDOG_FULL734_HEADER_BEGIN
Source235: uke-gunyah-watchdog-source.tar.xz
Source236: gunyah-watchdog-native-proof.rpm
# UKE_GUNYAH_WATCHDOG_FULL734_HEADER_END
# UKE_SPEAKER_RGB_FULL734_HEADER_BEGIN
Source237: uke-speaker-rgb-source.tar.xz
Source238: fs19xx-stop-reset-native-proof.rpm
Source239: rgb-demand-native-proof.rpm
# UKE_SPEAKER_RGB_FULL734_HEADER_END
# UKE_FS19XX_TELEMETRY734_HEADER_BEGIN
Source240: 0033-fs19xx-bound-preset-records.patch
Source241: 0034-fs19xx-prediction-readback.patch
Source242: 0035-fs19xx-coil-temperature-readback.patch
Source243: fs19xx-telemetry-prelink-proof.rpm
Source244: apply-fs19xx-telemetry-full734.sh
Source245: verify-stable7353-parent.sh
Source246: stable7353-prepared.sha256
Source247: 0036-audioreach-tdm-payload-size.patch
Source248: audio-tdm-sink-contract.sh
Source249: 0125-uke-ucsi-contract-cache.patch
Source250: ucsi-pd-contract.sh
Source251: uke-audio-power-735-prelink-7.3.5-1.fc46.aarch64.rpm
Source252: uke-audio-power7352.sha256
Source253: 0127-uke-ucsi-refresh-contract-after-recheck.patch
Source254: 0128-uke-ucsi-validate-source-pdo-reply.patch
Source255: ucsi-pd-contract-7353.sh
Source256: ucsi-pdo-wire.sh
Source257: uke-ucsi-contract-735-check-0.1-5.fc46.aarch64.rpm
Source258: uke-ucsi7353.sha256
# UKE_FS19XX_DIRECTION735_HEADER_BEGIN
Source259: 0037-fs19xx-protected-subgraph-directions.patch
Source260: audio-protected-direction.mjs
Source261: apply-fs19xx-directions-735.sh
Source262: uke-vi-tdm-wire-check-0.1-6.fc46.aarch64.rpm
Source263: 0023-iris-use-enforced-dma-aperture.patch
Source264: uke-native-touch-pd-layers.tar.xz
Source265: uke-vi-tdm-wire-check-0.1-8.fc46.aarch64.rpm
Source266: uke-ucsi-contract-735-check-0.1-6.fc46.aarch64.rpm
Source267: uke-vi-tdm-wire-check-0.1-11.fc46.aarch64.rpm
Source268: uke-fs19xx-device-scenarios.tar.xz
Source269: apply-fs19xx-telemetry-scenario-735.sh
Source270: 0039-fs19xx-read-feedback-converter-status.patch
Source271: audio-fs19xx-feedback-status.sh
Source272: uke-fs19xx-stop-reset-source-check-0.1-3.fc46.aarch64.rpm
Source273: 0003-qcom-battmgr-wait-for-initial-uke-service.patch
Source274: uke-upower-refresh-source-check-1.91.5-4.fc46.aarch64.rpm
Source275: 0040-q6apm-start-uke-feedback-before-playback.patch
Source276: uke-vi-tdm-wire-check-0.1-12.fc46.aarch64.rpm
Source277: 0041-fs19xx-encode-qualified-uke-gain-ceiling.patch
Source278: uke-vi-tdm-wire-check-0.1-13.fc46.aarch64.rpm
Source279: 0004-uke-qcom-battmgr-read-fitted-oem-charge-status.patch
Source280: uke-upower-refresh-source-check-1.91.5-5.fc46.aarch64.rpm
Source281: uke-oem-charge-status-qualification.config.patch
Source282: 0005-uke-qcom-battmgr-observe-fitted-usb-source-class.patch
Source283: uke-upower-refresh-source-check-1.91.5-6.fc46.aarch64.rpm
Source284: 0007-uke-qcom-battmgr-publish-after-firmware-identity.patch
Source285: uke-upower-refresh-source-check-1.91.5-9.fc46.aarch64.rpm
Source286: uke-battery-ready-publication.config.patch
Source287: 0008-uke-qcom-battmgr-observe-fitted-charge-modes.patch
Source288: uke-upower-refresh-source-check-1.91.5-10.fc46.aarch64.rpm
Source289: unstable-boot-family-merged-contract.sh
Source290: 0130-uke-ucsi-report-source-pdo-discovery.patch
Source291: uke-ucsi-contract-735-check-0.1-7.fc46.aarch64.rpm
Source292: 0009-uke-qcom-battmgr-observe-fast-charge-status.patch
Source293: uke-upower-refresh-source-check-1.91.5-11.fc46.aarch64.rpm
Source294: 0042-fs19xx-preserve-alsa-state-on-restricted-read.patch
Source295: uke-fs19xx-alsa-state-check-0.1-3.fc46.aarch64.rpm
Source296: 0010-uke-charge-observe-confirmed-panel-state.patch
Source297: uke-charge-screen-dt-check-0.1-3.fc46.aarch64.rpm
Source298: uke-o82-charge-screen-check-0.1-1.fc46.aarch64.rpm
Source299: uke-o82-charge-screen-object-check-0.1-3.fc46.aarch64.rpm
# UKE_FS19XX_DIRECTION735_HEADER_END
# UKE_FS19XX_TELEMETRY734_HEADER_END
Source396: senemos-publication-abi.patch
Source397: normal-publication-views.sh
Source398: unstable-merged-contract.sh
Source399: uke-normal-vi-overlay735.tar.xz
Source400: uke-normal-charge-observation735.tar.xz
Source401: uke-normal-display735.tar.xz
Source402: uke-normal-usb-type735.tar.xz
Source403: uke-normal-ucsi-fixed-contract735.tar.xz
Source404: uke-normal-threshold-observation735.tar.xz
Source405: uke-normal-battery-limit735.tar.xz
Source406: uke-normal-camss735.tar.xz
Source407: uke-normal-root-probe735.tar.xz
Source408: uke-normal-observations735.tar.xz
Source409: uke-senemos-dtbo-1.0-1.fc46.aarch64.rpm
Source410: install-normal-recovered-dtbo.sh
Source411: uke-kernel-migration-check-7.3.5-20.fc46.aarch64.rpm
Source412: uke-normal-transport-charge735.tar.xz
Source413: uke-normal-feedback-geni735.tar.xz
Source414: uke-normal-ktz-minimum735.tar.xz
Source415: uke-normal-gpi735.tar.xz
Source416: uke-normal-battery-status-burst735.tar.xz
Source417: uke-normal-fcc-remoteproc735.tar.xz
Source418: uke-normal-fixed-cap-epoch735.tar.xz
Source419: uke-normal-rgb-ssc735.tar.xz
Source420: uke-normal-touch-watchdog735.tar.xz
Source421: uke-normal-bsg-monitor735.tar.xz
Source422: uke-normal-touch-distinct735.tar.xz
Source423: uke-normal-display-cap-status735.tar.xz
Source424: uke-normal-pack-voltage73526.tar.xz
Source425: uke-normal-dp-hbr3-trial73526.tar.xz
Source426: uke-pmic-glink-safe-detach73527.tar.xz
Source427: uke-hbr3-mainlink-fallback73526.tar.xz
Source428: uke-dpu-optional-dspp73526.tar.xz
Source429: uke-ov08d10-reset-unwind73527.tar.xz
Source430: uke-front-vdig-guard29.tar.xz
Source431: uke-mst-detect-controller73529.tar.xz
Source432: uke-juo-display73530.tar.xz
Source433: uke-usb-dp-stability73531.tar.xz
Source434: uke-display-fault73531.tar.xz
Source435: uke-dpu-atomic-total73533.tar.xz
Source436: uke-mst-single-payload73533.tar.xz
Source437: uke-dp-attach-ownership73533.tar.xz
Source438: uke-mst-rate-governor73533.tar.xz
Source439: uke-mst-encoder-prepass73534.tar.xz
Source440: uke-altmode-hpd-route-error73534.tar.xz
Source441: uke-battmgr-deadline73534.tar.xz
Source442: uke-front-camera-id-qualification73535.tar.xz
Source443: uke-altmode-ack-publish73536.tar.xz
Source444: uke-mst-link-budget-guard73538.tar.xz
Source445: uke-dp-hpd-worker73538.tar.xz
Source446: uke-dp-sdr-dsc-fallback73539.tar.xz
Source447: uke-altmode-pan-lifecycle73540.tar.xz
Source448: uke-resident-keymaster-73540.tar.xz
Source449: uke-cdsp-toolchain-contract2318.tar.xz
Source450: uke-dp-sst422-73541.tar.xz
Source451: uke-dp-idle-aux73542.tar.xz
Source452: uke-dp-hbr3-usb-pcs73543.tar.xz
Source453: uke-dpu-linear-gamma73544.tar.xz
Source454: uke-o82-boot-preferred73544.tar.xz
Source455: uke-fixed-dsi-depth73545.tar.xz
Source456: uke-rtc-counter-boot73546.tar.xz
Source457: uke-adsp-lifecycle-boot73547.tar.xz
Source458: uke-fs19xx-pack-voltage73548.tar.xz
Source459: uke-eva-runtime-startup73552.tar.xz
Source460: uke-jh925-dock735.tar.xz
Source461: uke-q6apm-playback735.tar.xz
Source462: uke-dm-verity735.tar.xz

Source463: o82-ambient.tar.xz
Source464: uke-jh925-lid-policy735.tar.xz
Source468: uke-jh925-dsc-transport735.tar.xz
Source469: uke-jh925-three-dsc735.tar.xz
Source470: uke-jh925-mst-plan735.tar.xz
Source471: uke-atomic-dsi735.tar.xz
Source472: uke-mst-affected735.tar.xz
Source473: uke-raw-mst-companion735.tar.xz
Source474: uke-display-latency735.tar.xz
Source475: uke-battery-status735.tar.xz
Source476: uke-alpha-dsi-dsc-sharing735.tar.xz
Source477: uke-o82-edid-fitted-modes735.tar.xz
Source478: uke-o82-edid-all-rates735.tar.xz
Source479: uke-o82-edid-factory-p3735.tar.xz
Source480: uke-o82-ambient-flicker735.tar.xz
Source481: uke-o82-ambient-dt-gate735.tar.xz
Source482: uke-o82-ambient-lut-handoff735.tar.xz
Source483: uke-o82-ambient-sdr-resume735.tar.xz
Source484: uke-o82-panel-proportion735.tar.xz
Source485: linux-7.3.6.tar.xz
%global uke_linux_736_runtime_layer_sha256 7cb47bff119191201db1638f20ac4e1c2be10eaa250c41ab1c4594fb6bd63ea5
Source486: uke-linux-736-runtime-layer.tar.xz
Source487: uke-emergency-adsp-initramfs.tar.xz
Source488: uke-emergency-touch-initramfs.tar.xz
Source489: uke-73629-candidates.tar.xz
Source490: uke-73630-candidates.tar.xz
Source491: uke-dock-journal-followups.tar.xz
Source492: uke-post31-reliability-followups.tar.xz

Source493: uke-camera-discovery-736.tar.xz
Source494: uke-camera-streams-736.tar.xz
Source495: uke-camera-calibration-736.tar.xz
Source496: uke-camera-media-model-736.tar.xz
Source497: uke-ufs-mcq-736.tar.xz
Source498: uke-offline-switch-root-736.tar.xz
Source499: uke-camera-independent-736.tar.xz
Source500: uke-camera-crm-ack-736.tar.xz
Source501: uke-camera-cci-cpas-736.tar.xz
Source502: uke-camera-cpas-fabric-736.tar.xz
Source503: uke-wake-reliability-736.tar.xz
Source504: uke-o82-live-ambient-736.tar.xz
Source505: uke-gem-folio-policy-736.tar.xz
Source506: uke-runtime-maintenance-736.tar.xz
Source507: uke-journal-736.tar.xz
Source508: uke-cliffs-rgb-736.tar.xz
Source509: uke-msm-kms-open-736.tar.xz
Source510: uke-fm19511-workqueue-736.tar.xz
Source511: uke-mic-read-start-736.tar.xz
Source512: uke-touch-motion-736.tar.xz
Source513: uke-wlan-ppdu-736.tar.xz
Source514: uke-camera-cpas-ahb-736.tar.xz
Source515: uke-camera-crm-timeout-736.tar.xz
Source516: uke-charge-threshold-pair-736.tar.xz
Source517: uke-msm-fb-lifetime-736.tar.xz
Source518: uke-o82-panel-wake-736.tar.xz
Source519: uke-wifi-direct-736.tar.xz
Source520: uke-charge-single-request-736.tar.xz
%global uke_linux_737_rebase_sha256 dea73f072227f1fc0b74abee499b1c3352d6ddc4353e75124181823fa6136a68
Source521: uke-linux-737-stable-rebase.tar.xz
%global uke_camera_prs_737_sha256 e0056c6cf65f5c058329455eb514073d4f0f4f8997290419a590a9395fe36df8
Source522: uke-camera-prs-737.tar.xz
%global uke_camera_disjoint_rdi_737_sha256 46662529d24e0819ea352d0b51b86d89b627489d84bf591849a3d551695d7cf0
Source523: uke-camera-disjoint-rdi-737.tar.xz
%global uke_camera_rear_flash_737_sha256 adb952e399adb89519c6f7295c6982e1deb4e35981597b41dbce254b82e47c29
Source524: uke-camera-rear-flash-737.tar.xz
%global uke_camera_flash_order_737_sha256 ddabcdcf389ecfb7ec0073f63de5b6f33b0b658ad3b65891fabb0b9cb82c405c
Source525: uke-camera-flash-order-and-nvmem-737.tar.xz
%global uke_camera_rear_lens_737_sha256 2f316dfb11ec6bb6ce3c00ac77b0f7b300bef479a1a484d8610b4fc06ac44861
Source526: uke-camera-rear-lens-737.tar.xz
%global uke_camera_windows_stride_737_sha256 c7f54aec013f950bcb48e78f991bb2d63e0d768b22a77102e9fce212719f22d4
Source527: uke-camera-fitted-windows-and-stride-737.tar.xz
Source528: uke-unified-boot-proof.tar.xz
BuildRequires: patch glibc-static libstdc++-static libsodium-devel libsodium-static zlib-ng-compat-static
Source529: uke-unified-axion-inputs.tar.xz
BuildRequires: lz4
%global uke_camera_binned_calibration_737_sha256 29b36480591797b9e8417608e6f3999d12efd118e3d23b03b6c484b69d6f8d2d
Source534: uke-camera-binned-mode-and-calibration-cells-737.tar.xz
%global uke_camera_ife860_737_sha256 3f440c9cb43162cd31b2e3706fadce1c9a90bceb4fe782af39431ec8817cfc8d
Source535: uke-camera-ife860-processed-capture-737.tar.xz
%global uke_camera_front_controls_737_sha256 19a053524275959b225e24b88eb5e8dfb24f9bc01b04c910cff43cd70efe79e0
Source536: uke-ov08d10-front-controls-737.tar.xz
Source550: uke-gpt-device-warnings-737.tar.xz
Source555: uke-gpt-matched-backup-737.tar.xz
%global uke_gpt_matched_backup_737_sha256 0f0e68d6e432194e474049e13b03c713360272c67de0a75fa72166ed70409bf5
Source553: uke-cliffs-background-color-737.tar.xz
Source554: uke-manual-charge-pair-737.tar.xz
Source556: uke-charge-pump-observation-737.tar.xz
Source557: uke-charge-night-and-pump-meters-737.tar.xz
Source558: uke-focus-pen-dock-737.tar.xz
Source559: uke-iris-au-slices-737.tar.xz
%global uke_camera_ife860_updates_737_sha256 0e6fd7ad129ce0060abfdb419d34ec9e1571e5fe9695f275eef0df4f8256b1fc
Source560: uke-ife860-ipp-updates-737.tar.xz
Source561: uke-mifc-observation-transport.tar.xz
%global uke_camera_ife860_clock_737_sha256 f8c86e6b5d59a1d35610d5fff1b1023e3e15ac79883ceb02eb6fa9e797c0a0d0
Source562: uke-ife860-pix-clock-737.tar.xz
%global uke_ife860_crop_737_sha256 ebf390ba17a4747f72a672c1474ae85e6cb113c94a2b9dda57d00ed6d92119d5
Source563: uke-ife860-nv12-crop-737.tar.xz
%global uke_wired_checkpoint_737_sha256 97711ad7aba206503cef037281cdebcb1fd7b3c3e134f7b884047e10a59af2c3
Source564: uke-battmgr-wired-checkpoint-737.tar.xz
%global uke_ife860_wb_unity_737_sha256 8e93dbe8518f149c7bb3dcc22a6bbc46116e624b07c64703c7911dcd20ca7161
Source565: uke-ife860-nv12-wb-unity-737.tar.xz
%global uke_mifc_peer_ulog_sha256 d30040d2c3da5a90af47e61b9d3065a9ef1ec8b46d6a0f6c1e486e17f5abd3fb
Source567: uke-mifc-peer-ulog-737.tar.xz
%global uke_ov13b10_digital_unity_737_sha256 2eda7b98e3eeefd2e66e0a22ec36f90ae3590ae833a586e7d725d5870c7f07a8
Source566: uke-ov13b10-unity-cadence-737.tar.xz
Source568: uke-front-eeprom-power-on-delay.patch
Source569: uke-manual-pair-pack-temperature-737.tar.xz
%global uke_qup_dfs_737_sha256 a739235e5518e0320f5d95827530f55b7258ed27747a20e046ee462681b1abb5
Source570: uke-qup-dfs-737.tar.xz
Source571: uke-charge-settings-control-cadence-737.tar.xz
Source572: uke-charge-glink-enqueue-and-usb-ready-737.tar.xz
Source573: uke-camera-awb-and-relative-focus-737.tar.xz
Source574: uke-ife860-awb-channel-order-737.tar.xz
Source575: uke-camss-port-lifetime-737.tar.xz
Source593: uke-camss-ipp-exposure-timing-737.tar.xz
Source576: uke-camss-vfe-line-map-737.tar.xz
Source577: uke-ife860-awb-reopen-737.tar.xz
Source578: uke-ife860-startup-wb-737.tar.xz
Source579: uke-ssc-direct-wait-737.tar.xz
Source592: uke-sip1328-waveform-737.tar.xz
Source580: uke-mi-fc2-authenticator-737.tar.xz
Source590: uke-saver-graphics-headroom-737.tar.xz
Source591: uke-coresight-cpu-737.tar.xz
Source595: uke-cpucp-adaptive-ddr-737.tar.xz
Source596: uke-camera-rt-cdm-737.tar.xz
Source594: uke-wcn6750-beacon-737.tar.xz
Source597: uke-gem-wcn-defaults-737.tar.xz
Source598: uke-camss-sf-icc-737.tar.xz
Source599: uke-ubwc-formats-737.tar.xz
Source600: uke-ife860-camera-ubwc-737.tar.xz
Source601: uke-ife860-camera-qc10c-737.tar.xz
Source602: uke-profile-boost-737.tar.xz
Source603: uke-msm-deadline-wrap-737.tar.xz
Source604: uke-saver-deadline-policy-737.tar.xz
Source605: uke-dpu-nv12-vig-737.tar.xz
Source606: uke-linux-738-stable-rebase.tar.xz
Source607: uke-saver-deadline-idle-738.tar.xz
Source608: uke-scanout-default-738.tar.xz
Source609: uke-o82-video-scanout-738.tar.xz
Source610: uke-display-commit-738.tar.xz
Source611: uke-camera-led-738.tar.xz
%if "%{krel}" == "%{version}-%{normal_rpm_release}-unstable"
Source613: uke-test-module-cert-737.tar.xz
%endif
Source614: uke-kernel-devel.tar.xz
Source615: uke-pogo-attachment-hid.tar.xz
Source616: uke-battmgr-rpmsg-recovery.tar.xz
Source617: uke-battmgr-threshold-uevent.tar.xz
Source618: uke-camera-frame-interval-738.tar.xz
Source619: uke-display-touch-recovery-738.tar.xz
Source620: uke-cpucp-log-738.tar.xz
Source621: uke-dual-display-peak-738.tar.xz
Source622: uke-iris-live-layer-count-738.tar.xz
Source623: uke-iris-qc10c-import-738.tar.xz
Source624: uke-camera-antibanding-738.tar.xz
Source625: uke-ssc-gyro-rates-738.tar.xz
Source626: uke-ife860-crop-position-738.tar.xz
Source627: uke-camera-automatic-flicker-738.tar.xz
Source628: uke-audioreach-compressed-stereo-738.tar.xz
Source629: uke-audioreach-compressed-map-738.tar.xz
Source630: uke-speaker-direct-pcm-738.conf
BuildRequires: file
Source631: uke-early-charge-initramfs.tar.xz
Source632: uke-control-early-charge.aarch64.rpm
Source633: uke-early-charge-copr-key.gpg
Source634: uke-ssc-gravity-capture-738.tar.xz
Source635: uke-o82-white-balance-738.tar.xz
Source636: uke-o82-private-balance-738.tar.xz
Source637: uke-video-scanout-pins-738.tar.xz
Source638: uke-iris-ddr-continuity-738.tar.xz
Source639: uke-dp-hpd-stability-738.tar.xz
Source640: uke-nt36532-retry-watchdog-738.tar.xz
Source641: uke-typec-detach-738.tar.xz
Source642: uke-speaker-vi-738.tar.xz
Source643: uke-shared-senemos-producer.tar.xz
Source644: uke-shared-axion-inputs.tar.xz
Source645: uke-detach-738.tar.xz
Source646: uke-keyboard-panel-738.tar.xz
Source647: uke-axion-memory-738.tar.xz
Source648: uke-pal-rust-738.tar.xz
Source649: uke-mipps-738.tar.xz
Source650: uke-shared-proof-order-738.patch
Source651: uke-gem-wc-738.tar.xz
Source652: uke-wlan-pno-738.tar.xz
Source653: uke-fastrpc-controllers-738.tar.xz
Source654: uke-compressed-geometry-738.tar.xz
Source655: uke-oss-runtime-738.tar.xz
Source656: uke-face-vault-738.tar.xz
Source657: uke-739.tar.xz
Source659: with-mifc.sh
Source660: o82-fade.tar.xz
Source661: linux-7.4.tar.xz
Source662: linux-7.4.tar.sign
Source663: uke-740.tar.xz
Source658: mi-fc2-driver-dispatch.patch
Source671: uke-hwkm-luks-738.tar.xz
BuildRequires: cryptsetup-libs device-mapper
BuildRequires: pkgconfig(zlib)
BuildRequires: alsa-lib cairo diffutils fontconfig glibc-locale-source gstreamer1
BuildRequires: json-c lcms2 libdisplay-info libdrm libfdisk libgcc pango python3-fonttools rpm-libs
BuildRequires: /usr/bin/msgunfmt
BuildRequires: google-noto-sans-vf-fonts google-noto-sans-arabic-vf-fonts google-noto-sans-bengali-vf-fonts
BuildRequires: google-noto-sans-cjk-vf-fonts google-noto-sans-devanagari-vf-fonts
BuildRequires: google-noto-sans-hebrew-vf-fonts google-noto-sans-thai-vf-fonts
%global uke_camss_vfe_line_map_sha256 eb8f63d2f43ce2dc6911b941b168c6c97c8f3cf61e591bf61a1c19489d0ff87d
%global uke_camss_port_lifetime_737_sha256 9b42b3435bf1d854abbb971ff769bcd73eea6798cb57d1d79ea668a5c88451bc
%global uke_ife860_awb_channel_order_sha256 4619a23b246100d1308a8d16214e80664d9a3faeaf543688b56df909bacb003c
%global uke_ife860_awb_capture_737_sha256 837eb015b6d0e3f2d5c196a233e7e144c8fa807472b41d90ef897d863e0b4edf
%global uke_gpt_device_warnings_737_sha256 48e9c876d50d6f1b408405db155af71516d8519d83d6b9c0a7741a2bfbd44034

%description
Source-built kernel with the reviewed O82 native display profile.
The core package contains a source-built initramfs and Android v4 container
with matching modules. It contains no OEM firmware or device-private data.
The native updater respects administrator policy. Guarded automatic staging
is enabled by default, without an automatic reboot. Build success does not
establish physical tablet acceptance.

%package core
Provides: senemos-uke-linux-kernel-mainline-unstable-core = %{version}-%{release}
Requires: %{name}-deploy-control = %{version}-%{release}
Summary: Uke kernel Image, modules, device tree and boot bundle
Provides: uke-kernel(merged-layout-v1) = 1
Provides: uke-kernel(dm-verity) = 1
Provides: %{name}-modules = %{version}-%{release}
Provides: %{name}-modules%{?_isa} = %{version}-%{release}
Provides: %{name}-boot = %{version}-%{release}
Provides: %{name}-boot%{?_isa} = %{version}-%{release}
Provides: %{name}-dtbs = %{version}-%{release}
Provides: %{name}-dtbs%{?_isa} = %{version}-%{release}
Requires: kmod
Requires: uke-firmware >= 3.0.304.0
Provides: uke-kernel(offline-target-handoff-v2) = 1
Provides: uke-kernel(rootless-offline-charge-v1) = 1
Provides: installonlypkg(kernel)
Provides: kernel-uname-r(%{krel})
Provides: uke-kernel(platform-profile-qos-v1) = 1
Provides: uke-kernel(nfc-ir-v1) = 1
Provides: uke-kernel(memlat-v1) = 1
Provides: uke-kernel(rtc-secure-offset-v1) = 1
Provides: uke-kernel(ssc-iio-v1) = 1
Provides: uke-kernel(ssc-heading-iio-v1) = 1
Provides: uke-kernel(ssc-proximity-input-v1) = 1
Provides: uke-kernel(camcc-crmc-resources-v1) = 1
Provides: uke-kernel(ssc-stream-buffer-fresh-v1) = 1
Provides: uke-kernel(ssc-time-reference-diagnostic-v1) = 1
Provides: uke-kernel(hwkm-probe-profile-v1) = 1
Provides: uke-kernel(qtee-tpm-information-v1) = 1
Provides: uke-kernel(charge-existing-band-online-v1) = 1
Provides: uke-kernel(battery-status-event-v1) = 1
Provides: uke-kernel(charge-standard-observed-thresholds-v1) = 1
Provides: uke-kernel(charge-demand-protection-v1) = 1
Provides: uke-kernel(charge-protection-passive-v1) = 1
Provides: uke-kernel(charge-protection-observe-v2) = 1
Provides: uke-kernel(storage-encryption-config-v1) = 1
Provides: uke-kernel(nfc-ir-v2) = 1
Provides: uke-displayport-audio = 0.1.0-13%{?dist}
Requires: (wireplumber >= 0.5 if wireplumber)
Requires: (pipewire-pulseaudio >= 1.6.10-1.uke1 if pipewire-pulseaudio)
Recommends: alsa-ucm

# UKE_SUPER_FULL7344_CAPABILITY_BEGIN
Provides: uke-kernel(super-root-seed4-v1) = 1
# UKE_SUPER_FULL7344_CAPABILITY_END
%description core
Image, modules, device tree, matching boot images, configuration and source record.

%package singleboot
Provides: senemos-uke-linux-kernel-mainline-unstable-singleboot = %{version}-%{release}
Obsoletes: senemos-uke-linux-kernel-mainline-unstable-singleboot < %{version}-%{release}
Provides: uke-kernel-default(waydroid-netd) = 1
Provides: uke-senemos-dtbo = 1.0-1%{?dist}
Provides: uke-senemos-dtbo%{?_isa} = 1.0-1%{?dist}
Provides: uke-dtbo(recovered-source-cohort-v1) = 1
Obsoletes: uke-senemos-dtbo <= 1.0-1%{?dist}
Summary: Matched Uke userdata boot profile
License: MIT AND Apache-2.0 AND BSD-3-Clause AND LicenseRef-Proprietary
Requires: %{name} = %{version}-%{release}
Requires: uke-installation-profile >= 1.3.1
Requires: uke-kernel-update(root-filesystem-v2) >= 1

%description singleboot
Selects the userdata image from this source family's exact kernel tuple.
Image, modules, DTBs and both root profiles are built once. When automatic
updates are enabled, installation uses the guarded native transaction to write
and select the inactive Linux slot. The accepted running slot and modules are
retained for rollback. Administrator policy is preserved; no reboot is requested.

%package devel
Provides: senemos-uke-linux-kernel-mainline-unstable-devel = %{version}-%{release}
Requires: %{name}-deploy-control = %{version}-%{release}
Summary: Development files for the Uke unstable ARM64 kernel
BuildArch: noarch
Requires: bash coreutils findutils gcc glibc-devel make openssl-devel
Requires: clang lld llvm binutils
Requires: gawk grep sed
Provides: uke-kernel-devel-uname-r(%{krel})

%description devel
Prepared configuration, generated ARM64 headers, exported module symbols and
Kbuild sources for this exact Uke unstable kernel release. The prepare-host
helper sets up a developer-owned build directory and builds native Kbuild tools
on a Fedora workstation.

%prep
uke_prep_start=$SECONDS
tar -xOJf %{SOURCE1} senemos-adaptation/source-lock.json > %{_topdir}/uke-source-lock.json
expected=$(jq -er .source_sha256 %{_topdir}/uke-source-lock.json)
test "$(sha256sum %{SOURCE0} | cut -d ' ' -f1)" = "$expected"
signer=$(jq -er .signer %{_topdir}/uke-source-lock.json)
# GnuPG agent sockets cannot use arbitrarily long RPM build paths.
keyring=$(mktemp -d)
trap 'gpgconf --homedir "$keyring" --kill gpg-agent; rm -rf "$keyring"' EXIT
gpg --homedir "$keyring" --batch --import %{SOURCE3}
xz -cd %{SOURCE0} | gpg --homedir "$keyring" --batch --status-fd=1 \
    --verify %{SOURCE2} - > %{_topdir}/source-verification.txt
grep -F "[GNUPG:] VALIDSIG $signer " %{_topdir}/source-verification.txt
%setup -q -n linux-%{uke_seed_version}
tar -xJf %{SOURCE1}
jq -r '.patches[].path | split("/") | last' senemos-adaptation/source-lock.json > senemos-expected-patches.txt
cmp senemos-expected-patches.txt senemos-adaptation/patches/series
while IFS="$(printf '\t')" read -r path expected; do
    case "$path" in
        patches/*) staged="senemos-adaptation/patches/${path##*/}" ;;
        configs/*) staged="senemos-adaptation/configs/${path##*/}" ;;
        *) exit 1 ;;
    esac
    test "$(sha256sum "$staged" | cut -d ' ' -f1)" = "$expected" || exit 1
done <<EOF
$(jq -r '.patches[], .configs[] | [.path,.sha256] | @tsv' senemos-adaptation/source-lock.json)
EOF
# Keep git apply rooted here even when the RPM development tree is nested
# inside a workspace repository. Otherwise Git silently skips those paths.
git -c init.defaultBranch=senemos init -q
: > senemos-applied-patches.txt
while IFS= read -r patch_name; do
    test -n "$patch_name" || continue
    git apply --check "senemos-adaptation/patches/$patch_name" || exit 1
    git apply "senemos-adaptation/patches/$patch_name" || exit 1
    printf '%s\n' "$patch_name" >> senemos-applied-patches.txt
done < senemos-adaptation/patches/series
cmp senemos-expected-patches.txt senemos-applied-patches.txt

tar -xJf %{SOURCE4}
(cd native-profile;sha256sum -c --strict --quiet SHA256SUMS)
bash native-profile/tests/ssc-heading-math.sh
bash native-profile/packaging/native/preflight-ssc-heading733.sh "$PWD"
bash native-profile/prepare.sh "$PWD"
# UKE_FS19XX_DIRECTION735_PREP_BEGIN
printf '%s  %s\n' 70d140435e4c7c7046ec6937078f9730bf11d8dc115081aaa9dfc5a8f5fd4e38 %{SOURCE259} | sha256sum -c --strict --quiet -
printf '%s  %s\n' b657f07a1818aa3aaa755f13c33345752c1b0ac81a81792ef6e959396edb6ecc %{SOURCE260} | sha256sum -c --strict --quiet -
printf '%s  %s\n' c6bfcdc7c54632e39ac30a8ac62e2ee0dcddf4c9e0b7bb317485c0892571620f %{SOURCE261} | sha256sum -c --strict --quiet -
printf '%s  %s\n' de55b832bd4c4135fa090696daa8e82d7ee868f25b529c13d753cf9c6ea4c63b %{SOURCE262} | sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE262} | cpio -i --quiet --to-stdout './usr/share/uke-vi-tdm-wire-check/results.txt' > native-generated/fs19xx-direction735-proof.txt
grep -Fx 'Compiled topology: graph 40 speaker RX=2 and VI TX=1, all other bytes identical.' native-generated/fs19xx-direction735-proof.txt
test "$(grep -c '^Protected graph direction admission:' native-generated/fs19xx-direction735-proof.txt)" = 2
grep -Fx "Cumulative direction layer: assembled speaker/microphone topology and exact post-telemetry runtime verified." native-generated/fs19xx-direction735-proof.txt
grep -Fx '70d140435e4c7c7046ec6937078f9730bf11d8dc115081aaa9dfc5a8f5fd4e38  0037-fs19xx-protected-subgraph-directions.patch' native-generated/fs19xx-direction735-proof.txt
grep -Fx 'b657f07a1818aa3aaa755f13c33345752c1b0ac81a81792ef6e959396edb6ecc  audio-protected-direction.mjs' native-generated/fs19xx-direction735-proof.txt
bash %{SOURCE261} "$PWD" topology %{SOURCE259} %{SOURCE260}
# UKE_FS19XX_DIRECTION735_PREP_END
# UKE_IRIS_DMA_FLOOR735_PREP_BEGIN
printf '%s  %s\n' c17a154d3a46e66d7911eaeb9f37eae0a0c34afb266de84ba88dc8fc8edda598 %{SOURCE263} | sha256sum -c --strict --quiet -
grep -Fx 'c17a154d3a46e66d7911eaeb9f37eae0a0c34afb266de84ba88dc8fc8edda598  0023-iris-use-enforced-dma-aperture.patch' native-generated/fs19xx-direction735-proof.txt
test "$(grep -Fxc 'Original Iris reservation cannot allocate below the DMA-IOMMU floor.' native-generated/fs19xx-direction735-proof.txt)" = 4
test "$(grep -Fxc 'Iris DMA aperture and legacy allocation/unwind cases passed.' native-generated/fs19xx-direction735-proof.txt)" = 4
# UKE_IRIS_DMA_FLOOR735_PREP_END
mkdir -p native-generated/camera-sensors-before731
cp drivers/media/i2c/ov08d10.c drivers/media/i2c/ov13b10.c native-generated/camera-sensors-before731/
for sensor_patch in native-profile/src/camera/sensors/000[123]-*.patch; do git apply --check "$sensor_patch"; git apply "$sensor_patch"; done
test "$(find native-profile/src/camera/sensors -name '000[123]-*.patch' | wc -l)" = 3
mkdir -p native-generated/camcc-baseline/drivers/clk/qcom
cp drivers/clk/qcom/gdsc.c drivers/clk/qcom/gdsc.h native-generated/camcc-baseline/drivers/clk/qcom/
for patch in native-profile/src/camera/provider/000[123]-clk-qcom-gdsc-*.patch; do git apply --check "$patch"; git apply "$patch"; done
test "$(find native-profile/src/camera/provider -name '000[123]-clk-qcom-gdsc-*.patch' | wc -l)" = 3
git apply --check native-profile/src/camera/provider/0004-clk-qcom-gdsc-permanent-storage.patch
git apply native-profile/src/camera/provider/0004-clk-qcom-gdsc-permanent-storage.patch
git apply --check native-profile/src/camera/sensors/0004-ov08d10-exposure-read-errors.patch
git apply native-profile/src/camera/sensors/0004-ov08d10-exposure-read-errors.patch
if grep -l GDSC_CONTROLLER_PM drivers/clk/qcom/*-*.c; then exit 1; fi
cmp native-profile/src/input/nt36532-uke-spi.c drivers/input/touchscreen/nt36532-uke/nt36532-uke-spi.c
tar -xJf %{SOURCE5}
cmp boot-recipe/lock.json %{SOURCE6}
(cd boot-recipe; jq -r '.source_assets[] | .sha256 + "  " + .path' lock.json | sha256sum -c -)

printf 'UKE_BUILD_STAGE source_prepare elapsed_s=%d\n' "$((SECONDS-uke_prep_start))"

camss_dir=drivers/media/platform/qcom/camss
mkdir -p native-generated/camss-before731/$camss_dir
cp $camss_dir/camss-csiphy.c $camss_dir/camss-csiphy-3ph-1-0.c native-generated/camss-before731/$camss_dir/
patch -p1 --fuzz=0 -i native-profile/src/camera/camss/0001-media-camss-return-phy-setup-errors.patch
patch -p1 --fuzz=0 -i native-profile/src/camera/camss/0002-media-camss-sm7675-resources.patch
for header in csiphy-sm7675.h camss-sm7675-phy-ops.h camss-sm7675-data.h; do cp native-profile/src/camera/camss/$header $camss_dir/$header; done
bash native-profile/src/camera/prepare-controller731.sh "$PWD"
mkdir -p native-generated/cci-before731/drivers/i2c/busses
cp drivers/i2c/busses/i2c-qcom-cci.c native-generated/cci-before731/drivers/i2c/busses/
printf '45b2dc46ea637f411a39f9352156e91d85a191b4fd3d2bfb44d5b7fc81d57693  drivers/i2c/busses/i2c-qcom-cci.c\n' | sha256sum -c --strict
patch -p1 --fuzz=0 -i native-profile/src/camera/cci/0001-i2c-qcom-cci-initialize-all-completions.patch
mkdir -p native-generated/at24-before731/drivers/nvmem
cp drivers/nvmem/at24.c native-generated/at24-before731/drivers/nvmem/
printf 'f37ed370a86b2b850625ecd7e5e4d810b5feeb65c10f719a9e505aa8db2795a0  drivers/nvmem/at24.c\n' | sha256sum -c --strict
printf '98452b4e32c41de9f74608356d2126e0743f7f229391577f0bb451bc180f2e3e  Documentation/devicetree/bindings/eeprom/at24.yaml\n' | sha256sum -c --strict
patch -p1 --fuzz=0 -i native-profile/src/camera/eeprom/0001-at24-readonly-vcc.patch
patch -p1 --fuzz=0 -i native-profile/src/camera/eeprom/0002-at24-readonly-vcc-binding.patch
install -m644 native-profile/src/camera/eeprom/at24-vcc-readonly.h drivers/nvmem/at24-vcc-readonly.h
cp drivers/regulator/qcom-rpmh-regulator-uke.c native-generated/rpmh-before-front731.c
patch -p1 --fuzz=0 -i native-profile/src/camera/eeprom/0003-rpmh-front-vio.patch
CC=clang bash native-profile/tests/o82-avr-contract.sh "$PWD"
CXX=clang++ bash native-profile/tests/dpu-video-timing-contract.sh "$PWD"
CC=clang bash native-profile/tests/msm-retirement-proof-contract.sh "$PWD"
CC=clang bash native-profile/tests/dpu-reservation-contract.sh "$PWD" "$PWD/native-generated/dpu-reservation-before56"
CC=clang bash native-profile/tests/dpu-color-topology-contract.sh "$PWD/drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c"
bash native-profile/tests/o82-profile-loader-contract.sh native-profile
bash native-profile/tests/o82-lutbus-contract.sh
bash native-profile/tests/o82-regdma-transport-contract.sh native-profile "$PWD"
bash native-profile/tests/o82-atomic-contract.sh native-profile "$PWD"
bash native-profile/tests/cdsp-actlr-qualify.sh "$PWD"
bash native-profile/src/camera/provider/apply-gcc-config731.sh "$PWD"
bash native-profile/packaging/native/prepare-queued-kernel731.sh "$PWD" native-profile
bash native-profile/src/audio/apply-config-smmu731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-client-data731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-client-byte-ready731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-protected-stop731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-idle-stop731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/display/apply-vrr-api731.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-stop-deadline733.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-pcm-period733.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/audio/apply-enable-readback733.sh "$PWD" "$PWD/native-profile"
bash native-profile/src/input/apply-hall-initial-gpio733.sh "$PWD"
tar -xJf %{SOURCE190}
(cd native-hardware; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/native-hardware-delivery-20261113.json | sha256sum -c --strict --quiet -)
bash native-hardware/tests/native-hardware-source-view.sh

tar -xJf %{SOURCE191}
(cd ssc-time-reference-full; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/ssc-time-reference-delivery-20261113.json | sha256sum -c --strict --quiet -)
(cd ssc-time-reference-full; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/ssc-time-reference-20261113.json | sha256sum -c --strict --quiet -)

tar -xJf %{SOURCE192}
(cd hwkm-early; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/hwkm-early-20261115.json | sha256sum -c --strict --quiet -)
tar -xJf %{SOURCE200}
(cd crm-passive; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/camera-crm-passive-20261114.json | sha256sum -c --strict --quiet -)

tar -xJf %{SOURCE193}
(cd qtee-information; jq -r '.source_assets[]|.sha256+"  "+.path' manifests/qtee-information-20261115.json | sha256sum -c --strict --quiet -)

sha256sum -c --strict --quiet %{SOURCE246}
# Validate the two small deltas before the quad and PCM source layers record their parent files.
(
set -o pipefail
(cd %{_sourcedir}; sha256sum -c --strict --quiet %{SOURCE252})
check=native-generated/audio-power7352
install -d "$check"
for receipt in parent.sha256 candidate.sha256 cumulative-fixtures.txt elf.txt; do
    rpm2cpio %{SOURCE251} | cpio -i --quiet --to-stdout "./usr/share/uke-audio-power-735-prelink/$receipt" > "$check/$receipt"
    test -s "$check/$receipt"
done
test "$(grep -c 'AArch64' "$check/elf.txt")" -eq 4
test "$(grep -c '^TDM speaker and VI parameter fixtures passed$' "$check/cumulative-fixtures.txt")" -eq 2
sha256sum -c --strict --quiet "$check/parent.sha256"
for overlay in %{SOURCE247} %{SOURCE249}; do
    git apply --check --whitespace=error "$overlay"
    git apply --whitespace=error "$overlay"
done
sha256sum -c --strict --quiet "$check/candidate.sha256"
)

# Verify the Uke PDO changes against the signed source-check result.
(
set -o pipefail
(cd %{_sourcedir}; sha256sum -c --strict --quiet %{SOURCE258})
check=native-generated/ucsi7353
install -d "$check"
rpm2cpio %{SOURCE257} | cpio -i --quiet --to-stdout './usr/share/uke-source-checks/ucsi-735.txt' > "$check/qualification"
rpm2cpio %{SOURCE257} | cpio -i --quiet --to-stdout './usr/share/uke-source-checks/ucsi-735.sha256' > "$check/prepared.sha256"
test "$(grep -c '^Actual source PDO parser validated 13 complete, malformed and failed replies$' "$check/qualification")" -eq 2
test "$(wc -l < "$check/prepared.sha256")" -eq 4
for overlay in %{SOURCE253} %{SOURCE254}; do
    git apply --check --whitespace=error "$overlay"
    git apply --whitespace=error "$overlay"
done
sha256sum -c --strict --quiet "$check/prepared.sha256"
)

%build
uke_build_start=$SECONDS
# UKE_CAMERA_FULL7346_PREPARE_BEGIN
tar -xJf %{SOURCE215}
(cd camera-full7346;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_CAMERA_FULL7346_PREPARE_END
# UKE_CAMERA_FULL7347_PREPARE_BEGIN
tar -xJf %{SOURCE218}
(cd camera-full7347;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_CAMERA_FULL7347_PREPARE_END
# UKE_CAMERA_FULL7348_PREPARE_BEGIN
tar -xJf %{SOURCE221}
(cd camera-full7348;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_CAMERA_FULL7348_PREPARE_END
# UKE_CAMERA_FULL7349_PREPARE_BEGIN
tar -xJf %{SOURCE224}
(cd camera-full7349;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_CAMERA_FULL7349_PREPARE_END
# UKE_CAMERA_FULL73410_PREPARE_BEGIN
tar -xJf %{SOURCE227}
(cd camera-full73410;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_CAMERA_FULL73410_PREPARE_END
# UKE_DISPLAY_FULL7345_PREPARE_BEGIN
tar -xJf %{SOURCE212}
(cd display-full7345;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_DISPLAY_FULL7345_PREPARE_END
# UKE_LEAN_FULL_RECIPE
# Resolve every historical and production config with the same new Kconfig definitions.
printf '%s  %s\n' \
    4d01d0fbff61af6f33a9e86812f65739ec7fa5ce2fd22347835f22e5764e1759 %{SOURCE277} \
    22babe520c7a5144559454f232bcfec9bebb025eb44e26afab8aad25d699b360 %{SOURCE279} \
    0ee9cd6084958226f891c1a4b7787f75389cd557cbb27666a0a1d142c34fce02 %{SOURCE281} |
    sha256sum -c --strict --quiet -
for file in %{SOURCE277} %{SOURCE279} %{SOURCE284}; do
    git apply --include='*/Kconfig' --check --whitespace=error "$file"
    git apply --include='*/Kconfig' --whitespace=error "$file"
done
git apply --check --whitespace=error %{SOURCE281}
git apply --whitespace=error %{SOURCE281}
printf '%s  %s\n' 9c57e03e31045933bdfd184ec4b7e0d8097cb6b54c316912416be924ce50031a %{SOURCE286} | sha256sum -c --strict --quiet -
git apply --check --whitespace=error %{SOURCE286}
git apply --whitespace=error %{SOURCE286}
for role in cdsp waydroid cdsp-before; do
  ref="$PWD/native-generated/nfc-$role-reference"
  mkdir -p "$ref"
  if [[ $role == cdsp-before ]]; then
    cp native-profile/configs/governor-before-nfc-cdsp.config "$ref/.config"
  else
  cp "native-profile/configs/nfc-$role-reference.config" "$ref/.config"
  fi
  bash scripts/config --file "$ref/.config" --set-str INITRAMFS_SOURCE "%{_uke_out}/boot-initramfs.cpio.gz"
  make -s O="$ref" ARCH=arm64 LLVM=1 LLVM_IAS=1 RUSTC=/usr/bin/false BINDGEN=/usr/bin/false olddefconfig
  grep -Fxq 'CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=y' "$ref/.config"
  grep -Fxq 'CONFIG_BATTERY_QCOM_BATTMGR_UKE_READY_PUBLICATION=y' "$ref/.config"
  grep -Fxq '# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set' "$ref/.config"
done
# Keep the sealed historical CDSP report reproducible alongside the new configs.
ref="$PWD/native-generated/nfc-cdsp-before-reference"
status_on='CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=y'
publication_on='CONFIG_BATTERY_QCOM_BATTMGR_UKE_READY_PUBLICATION=y'
gain_off='# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set'
test "$(grep -Fxc "$status_on" "$ref/.config")" = 1
test "$(grep -Fxc "$gain_off" "$ref/.config")" = 1
test "$(grep -Fxc "$publication_on" "$ref/.config")" = 1
grep -Fvx -e "$status_on" -e "$gain_off" -e "$publication_on" "$ref/.config" > "$ref/historical.config"
test "$(wc -l < "$ref/.config")" = "$(( $(wc -l < "$ref/historical.config") + 3 ))"
toolchain_assets=$PWD/native-generated/fedora-llvm-23.1.8
printf '%%s  %%s\n' 151aafdffa2fca9f1a426b590a50bdabaa1b0e9cdf216aa96d3c2e316cad84c7 %{SOURCE449} | sha256sum -c --strict --quiet -
mkdir "$toolchain_assets"
tar -xJf %{SOURCE449} -C "$toolchain_assets"
toolchain_assets=$toolchain_assets/overlay
sha256sum -c --strict "$toolchain_assets/before.sha256"
git apply --check --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
git apply --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
sha256sum -c --strict "$toolchain_assets/after.sha256"
bash native-profile/tests/cdsp-pogo-toolchain-contract.sh "$ref/historical.config"
bash native-profile/tests/cdsp-pogo-config-contract.sh "$ref/historical.config"
sha256sum -c --strict "$toolchain_assets/after.sha256"
git apply --reverse --check --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
git apply --reverse --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
sha256sum -c --strict "$toolchain_assets/before.sha256"
bash native-profile/tests/governor-config-contract.sh "$ref/.config" native-generated/nfc-cdsp-reference/.config
sha256sum "$ref/.config" "$ref/historical.config" > "$ref/historical-inputs.sha256"
bash native-profile/packaging/native/prepare-memory-manager733.sh "$PWD" %{_uke_out}
bash native-profile/packaging/native/check-dual-light-delivery733.sh "$PWD" %{_uke_out} prepared
unified_proof_assets=$PWD/native-generated/uke-unified-boot-proof
echo 7cb3ec3dc6a45e29079bad888eb35cb3eed039a8d40f39170b73d3919611d0f2 %{SOURCE528} | sha256sum -c --strict --quiet
mkdir -p "$unified_proof_assets"
tar -xJf %{SOURCE528} -C "$unified_proof_assets"
export UKE_UNIFIED_AXION_INPUT_DIR=$PWD/native-generated/uke-unified-axion-inputs
echo bb32b0c488f1b3e08d8898d24beefb8466ca58db72006cf7621b631c0bb25bbe %{SOURCE529} | sha256sum -c --strict --quiet
mkdir -p "$UKE_UNIFIED_AXION_INPUT_DIR"
tar -xJf %{SOURCE529} -C "$UKE_UNIFIED_AXION_INPUT_DIR"
shared_senemos_producer=$PWD/native-generated/uke-shared-senemos-producer
shared_axion_inputs=$PWD/native-generated/uke-shared-axion-inputs
mkdir -p "$shared_senemos_producer" "$shared_axion_inputs"
echo d14feb1a300a74d1235c0362a8732ea2ae9c18efaa08ea2df8030323f60f6a2e %{SOURCE643} | sha256sum -c --strict --quiet
echo 4d4692caac564052e3c26d5572288cb406502f1e678ead5461e0e2b7271ca2fc %{SOURCE644} | sha256sum -c --strict --quiet
tar -xJf %{SOURCE643} -C "$shared_senemos_producer"
tar -xJf %{SOURCE644} -C "$shared_axion_inputs"
test "$(cat "$shared_senemos_producer/source-commit")" = "8be212ca0ad7cac1449d9b1868691b411a93a598"
export ARCH=arm64 LLVM=1 LLVM_IAS=1
test -z "${UKE_PREBUILT_SWITCH_ROOT:-}"
export KBUILD_BUILD_USER=senemos KBUILD_BUILD_HOST=copr-builder KBUILD_BUILD_VERSION=1
export SOURCE_DATE_EPOCH=1794334272
export KBUILD_BUILD_TIMESTAMP="$(date -u -d "@$SOURCE_DATE_EPOCH" '+%%Y-%%m-%%d %%H:%%M:%%S UTC')"
mkdir -p %{_uke_out}
# UKE_SUPER_FULL7344_INITRD_BEGIN
tar -xJf %{SOURCE208}
(cd full4;sha256sum -c --strict --quiet SHA256SUMS)
for proof_role in native initrd;do
 if test "$proof_role" = native;then archive=%{SOURCE209};else archive=%{SOURCE210};fi
 printf '%s  %s\n' "$(jq -er ".$proof_role.proof_sha256" %{SOURCE211})" "$archive" | sha256sum -c --strict --quiet -
 mkdir -p "native-generated/super734-$proof_role-proof"
 (cd "native-generated/super734-$proof_role-proof";rpm2cpio "$archive" | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
done
super_native=$PWD/native-generated/super734-native-proof/usr/share/uke-kernel-migration-check/super-root734
super_initrd=$PWD/native-generated/super734-initrd-proof/usr/share/uke-super-root-source-check
test "$(cat "$super_native/source-commit")" = "$(jq -er .native.source_commit %{SOURCE211})"
test "$(cat "$super_initrd/source-commit")" = "$(jq -er .initrd.source_commit %{SOURCE211})"
cmp "$super_native/SHA256SUMS" full4/root15/SHA256SUMS
cmp "$super_initrd/early/SHA256SUMS" full4/early/SHA256SUMS
jq -e '.prepared_parent_header_preserved and .actual_arm64_objects==2 and .exact_old_and_new_capability_notes' "$super_native/qualification.json"
jq -e '.original_physical_root_guard_preserved and .actual_dracut_units_verified and .new_codec_modes==4 and .no_python_payload' "$super_initrd/early/measurement.json"
bash full4/early/src/boot/super-root734/integrate-initrd.sh "$PWD/boot-recipe" "$PWD/full4/early/builder"
bash full4/early/src/boot/super-root734/apply-boot-profiles.sh "$PWD/boot-recipe"
# UKE_SUPER_FULL7344_INITRD_END
# UKE_EARLY_PLYMOUTH734_COMPOSE_BEGIN
printf '%s  %s\n' 9ad1d6c75699b8cc5325de390ee8db0328886ba8130c1413d6001e69e61b7a8c %{SOURCE232} | sha256sum -c --strict --quiet -
printf '%s  %s\n' 70eb692f01b6811816a19459b489b9f45a9faea937d2eb7ef370216de9afaec3 %{SOURCE233} | sha256sum -c --strict --quiet -
tar -xJf %{SOURCE232}
(cd early-plymouth; sha256sum -c --strict --quiet SHA256SUMS)
mkdir native-generated/early-plymouth-proof
(cd native-generated/early-plymouth-proof; rpm2cpio %{SOURCE233} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
plymouth_proof=native-generated/early-plymouth-proof/usr/share/uke-early-plymouth-source-check
cmp early-plymouth/SHA256SUMS "$plymouth_proof/SHA256SUMS"
cmp early-plymouth/layer/pre.sha256 "$plymouth_proof/pre.sha256"
cmp early-plymouth/layer/post.sha256 "$plymouth_proof/post.sha256"
jq -e '.architecture=="aarch64" and .root_guard_preserved and .extra_bytes==3462675' "$plymouth_proof/measurement.json"
printf '%s  %s\n' 760f6feb936b36a5366e93c4db4403325aff859c279b967ad9bd3b696ca9da25 %{SOURCE234} | sha256sum -c --strict --quiet -
install -m644 %{SOURCE234} early-plymouth/prepare-full.sh
bash early-plymouth/prepare-full.sh compose "$PWD"
# UKE_EARLY_PLYMOUTH734_COMPOSE_END
# Keep the inherited source receipts valid during Plymouth verification.
printf '%s  %s\n' 66ae8cbdc1d0c237f5341020fd1a8be28af187b25caacbff2e846c49730d724b %{SOURCE396} \
    2fb031a6628f6cb903b8cc549fc629ca6ba916074ef7ed5443e5473f53f9ebe0 %{SOURCE397} \
    7a9351895d9dd90d3bd6e0f0a811f3ce23da9ed76ef8976ba153492032fcfc77 %{SOURCE398} | sha256sum -c --strict --quiet -
apply_normal_boot_recipe() {
    git apply --check --include='boot-recipe/**' %{SOURCE396}
    git apply --include='boot-recipe/**' %{SOURCE396}
    for path in src/boot/boot-status.cpp src/boot/build-payload.sh src/boot/make-initramfs-base.sh; do
        sha=$(sha256sum "boot-recipe/$path" | cut -d ' ' -f1)
        jq -e --arg path "$path" --arg sha "$sha" '
            select([.source_assets[] | select(.path==$path)] | length==1)
            | .source_assets |= map(if .path==$path then .sha256=$sha else . end)' \
            boot-recipe/lock.json > boot-recipe/lock.json.new
        mv boot-recipe/lock.json.new boot-recipe/lock.json
    done
}
cp boot-recipe/lock.json native-generated/normal-boot-lock-before.json
apply_normal_boot_recipe
early_adsp_assets="$PWD/native-generated/emergency-adsp"
printf '%%s  %%s\n' 5ab81865fc64cae9420b7545ab2a6dfc9ab7303aec82f18220d64253698d6681 %{SOURCE487} | sha256sum -c --strict --quiet -
mkdir "$early_adsp_assets"
tar -xJf %{SOURCE487} -C "$early_adsp_assets" --strip-components=1
(cd "$early_adsp_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$early_adsp_assets/apply.sh" prepare-base "$PWD"
early_touch_assets="$PWD/native-generated/emergency-touch"
printf '%%s  %%s\n' ffe6e9c96360946802dbff742ee79c0e8e3d2940b0795048df14885e9b7a6700 %{SOURCE488} | sha256sum -c --strict --quiet -
mkdir "$early_touch_assets"
tar -xJf %{SOURCE488} -C "$early_touch_assets" --strip-components=1
(cd "$early_touch_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$early_touch_assets/apply.sh" prepare-base "$PWD"
if test ! -e %{uke_boot_userspace}; then
    UKE_INITRD_TOUCH_INPUTS="$early_touch_assets/firmware" bash boot-recipe/src/boot/make-initramfs-base.sh %{uke_boot_userspace} '%{krel}'
fi
bash "$early_touch_assets/apply.sh" restore-base "$PWD"
bash "$early_adsp_assets/apply.sh" restore-base "$PWD"
echo cec9bd54ca5e4a946bfd0c0ee4788048a65c2f68436a71ce6eda3c8c5a6b66b7 %{SOURCE551} | sha256sum -c --strict
echo 768bcd9909f9ccf7f9d3e863bb10b9aee7223a010b0b0c707cc2c943fd25e102 %{SOURCE552} | sha256sum -c --strict
bash %{SOURCE552} build %{SOURCE551} %{uke_boot_userspace}
test -h %{uke_boot_userspace}/base/usr/lib/systemd/system/emergency.service.wants/uke-emergency-adsp.service
test -x %{uke_boot_userspace}/base/usr/libexec/senemos-uke/uke-emergency-adsp
test -x %{uke_boot_userspace}/base/usr/libexec/senemos-uke/uke-emergency-terminal
grep -F /usr/libexec/senemos-uke/uke-emergency-touch-start %{uke_boot_userspace}/base/usr/bin/dracut-emergency
test -s %{uke_boot_userspace}/base/usr/share/terminfo/x/xterm
test "$(find %{uke_boot_userspace}/base/usr/lib/firmware -type f | wc -l)" -eq 2
# UKE_EARLY_PLYMOUTH734_RESTORE_BEGIN
git apply --reverse --include='boot-recipe/**' %{SOURCE396}
mv native-generated/normal-boot-lock-before.json boot-recipe/lock.json
bash early-plymouth/prepare-full.sh restore "$PWD"
apply_normal_boot_recipe
# UKE_EARLY_PLYMOUTH734_RESTORE_END
test "$(cat %{uke_boot_userspace}/kernel-release)" = '%{krel}'
(cd %{uke_boot_userspace}; sha256sum -c base-files.sha256)
early_charge_assets="$PWD/native-generated/early-charge"
printf '%%s  %%s\n' f476ff3666645a0c0966619603a10a7a62f43b4cdad2b8d006d5fa73488a1b67 %{SOURCE631} \
    5e60a9f53431b4bf6ea4dcf17b28588c60250b0de392aa4b43e5e51df2614141 %{SOURCE632} \
    09612473936422a20ac218402142f6e40b903e42f78d6d9bc13c1812db435d50 %{SOURCE633} | sha256sum -c --strict --quiet -
mkdir "$early_charge_assets"
tar -xJf %{SOURCE631} -C "$early_charge_assets" --strip-components=1
bash "$early_charge_assets/install-early-charge.sh" "%{uke_boot_userspace}" %{SOURCE632} %{SOURCE633}
jobs=%{?_smp_build_ncpus}%{!?_smp_build_ncpus:4}
test "$jobs" -ge 1
bash native-profile/tests/mainline-boot-status-contract.sh
bash %{SOURCE397} tests %{SOURCE396}
bash native-profile/src/sensors/apply-dual-light733.sh "$PWD"
bash native-profile/src/audio/apply-speaker-display733.sh "$PWD"
bash native-profile/src/display/apply-avr-transaction733.sh "$PWD"
bash native-profile/packaging/native/check-avr-transaction733.sh "$PWD" %{_uke_out} source
bash native-profile/src/health/apply-rproc-event733.sh "$PWD"
bash native-profile/packaging/native/check-rproc-event733.sh "$PWD" %{_uke_out} source
bash native-profile/src/audio/apply-speaker-quad733.sh "$PWD"
bash native-profile/packaging/native/check-speaker-quad733.sh "$PWD" %{_uke_out} source
# UKE_PROXIMITY_CRASH_HISTORY_DELIVERY
bash native-profile/src/sensors/apply-proximity-input733.sh "$PWD"
bash native-profile/src/health/apply-rproc-count733.sh "$PWD"
# UKE_MST_POWER_DELIVERY
bash native-profile/packaging/native/prepare-mst-power-delivery733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-surround-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-pcm-surround-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-gravity-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-quaternion-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-quaternion-buffer-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-heading-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-proximity-abi-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-charge-online-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-battery-event-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-charge-standard-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-charge-demand-full733.sh "$PWD" %{_uke_out} source
bash native-profile/packaging/native/prepare-charge-observe-full733.sh "$PWD" %{_uke_out} source
bash native-hardware/packaging/native/prepare-native-hardware-full733.sh "$PWD" %{_uke_out} source
bash ssc-time-reference-full/packaging/native/prepare-ssc-time-reference-full733.sh "$PWD" %{_uke_out} source
bash hwkm-early/packaging/native/prepare-hwkm-early733.sh "$PWD" %{_uke_out} source %{uke_boot_userspace}/base
uke_hwkm_parent=$(bash hwkm-early/packaging/native/hwkm-early-legacy-view733.sh "$PWD")
bash qtee-information/packaging/native/prepare-qtee-information733.sh "$PWD" %{_uke_out} source
# UKE_STABLE734_FULL_BUILD_BEGIN
tar -xJf %{SOURCE201}
bash native-profile/src/display/apply-native-vrr734.sh "$PWD"
mkdir native-generated/stable734-native-proof
(cd native-generated/stable734-native-proof;rpm2cpio %{SOURCE203} | cpio -idm --quiet --no-absolute-filenames)
native_proof=$PWD/native-generated/stable734-native-proof/usr/share/uke-kernel-migration-check
test "$(cat "$native_proof/source-commit")" = "$(jq -er .source_check.source_commit %{SOURCE202})"
# UKE_ABM_FULL7343_PARENT_BEGIN
tar -xJf %{SOURCE205}
(cd abm734;sha256sum -c --strict --quiet SHA256SUMS)
# UKE_SUPER_FULL7344_TUPLE_BEGIN
# UKE_DISPLAY_FULL7345_TUPLE_BEGIN
# UKE_CAMERA_FULL7346_TUPLE_BEGIN
# UKE_CAMERA_FULL7347_TUPLE_BEGIN
# UKE_CAMERA_FULL7348_TUPLE_BEGIN
# UKE_CAMERA_FULL7349_TUPLE_BEGIN
# UKE_CAMERA_FULL73410_TUPLE_BEGIN
bash %{SOURCE245} "$PWD" "$native_proof/source.sha256" camera-full73410/verify-parent-source-tuple73410.sh '%{source_krel}'
# UKE_CAMERA_FULL73410_TUPLE_END
# UKE_CAMERA_FULL7349_TUPLE_END
# UKE_CAMERA_FULL7348_TUPLE_END
# UKE_CAMERA_FULL7347_TUPLE_END
# UKE_CAMERA_FULL7346_TUPLE_END
# UKE_DISPLAY_FULL7345_TUPLE_END
# UKE_SUPER_FULL7344_TUPLE_END
# UKE_ABM_FULL7343_PARENT_END
bash native-profile/packaging/native/preflight-audio-identity734.sh "$PWD"
# UKE_STABLE734_FULL_BUILD_END
# UKE_ABM_FULL7343_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE207})" %{SOURCE206} | sha256sum -c --strict --quiet -
mkdir native-generated/abm734-native-proof
(cd native-generated/abm734-native-proof;rpm2cpio %{SOURCE206} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
abm_proof=$PWD/native-generated/abm734-native-proof/usr/share/uke-kernel-migration-check/abm734
test "$(cat "$abm_proof/layer-source-commit")" = "$(jq -er .native.source_commit %{SOURCE207})"
cmp "$abm_proof/qualified-source.sha256" abm734/src/display/abm734-post.sha256
bash abm734/src/display/apply-native-abm734.sh "$PWD"
sha256sum -c --strict --quiet "$abm_proof/qualified-source.sha256"
if ! bash abm734/tests/native-abm734.sh "$PWD" > native-generated/abm734-native-results.txt 2>&1;then tail -n 100 native-generated/abm734-native-results.txt;exit 1;fi
cat native-generated/abm734-native-results.txt
# UKE_ABM_FULL7343_BUILD_END
# UKE_SUPER_FULL7344_ROOT_BEGIN
export LOCALVERSION=-%{senemos_build_release}-unstable
super_objects=$PWD/native-generated/super734-native-objects
test ! -e "$super_objects"
mkdir "$super_objects"
cp native-profile/native.config "$super_objects/.config"
bash native-profile/src/livepatch/configure734.sh "$PWD" "$super_objects/.config" "$PWD/native-profile"
bash scripts/config --file "$super_objects/.config" --set-str INITRAMFS_SOURCE ''
make -s O="$super_objects" ARCH=arm64 LLVM=1 LLVM_IAS=1 olddefconfig prepare modules_prepare
bash full4/root15/tests/native-super-root734.sh "$PWD" "$super_objects"
sha256sum -c --strict --quiet "$super_native/source.sha256"
# UKE_SUPER_FULL7344_ROOT_END
# UKE_DISPLAY_FULL7345_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE214})" %{SOURCE213} | sha256sum -c --strict --quiet -
mkdir native-generated/display-handoff-native-proof
(cd native-generated/display-handoff-native-proof;rpm2cpio %{SOURCE213} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
display_proof=$PWD/native-generated/display-handoff-native-proof/usr/share/uke-kernel-migration-check/display-handoff734
test "$(cat "$display_proof/source-commit")" = "$(jq -er .native.source_commit %{SOURCE214})"
cmp "$display_proof/SHA256SUMS" display-full7345/display-handoff734/SHA256SUMS
jq -e '.compiler_modes==4 and .actual_arm64_provider_objects==1 and .firmware_rcg_configuration_preserved and .normal_park_restore_retained and .semantic_mutants==2' "$display_proof/qualification.json"
bash display-full7345/display-handoff734/tests/native-display-handoff734.sh "$PWD" "$super_objects"
sha256sum -c --strict --quiet "$display_proof/source.sha256"
# UKE_DISPLAY_FULL7345_BUILD_END
# UKE_CAMERA_FULL7346_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE217})" %{SOURCE216} | sha256sum -c --strict --quiet -
mkdir native-generated/camera-native22-proof
(cd native-generated/camera-native22-proof;rpm2cpio %{SOURCE216} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
camera_proof=$PWD/native-generated/camera-native22-proof/usr/share/uke-kernel-migration-check/camera-owner734
test "$(cat "$camera_proof/source-commit")" = "$(jq -er .native.source_commit %{SOURCE217})"
cmp "$camera_proof/SHA256SUMS" camera-full7346/camera-owner734/SHA256SUMS
jq -e '.schema_version==2 and .owner_compiler_modes==4 and .rom_compiler_modes==4 and .startup_compiler_modes==4 and .floor_compiler_modes==4 and .composition_compiler_modes==4 and .actual_caller_compiler_modes==4 and .semantic_mutants==7 and .actual_arm64_objects==2 and .inherited_AP0_preserved_until_sync and .all8_IRQ_enable_failures_covered and .firmware_guard_retained and .probe_calls_owner and .probe_calls_rom and .probe_calls_startup and .probe_calls_floor and .primary_CRM_command_map and .separate_CRMC_ROM_map and (.physical_camera_accepted|not) and (.contains_kernel_image|not)' "$camera_proof/qualification.json"
bash camera-full7346/camera-owner734/tests/native-camera-owner734.sh "$PWD" "$super_objects"
cmp "$camera_proof/qualification.json" camera-owner734-result/qualification.json
sha256sum -c --strict --quiet "$camera_proof/source.sha256"
camera_full5_parent=$(bash camera-full7346/camera-full5-legacy-view734.sh "$PWD")
uke_hwkm_parent=$(bash camera-full7346/camera-hwkm-legacy-view7346.sh "$camera_full5_parent")
# UKE_CAMERA_FULL7346_BUILD_END
# UKE_CAMERA_FULL7347_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE220})" %{SOURCE219} | sha256sum -c --strict --quiet -
mkdir native-generated/camera-native23-proof
(cd native-generated/camera-native23-proof;rpm2cpio %{SOURCE219} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
rom_proof=$PWD/native-generated/camera-native23-proof/usr/share/uke-kernel-migration-check/camera-rom-report734
rom_layer=$PWD/camera-full7347/camera-rom-report734
test "$(cat "$rom_proof/source-commit")" = "$(jq -er .native.source_commit %{SOURCE220})"
cmp "$rom_proof/SHA256SUMS" "$rom_layer/SHA256SUMS"
jq -e '.schema_version==1 and .reporter_modes==4 and .production_admission_modes==4 and .actual_arm64_objects==2 and .maximum_lines_per_failure==23 and .hardware_reads_added==0 and .hardware_writes_added==0 and .errno_preserved and .cached_input_unchanged and .invalid_counts_refused and .firmware_guard_retained and (.physical_camera_accepted|not)' "$rom_proof/qualification.json"
bash "$rom_layer/tests/native-camera-rom-report734.sh" "$PWD" "$super_objects" "$rom_layer" "$PWD/camera-rom-report734-result"
cmp "$rom_proof/qualification.json" camera-rom-report734-result/qualification.json
sha256sum -c --strict --quiet "$rom_proof/source.sha256"
bash camera-full7347/seal-camera-rom-report7347.sh "$PWD" "$PWD/camera-rom-report734-result"
# UKE_CAMERA_FULL7347_BUILD_END
# UKE_CAMERA_FULL7348_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE223})" %{SOURCE222} | sha256sum -c --strict --quiet -
mkdir native-generated/camera-native26-proof
(cd native-generated/camera-native26-proof;rpm2cpio %{SOURCE222} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
native_proof25=$PWD/native-generated/camera-native26-proof/usr/share/uke-kernel-migration-check
for pair in odd parent;do
 case "$pair" in
  odd) name=camera-odd734;source_commit=$(jq -er .odd.source_commit %{SOURCE223});;
  parent) name=camera-parent734;source_commit=$(jq -er .native.source_commit %{SOURCE223});;
 esac
 proof=$native_proof25/$name
 layer=$PWD/camera-full7348/$name
 test "$(cat "$proof/source-commit")" = "$source_commit"
 cmp "$proof/SHA256SUMS" "$layer/SHA256SUMS"
 if test "$pair" = odd;then
  jq -e '.compiler_modes==4 and .before_controls==2 and .actual_arm64_objects==2 and .unknown_shifts_refused and .voltage_limits_unchanged and .firmware_ownership_retained and (.physical_camera_accepted|not)' "$proof/qualification.json"
 else
  jq -e '.constructor_modes==4 and .actual_pll_and_caller_modes==4 and .passive_modes==4 and .passive_semantic_mutants==4 and .before_controls==2 and .actual_arm64_objects==2 and .firmware_plls_unchanged and .original_limits_and_guards_retained and (.physical_camera_accepted|not)' "$proof/qualification.json"
 fi
 bash "$layer/tests/native-camera-$pair"'734.sh' "$PWD" "$super_objects" "$layer" "$PWD/camera-$pair"'734-result'
 cmp "$proof/qualification.json" "camera-$pair"'734-result/qualification.json'
 sha256sum -c --strict --quiet "$proof/source.sha256"
done
bash camera-full7348/seal-camera-native7348.sh "$PWD"
camera_full5_parent=$(bash camera-full7348/project-camera-native7348.sh "$PWD")
# UKE_CAMERA_FULL7348_BUILD_END
# UKE_CAMERA_FULL7349_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE226})" %{SOURCE225} | sha256sum -c --strict --quiet -
mkdir native-generated/camera-native32-proof
(cd native-generated/camera-native32-proof;rpm2cpio %{SOURCE225} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
receive_proof=$PWD/native-generated/camera-native32-proof/usr/share/uke-kernel-migration-check
for name in camss-lite734 phy-power734 csid-irq734 csid-stream734;do
 layer=$PWD/camera-full7349/$name
 proof=$receive_proof/$name
 test "$(cat "$layer/source-commit")" = "$(jq -er --arg name "$name" '.qualified_layers[]|select(.name==$name)|.source_commit' %{SOURCE226})"
 cmp "$proof/source-commit" "$layer/source-commit"
 cmp "$proof/SHA256SUMS" "$layer/SHA256SUMS"
 case "$name" in
  camss-lite734) script=native-camss-lite734.sh;;
  phy-power734) script=native-phy-power734.sh;;
  csid-irq734) script=native-csid-irq734.sh;;
  csid-stream734) script=native-csid-stream734.sh;;
 esac
 bash "$layer/tests/$script" "$PWD" "$super_objects" "$layer" "$PWD/$name-result"
 cmp "$proof/qualification.json" "$name-result/qualification.json"
 sha256sum -c --strict --quiet "$proof/source.sha256"
done
bash camera-full7349/tests/native-front-eeprom734.sh "$PWD" "$super_objects" "$PWD/camera-full7349" "$PWD/front-eeprom734-result"
bash camera-full7349/seal-camera-full7349.sh "$PWD"
# UKE_CAMERA_FULL7349_BUILD_END
# UKE_CAMERA_FULL73410_BUILD_BEGIN
printf '%s  %s\n' "$(jq -er .native.proof_sha256 %{SOURCE229})" %{SOURCE228} | sha256sum -c --strict --quiet -
mkdir native-generated/camera-native33-proof
(cd native-generated/camera-native33-proof;rpm2cpio %{SOURCE228} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
front_proof=$PWD/native-generated/camera-native33-proof/usr/share/uke-kernel-migration-check/front-stage734
test "$(cat "$front_proof/source-commit")" = "$(jq -er .native.source_commit %{SOURCE229})"
bash camera-full73410/tests/native-camera-full73410.sh "$PWD" "$super_objects" "$PWD/camera-full73410" "$front_proof"
# UKE_CAMERA_FULL73410_BUILD_END
# UKE_CAMERA_ICC_HF_FULL734_BUILD_BEGIN
printf '%s  %s\n' f21e4d0383eb36ffc9e5c25f89bcb24eedf2fff713822255064366f94515322c %{SOURCE230} | sha256sum -c --strict --quiet -
printf '%s  %s\n' 7f6fc3dc2fdf3d34a7f7a428a41ee475830e2b7e97269de8c8e21e7da003e57f %{SOURCE231} | sha256sum -c --strict --quiet -
tar -xJf %{SOURCE230}
icc_layer=$PWD/camera-icc-hf734
(cd "$icc_layer"; sha256sum -c --strict --quiet SHA256SUMS)
mkdir native-generated/camera-icc-hf-native34-proof
(cd native-generated/camera-icc-hf-native34-proof; rpm2cpio %{SOURCE231} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
icc_proof=$PWD/native-generated/camera-icc-hf-native34-proof/usr/share/uke-kernel-migration-check/camera-icc-hf734
grep -Fxq 9bdafb92d5189ba834b606c84d7c8ec59e844101 "$icc_proof/source-commit"
cmp "$icc_proof/source-commit" "$icc_layer/source-commit"
cmp "$icc_proof/SHA256SUMS" "$icc_layer/SHA256SUMS"
for file in pre.sha256 post.sha256 icc.patch; do
    cmp "$icc_proof/$file" "$icc_layer/src/camera/icc-hf734/$file"
done
bash "$icc_layer/tests/native-camera-icc-hf734.sh" "$PWD" "$super_objects" "$icc_layer" "$PWD/camera-icc-hf734-result"
cmp "$icc_proof/qualification.json" camera-icc-hf734-result/qualification.json
cmp "$icc_proof/source.sha256" camera-icc-hf734-result/source.sha256
sha256sum -c --strict --quiet camera-icc-hf734-result/source.sha256
# UKE_CAMERA_ICC_HF_FULL734_BUILD_END
# UKE_GUNYAH_WATCHDOG_FULL734_BUILD_BEGIN
(
printf '%s  %s\n' c07e80a3e33a5e5be0ee06bf5f38f700e211c1f37d305cb49d82c16b23ef7856 %{SOURCE235} | sha256sum -c --strict --quiet -
printf '%s  %s\n' f5fee5cc98b9ee0b1d0e1b93f42aa12f1893fd38e6b705aaf384089bea0ab610 %{SOURCE236} | sha256sum -c --strict --quiet -
evidence=$PWD/native-generated/gunyah-watchdog734
mkdir -p "$evidence/proof"
tar -xJf %{SOURCE235} -C "$evidence"
layer=$evidence/gunyah-watchdog-source
(cd "$layer"; sha256sum -c --strict --quiet SHA256SUMS)
(cd "$evidence/proof"; rpm2cpio %{SOURCE236} | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
receipt=$evidence/proof/usr/share/uke-gunyah-watchdog-source-check
cmp "$receipt/SHA256SUMS" "$layer/SHA256SUMS"
for name in pre resume post; do
    cmp "$receipt/$name.sha256" "$layer/layer/$name.sha256"
done
jq -e '.architecture=="aarch64" and .compiler_modes==2 and .actual_driver_callbacks and
    .actual_core_timeout_and_worker and .software_deadline_seconds==600 and .hardware_limit_ms==32000 and
    .upstream_resume_backport and (.physical_watchdog_reset_verified|not)' "$receipt/qualification.json" >/dev/null
for file in drivers/watchdog/watchdog_dev.c include/linux/watchdog.h; do
    cmp "$file" "$layer/kernel/$file"
done
bash "$layer/layer/apply.sh" "$PWD"
for compiler in gcc clang; do
    CC="$compiler" bash "$layer/gunyah-watchdog-heartbeat734.sh" "$PWD"
done
grep -Fxq 'CONFIG_GUNYAH_WATCHDOG=y' "$super_objects/.config"
make -s O="$super_objects" ARCH=arm64 LLVM=1 LLVM_IAS=1 drivers/watchdog/gunyah_wdt.o
llvm-readelf -h "$super_objects/drivers/watchdog/gunyah_wdt.o" | grep -F AArch64
sha256sum -c --strict --quiet "$receipt/post.sha256"
)
# UKE_GUNYAH_WATCHDOG_FULL734_BUILD_END
# UKE_SPEAKER_RGB_FULL734_BUILD_BEGIN
(
printf '%s  %s\n' \
    9d3144c4725a56f07bd24621975f51c33210d2409b0972966635350be2e7fce8 %{SOURCE237} \
    2be7d526ab05b19c58d01c278941e899af47893d452f36e4c9b14950889ca831 %{SOURCE238} \
    06ff5e77997bb9c8036191a71aa97544b0c8e297b831d8ab99913f461b96c7b8 %{SOURCE239} \
    | sha256sum -c --strict --quiet -
stage=$PWD/native-generated/speaker-rgb-input734
mkdir "$stage"
tar -xJf %{SOURCE237} -C "$stage"
layer=$stage/uke-speaker-rgb-source
(cd "$layer"; sha256sum -c --strict --quiet SHA256SUMS)
(cd "$layer/rgb"; sha256sum -c --strict --quiet SHA256SUMS)
rpm2cpio %{SOURCE239} | cpio --quiet -i --to-stdout '*/uke-rgb-pattern-source-check/SHA256SUMS' | cmp - "$layer/rgb/SHA256SUMS"
rpm2cpio %{SOURCE239} | cpio --quiet -i --to-stdout '*/uke-rgb-pattern-source-check/qualification.txt' > "$stage/rgb-proof.txt"
test "$(grep -c '^Stable full reports issue no USB online requests' "$stage/rgb-proof.txt")" = 2
rpm2cpio %{SOURCE238} | cpio --quiet -i --to-stdout '*/uke-fs19xx-stop-reset-source-check/qualification.txt' > "$stage/speaker-proof.txt"
test "$(grep -c '^candidate: eight STOP cases passed; first failed write uses 1 bus request' "$stage/speaker-proof.txt")" = 2
awk '$2=="check-stop-reset.sh" || $2=="0032-fs19xx-stop-reset-on-bus-error.patch" { print; n++ } END { if (n!=2) exit 1 }' "$stage/speaker-proof.txt" > "$stage/speaker-sources.sha256"
(cd "$layer"; sha256sum -c --strict --quiet "$stage/speaker-sources.sha256")
bash "$layer/apply-speaker-rgb-full734.sh" "$PWD" "$layer" source
for compiler in gcc clang; do
    CC="$compiler" bash "$layer/check-stop-reset.sh" sound/soc/codecs/fs19xx.c candidate
    CC="$compiler" bash "$layer/rgb/tests/rgb-charge-events.sh"
done
grep -Fxq 'CONFIG_SND_SOC_FS19XX=m' "$super_objects/.config"
grep -Fxq 'CONFIG_LEDS_UKE_RGB=m' "$super_objects/.config"
make -s O="$super_objects" ARCH=arm64 LLVM=1 LLVM_IAS=1 sound/soc/codecs/fs19xx.o drivers/leds/leds-uke-rgb.o
for object in sound/soc/codecs/fs19xx drivers/leds/leds-uke-rgb; do
    llvm-readelf -h "$super_objects/$object.o" | grep -F AArch64
done
)
# UKE_SPEAKER_RGB_FULL734_BUILD_END
# UKE_FS19XX_TELEMETRY734_BUILD_BEGIN
(
printf '%s  %s\n' \
    012d6dd91d44387f152d64c6e97fd225a14588bcf3b327461041e2e375e8b7e0 %{SOURCE243} \
    ebed70323d6d9d02744645ef6c2dd6d7019747ca51a835ab55e55d648a946269 %{SOURCE244} |
    sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE243} | cpio --quiet -i --to-stdout './usr/share/uke-early-plymouth-source-check/fs19xx-coil.json' |
    jq -e '.architecture=="aarch64" and .parent_prelink==11348679 and
        .callback_fixtures==11349735 and .actual_coil_object and .actual_apm_composite and
        .restore_exact and (.linked_kernel_image|not) and (.live_read|not)' >/dev/null
bash %{SOURCE244} "$PWD" source %{SOURCE240} %{SOURCE241} %{SOURCE242}
bash %{SOURCE261} "$PWD" runtime %{SOURCE259} %{SOURCE260}
)
# UKE_FS19XX_TELEMETRY734_BUILD_END
# The historical native receipt checks the original Iris source before this layer.
# UKE_IRIS_DMA_FLOOR735_BUILD_BEGIN
iris_source=drivers/media/platform/qcom/iris/iris_probe.c
iris_origin=$(awk -v file="$iris_source" '$2==file {print $1; n++} END {if(n!=1)exit 1}' "$native_proof/source.sha256")
printf '%s  %s\n' "$iris_origin" "$iris_source" | sha256sum -c --strict --quiet -
git apply --check --whitespace=error %{SOURCE263}
git apply --whitespace=error %{SOURCE263}
git apply --reverse --check --whitespace=error %{SOURCE263}
# UKE_IRIS_DMA_FLOOR735_BUILD_END
# UKE_TOUCH_UCSI_LAYERS735_BUILD_BEGIN
printf '%s  %s\n' d6922466da05b96bfc8d0a00f2939b274bf2c7aab6d217488b8ea249c8f79e0e %{SOURCE264} | sha256sum -c --strict --quiet -
printf '%s  %s\n' 5273901d163df47390404e24dbe5bde99bc63e9e6fbf2fff477dcbf805c730a9 %{SOURCE265} | sha256sum -c --strict --quiet -
printf '%s  %s\n' 519d5537b82179a2c03bf2a52f6afbf646aca1668e0eb9c4140c59e398d16406 %{SOURCE266} | sha256sum -c --strict --quiet -
mkdir native-generated/touch-ucsi735
(cd native-generated/touch-ucsi735; tar -xJf %{SOURCE264})
rpm2cpio %{SOURCE265} | cpio -i --quiet --to-stdout './usr/share/uke-vi-tdm-wire-check/results.txt' > native-generated/touch-ucsi735/touch-proof.txt
rpm2cpio %{SOURCE266} | cpio -i --quiet --to-stdout './usr/share/uke-source-checks/ucsi-735.txt' > native-generated/touch-ucsi735/ucsi-proof.txt
test "$(grep -c '^Actual touch fallback:' native-generated/touch-ucsi735/touch-proof.txt)" = 4
test "$(grep -c '^UCSI partner PD registration:' native-generated/touch-ucsi735/ucsi-proof.txt)" = 4
bash native-generated/touch-ucsi735/overlay/check-layer.sh "$PWD" source native-generated/ucsi7353/prepared.sha256
# UKE_TOUCH_UCSI_LAYERS735_BUILD_END
# Validate the signed scenario proof and build the final packaged topology.
printf '%s  %s\n' 5fa724ea9cfaf9470c5c80c5e06ad8572a8380d5487d4e7ff0b4f7da6a9efb19 %{SOURCE267} | sha256sum -c --strict --quiet -
printf '%s  %s\n' 99fc0bcd5355538e2f3b13f83c2e185a6d0bae8d09510c29d846826b5ac29b13 %{SOURCE268} | sha256sum -c --strict --quiet -
printf '%s  %s\n' ec4c40b16c87cc3f5ce7538159d5cda2933af2d7e4436301ef73b495a4dd6fea %{SOURCE269} | sha256sum -c --strict --quiet -
(cd native-generated; tar -xJf %{SOURCE268})
(cd native-generated/scenario-layer; sha256sum -c --strict --quiet SHA256SUMS)
rpm2cpio %{SOURCE267} | cpio -i --quiet --to-stdout './usr/share/uke-vi-tdm-wire-check/results.txt' > native-generated/scenario-layer/proof.txt
grep -Fx 'Compiled topology: graph 40 speaker and VI use DONT_CARE; all other bytes match.' native-generated/scenario-layer/proof.txt
test "$(grep -c '^Protected device scenario admission tests passed with ' native-generated/scenario-layer/proof.txt)" = 2
bash native-generated/scenario-layer/apply.sh "$PWD" apply
# Apply the demand-only readback after the historical source qualification.
feedback_stage=$PWD/native-generated/fs19xx-feedback735
feedback_codec=sound/soc/codecs/fs19xx.c
mkdir "$feedback_stage"
printf '%s  %s\n' \
  f3362beee71fa34a81b29d19e3314dd913039c27438fdb0c89b8afdd57666cc7 %{SOURCE270} \
  9000e0e5bc48ba24bfd1d5ccb08a31cf6bb3b8ecbb9b8fb54ad4cf0745eaeb00 %{SOURCE271} \
  5e698ae9bd69103885d410f0575301acbb00381a43b12e3fad694b2f18f6893e %{SOURCE272} \
  b85984dd3b06d4ae83dd3499b8372b7924209462c37a9017e868d441917b2927 "$feedback_codec" |
  sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE272} | cpio -i --quiet --to-stdout './usr/share/uke-fs19xx-stop-reset-source-check/qualification.txt' > "$feedback_stage/proof.txt"
test "$(grep -Fxc 'FS19xx converter status: four flags, idle with no bus reads, permissions and two bus failures passed.' "$feedback_stage/proof.txt")" = 4
grep -Fx 'f3362beee71fa34a81b29d19e3314dd913039c27438fdb0c89b8afdd57666cc7  0039-fs19xx-read-feedback-converter-status.patch' "$feedback_stage/proof.txt"
grep -Fx '9000e0e5bc48ba24bfd1d5ccb08a31cf6bb3b8ecbb9b8fb54ad4cf0745eaeb00  audio-fs19xx-feedback-status.sh' "$feedback_stage/proof.txt"
cp -p "$feedback_codec" "$feedback_stage/parent.c"
git apply --check --whitespace=error %{SOURCE270}
git apply --whitespace=error %{SOURCE270}
printf '%s  %s\n' 6a3a88d307a91f89ad90c0a0e61c45bd3f2392f854bfc9ac38d045a576334bf1 "$feedback_codec" |
  sha256sum -c --strict --quiet -
# Keep the coldplug patch behind the existing native source proof.
battery_stage=$PWD/native-generated/battery-coldplug735
battery_source=drivers/power/supply/qcom_battmgr.c
mkdir -p "$battery_stage"
rpm2cpio %{SOURCE274} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$battery_stage/qualification.txt"
test "$(grep -Fxc 'Uke battery coldplug: limit, wrap, signal, teardown, firmware loss and unrelated reads passed.' "$battery_stage/qualification.txt")" = 4
printf '%s  %s\n' 63b0832264ac851cd7eff35f9c0f36ddb45fa36d24562375cb0684c640c0420c "$battery_source" | sha256sum -c --strict --quiet -
cp -p "$battery_source" "$battery_stage/parent.c"
git apply --check --whitespace=error %{SOURCE273}
git apply --whitespace=error %{SOURCE273}
printf '%s  %s\n' 41298b1d3f925e8d59f21fe3dbb2243c7e582641b53e886404397fcf6934be50 "$battery_source" | sha256sum -c --strict --quiet -
# Keep the new runtime layers behind their exact signed source checks.
followup=$PWD/native-generated/uke-audio-charge735
apm_source=sound/soc/qcom/qdsp6/q6apm.c
mkdir -p "$followup"
rpm2cpio %{SOURCE276} | cpio -i --quiet --to-stdout './usr/share/uke-vi-tdm-wire-check/results.txt' > "$followup/vi.txt"
rpm2cpio %{SOURCE278} | cpio -i --quiet --to-stdout './usr/share/uke-vi-tdm-wire-check/results.txt' > "$followup/gain.txt"
rpm2cpio %{SOURCE280} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$followup/charge.txt"
test "$(grep -Fc 'Feedback START: exact subgraph lists, acknowledged order, faults, and ordinary graphs passed.' "$followup/vi.txt")" = 4
test "$(grep -Fc 'Default policy: effective 223 limit and refusal of 243 passed.' "$followup/gain.txt")" = 4
test "$(grep -Fc 'Qualified Uke: OEM 243 limit and protected register writer passed.' "$followup/gain.txt")" = 4
test "$(grep -Fc 'Fixed OEM charger reads: privilege, wire identity, epoch and write refusal passed.' "$followup/charge.txt")" = 4
for file in %{SOURCE275} %{SOURCE277} %{SOURCE279}; do
    digest=$(sha256sum "$file" | cut -d' ' -f1)
    test "$(grep -lFx "$digest  ${file##*/}" "$followup/"*.txt | wc -l)" = 1
done
sha256sum -c --strict --quiet - <<'FOLLOWUP_SHA256'
ca0c21c51dfc756a9ec22aec94790e5faa005b682c99a49a43c983de8cab0709  sound/soc/qcom/qdsp6/q6apm.c
6a3a88d307a91f89ad90c0a0e61c45bd3f2392f854bfc9ac38d045a576334bf1  sound/soc/codecs/fs19xx.c
41298b1d3f925e8d59f21fe3dbb2243c7e582641b53e886404397fcf6934be50  drivers/power/supply/qcom_battmgr.c
FOLLOWUP_SHA256
cp -p "$apm_source" "$followup/q6apm-parent.c"
cp -p "$feedback_codec" "$followup/fs19xx-parent.c"
cp -p "$battery_source" "$followup/battmgr-parent.c"
for file in %{SOURCE275} %{SOURCE277} %{SOURCE279}; do
    git apply --exclude='*/Kconfig' --check --whitespace=error "$file"
    git apply --exclude='*/Kconfig' --whitespace=error "$file"
done
# Keep the two separately signed native battery checks tied to the production inputs.
printf '%s  %s\n' d198f0d5f07ddfd37854112e45ed336ba67ec2f680fd4557a5b0b582345453d1 %{SOURCE283} \
    545617dd27d40cb417073ce59093b26d83a5c9e3a5f1230767d392ccf6b8321e %{SOURCE285} |
    sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE283} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$followup/usb-class.txt"
rpm2cpio %{SOURCE285} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$followup/battery-publication.txt"
test "$(grep -Fxc 'OEM USB status: privilege, namespace, legacy adapter cache and epoch passed.' "$followup/usb-class.txt")" = 4
test "$(grep -Fxc 'Battery publication: readiness, confirmed absence, epoch changes, retry and cleanup passed.' "$followup/battery-publication.txt")" = 8
grep -Fx '3cd42753bca531099ccbf2de943201ebbf769cf9e8d06dac5b5a18b73d97d4c2  0005-uke-qcom-battmgr-observe-fitted-usb-source-class.patch' "$followup/usb-class.txt"
grep -Fx 'a0cb81d05f7596af2c41931c60ebc3441b7f9a12c83b094824c8cce344b5188c  0007-uke-qcom-battmgr-publish-after-firmware-identity.patch' "$followup/battery-publication.txt"
printf '%s  %s\n' 3cd42753bca531099ccbf2de943201ebbf769cf9e8d06dac5b5a18b73d97d4c2 %{SOURCE282} \
  a0cb81d05f7596af2c41931c60ebc3441b7f9a12c83b094824c8cce344b5188c %{SOURCE284} \
  e32067a067cff6f1b75b6e7056ce62250b565bb839b3353757ab85a30c78fec9 "$battery_source" | sha256sum -c --strict --quiet -
git apply --check --whitespace=error %{SOURCE282}
git apply --whitespace=error %{SOURCE282}
printf '%s  %s\n' 1a2dae2f3bc6b7ee3e510994c14a540e01c3ab4b47fbd66bbea9d82175896daf "$battery_source" | sha256sum -c --strict --quiet -
git apply --exclude='*/Kconfig' --check --whitespace=error %{SOURCE284}
git apply --exclude='*/Kconfig' --whitespace=error %{SOURCE284}
printf '%s  %s\n' 9f4e6e43720d1791d1c55f2824061fc3a1233a124f72ec03e209908704b15ff5 "$battery_source" | sha256sum -c --strict --quiet -
# Admit the fixed adapter ID, SVID and three OEM modes through the existing GET-only path.
printf '%s  %s\n' 4390ed2101da77f55a145ebce85935e299394a1fcbaa911ef85b6dfec8622b82 %{SOURCE287} \
    eab0dc5d349abf07ce8a20b49bda013398c195396bcf397d4639015ddb42fe57 %{SOURCE288} | sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE288} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$followup/charge-modes.txt"
test "$(grep -Fxc 'Fixed OEM charger and mode reads: privilege, wire identity, epoch and write refusal passed.' "$followup/charge-modes.txt")" = 4
grep -Fx '4390ed2101da77f55a145ebce85935e299394a1fcbaa911ef85b6dfec8622b82  0008-uke-qcom-battmgr-observe-fitted-charge-modes.patch' "$followup/charge-modes.txt"
git apply --check --whitespace=error %{SOURCE287}
git apply --whitespace=error %{SOURCE287}
printf '%s  %s\n' 7c457f6d35628502601a4c98041321bac49fe95ac80555ca554b0f377c557e55 "$battery_source" | sha256sum -c --strict --quiet -
# Admit the signed checks for source PDO discovery and fast-charge diagnostics.
printf '%s  %s\n' b7734587dbd5a2accbee2f0f7c1d7e7dfc2b520e9f1eeb8a921129b9e6f1ee52 %{SOURCE290} \
    d6de2e29022ee451831268b36a465a6979d6f51a268dd67bcde4213f910fd18b %{SOURCE291} \
    13d8d789fa04507c72ec25f0a07e5f0a3ec0ed02d3254e96e8ff6ad9eb6aaf54 %{SOURCE292} \
    1c3e704abdd54e304bd767d8a9e9cf384d6a2089275af63e278380d8f127eb60 %{SOURCE293} | sha256sum -c --strict --quiet -
rpm2cpio %{SOURCE291} | cpio -i --quiet --to-stdout './usr/share/uke-source-checks/ucsi-pdo-discovery.txt' > "$followup/pd-source-details.txt"
rpm2cpio %{SOURCE293} | cpio -i --quiet --to-stdout './usr/share/uke-upower-refresh-source-check/qualification.txt' > "$followup/fast-charge-status.txt"
test "$(grep -Fxc 'PDO discovery reports capability, current replies and invalidation without new firmware calls' "$followup/pd-source-details.txt")" = 2
test "$(grep -Fxc 'Fixed OEM charger and mode reads: privilege, wire identity, epoch and write refusal passed.' "$followup/fast-charge-status.txt")" = 4
printf '%s  %s\n' \
    0c18fdc5d25bbdb7ae270bc703e6a7c7a43b1463bc754a28ce2232517c263dc9 drivers/usb/typec/ucsi/psy.c \
    e8f90cc3fcd1f3b4111150b245b711fd540d23a51751d53080adfaa6db16f60f drivers/usb/typec/ucsi/ucsi.c \
    7308c1acb8c7545ed75db35c7caee94d454611e65250a4d0ce390aaeb434ee7f drivers/usb/typec/ucsi/ucsi.h \
    | sha256sum -c --strict --quiet -
for file in %{SOURCE290} %{SOURCE292}; do
    git apply --check --whitespace=error "$file"
    git apply --whitespace=error "$file"
done
printf '%s  %s\n' 6a2468f8da558d1e9cf2308c23b8dbbe12a6cfbd1409a3e6ee72a11bfb7a03c8 "$battery_source" | sha256sum -c --strict --quiet -
printf '%s  %s\n' ce583356a12114b509bdb36b2f2aa5e7de270638dcd8eda9e5097dc76d5cd97d Documentation/ABI/testing/sysfs-driver-ucsi-uke-contract | sha256sum -c --strict --quiet -
sha256sum drivers/usb/typec/ucsi/{psy.c,ucsi.c,ucsi.h} > "$followup/linked-ucsi-observer.sha256"
# Admit the signed Uke fixed-PDO reporting check after the historical cache layer.
ucsi_fixed_assets=$PWD/native-generated/normal-ucsi-fixed-assets
printf '%%s  %%s\n' 51a999c7fec2ed0782fbae29018289cbae0105b35cf2baff35683883a7291564 %{SOURCE403} | sha256sum -c --strict --quiet -
mkdir "$ucsi_fixed_assets"
tar -xJf %{SOURCE403} -C "$ucsi_fixed_assets"
(cd "$ucsi_fixed_assets"; sha256sum -c --strict --quiet SHA256SUMS)
rpm2cpio "$ucsi_fixed_assets/uke-ucsi-contract-735-check-0.1-8.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-source-checks/ucsi-pdo-discovery.txt > "$followup/ucsi-fixed-contract.txt"
test "$(grep -Fxc 'Uke current and voltage require coherent fixed PD; raw contract and generic paths retained' "$followup/ucsi-fixed-contract.txt")" = 4
ucsi_now_file=drivers/usb/typec/ucsi/psy.c
ucsi_now_patch=$ucsi_fixed_assets/0131-uke-ucsi-require-coherent-fixed-contract-for-now.patch
printf '%%s  %%s\n' c9ac7e527371b52f1f26d3a6fd46e500be4bb3086f9e0efba1551e307294ceab "$ucsi_now_patch" bbe4d0cbab6e7c6de0d519bc720428fefeec5b540ab124f47e8e602b5176702a "$ucsi_now_file" | sha256sum -c --strict --quiet -
git apply --check --whitespace=error "$ucsi_now_patch"
git apply --whitespace=error "$ucsi_now_patch"
grep -Fx 'b9f5cb832ab77f95a5702de3424d5b575aa3e3103283a63143d8d7e1ab4a41f3  drivers/usb/typec/ucsi/psy.c' "$followup/ucsi-fixed-contract.txt"
printf '%%s  %%s\n' b9f5cb832ab77f95a5702de3424d5b575aa3e3103283a63143d8d7e1ab4a41f3 "$ucsi_now_file" | sha256sum -c --strict --quiet -
sha256sum drivers/power/supply/Kconfig > "$followup/linked-charge-config.sha256"
# Confirm that the signed fixture tested the exact codec preimage and correction.
alsa_state_proof="$followup/alsa-state.txt"
rpm2cpio %{SOURCE295} | cpio -i --quiet --to-stdout './usr/share/uke-source-checks/fs19xx-alsa-state.txt' > "$alsa_state_proof"
test "$(grep -Fxc 'FS19xx converter status: four flags, restricted and idle reads without bus access, two bus failures passed.' "$alsa_state_proof")" = 4
grep -Fx '3495370e97bf4ceef5e3907b264c182e8dcbda38ca724ff758311672c9e61ca2  fs19xx-full73511.c' "$alsa_state_proof"
grep -Fx '36d471fb4c6f9335f1b94d6b4964ea6e48d885724d78323e9817851c383e59b2  0042-fs19xx-preserve-alsa-state-on-restricted-read.patch' "$alsa_state_proof"
grep -Fx 'efb4d2fbcd3f3687cfb2f7900a0f26d9b743020565192b63d7d1196b3da2d2ca  audio-fs19xx-feedback-status.sh' "$alsa_state_proof"
printf '%s  %s\n' 3495370e97bf4ceef5e3907b264c182e8dcbda38ca724ff758311672c9e61ca2 "$feedback_codec" \
    36d471fb4c6f9335f1b94d6b4964ea6e48d885724d78323e9817851c383e59b2 %{SOURCE294} |
  sha256sum -c --strict --quiet -
git apply --check --whitespace=error %{SOURCE294}
git apply --whitespace=error %{SOURCE294}
printf '%s  %s\n' 0e1f93f9d22cd87f82d0ae46d2ff5f22cb6bf9e386c0398c10f03d74bac28500 "$feedback_codec" |
  sha256sum -c --strict --quiet -
sha256sum "$apm_source" "$feedback_codec" "$battery_source" > "$followup/linked-source.sha256"
# Match the event patch to the signed DT, behavior and object proofs.
printf '%s  %s\n' 998a943dec14ac8cc5546e4c55957bb252bbc6da24f9e3bfbbf0f3cd58275424 %{SOURCE296} 0ae9ed52cddcf9c946f24d4b907f0102b431a7c344cdcb60b518738a27b81b51 %{SOURCE297} 689cfe3de47413bca02ed0a7387f2b8dbbe2044a08228f5913bb74993c8dcea2 %{SOURCE298} 8117fdbc4a9aca832044603cfee869611e231f586763138c51526f1e80102bd7 %{SOURCE299} | sha256sum -c --strict --quiet -
for entry in '%{SOURCE297}|charge-screen-dt' '%{SOURCE298}|o82-charge-screen' '%{SOURCE299}|o82-charge-screen-object'; do
    file=${entry%%|*}
    report=${entry#*|}
    rpm2cpio "$file" | cpio -i --quiet --to-stdout "./usr/share/uke-source-checks/$report.txt" > "$followup/$report.txt"
done
grep -Fx 'O82 DT generation: distinct supplier identities, shared native/video graph and both embedded overlays passed' "$followup/charge-screen-dt.txt"
test "$(grep -Fxc 'O82 charge screen: exact selection, late subscriber, deduplication, blank/unblank and teardown passed.' "$followup/o82-charge-screen.txt")" = 4
test "$(grep -cE 'Machine:[[:space:]]+AArch64$' "$followup/o82-charge-screen-object.txt")" = 3
grep -Fx 'Native DRM archive exports panel events to both independent ARM64 module objects.' "$followup/o82-charge-screen-object.txt"
dt_source_hashes="$followup/charge-screen-dt.sha256"
grep -E '  \./(src/display/sm7675-uke-native-display\.dtso|tests/o82-variants-dt-contract\.sh)$' "$followup/charge-screen-dt.txt" > "$dt_source_hashes"
test "$(wc -l < "$dt_source_hashes")" = 2
for tree in native-profile boot-recipe; do
    (cd "$tree"; sha256sum -c --strict "$dt_source_hashes")
done
sed -n '2,4p' "$followup/o82-charge-screen.txt" > "$followup/charge-screen-preimage.sha256"
sed -n '5,10p' "$followup/o82-charge-screen.txt" > "$followup/charge-screen-prepared.sha256"
sha256sum -c --strict --quiet "$followup/charge-screen-preimage.sha256"
git apply --check --whitespace=error %{SOURCE296}
git apply --whitespace=error %{SOURCE296}
sha256sum -c --strict --quiet "$followup/charge-screen-prepared.sha256"
bash %{SOURCE397} linked %{SOURCE396}
export SENEMOS_PUBLICATION_ABI='%{krel}'
# Apply the signed R13-compatible gain-223 VI diagnostic layer only.
vi_assets=$PWD/native-generated/normal-vi-assets
vi_layer=$PWD/native-generated/normal-vi-linked
printf '%%s  %%s\n' b8e5f7f4e475f2d70ca3e0ab01883249dc471daee5eb670a04edd15d2510a46f %{SOURCE399} | sha256sum -c --strict --quiet -
mkdir "$vi_assets"
tar -xJf %{SOURCE399} -C "$vi_assets"
(cd "$vi_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$vi_assets/vi-layer.sh" prepare "$PWD" "$vi_layer"
# Fixed, read-only FourSemi BSG monitor; retain the gain-223 guard.
bsg_assets=$PWD/native-generated/normal-bsg-monitor
printf '%%s  %%s\n' 5837ce0c5a8902de2bae42a09e34f942c9b5df09afc8070b5028275b53bf810d %{SOURCE421} | sha256sum -c --strict --quiet -
mkdir "$bsg_assets"
tar -xJf %{SOURCE421} -C "$bsg_assets"
(cd "$bsg_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$bsg_assets/verify-prelink-proof.sh"
bash "$bsg_assets/apply-bsg-monitor735.sh" prepare "$PWD"
vi_checker=native-profile/packaging/native/check-migration-boot-config731.sh
printf '%%s  %%s\n' a6dea0ea56e0f15028910233f9ffd7a441c31ea23d2454fa682f3e3106ffd502 "$vi_checker" | sha256sum -c --strict --quiet -
cp -- "$vi_checker" "$vi_layer/migration-check-parent.sh"
install -m644 "$vi_assets/check-migration-boot-config731-vi.sh" "$vi_checker"
vi_boot=boot-recipe/src/boot/build-payload.sh
cp -- "$vi_boot" "$vi_layer/boot-payload-parent.sh"
node "$vi_assets/vi-boot-edit.mjs" "$vi_boot" - - payload
bash -n "$vi_boot"
charge_assets=$PWD/native-generated/normal-charge-assets
charge_layer=$PWD/native-generated/normal-charge-linked
printf '%%s  %%s\n' e402a1b6969008f8525947cb1e2d77efe37460673396ad3a5938213ad73c8be2 %{SOURCE400} | sha256sum -c --strict --quiet -
mkdir "$charge_assets"
tar -xJf %{SOURCE400} -C "$charge_assets"
(cd "$charge_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$charge_assets/normal-charge-layer.sh" prepare "$PWD" "$charge_layer"
usb_type_assets=$PWD/native-generated/normal-usb-type-assets
printf '%%s  %%s\n' 38341d486c2e5d369bcf9548b4b76f11aae34072710c4d6967a8508372c62da6 %{SOURCE402} | sha256sum -c --strict --quiet -
mkdir "$usb_type_assets"
tar -xJf %{SOURCE402} -C "$usb_type_assets"
(cd "$usb_type_assets"; sha256sum -c --strict --quiet SHA256SUMS)
usb_type_proof=$(rpm2cpio "$usb_type_assets/uke-fitted-fuel-gauge-soc-check-0.1-2.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-fitted-fuel-gauge-soc-check/qualification.txt)
usb_type_patch="$usb_type_assets/0015-uke-report-confirmed-pd-usb-type.patch"
usb_type_digest=$(sha256sum "$usb_type_patch" | cut -d ' ' -f1)
grep -Fxq "$usb_type_digest  ${usb_type_patch##*/}" <<< "$usb_type_proof"
test "$(grep -Fxc 'Actual USB type reader preserves legacy telemetry and requires a fresh online PD source.' <<< "$usb_type_proof")" = 2
usb_type_source=drivers/power/supply/qcom_battmgr.c
printf '%%s  %%s\n' 238500f7825481331b563bb95a836b639a80a4e286f663f1336d9598e9d42b51 "$usb_type_source" | sha256sum -c --strict --quiet -
git apply --check --whitespace=error "$usb_type_patch"
git apply --whitespace=error "$usb_type_patch"
printf '%%s  %%s\n' 543c51d030d267700f75941fdb60a6cc70a09ca79f043842afd4ffaa0986d0df "$usb_type_source" | sha256sum -c --strict --quiet -
CC=gcc bash "$usb_type_assets/battery-usb-type-report.sh" "$usb_type_source"
# UKE_THRESHOLD_OBSERVATION_PREPARE_BEGIN
threshold_assets=$PWD/native-generated/normal-threshold-observation-assets
printf '%%s  %%s\n' 0159e8c92f449c84cd80a18f34c76edfa4833e243d16523253920b45a43c4dac %{SOURCE404} | sha256sum -c --strict --quiet -
mkdir "$threshold_assets"
tar -xJf %{SOURCE404} -C "$threshold_assets"
(cd "$threshold_assets"; sha256sum -c --strict --quiet SHA256SUMS)
threshold_patch="$threshold_assets/0016-uke-reuse-observed-charge-threshold-pair.patch"
threshold_proof="$threshold_assets/qualification.txt"
rpm2cpio "$threshold_assets/uke-kernel-migration-check-7.3.5-6.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/threshold-observation735/qualification.txt > "$threshold_proof"
threshold_digest=$(sha256sum "$threshold_patch" | cut -d ' ' -f1)
grep -Fxq "$threshold_digest  ${threshold_patch##*/}" "$threshold_proof"
test "$(grep -Fxc 'Baseline: 12 firmware queries for four standard threshold reads' "$threshold_proof")" = 2
test "$(grep -Fxc 'Candidate: 3 firmware queries; expiry, epochs, locks, fresh reads and partial failure passed' "$threshold_proof")" = 2
sha256sum -c --strict --quiet "$threshold_assets/before.sha256"
git apply --check --whitespace=error "$threshold_patch"
git apply --whitespace=error "$threshold_patch"
sha256sum -c --strict --quiet "$threshold_assets/after.sha256"
# UKE_THRESHOLD_OBSERVATION_PREPARE_END
# UKE_BATTERY_LIMIT_OBSERVATION_PREPARE_BEGIN
battery_limit_assets=$PWD/native-generated/normal-battery-limit-assets
printf '%%s  %%s\n' 997925be73a2539ec0b05c3cae5e7cfe01ffbabc43cb6c42cc11a4f3803816d5 %{SOURCE405} | sha256sum -c --strict --quiet -
mkdir "$battery_limit_assets"
tar -xJf %{SOURCE405} -C "$battery_limit_assets"
(cd "$battery_limit_assets"; sha256sum -c --strict --quiet SHA256SUMS)
battery_limit_patch="$battery_limit_assets/0017-uke-observe-fitted-battery-limit-replies.patch"
battery_limit_proof="$battery_limit_assets/qualification.txt"
rpm2cpio "$battery_limit_assets/uke-kernel-migration-check-7.3.5-8.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/fitted-battery-limit735/qualification.txt > "$battery_limit_proof"
battery_limit_digest=$(sha256sum "$battery_limit_patch" | cut -d ' ' -f1)
grep -Fxq "$battery_limit_digest  ${battery_limit_patch##*/}" "$battery_limit_proof"
test "$(grep -Fxc 'Fitted BAT10/11: exact read-only envelopes, raw values, privilege and failure handling passed.' "$battery_limit_proof")" = 4
test "$(grep -Fc 'Actual Uke request matching, error, late reply, generation, PDR' "$battery_limit_proof")" = 8
sha256sum -c --strict --quiet "$battery_limit_assets/pre.sha256"
git apply --check --whitespace=error "$battery_limit_patch"
git apply --whitespace=error "$battery_limit_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/post.sha256"
# UKE_BATTERY_LIMIT_OBSERVATION_PREPARE_END
# UKE_BATTERY_POWER_OBSERVATION_PREPARE_BEGIN
battery_power_patch="$battery_limit_assets/0018-uke-observe-fitted-battery-power.patch"
battery_power_proof="$battery_limit_assets/power-qualification.txt"
rpm2cpio "$battery_limit_assets/uke-kernel-migration-check-7.3.5-9.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/fitted-battery-power735/qualification.txt > "$battery_power_proof"
battery_power_digest=$(sha256sum "$battery_power_patch" | cut -d ' ' -f1)
grep -Fxq "$battery_power_digest  ${battery_power_patch##*/}" "$battery_power_proof"
test "$(grep -Fxc 'Fitted BAT23: signed raw report, request isolation and error handling passed.' "$battery_power_proof")" = 4
test "$(grep -Fc 'Actual Uke request matching, error, late reply, generation, PDR' "$battery_power_proof")" = 8
sha256sum -c --strict --quiet "$battery_limit_assets/power-pre.sha256"
git apply --check --whitespace=error "$battery_power_patch"
git apply --whitespace=error "$battery_power_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/power-post.sha256"
# UKE_BATTERY_POWER_OBSERVATION_PREPARE_END
# UKE_CHARGE_BAND_EPOCH_PREPARE_BEGIN
epoch_patch="$battery_limit_assets/0019-uke-reject-cross-epoch-charge-band-reads.patch"
epoch_proof="$battery_limit_assets/epoch-qualification.txt"
rpm2cpio "$battery_limit_assets/uke-kernel-migration-check-7.3.5-11.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/charge-band-epoch735/qualification.txt > "$epoch_proof"
for asset in "${epoch_patch##*/}" epoch-pre.sha256 epoch-post.sha256; do
    receipt_asset=${asset#epoch-}
    digest=$(sha256sum "$battery_limit_assets/$asset" | cut -d ' ' -f1)
    grep -Fxq "$digest  $receipt_asset" "$epoch_proof"
done
test "$(grep -Fxc 'Baseline reproduces publication from mixed settings epochs' "$epoch_proof")" = 2
test "$(grep -Fxc 'Candidate refuses crossed settings epochs and preserves stable reads and burst reuse' "$epoch_proof")" = 2
sha256sum -c --strict --quiet "$battery_limit_assets/epoch-pre.sha256"
git apply --check --whitespace=error "$epoch_patch"
git apply --whitespace=error "$epoch_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/epoch-post.sha256"
# UKE_CHARGE_BAND_EPOCH_PREPARE_END
display_assets=$PWD/native-generated/normal-display-assets
printf '%%s  %%s\n' f93e2bef07dae46800cd2729ace96ebb9cacc8db34b171988b57d48fb0c544b1 %{SOURCE401} | sha256sum -c --strict --quiet -
mkdir "$display_assets"
tar -xJf %{SOURCE401} -C "$display_assets"
(cd "$display_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$display_assets/prepare-normal-display.sh" prepare "$PWD"
# UKE_CAMSS_BUILTIN_PREPARE_BEGIN
camss_assets=$PWD/native-generated/normal-camss-assets
printf '%%s  %%s\n' 24b62a0b168e7d8e18f13d26bed98af035bbb8998465c0c651c873475da0e603 %{SOURCE406} | sha256sum -c --strict --quiet -
mkdir "$camss_assets"
tar -xJf %{SOURCE406} -C "$camss_assets"
(cd "$camss_assets" && sha256sum -c --strict --quiet SHA256SUMS)
camss_fixture="$camss_assets/layout-qualification.txt"
rpm2cpio "$camss_assets/uke-kernel-migration-check-7.3.5-10.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/camss-published-layout735/qualification.txt > "$camss_fixture"
test "$(grep -c '^Refused: ' "$camss_fixture")" = 11
grep -Fxq 'Verified: linked ARM64 DYN and matching packaged symbols, metadata and FDT.' "$camss_fixture"
camss_objects="$camss_assets/objects-qualification.txt"
rpm2cpio "$camss_assets/uke-kernel-migration-check-7.3.5-5.fc46.aarch64.rpm" |
    cpio -i --quiet --to-stdout ./usr/share/uke-kernel-migration-check/camss-receive735/qualification.txt > "$camss_objects"
grep -Fxq 'ARM64 built-in CAMSS archive and CAMCC provider; camera graph unchanged.' "$camss_objects"
grep '^[-a-f0-9]\{64\}  \(drivers/.*\.[ch]\|include/.*\.h\)$' "$camss_objects" | cmp - "$camss_assets/combined-source.sha256"
bash "$camss_assets/camss-late-layer735.sh" prepare "$PWD"
node "$camss_assets/camss-boot-view735.mjs" "$vi_boot" "$vi_checker"
bash -n "$vi_boot"
bash -n "$vi_checker"
# UKE_CAMSS_BUILTIN_PREPARE_END
root_probe_assets=$PWD/native-generated/normal-root-probe-assets
root_probe_rollback=$PWD/native-generated/normal-root-probe-rollback
observation_assets=$PWD/native-generated/normal-observation-assets
printf '%%s  %%s\n' ec8089f869207cffa482a66f94c936070cffce9a566f95a93da9fb61e2112f92 %{SOURCE407} 6a83498907f2c772b5222ba6edbacc611e766a1070b3d336a1a76183dcc849a0 %{SOURCE408} | sha256sum -c --strict --quiet -
mkdir "$root_probe_assets" "$observation_assets"
tar -xJf %{SOURCE407} -C "$root_probe_assets"
tar -xJf %{SOURCE408} -C "$observation_assets"
(cd "$root_probe_assets"; sha256sum -c --strict --quiet SHA256SUMS)
(cd "$observation_assets"; sha256sum -c --strict --quiet SHA256SUMS)
observation_proof="$observation_assets/uke-kernel-migration-check-7.3.5-15.fc46.aarch64.rpm"
printf '%%s  %%s\n' ba8fad91af70f39de1dc8a363836fed225de0346fd2bb52e95c085ade5eaaade "$observation_proof" | sha256sum -c --strict --quiet -
observation_receipt="$observation_assets/qualification.txt"
rpm2cpio "$observation_proof" |
    cpio -i --quiet --to-stdout './usr/share/uke-kernel-migration-check/normal-observations735/qualification.txt' > "$observation_receipt"
grep -Fxq 'Parent: signed normal 7.4.7 source, COPR 11365568' "$observation_receipt"
grep -Fxq 'Actual ARM64 battery and AudioReach objects contain the three observation changes.' "$observation_receipt"
grep -Fxq 'Combined observations reversed to the exact signed 7.4.7 preimages.' "$observation_receipt"
(
    cd "$observation_assets"
    find . -type f ! -name SHA256SUMS ! -name qualification.txt ! -name 'uke-kernel-migration-check-7.3.5-15.fc46.aarch64.rpm' -print0 |
        LC_ALL=C sort -z | xargs -0 sha256sum |
        while IFS= read -r source; do grep -Fxq "$source" "$observation_receipt" || exit 1; done
)
bash "$observation_assets/prepare-normal-observation-overlay.sh" prepare "$PWD"
transport_charge_assets=$PWD/native-generated/normal-transport-charge-assets
printf '%%s  %%s\n' 60094e1242e5295e529535522ce2bf022043a5ffe788cd987c70c6a797bded1c %{SOURCE412} | sha256sum -c --strict --quiet -
mkdir "$transport_charge_assets"
tar -xJf %{SOURCE412} -C "$transport_charge_assets"
bash "$transport_charge_assets/prepare-normal-transport-charge.sh" prepare "$PWD"
burst_assets=$PWD/native-generated/normal-battery-status-burst-assets
printf '%%s  %%s\n' 23686f0c6ddcc0d5780fef26ad04b10a35a9727c2e88bf8cfea784ea7240790f %{SOURCE416} | sha256sum -c --strict --quiet -
mkdir "$burst_assets"
tar -xJf %{SOURCE416} -C "$burst_assets"
bash "$burst_assets/prepare-battery-status-burst.sh" prepare "$PWD"
fcc_rproc_assets=$PWD/native-generated/normal-fcc-remoteproc-assets
printf '%%s  %%s\n' deaac33f3aea860085447177864d8c136b1abc314d099c0e97557bd47290f150 %{SOURCE417} | sha256sum -c --strict --quiet -
mkdir "$fcc_rproc_assets"
tar -xJf %{SOURCE417} -C "$fcc_rproc_assets"
bash "$fcc_rproc_assets/prepare-fcc-remoteproc.sh" prepare "$PWD"
epoch_assets="$PWD/native-generated/normal-fixed-cap-epoch-assets"
printf '%%s  %%s\n' de582397521396819fe57dc4356162fef988b870b17d48fdeb7cff98ccb8a9c0 %{SOURCE418} | sha256sum -c --strict --quiet -
mkdir "$epoch_assets"
tar -xJf %{SOURCE418} -C "$epoch_assets"
bash "$epoch_assets/overlay/prepare-fixed-cap-epoch735.sh" prepare "$PWD"
rgb_ssc_assets="$PWD/native-generated/normal-rgb-ssc-assets"
printf '%%s  %%s\n' ec84360ce6335b4e285ced16f92720fc30bbfe8118e816ca0decda8105872d6c %{SOURCE419} | sha256sum -c --strict --quiet -
mkdir "$rgb_ssc_assets"
tar -xJf %{SOURCE419} -C "$rgb_ssc_assets"
bash "$rgb_ssc_assets/overlay/prepare-rgb-ssc735.sh" prepare "$PWD"
touch_progress_assets="$PWD/native-generated/normal-touch-watchdog-assets"
printf '%%s  %%s\n' f05b7b80a073d5583972871af4e0631822f9b61147b5e9bfacc6d3bcc2f2b02c %{SOURCE420} | sha256sum -c --strict --quiet -
mkdir "$touch_progress_assets"
tar -xJf %{SOURCE420} -C "$touch_progress_assets"
bash "$touch_progress_assets/overlay/prepare-touch-watchdog735.sh" prepare "$PWD"
touch_distinct_assets="$PWD/native-generated/normal-touch-distinct-assets"
printf '%%s  %%s\n' a21fce194b00af6ae1bd760400e0fcf21f2d652a5fd0f6731234395468fa636f %{SOURCE422} | sha256sum -c --strict --quiet -
mkdir "$touch_distinct_assets"
tar -xJf %{SOURCE422} -C "$touch_distinct_assets"
bash "$touch_distinct_assets/overlay/prepare-touch-distinct735.sh" prepare "$PWD"
bash "$root_probe_assets/prepare-normal-root-probe.sh" prepare "$PWD/boot-recipe" %{uke_boot_userspace} "$root_probe_rollback"
feedback_geni_assets=$PWD/native-generated/normal-feedback-geni-assets
printf '%%s  %%s\n' e7842ecb237472c4df8a67db6111a95ff7cc3c9686ee62235210cc800f41aecf %{SOURCE413} | sha256sum -c --strict --quiet -
mkdir "$feedback_geni_assets"
tar -xJf %{SOURCE413} -C "$feedback_geni_assets"
bash "$feedback_geni_assets/prepare-feedback-geni.sh" prepare "$PWD"
gpi_assets=$PWD/native-generated/normal-gpi-assets
printf '%%s  %%s\n' 9a78ae2eb6a1b8d5ebf179cc53e7aa1d3cebd348c8b182699e7453aeea5c93f7 %{SOURCE415} | sha256sum -c --strict --quiet -
mkdir "$gpi_assets"
tar -xJf %{SOURCE415} -C "$gpi_assets"
bash "$gpi_assets/prepare-gpi.sh" prepare "$PWD"
ktz_assets=$PWD/native-generated/normal-ktz-minimum-assets
printf '%%s  %%s\n' a867c77b9e0541c26fb44b0fdc4d6bd10b2e8339b62f7075803752f3fbe60c04 %{SOURCE414} | sha256sum -c --strict --quiet -
mkdir "$ktz_assets"
tar -xJf %{SOURCE414} -C "$ktz_assets"
bash "$ktz_assets/prepare-ktz-minimum.sh" prepare "$PWD"
display_cap_assets=$PWD/native-generated/normal-display-cap-status-assets
printf '%%s  %%s\n' 5cd55eb5ce9db3f12dfcb7f1524b7d57bab9c750e87ecc3f0a3123322273180a %{SOURCE423} | sha256sum -c --strict --quiet -
mkdir "$display_cap_assets"
tar -xJf %{SOURCE423} -C "$display_cap_assets"
bash "$display_cap_assets/overlay/prepare-display-cap-status735.sh" prepare "$PWD"
pack_voltage_assets=$PWD/native-generated/normal-pack-voltage-assets
printf '%%s  %%s\n' c1448ccd3c790aab1f00ce1da34e1c3e882b3acb2488187897b161b3680807c4 %{SOURCE424} | sha256sum -c --strict --quiet -
mkdir "$pack_voltage_assets"
tar -xJf %{SOURCE424} -C "$pack_voltage_assets"
bash "$pack_voltage_assets/overlay/prepare-pack-voltage73526.sh" prepare "$PWD"
hbr3_assets=$PWD/native-generated/normal-hbr3-trial-assets
printf '%%s  %%s\n' c757a4e1aaa9531d5c07aa3ff53b47a4fc694fb28ff64398084727206881e26d %{SOURCE425} | sha256sum -c --strict --quiet -
mkdir "$hbr3_assets"
tar -xJf %{SOURCE425} -C "$hbr3_assets"
bash "$hbr3_assets/overlay/compile-hbr3-profile.sh" "$PWD"
# Compose both verified HBR3 variants with the fitted panel ESD inputs.
echo %{uke_linux_736_runtime_layer_sha256} "%{SOURCE486}" | sha256sum -c --strict
esd_assets=$PWD/native-generated/uke-o82-esd-dt
mkdir "$esd_assets"
tar -xJf "%{SOURCE486}" -C "$esd_assets" ./prepare-esd-overlays.sh ./esd-gpios.dtsi
bash "$esd_assets/prepare-esd-overlays.sh" "$PWD" "$esd_assets/esd-gpios.dtsi" "$hbr3_assets/overlay"
bash "$hbr3_assets/overlay/prepare-hbr3-trial73526.sh" prepare "$PWD"
pmic_safe_assets=$PWD/native-generated/pmic_safe_assets
printf '%%s  %%s\n' df46ad746cb2b65715570760dea24c8ea455fa7739f4087ac50158ac92befd71 %{SOURCE426} | sha256sum -c --strict --quiet -
mkdir "$pmic_safe_assets"
tar -xJf %{SOURCE426} -C "$pmic_safe_assets"
bash "$pmic_safe_assets/overlay/prepare-safe-detach73527.sh" prepare "$PWD"
hbr3_recovery_assets=$PWD/native-generated/hbr3_recovery_assets
printf '%%s  %%s\n' 450881e6abcb7a6f63548c66f6b28e0f62b44dd1f43be84f053a969c5ab95c6b %{SOURCE427} | sha256sum -c --strict --quiet -
mkdir "$hbr3_recovery_assets"
tar -xJf %{SOURCE427} -C "$hbr3_recovery_assets"
bash "$hbr3_recovery_assets/overlay/prepare-hbr3-fallback.sh" prepare "$PWD"
dpu_optional_assets=$PWD/native-generated/dpu_optional_assets
printf '%%s  %%s\n' 472b2fb86b3c3d485f15daaead5af2f2b5b3142cc57122f476ede5720fc9ca76 %{SOURCE428} | sha256sum -c --strict --quiet -
mkdir "$dpu_optional_assets"
tar -xJf %{SOURCE428} -C "$dpu_optional_assets"
bash "$dpu_optional_assets/overlay/prepare-dpu-optional-dspp.sh" prepare "$PWD"
ov08d10_assets=$PWD/native-generated/ov08d10_reset
printf '%%s  %%s\n' 8726f3109396bd6cf9388c8c3c162066a928df5725cbb1a868ec0188e949109a %{SOURCE429} | sha256sum -c --strict --quiet -
mkdir "$ov08d10_assets"
tar -xJf %{SOURCE429} -C "$ov08d10_assets"
bash "$ov08d10_assets/overlay/prepare-ov08d10-reset73527.sh" prepare "$PWD"
front_vdig_assets=$PWD/native-generated/front_vdig_demand
printf '%%s  %%s\n' 862de62ac0dbdac25dde1a478e7765936873f0237e7565e2b5f4b158fec7a4c4 %{SOURCE430} | sha256sum -c --strict --quiet -
mkdir "$front_vdig_assets"
tar -xJf %{SOURCE430} -C "$front_vdig_assets"
bash "$front_vdig_assets/overlay/prepare-front-vdig-demand.sh" prepare "$PWD"
mst_controller_assets=$PWD/native-generated/mst_controller_pm
printf '%%s  %%s\n' 32f3662ba97bf4212d0428530c94bf6901f3dff43eefa1e28979f6ac424fd5db %{SOURCE431} | sha256sum -c --strict --quiet -
mkdir "$mst_controller_assets"
tar -xJf %{SOURCE431} -C "$mst_controller_assets"
bash "$mst_controller_assets/overlay/prepare-mst-detect-controller.sh" prepare "$PWD"
juo_display_assets=$PWD/native-generated/juo_display
printf '%%s  %%s\n' 0e7a12820cbb41882892253883823bd0ea3326b89bbf8d48023ec46e741850ee %{SOURCE432} | sha256sum -c --strict --quiet -
mkdir "$juo_display_assets"
tar -xJf %{SOURCE432} -C "$juo_display_assets"
bash "$juo_display_assets/overlay/prepare-juo-display73530.sh" prepare "$PWD"
usb_dp_assets=$PWD/native-generated/usb_dp_stability
printf '%%s  %%s\n' 3f2e2c53abdd1a12819cb2886950929067181bc2fa1ef87b1ee3f68f0c9f08c0 %{SOURCE433} | sha256sum -c --strict --quiet -
mkdir "$usb_dp_assets"
tar -xJf %{SOURCE433} -C "$usb_dp_assets"
bash "$usb_dp_assets/overlay/prepare-usb-dp-stability73531.sh" prepare "$PWD"
display_fault_assets=$PWD/native-generated/display_fault
printf '%%s  %%s\n' 11afe01064fa2a98662afce1e48fba71a7b2c369a7a9850601f359b2b24baf11 %{SOURCE434} | sha256sum -c --strict --quiet -
mkdir "$display_fault_assets"
tar -xJf %{SOURCE434} -C "$display_fault_assets"
bash "$display_fault_assets/overlay/prepare-display-fault73531.sh" prepare "$PWD"
dpu_atomic_assets=$PWD/native-generated/dpu_atomic_total
printf '%%s  %%s\n' 5a47f945c896985f4c422e58c19f7b73b731866f4b0b63cd72cdd2ffd265ee08 %{SOURCE435} | sha256sum -c --strict --quiet -
mkdir "$dpu_atomic_assets"
tar -xJf %{SOURCE435} -C "$dpu_atomic_assets"
bash "$dpu_atomic_assets/overlay/prepare-dpu-atomic-total.sh" prepare "$PWD"
mst_slot_assets=$PWD/native-generated/mst_single_payload
printf '%%s  %%s\n' ebeb950598e804683e84eccf68b759d8e1f5028a38b33c568c4bd735557c1cd9 %{SOURCE436} | sha256sum -c --strict --quiet -
mkdir "$mst_slot_assets"
tar -xJf %{SOURCE436} -C "$mst_slot_assets"
bash "$mst_slot_assets/overlay/prepare-mst-slot-budget.sh" prepare "$PWD"
dp_attach_assets=$PWD/native-generated/dp_attach_ownership
printf '%%s  %%s\n' 62d1671e4df4703d8f875941464d153ae1e3fca83175353d3545bc3cd4b861dc %{SOURCE437} | sha256sum -c --strict --quiet -
mkdir "$dp_attach_assets"
tar -xJf %{SOURCE437} -C "$dp_attach_assets"
bash "$dp_attach_assets/overlay/prepare-dp-attach-ownership.sh" prepare "$PWD"
mst_rate_assets=$PWD/native-generated/mst_rate_governor
printf '%%s  %%s\n' bfac8d338bd021bcaf4682958e73cc258622ddc19fe9dbc96ae4347aae8c527a %{SOURCE438} | sha256sum -c --strict --quiet -
mkdir "$mst_rate_assets"
tar -xJf %{SOURCE438} -C "$mst_rate_assets"
bash "$mst_rate_assets/overlay/prepare-mst-rate-governor.sh" prepare "$PWD"
mst_encoder_assets=$PWD/native-generated/mst_encoder_prepass
printf '%%s  %%s\n' a35babf246867daad963463c57783dce2fb1606acccf46f63864273cff5671dc %{SOURCE439} | sha256sum -c --strict --quiet -
mkdir "$mst_encoder_assets"
tar -xJf %{SOURCE439} -C "$mst_encoder_assets"
bash "$mst_encoder_assets/overlay/prepare-mst-encoder-prepass.sh" prepare "$PWD"
altmode_hpd_assets=$PWD/native-generated/altmode_hpd_assets
printf '%%s  %%s\n' 6170872eaed46b42582fef07c3c422386865e3af641e31feb4ae983c69cdb90c %{SOURCE440} | sha256sum -c --strict --quiet -
mkdir "$altmode_hpd_assets"
tar -xJf %{SOURCE440} -C "$altmode_hpd_assets"
bash "$altmode_hpd_assets/overlay/prepare-altmode-hpd-route-error.sh" prepare "$PWD"
altmode_ack_assets=$PWD/native-generated/altmode_ack_assets
printf '%%s  %%s\n' 24324c55214f3d5fad698687681b11095e6ace7ad5a3ef15cfe1c146d96829ef %{SOURCE443} | sha256sum -c --strict --quiet -
mkdir "$altmode_ack_assets"
tar -xJf %{SOURCE443} -C "$altmode_ack_assets"
bash "$altmode_ack_assets/overlay/prepare-altmode-ack-deadline.sh" prepare "$PWD"
altmode_pan_assets=$PWD/native-generated/altmode_pan_assets
printf '%%s  %%s\n' d4c5a832a51418dd5185867574153402b0ebf87ce337fd99541b3c32f2a12421 %{SOURCE447} | sha256sum -c --strict --quiet -
mkdir "$altmode_pan_assets"
tar -xJf %{SOURCE447} -C "$altmode_pan_assets"
bash "$altmode_pan_assets/overlay/prepare-altmode-pan-lifecycle.sh" prepare "$PWD"
battmgr_deadline_assets=$PWD/native-generated/battmgr_deadline_assets
printf '%%s  %%s\n' e1529cdc9bf1520e8ae34c81aea798b482eaae0d697e5e89db1c20dc2a7bd4a6 %{SOURCE441} | sha256sum -c --strict --quiet -
mkdir "$battmgr_deadline_assets"
tar -xJf %{SOURCE441} -C "$battmgr_deadline_assets"
bash "$battmgr_deadline_assets/overlay/prepare-battmgr-deadline.sh" prepare "$PWD"
front_camera_id_assets=$PWD/native-generated/front_camera_id
printf '%%s  %%s\n' d3ee03cef5637e4352d305b154fce4d88ea9a5f652c2a1c41f3e5761585a6f1b %{SOURCE442} | sha256sum -c --strict --quiet -
mkdir "$front_camera_id_assets"
tar -xJf %{SOURCE442} -C "$front_camera_id_assets"
bash "$front_camera_id_assets/overlay/prepare-front-camera-id.sh" prepare "$PWD"
mst_link_budget_assets=$PWD/native-generated/mst_link_budget_assets
printf '%%s  %%s\n' 833bf1043c309d49c22962dc4d1478a27475635096274a143e8a4b353cacbaf9 %{SOURCE444} | sha256sum -c --strict --quiet -
mkdir "$mst_link_budget_assets"
tar -xJf %{SOURCE444} -C "$mst_link_budget_assets"
bash "$mst_link_budget_assets/overlay/prepare-mst-link-budget.sh" prepare "$PWD"
dp_hpd_probe_assets=$PWD/native-generated/dp_hpd_probe_assets
printf '%%s  %%s\n' 7b96228cd871f3b795c8d2af18beb8a6ae5f4889472cfa8e4f73037b86d5e276 %{SOURCE445} | sha256sum -c --strict --quiet -
mkdir "$dp_hpd_probe_assets"
tar -xJf %{SOURCE445} -C "$dp_hpd_probe_assets"
bash "$dp_hpd_probe_assets/hpd-overlay/prepare-dp-hpd-probe.sh" prepare "$PWD"
dp_sdr_dsc_assets=$PWD/native-generated/dp_sdr_dsc_assets
printf '%%s  %%s\n' 4b9e8e03c058e1c8448c7cdf555d0e5a1b3965f60f04f3acf25ae6f4d0012504 %{SOURCE446} | sha256sum -c --strict --quiet -
mkdir "$dp_sdr_dsc_assets"
tar -xJf %{SOURCE446} -C "$dp_sdr_dsc_assets"
bash "$dp_sdr_dsc_assets/overlay/prepare-dp-sdr-dsc-fallback.sh" prepare "$PWD"
keymaster_assets=$PWD/native-generated/keymaster_assets
printf '%%s  %%s\n' 5842896f227e28660f4dcfa3bc695b7b86b2e6b30a943970ca05d19bb4e540dc %{SOURCE448} | sha256sum -c --strict --quiet -
mkdir "$keymaster_assets"
tar -xJf %{SOURCE448} -C "$keymaster_assets"
bash "$keymaster_assets/apply.sh" "$PWD" "$keymaster_assets"
dp_sst422_assets=$PWD/native-generated/dp_sst422_assets
printf '%%s  %%s\n' 048eddcf2bbed8f44e27b6e415835e8bc9204b0b898e0c5a71dd393afa00ffa8 %{SOURCE450} | sha256sum -c --strict --quiet -
mkdir "$dp_sst422_assets"
tar -xJf %{SOURCE450} -C "$dp_sst422_assets"
(cd "$dp_sst422_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$dp_sst422_assets/dp-preimage.sha256"
git apply --check --whitespace=error "$dp_sst422_assets/0001-drm-msm-dp-support-native-sdr-ycbcr422.patch"
git apply --whitespace=error "$dp_sst422_assets/0001-drm-msm-dp-support-native-sdr-ycbcr422.patch"
git apply --check --whitespace=error "$dp_sst422_assets/0002-drm-msm-dp-reset-only-with-link-clocks.patch"
git apply --whitespace=error "$dp_sst422_assets/0002-drm-msm-dp-reset-only-with-link-clocks.patch"
git apply --check --whitespace=error "$dp_sst422_assets/0003-drm-msm-dp-quiesce-stream-before-gating-pixel-clock.patch"
git apply --whitespace=error "$dp_sst422_assets/0003-drm-msm-dp-quiesce-stream-before-gating-pixel-clock.patch"
sha256sum -c --strict "$dp_sst422_assets/dp-postimage.sha256"
dp_idle_aux_assets=$PWD/native-generated/dp_idle_aux_assets
printf '%%s  %%s\n' 9d670fde91a633bdc368ee5a8c3397aa169cb155b2e4b461538a57cd9212eefc %{SOURCE451} | sha256sum -c --strict --quiet -
mkdir "$dp_idle_aux_assets"
tar -xJf %{SOURCE451} -C "$dp_idle_aux_assets"
(cd "$dp_idle_aux_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$dp_idle_aux_assets/idle-aux-before.sha256"
for patch in 0001-drm-msm-dp-restore-idle-sst-aux-on-cliffs.patch 0002-drm-msm-dp-guard-idle-link-maintenance.patch; do
    git apply --check --whitespace=error "$dp_idle_aux_assets/$patch"
    git apply --whitespace=error "$dp_idle_aux_assets/$patch"
done
sha256sum -c --strict "$dp_idle_aux_assets/idle-aux-after.sha256"
dp_hbr3_usb_assets=$PWD/native-generated/dp_hbr3_usb_assets
printf '%%s  %%s\n' da453b13dc906cd83c4a6a132a842e3ade5809bee666223fdb72c18259967127 %{SOURCE452} | sha256sum -c --strict --quiet -
mkdir "$dp_hbr3_usb_assets"
tar -xJf %{SOURCE452} -C "$dp_hbr3_usb_assets"
(cd "$dp_hbr3_usb_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$dp_hbr3_usb_assets/hbr3-before.sha256"
sha256sum -c --strict "$dp_hbr3_usb_assets/usb-pcs-before.sha256"
dp_hbr3_usb_patches=(
    0001-drm-msm-check-displayport-link-training-transactions.patch
    0002-drm-msm-prefer-hbr-retries-by-available-bandwidth.patch
    0001-phy-qcom-qmp-preserve-pipe-clock-on-usb-start-failure.patch
    0002-phy-qcom-qmp-keep-usb-pcs-off-in-uke-dp-only-mode.patch
)
for patch in "${dp_hbr3_usb_patches[@]}"; do
    git apply --check --whitespace=error "$dp_hbr3_usb_assets/$patch"
    git apply --whitespace=error "$dp_hbr3_usb_assets/$patch"
done
sha256sum -c --strict "$dp_hbr3_usb_assets/hbr3-after.sha256"
sha256sum -c --strict "$dp_hbr3_usb_assets/usb-pcs-after.sha256"
dpu_gamma_assets=$PWD/native-generated/dpu_gamma_assets
printf '%%s  %%s\n' fa191fa776432d492f3fe8bda3c085a8108f72a0da74ff7e2badadafc209aa53 %{SOURCE453} | sha256sum -c --strict --quiet -
mkdir "$dpu_gamma_assets"
tar -xJf %{SOURCE453} -C "$dpu_gamma_assets"
(cd "$dpu_gamma_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$dpu_gamma_assets/before.sha256"
dpu_gamma_patch=$dpu_gamma_assets/0001-drm-msm-skip-identity-gamma-hardware.patch
git apply --check --whitespace=error "$dpu_gamma_patch"
git apply --whitespace=error "$dpu_gamma_patch"
sha256sum -c --strict "$dpu_gamma_assets/after.sha256"
o82_preferred_assets=$PWD/native-generated/o82_preferred_assets
printf '%%s  %%s\n' 7969374688daf2e6911f111f4a4641abb8a882cd2ab5376134fd36ffcb8157f2 %{SOURCE454} | sha256sum -c --strict --quiet -
mkdir "$o82_preferred_assets"
tar -xJf %{SOURCE454} -C "$o82_preferred_assets"
(cd "$o82_preferred_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$o82_preferred_assets/before.sha256"
o82_preferred_patch=$o82_preferred_assets/0001-drm-panel-o82-use-144hz-for-boot-handoff.patch
git apply --check --whitespace=error "$o82_preferred_patch"
git apply --whitespace=error "$o82_preferred_patch"
sha256sum -c --strict "$o82_preferred_assets/after.sha256"
fixed_dsi_assets=$PWD/native-generated/fixed_dsi_assets
printf '%%s  %%s\n' 9fa039e2aec91e31c8b6d84e3fd8a8835ca6781d2e9a38ba4ff1f83f305b471e %{SOURCE455} | sha256sum -c --strict --quiet -
mkdir "$fixed_dsi_assets"
tar -xJf %{SOURCE455} -C "$fixed_dsi_assets"
(cd "$fixed_dsi_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$fixed_dsi_assets/before.sha256"
fixed_dsi_patch=$fixed_dsi_assets/0001-drm-bridge-restore-fixed-dsi-depth-on-state-create.patch
git apply --check --whitespace=error "$fixed_dsi_patch"
git apply --whitespace=error "$fixed_dsi_patch"
sha256sum -c --strict "$fixed_dsi_assets/after.sha256"
rtc_counter_assets=$PWD/native-generated/rtc-counter-boot
printf '%%s  %%s\n' bf7bb3394c5a781ce93625ebb958e82bddcac684c7f3030d128da520f4d78249 %{SOURCE456} | sha256sum -c --strict --quiet -
mkdir "$rtc_counter_assets"
tar -xJf %{SOURCE456} -C "$rtc_counter_assets"
(cd "$rtc_counter_assets"; sha256sum -c --strict --quiet SHA256SUMS)
sha256sum -c --strict "$rtc_counter_assets/before.sha256"
rtc_bindings_patch=$rtc_counter_assets/0001-dt-bindings-rtc-describe-the-Qualcomm-PMIC-counter-w.patch
rtc_counter_patch=$rtc_counter_assets/0002-rtc-keep-the-Uke-PMIC-counter-out-of-boot-clock-init.patch
for patch in "$rtc_bindings_patch" "$rtc_counter_patch"; do
    git apply --check --whitespace=error "$patch"
    git apply --whitespace=error "$patch"
done
sha256sum -c --strict "$rtc_counter_assets/after.sha256"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG -Iarch/arm64/kernel \
    "$rtc_counter_assets/rtc-counter-hctosys.c" -lfdt -o "$rtc_counter_assets/fdt-check"
"$rtc_counter_assets/fdt-check"

adsp_assets=$PWD/native-generated/uke-adsp-lifecycle
printf '%%s  %%s\n' e0a9816149c1856a573d64110407d3adddd06909717e5916ff153f960626e602 %{SOURCE457} | sha256sum -c --strict --quiet -
mkdir "$adsp_assets"
tar -xJf %{SOURCE457} -C "$adsp_assets"
(cd "$adsp_assets"; sha256sum -c --strict --quiet SHA256SUMS)
adsp_mic_patch=$adsp_assets/0001-uke-stop-microphone-before-power-down.patch
adsp_recovery_patch=$adsp_assets/0001-uke-adsp-bound-automatic-recovery.patch
adsp_paths=(sound/soc/qcom/qdsp6/q6apm-lpass-dais.c drivers/remoteproc/qcom_q6v5_pas.c
    drivers/remoteproc/remoteproc_core.c include/linux/remoteproc.h)
sha256sum "${adsp_paths[@]}" > "$adsp_assets/preimage.sha256"
for patch in "$adsp_mic_patch" "$adsp_recovery_patch"; do
    git apply --check --whitespace=error "$patch"
    git apply --whitespace=error "$patch"
done
sha256sum "${adsp_paths[@]}" > "$adsp_assets/candidate.sha256"
for adsp_cc in gcc clang; do
    for adsp_sanitize in 0 1; do
        CC=$adsp_cc UKE_SANITIZE=$adsp_sanitize bash "$adsp_assets/check-uke-adsp-lifecycle.sh" "$PWD"
    done
done

fb5_assets=$PWD/native-generated/fs19xx-pack-voltage
printf '%%s  %%s\n' 2463cb92ce889543ddbbceb07204166b24e564734501c25222f5adc91f7fe29d %{SOURCE458} | sha256sum -c --strict --quiet -
mkdir "$fb5_assets"
tar -xJf %{SOURCE458} -C "$fb5_assets"
(cd "$fb5_assets"; sha256sum -c --strict --quiet SHA256SUMS)
fb5_patch=$fb5_assets/0002-uke-deliver-pack-voltage-to-four-semi.patch
fb5_proof="$fb5_assets/uke-kernel-migration-check-7.3.5-49.fs19xx_fb5.fc46.aarch64.rpm"
rpm2cpio "$fb5_proof" | cpio -i --quiet --to-stdout \
    ./usr/share/uke-kernel-migration-check/fs19xx-fb5/qualification.txt > "$fb5_assets/qualification.txt"
grep -Fxq 'Actual AArch64 FB5 sender and snd-q6apm composite linked; gain 223 and source inverse verified.' "$fb5_assets/qualification.txt"
read -r fb5_diff_digest _ < <(sed -n '/^diff --git /,$p' "$fb5_patch" | sha256sum)
grep -Fxq "$fb5_diff_digest  fs19xx-pack-voltage.patch" "$fb5_assets/qualification.txt"
read -r fb5_test_digest _ < <(sha256sum "$fb5_assets/uke-fs19xx-pack-voltage.c")
grep -Fxq "$fb5_test_digest  fb5-wire-test.c" "$fb5_assets/qualification.txt"
fb5_vi_port=sound/soc/qcom/qdsp6/uke-fs19xx-vi-port.c
fb5_vi_transport=$transport_charge_assets/audio/trace-transport.patch
fb5_vi_layout=$feedback_geni_assets/audio/vi-packed-layout.patch
fb5_vi_apply() {
    git apply --check --whitespace=error --include="$fb5_vi_port" "$@"
    git apply --whitespace=error --include="$fb5_vi_port" "$@"
}
# Project only the VI port back to the signed FB5 input, then put the
# inherited transport and packed-layout changes back before compiling.
awk -v port="$fb5_vi_port" '$2 == port' "$feedback_geni_assets/audio/postimage.sha256" \
    > "$fb5_assets/vi-inherited.sha256"
sha256sum -c --strict "$fb5_assets/vi-inherited.sha256"
fb5_vi_apply --reverse "$fb5_vi_layout"
fb5_vi_apply --reverse "$fb5_vi_transport"
sha256sum -c --strict "$fb5_assets/sound-before.sha256"
git apply --check --whitespace=error "$fb5_patch"
git apply --whitespace=error "$fb5_patch"
sha256sum -c --strict "$fb5_assets/fb5-after.sha256"
fb5_vi_apply "$fb5_vi_transport"
fb5_vi_apply "$fb5_vi_layout"
sha256sum "$fb5_vi_port" > "$fb5_assets/vi-composed.sha256"
gcc -std=gnu11 -O2 -Wall -Wextra -Werror -UNDEBUG -Isound/soc/qcom/qdsp6 \
    "$fb5_assets/uke-fs19xx-pack-voltage.c" -o "$fb5_assets/wire-check"
"$fb5_assets/wire-check"

eva_assets=$PWD/native-generated/eva-runtime735
printf '%%s  %%s\n' 7d2826ceec39eba5f2150f19c27697b89e8338bf5f341a3e1f9672bb69c5652c %{SOURCE459} | sha256sum -c --strict --quiet -
mkdir "$eva_assets"
tar -xJf %{SOURCE459} -C "$eva_assets"
(cd "$eva_assets"; sha256sum -c --strict --quiet SHA256SUMS)
printf '%%s  %%s\n' 01616577654f81069c15f241029eb348283a1c2ecf15b2e5cc5ceb3b6dcffa82 "$eva_assets/proof/runtime-proof.rpm" | sha256sum -c --strict --quiet -
rpm2cpio "$eva_assets/proof/runtime-proof.rpm" | cpio -i --quiet --to-stdout \
    ./usr/share/uke-kernel-migration-check/eva-runtime-owner47/qualification.txt > "$eva_assets/proof/runtime-replay.txt"
cmp "$eva_assets/proof/11374096.txt" "$eva_assets/proof/runtime-replay.txt"
for eva_cc in gcc clang; do
    for eva_mode in plain sanitized; do
        eva_case="$eva_cc $eva_mode: EVA runtime sequences selftest, revocation, retention and explicit retry"
        test "$(grep -Fxc "$eva_case" "$eva_assets/proof/runtime-replay.txt")" = 1
    done
done
bash "$eva_assets/apply-eva-runtime735.sh" "$PWD" "$eva_assets"
bash "$eva_assets/apply-eva-boot735.sh" "$PWD" "$eva_assets"
for eva_config_patch in "$eva_assets"/patches/900{1,2}-*.patch; do
    git apply --check --whitespace=error "$eva_config_patch"
    git apply --whitespace=error "$eva_config_patch"
done
bash -n "$vi_checker"
bash -n "$vi_boot"

q6apm_queue_assets=$PWD/native-generated/q6apm-playback-queue735
printf '%%s  %%s\n' c6ad6298f0db824dfaf786239b0cc7c7e58d58cd81cc2fce37a3a69a0b8c1275 %{SOURCE461} | sha256sum -c --strict --quiet -
mkdir "$q6apm_queue_assets"
tar -xJf %{SOURCE461} -C "$q6apm_queue_assets"
bash "$q6apm_queue_assets/q6apm-playback-delivery735.sh" source "$PWD"
dock_assets=$PWD/native-generated/jh925-dock735
printf '%%s  %%s\n' b5ac79773932523aac938e024f880c0c8ac56da1aad1501232f4f589e2a1385c %{SOURCE460} | sha256sum -c --strict --quiet -
mkdir "$dock_assets"
tar -xJf %{SOURCE460} -C "$dock_assets"
(cd "$dock_assets"; sha256sum -c --strict --quiet SHA256SUMS)
bash "$dock_assets/prepare-jh925-runtime.sh" prepare "$PWD" %{_uke_out} "$dock_assets"
verity_assets=$PWD/native-generated/dm-verity
printf "%%s  %%s\n" 3bfcc362d01540d765b551c65c92caa591de8ce5b4b7603ba4b80dc72747e108 %{SOURCE462} | sha256sum -c --strict --quiet -
mkdir "$verity_assets"
tar -xJf %{SOURCE462} -C "$verity_assets"
(cd "$verity_assets"; sha256sum -c --strict --quiet SHA256SUMS)
proof_rpm="$verity_assets/uke-dm-verity-kernel-check-7.3.5-1.fc46.aarch64.rpm"
proof_dir=./usr/share/uke-dm-verity-kernel-check
rpm2cpio "$proof_rpm" | cpio -i --quiet --to-stdout "$proof_dir/result.txt" > "$verity_assets/result.txt"
grep -Fxq "Exact dm-verity config delta and both native AArch64 objects verified." "$verity_assets/result.txt"
rpm2cpio "$proof_rpm" | cpio -i --quiet --to-stdout "$proof_dir/input.sha256" > "$verity_assets/input.sha256"
awk '$2=="project-config.sh" || $2=="verify-modules.sh"' "$verity_assets/input.sha256" > "$verity_assets/script-inputs.sha256"
test "$(wc -l < "$verity_assets/script-inputs.sha256")" = 2
(cd "$verity_assets"; sha256sum -c --strict --quiet script-inputs.sha256)
git apply --check --whitespace=error "$verity_assets/boot-config.patch"
git apply --whitespace=error "$verity_assets/boot-config.patch"
ambient_assets=$PWD/native-generated/o82-ambient
mkdir -p "$ambient_assets"
tar -xJf %{SOURCE463} -C "$ambient_assets" --strip-components=1
bash "$ambient_assets/apply.sh" "$PWD"
dtc -@ -I dts -O dtb -o native-generated/uke-o82-builtin-p3.dtbo "$ambient_assets/follow-up/uke-o82-builtin-p3.dtso"
lid_assets=$PWD/native-generated/jh925-lid-policy735
echo 7be3187f717d05f19103e7d07641540ff6a741d4c4674709c192bca33061528d  "%{SOURCE464}" | sha256sum -c --strict
mkdir "$lid_assets"
tar -xJf %{SOURCE464} -C "$lid_assets"
(cd "$lid_assets"; sha256sum -c --strict SHA256SUMS)
bash "$lid_assets/prepare-jh925-lid-policy.sh" prepare "$PWD" %{_uke_out} "$lid_assets"
transport_assets=$PWD/native-generated/jh925-dsc-transport735
echo 3d1831c21ba225a8b63caf3dc14dee742ea4bb1379aa98b6d5d34b16e42a8a99  "%{SOURCE468}" | sha256sum -c --strict
mkdir "$transport_assets"
tar -xJf %{SOURCE468} -C "$transport_assets"
(cd "$transport_assets"; sha256sum -c --strict SHA256SUMS)
bash "$transport_assets/prepare-jh925-transport735.sh" prepare "$PWD" %{_uke_out} "$transport_assets"
three_dsc_assets=$PWD/native-generated/jh925-three-dsc735
echo 2bf92bfdda034fbc888a7ac7dc723a43410ec37da2a15b1f7a235924bdb78132  "%{SOURCE469}" | sha256sum -c --strict
mkdir "$three_dsc_assets"
tar -xJf %{SOURCE469} -C "$three_dsc_assets"
(cd "$three_dsc_assets"; sha256sum -c --strict SHA256SUMS)
bash "$three_dsc_assets/prepare-jh925-three-dsc735.sh" prepare "$PWD" %{_uke_out} "$three_dsc_assets"
mst_plan_assets=$PWD/native-generated/jh925-mst-plan735
echo 6c8735aa5d7c1db3ac6864de8cd41f8493b756bdbc46128a7edfc8397369050f  "%{SOURCE470}" | sha256sum -c --strict
mkdir "$mst_plan_assets"
tar -xJf %{SOURCE470} -C "$mst_plan_assets"
(cd "$mst_plan_assets"; sha256sum -c --strict SHA256SUMS)
bash "$mst_plan_assets/prepare-jh925-mst-plan735.sh" prepare "$PWD" %{_uke_out} "$mst_plan_assets"
atomic_dsi_assets=$PWD/native-generated/uke-atomic-dsi735
echo 8fb0ad964d3ad7728dc2388fa1d80b6c357282d44dbf49b41433295e1f11f951  "%{SOURCE471}" | sha256sum -c --strict
mkdir "$atomic_dsi_assets"
tar -xJf %{SOURCE471} -C "$atomic_dsi_assets"
(cd "$atomic_dsi_assets"; sha256sum -c --strict SHA256SUMS)
bash "$atomic_dsi_assets/prepare-uke-atomic-dsi735.sh" prepare "$PWD" %{_uke_out} "$atomic_dsi_assets"
mst_affected_assets=$PWD/native-generated/uke-mst-affected735
echo e42d60b4ded95e0cc09764d58472ca914076ab1ad68887ea91da6032dfb7fac9  "%{SOURCE472}" | sha256sum -c --strict
mkdir "$mst_affected_assets"
tar -xJf %{SOURCE472} -C "$mst_affected_assets"
(cd "$mst_affected_assets"; sha256sum -c --strict SHA256SUMS)
bash "$mst_affected_assets/prepare-uke-mst-affected735.sh" prepare "$PWD" %{_uke_out} "$mst_affected_assets"
raw_mst_assets=$PWD/native-generated/uke-raw-mst-companion735
echo d26dfd8dc128f0b9a72a33019572bf84be758594e68903548a76c6cfb1c0f967  "%{SOURCE473}" | sha256sum -c --strict
mkdir "$raw_mst_assets"
tar -xJf %{SOURCE473} -C "$raw_mst_assets"
(cd "$raw_mst_assets"; sha256sum -c --strict SHA256SUMS)
bash "$raw_mst_assets/prepare-uke-raw-mst-companion735.sh" prepare "$PWD" %{_uke_out} "$raw_mst_assets"
latency_assets=$PWD/native-generated/uke-display-latency735
echo c2ddbb4e4f10d8a89ca63e468f0cd5bedafee75922003a0241853cf0f36bd145  "%{SOURCE474}" | sha256sum -c --strict
mkdir "$latency_assets"
tar -xJf %{SOURCE474} -C "$latency_assets"
bash "$latency_assets/apply.sh" prepare "$PWD" %{_uke_out}
battery_status_assets=$PWD/native-generated/uke-battery-status735
echo 67e111933e3139963b9a044298fc2e5445aa02e8540b2c7303926e001d3bcaf9  "%{SOURCE475}" | sha256sum -c --strict
mkdir "$battery_status_assets"
tar -xJf %{SOURCE475} -C "$battery_status_assets"
bash "$battery_status_assets/apply.sh" prepare "$PWD" %{_uke_out}
dsi_dsc_alpha_assets=$PWD/native-generated/uke-alpha-dsi-dsc-sharing735
echo a1a9a4eacb713717696667588695be88a9d7cc8a9d7244b619bd1ac0a0233b06  "%{SOURCE476}" | sha256sum -c --strict
mkdir "$dsi_dsc_alpha_assets"
tar -xJf %{SOURCE476} -C "$dsi_dsc_alpha_assets"
bash "$dsi_dsc_alpha_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_fitted_assets=$PWD/native-generated/uke-o82-edid-fitted-modes735
echo f9821514906336ca30f9e4250a351a7670774abac89c315e0d415f3e0955dede  "%{SOURCE477}" | sha256sum -c --strict
mkdir "$o82_fitted_assets"
tar -xJf %{SOURCE477} -C "$o82_fitted_assets"
bash "$o82_fitted_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_all_rates_assets=$PWD/native-generated/uke-o82-edid-all-rates735
echo c6cf8029fab1a85e12f82f8ad902c45be375d8e29783c6a78815cd13eb67a8ce  "%{SOURCE478}" | sha256sum -c --strict
mkdir "$o82_all_rates_assets"
tar -xJf %{SOURCE478} -C "$o82_all_rates_assets"
bash "$o82_all_rates_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_factory_p3_assets=$PWD/native-generated/uke-o82-edid-factory-p3735
echo 1a2776d778d4d246878d14b107b7f9581351a5c4e5624d6fcb4a3f8c3a07cd86  "%{SOURCE479}" | sha256sum -c --strict
mkdir "$o82_factory_p3_assets"
tar -xJf %{SOURCE479} -C "$o82_factory_p3_assets"
bash "$o82_factory_p3_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_ambient_flicker_assets=$PWD/native-generated/uke-o82-ambient-flicker735
echo 4824417ff3e00824adf58e1a582a7724cf026812ef4dc610389b603cc9dc2e06  "%{SOURCE480}" | sha256sum -c --strict
mkdir "$o82_ambient_flicker_assets"
tar -xJf %{SOURCE480} -C "$o82_ambient_flicker_assets"
bash "$o82_ambient_flicker_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_ambient_dt_gate_assets=$PWD/native-generated/uke-o82-ambient-dt-gate735
echo 57a344c4f3c8892ca7fc16a4c8318013c89f5eec486e08b0323e09fb213c028e  "%{SOURCE481}" | sha256sum -c --strict
mkdir "$o82_ambient_dt_gate_assets"
tar -xJf %{SOURCE481} -C "$o82_ambient_dt_gate_assets"
bash "$o82_ambient_dt_gate_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_ambient_handoff_assets=$PWD/native-generated/uke-o82-ambient-lut-handoff735
echo a80dd6a09173535e1ac539d16b9d5302844fe4274a465f591124450e823a1477  "%{SOURCE482}" | sha256sum -c --strict
mkdir "$o82_ambient_handoff_assets"
tar -xJf %{SOURCE482} -C "$o82_ambient_handoff_assets"
bash "$o82_ambient_handoff_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_ambient_sdr_resume_assets=$PWD/native-generated/uke-o82-ambient-sdr-resume735
echo d130016f423d0b5917d67aa0458f42f974272d0d39173a1c3292c5d55767c5de  "%{SOURCE483}" | sha256sum -c --strict
mkdir "$o82_ambient_sdr_resume_assets"
tar -xJf %{SOURCE483} -C "$o82_ambient_sdr_resume_assets"
bash "$o82_ambient_sdr_resume_assets/apply.sh" prepare "$PWD" %{_uke_out}
o82_panel_proportion_assets=$PWD/native-generated/uke-o82-panel-proportion735
echo c56b6b73978052cfe26be1b76d0d92fe1663ec0b893b4838b7c3dadd67b0011c  "%{SOURCE484}" | sha256sum -c --strict
mkdir "$o82_panel_proportion_assets"
tar -xJf %{SOURCE484} -C "$o82_panel_proportion_assets"
bash "$o82_panel_proportion_assets/apply.sh" prepare "$PWD" %{_uke_out}

# Keep the signed source archives intact and pass the actual unstable
# publication ABI to the linked-module checks.
prepare_unstable_linked_check() {
    local check=$1 digest=$2 copy=$1.publication

    printf '%%s  %%s\n' "$digest" "$check" | sha256sum -c --strict --quiet -
    test "$(grep -Fc -- '[[ $# == 3 && $3 =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+$ ]]' "$check")" = 1
    sed '/\[\[ \$# == 3 \&\& \$3 =~ /s/+\$ \]\]/+-unstable$ ]]/' "$check" > "$copy"
    test "$(grep -Fc -- '[[ $# == 3 && $3 =~ ^[0-9]+\.[0-9]+\.[0-9]+-[0-9]+-unstable$ ]]' "$copy")" = 1
    sed '/\[\[ \$# == 3 \&\& \$3 =~ /s/+-unstable\$ \]\]/+$ ]]/' "$copy" | cmp - "$check"
    bash -n "$copy"
}
prepare_unstable_linked_check "$hbr3_assets/overlay/check-hbr3-linked.sh" d0d2a5e3ba9698dcc6b02b83e2bffa63d208ae9dc03b817c30f71585c8174289
prepare_unstable_linked_check "$pack_voltage_assets/overlay/prepare-pack-voltage73526.sh" 8a1ef400dd8784929d570c80a8d2a0df58ba3dbf10f6d32caae74c1f4c490d5e
prepare_unstable_linked_check "$fcc_rproc_assets/prepare-fcc-remoteproc.sh" 01fb63534f8b0b3e701288335a949e9e107f1d83d76b4159bfd4d4723d02f967
prepare_unstable_linked_check "$epoch_assets/overlay/prepare-fixed-cap-epoch735.sh" 1b851131d163de0c773e632249f434978055597768331bc71259e24df45a2e09
prepare_unstable_linked_check "$rgb_ssc_assets/overlay/prepare-rgb-ssc735.sh" eca08786852afd56f5d6ff1e90b7f2a380136773c5a8c0bd3d882003e6c5efc7
prepare_unstable_linked_check "$touch_progress_assets/overlay/prepare-touch-watchdog735.sh" 8369b530b72a4393f97b7562f59ccf8ef7429f330455089852a39f665c1558e2

runtime_736_assets=$PWD/native-generated/uke-736-runtime
echo %{uke_linux_736_runtime_layer_sha256} "%{SOURCE486}" | sha256sum -c --strict
mkdir "$runtime_736_assets"
tar -xJf %{SOURCE486} -C "$runtime_736_assets"
(cd "$runtime_736_assets"; sha256sum -c --strict SHA256SUMS)
bash "$runtime_736_assets/apply-ramoops-mapping.sh" apply "$PWD" "$runtime_736_assets"
cp arch/arm64/kernel/uke-pstore-dt.h "$runtime_736_assets/compiled-ramoops-header"
# Admit the new option on the resolved output after verifying the inherited seed.
pmsg_overlay=$runtime_736_assets/enable-native-pmsg.diff
pmsg_config=boot-recipe/packaging/native/native.config
sha256sum "$pmsg_config" > "$runtime_736_assets/pmsg-inherited-config.sha256"
git apply --check --whitespace=error "$pmsg_overlay"
git apply --whitespace=error "$pmsg_overlay"
bash "$early_adsp_assets/apply.sh" prepare-payload "$PWD"
bash "$early_touch_assets/apply.sh" prepare-payload "$PWD"
candidate_assets=$PWD/native-generated/uke-73629-candidates
echo dc06a39fdf6c0e6b50d6010b71a6ee06a721c518beba79abff7b89c6742e8225 "%{SOURCE489}" | sha256sum -c --strict
mkdir "$candidate_assets"
tar -xJf %{SOURCE489} -C "$candidate_assets"
(cd "$candidate_assets"; sha256sum --strict -c SHA256SUMS)
candidate_73630=$PWD/native-generated/uke-73630-candidates
echo 078b56804ea5f49cc122b0178e690a422bf4f0598505b4113bd06d9ce751347e "%{SOURCE490}" | sha256sum -c --strict
mkdir "$candidate_73630"
tar -xJf %{SOURCE490} -C "$candidate_73630"
(cd "$candidate_73630"; sha256sum --strict -c SHA256SUMS)
dock_followup=$PWD/%{uke_dock_followup_dir}
echo 11ced5191a022a4787fc89949fe0d766606f6e652109a59b23540b4f01797e96 "%{SOURCE491}" | sha256sum -c --strict
mkdir "$dock_followup"
tar -xJf %{SOURCE491} -C "$dock_followup"
(cd "$dock_followup"; sha256sum --strict -c SHA256SUMS)
bash "$dock_followup/fix-prepared-initrd-unit-modes.sh" %{uke_boot_userspace}/base
late_followups=$PWD/%{uke_reliability_followup_dir}
echo 2290fb90b19a3b9709eb7738ad20980e16085cb511f99bab95984207ab6acb16 "%{SOURCE492}" | sha256sum -c --strict
mkdir "$late_followups"
tar -xJf %{SOURCE492} -C "$late_followups"
(cd "$late_followups"; sha256sum --strict -c SHA256SUMS)
camera_discovery=$PWD/native-generated/camera-discovery
printf '%%s  %%s\n' f78f8aedfcdf7c94efb72cd0a8450272cd2632c2880952256717ab2c15324a09 "%{SOURCE493}" | sha256sum -c --strict
mkdir "$camera_discovery"
tar -xJf "%{SOURCE493}" -C "$camera_discovery"
camera_streams=$PWD/native-generated/camera-streams
printf '%%s  %%s\n' 0ca78e8b4f5f4379a98b7622ff9a8be407df7464fc88d25b6e4cd1aa38e11b21 "%{SOURCE494}" | sha256sum -c --strict
mkdir "$camera_streams"
tar -xJf "%{SOURCE494}" -C "$camera_streams"
camera_calibration=$PWD/native-generated/camera-calibration
printf '%%s  %%s\n' e77c5209813054a5ee416354af254a6b05754c253e306a8d99421e99e7ef7b53 "%{SOURCE495}" | sha256sum -c --strict
mkdir "$camera_calibration"
tar -xJf "%{SOURCE495}" -C "$camera_calibration"
camera_media_model=$PWD/native-generated/camera-media-model
printf '%%s  %%s\n' 348bc81880f48bd058fa51ccc24f84a40bebdfbb16b3d39183b4885cffd1904f "%{SOURCE496}" | sha256sum -c --strict
mkdir "$camera_media_model"
tar -xJf "%{SOURCE496}" -C "$camera_media_model"
ufs_mcq=$PWD/native-generated/uke-ufs-mcq-736
printf '%%s  %%s\n' fe371c26cbdb6eb280f7bb5645c4c3a5ca98128b2fd7fb2eb3bbdf25405a092e "%{SOURCE497}" | sha256sum -c --strict
mkdir "$ufs_mcq"
tar -xJf "%{SOURCE497}" -C "$ufs_mcq"
offline_switch_root=$PWD/native-generated/uke-offline-switch-root-736
printf '%%s  %%s\n' b2223a689711e06d2f030e2a93b4daac6ad4910779492b3a4b0af898a3878f5e "%{SOURCE498}" | sha256sum -c --strict
mkdir "$offline_switch_root"
tar -xJf "%{SOURCE498}" -C "$offline_switch_root"
camera_independent=$PWD/native-generated/camera-independent
printf "%%s  %%s\n" e9ad7905a732b2589676195d683c22594a7ea3b21001335e596a5d5f4da1fbe8 "%{SOURCE499}" | sha256sum -c --strict
mkdir "$camera_independent"
tar -xJf "%{SOURCE499}" -C "$camera_independent"
camera_crm_ack=$PWD/native-generated/camera-crm-ack
printf "%%s  %%s\n" 87020595eb09c5d333c9b944e315bce306478a5811e188fcc44505b4fc8706de "%{SOURCE500}" | sha256sum -c --strict
mkdir "$camera_crm_ack"
tar -xJf "%{SOURCE500}" -C "$camera_crm_ack"
camera_cci_cpas=$PWD/native-generated/camera-cci-cpas
printf "%%s  %%s\n" 07039861c6537395bca52b95320541d49d01bde8cf0eba48575c284478f5c99a "%{SOURCE501}" | sha256sum -c --strict
mkdir "$camera_cci_cpas"
tar -xJf "%{SOURCE501}" -C "$camera_cci_cpas"
camera_cpas_fabric=$PWD/native-generated/camera-cpas-fabric
printf "%%s  %%s\n" cf00413dad6eb29d0302fb4ad4a984e1532fd405b8169d2c5e57e5a7c52246b9 "%{SOURCE502}" | sha256sum -c --strict
mkdir "$camera_cpas_fabric"
tar -xJf "%{SOURCE502}" -C "$camera_cpas_fabric"
# Retain the withdrawn CAM_CFG trial as signed source evidence.
printf "%%s  %%s\n" 58273792974d7c37c86d3f16896d82fedfe309a2d565dbc714c463d3dca69145 "%{SOURCE514}" | sha256sum -c --strict
camera_crm_timeout=$PWD/native-generated/camera-crm-timeout
printf "%%s  %%s\n" e51c11bd08266e45edc9dd0d88b653211686e68908ff6e4ea569f79b8701ff17 "%{SOURCE515}" | sha256sum -c --strict
mkdir "$camera_crm_timeout"
tar -xJf "%{SOURCE515}" -C "$camera_crm_timeout"
wake_reliability=$PWD/native-generated/uke-wake-reliability-assets
printf "%%s  %%s\n" 3995195a2e4023664b2364ef82577caa281de21ef7eae1a5f73c0bc38c8c9ca2 "%{SOURCE503}" | sha256sum -c --strict
mkdir "$wake_reliability"
tar -xJf "%{SOURCE503}" -C "$wake_reliability"
o82_live_ambient=$PWD/native-generated/uke-o82-live-ambient
printf "%%s  %%s\n" eaa42994a282e0b3cf2203a8c1196f99f8eb110eca3a6d251862129177b48f27 "%{SOURCE504}" | sha256sum -c --strict
mkdir "$o82_live_ambient"
tar -xJf "%{SOURCE504}" -C "$o82_live_ambient"
runtime_maintenance=$PWD/native-generated/uke-runtime-maintenance
echo 314234dba0212a9e4c162206e863f4aa2a879c819daf371034696381a4c11fc7 "%{SOURCE506}" | sha256sum -c --strict
mkdir "$runtime_maintenance"
tar -xJf "%{SOURCE506}" -C "$runtime_maintenance"
journal_assets=$PWD/native-generated/uke-journal-assets
echo 7cb8bb02623e936704b6a5de05c90dd22367c0d04afef516b9ed5f4604ee9361 "%{SOURCE507}" | sha256sum --strict --check
mkdir "$journal_assets"
tar -xJf "%{SOURCE507}" -C "$journal_assets"
kms_open_assets=$PWD/native-generated/uke-msm-kms-open
printf "%%s  %%s\n" 160bb381277a2703d83bb450f48def2b57410994f640d8cf2688e96f147b62b5 "%{SOURCE509}" | sha256sum --strict --check
mkdir "$kms_open_assets"
tar -xJf "%{SOURCE509}" -C "$kms_open_assets"
nfc_queue_assets=$PWD/native-generated/uke-fm19511-workqueue
printf "%%s  %%s\n" 8e822c080e8945ded36f1407bca179b5d198417d9b60140b288addc9ceedf953 "%{SOURCE510}" | sha256sum --strict --check
mkdir "$nfc_queue_assets"
tar -xJf "%{SOURCE510}" -C "$nfc_queue_assets"
mic_read_assets=$PWD/native-generated/uke-mic-read-start
printf "%%s  %%s\n" 9902d9950611bb5c76e3c1a40417794f95790a4ad0de1c12afed313e0371f892 "%{SOURCE511}" | sha256sum --strict --check
mkdir "$mic_read_assets"
tar -xJf "%{SOURCE511}" -C "$mic_read_assets"
gem_folio_assets=$PWD/native-generated/uke-gem-folio-policy-assets
printf "%%s  %%s\n" 227fc8cca763544614fd91377720f9f4c78e0af8ed6240be4b8cf04050025aaf "%{SOURCE505}" | sha256sum -c --strict
mkdir "$gem_folio_assets"
tar -xJf "%{SOURCE505}" -C "$gem_folio_assets"
cliffs_rgb=$PWD/native-generated/uke-cliffs-rgb
echo de57604fedc257841e688219c3a19ee77ad90e790360b06eebb95b3f2ca7e296 "%{SOURCE508}" | sha256sum -c --strict
mkdir "$cliffs_rgb"
tar -xJf "%{SOURCE508}" -C "$cliffs_rgb"
touch_motion=$PWD/native-generated/uke-touch-motion
printf "%%s  %%s\n" 204e717e762f762922d35cda4ed3fc42667be3155bf0d87aef85d98dbe912feb "%{SOURCE512}" | sha256sum -c --strict
mkdir "$touch_motion"
tar -xJf "%{SOURCE512}" -C "$touch_motion"
wlan_ppdu=$PWD/native-generated/uke-wlan-ppdu
printf "%%s  %%s\n" c8450a31ec535205ff2c963e888bfc3a6b447542ac13819de8bdca1cd45a1881 "%{SOURCE513}" | sha256sum --strict --check
mkdir "$wlan_ppdu"
tar -xJf "%{SOURCE513}" -C "$wlan_ppdu"
charge_pair_assets=$PWD/native-generated/uke-charge-threshold-pair-736
echo 1a9ed0e75d52b5d0ca9d0b2f6d08d97579d05c066e192c2a71538a7eb35a8603 "%{SOURCE516}" | sha256sum -c --strict
mkdir "$charge_pair_assets"
tar -xJf "%{SOURCE516}" -C "$charge_pair_assets"
msm_lifetime_assets=$PWD/native-generated/uke-msm-fb-lifetime
printf "%%s  %%s\n" acc64cb18d321dd3eaf78c0a9e21fcfc6e741867e4d78c87154d6fbcba3af59c "%{SOURCE517}" | sha256sum -c --strict
mkdir "$msm_lifetime_assets"
tar -xJf "%{SOURCE517}" -C "$msm_lifetime_assets"
panel_wake_assets=$PWD/native-generated/uke-o82-panel-wake
printf "%%s  %%s\n" 63ce2f69d909dedd2c9a543a61d53024a16bea9e9483d1efd3d13aac67a74c6d "%{SOURCE518}" | sha256sum -c --strict
mkdir "$panel_wake_assets"
tar -xJf "%{SOURCE518}" -C "$panel_wake_assets"
wifi_direct_assets=$PWD/native-generated/uke-wifi-direct
echo b5ffdc16af38de77b5c11f4e38776bcca545d3f74a12508802185ebd9a1839b7 "%{SOURCE519}" | sha256sum --strict --check
mkdir "$wifi_direct_assets"
tar -xJf "%{SOURCE519}" -C "$wifi_direct_assets"
charge_single_request=$PWD/native-generated/uke-charge-single-request-736
echo 68db1a741feb1197f4357014b59976faeece1e805df97726b4282ee0982de322 "%{SOURCE520}" | sha256sum -c --strict
mkdir "$charge_single_request"
tar -xJf "%{SOURCE520}" -C "$charge_single_request"
stable_737_assets=$PWD/native-generated/uke-linux-737-rebase
echo "%{uke_linux_737_rebase_sha256} %{SOURCE521}" | sha256sum --strict --check
mkdir "$stable_737_assets"
gpt_warning_assets=$PWD/native-generated/uke-gpt-device-warnings-737
echo "%{uke_gpt_device_warnings_737_sha256} %{SOURCE550}" | sha256sum --strict --check
mkdir "$gpt_warning_assets"
tar -xJf "%{SOURCE550}" -C "$gpt_warning_assets"
gpt_backup_assets=$PWD/native-generated/uke-gpt-matched-backup-737
echo "%{uke_gpt_matched_backup_737_sha256} %{SOURCE555}" | sha256sum --strict --check
mkdir "$gpt_backup_assets"
tar -xJf "%{SOURCE555}" -C "$gpt_backup_assets"
manual_pair_assets=$PWD/native-generated/uke-manual-charge-pair-737
echo 74987bdde09b05a8d1fdd405f3aab60fe7a382e4a6e54f6a02a51163c3e0e9ad "%{SOURCE554}" | sha256sum -c --strict
mkdir "$manual_pair_assets"
tar -xJf "%{SOURCE554}" -C "$manual_pair_assets"
pump_observation_assets=$PWD/native-generated/uke-charge-pump-observation-737
echo 1e04bc56cfb16199aaafe28b034e7f1d1f339cf0c7b6bfcc57653861f458d8ef "%{SOURCE556}" | sha256sum -c --strict
mkdir "$pump_observation_assets"
tar -xJf "%{SOURCE556}" -C "$pump_observation_assets"
charge_night_assets=$PWD/native-generated/uke-charge-night-and-pump-meters-737
echo eb25fedbb91bb92d8cdd92244ad9223e751307d4edbb2ce3540a5eedb5706015 "%{SOURCE557}" | sha256sum -c --strict
mkdir "$charge_night_assets"
tar -xJf "%{SOURCE557}" -C "$charge_night_assets"
focus_pen_dock_assets=$PWD/native-generated/uke-focus-pen-dock-737
printf "%%s  %%s\n" 68a16c1b2c4ad41f832df14bb9beccb9b9248056e67cf1916e420fb4784e773a "%{SOURCE558}" | sha256sum --strict -c -
mkdir "$focus_pen_dock_assets"
tar -xJf "%{SOURCE558}" -C "$focus_pen_dock_assets"
mifc_observation_assets=$PWD/native-generated/uke-mifc-observation-transport
echo 8815d6c83f1f5d659d755dbb1da0bce0dd55349fbf35aa4abf0bcb63f440791d "%{SOURCE561}" | sha256sum -c --strict
mkdir "$mifc_observation_assets"
tar -xJf "%{SOURCE561}" -C "$mifc_observation_assets"
wired_checkpoint_assets=$PWD/native-generated/uke-battmgr-wired-checkpoint-737
echo "%{uke_wired_checkpoint_737_sha256} %{SOURCE564}" | sha256sum --strict --check
mkdir "$wired_checkpoint_assets"
tar -xJf "%{SOURCE564}" -C "$wired_checkpoint_assets"
manual_pair_temperature_assets=$PWD/native-generated/uke-manual-pair-pack-temperature-737
echo "5430d8720c0dc67293974fa26d57234c5e1cebd551e9454a5b8ba88b8bc5b9bf %{SOURCE569}" | sha256sum --check --strict
mkdir "$manual_pair_temperature_assets"
tar -xJf "%{SOURCE569}" -C "$manual_pair_temperature_assets"
charge_settings_cadence_assets=$PWD/native-generated/uke-charge-settings-control-cadence-737
echo "8dca687b239f53e5faa819273622544be3caa2fc9d6c843d186f91572e731445 %{SOURCE571}" | sha256sum --check --strict
mkdir "$charge_settings_cadence_assets"
tar -xJf "%{SOURCE571}" -C "$charge_settings_cadence_assets"
charge_glink_enqueue_assets=$PWD/native-generated/uke-charge-glink-enqueue-and-usb-ready-737
echo "df97c9e52df038152c369865eeffc2d1923d3392d2fa111e19532f94061b983c %{SOURCE572}" | sha256sum --check --strict
mkdir "$charge_glink_enqueue_assets"
tar -xJf "%{SOURCE572}" -C "$charge_glink_enqueue_assets"
battmgr_recovery_assets=$PWD/native-generated/uke-battmgr-rpmsg-recovery
echo "491d5b09563b8675e349b77a67de7232e574f0bab067284f729631c523dda5e0 %{SOURCE616}" | sha256sum --check --strict
mkdir "$battmgr_recovery_assets"
tar -xJf "%{SOURCE616}" -C "$battmgr_recovery_assets"
battmgr_threshold_uevent_assets=$PWD/native-generated/uke-battmgr-threshold-uevent
echo "c9c9f834a135c58e5f1e085e744395f782862e388e97e50765501c141fbe89de %{SOURCE617}" | sha256sum --check --strict
mkdir "$battmgr_threshold_uevent_assets"
tar -xJf "%{SOURCE617}" -C "$battmgr_threshold_uevent_assets"
mifc_authenticator_assets=$PWD/native-generated/uke-mi-fc2-authenticator-737
echo "afddcb9938a32abbef0cae441ad2f0fe469f9c6cc849fa397b96eeb940143a0d %{SOURCE580}" | sha256sum --check --strict
mkdir "$mifc_authenticator_assets"
tar -xJf "%{SOURCE580}" -C "$mifc_authenticator_assets"
mifc_peer_assets=$PWD/native-generated/uke-mifc-peer-ulog-737
echo "%{uke_mifc_peer_ulog_sha256} %{SOURCE567}" | sha256sum --strict --check
mkdir "$mifc_peer_assets"
tar -xJf "%{SOURCE567}" -C "$mifc_peer_assets"
(cd "$mifc_peer_assets"; sha256sum --check --strict SHA256SUMS)
iris_au_slice_assets=$PWD/native-generated/uke-iris-au-slices-737
printf "%%s  %%s\n" 09270ab3e49f09ae0891c757260e79175d1a9157ffee0ac5dbfcda7d538b9821 "%{SOURCE559}" | sha256sum --strict -c -
mkdir "$iris_au_slice_assets"
tar -xJf "%{SOURCE559}" -C "$iris_au_slice_assets"
tar -xJf "%{SOURCE521}" -C "$stable_737_assets"
cliffs_background_assets=$PWD/native-generated/uke-cliffs-background-color-737
echo "0d5cff7a55e64f9c763f8f544d12314f2d133c86c33ec9812aa625cd66748928 %{SOURCE553}" | sha256sum --strict --check
mkdir "$cliffs_background_assets"
tar -xJf "%{SOURCE553}" -C "$cliffs_background_assets"
camera_pr_assets=$PWD/native-generated/uke-camera-prs-737
echo "%{uke_camera_prs_737_sha256} %{SOURCE522}" | sha256sum --strict --check
mkdir "$camera_pr_assets"
tar -xJf "%{SOURCE522}" -C "$camera_pr_assets"
camera_pr_assets=$camera_pr_assets/kernel/patches
camera_route_root=$PWD/native-generated/uke-camera-disjoint-rdi-737
echo "%{uke_camera_disjoint_rdi_737_sha256} %{SOURCE523}" | sha256sum --strict --check
mkdir "$camera_route_root"
tar -xJf "%{SOURCE523}" -C "$camera_route_root"
camera_route_assets=$camera_route_root/kernel/patches/media/uke-camera-disjoint-rdi-737
camera_flash_root=$PWD/native-generated/uke-camera-rear-flash-737
echo "%{uke_camera_rear_flash_737_sha256} %{SOURCE524}" | sha256sum --strict --check
mkdir "$camera_flash_root"
tar -xJf "%{SOURCE524}" -C "$camera_flash_root"
camera_flash_cleanup_assets=$camera_flash_root/kernel/patches/leds/uke-qcom-camera-flash-cleanup-737
camera_flash_assets=$camera_flash_root/kernel/patches/media/uke-camera-rear-flash-737
camera_flash_devnode_assets=$camera_flash_root/kernel/patches/media/uke-camera-rear-flash-devnode-737
camera_flash_order_root=$PWD/native-generated/uke-camera-flash-order-and-nvmem-737
echo "%{uke_camera_flash_order_737_sha256} %{SOURCE525}" | sha256sum --strict --check
mkdir "$camera_flash_order_root"
tar -xJf "%{SOURCE525}" -C "$camera_flash_order_root"
camera_flash_order_assets=$camera_flash_order_root/kernel/patches/media/uke-camera-flash-after-lights-737
camera_nvmem_assets=$camera_flash_order_root/kernel/patches/media/uke-ov13b10-nvmem-737
camera_lens_root=$PWD/native-generated/uke-camera-rear-lens-737
echo "%{uke_camera_rear_lens_737_sha256} %{SOURCE526}" | sha256sum --strict --check
mkdir "$camera_lens_root"
tar -xJf "%{SOURCE526}" -C "$camera_lens_root"
camera_lens_assets=$camera_lens_root/kernel/patches/media/uke-cn3927v-737
camera_modes_root=$PWD/native-generated/uke-camera-fitted-windows-and-stride-737
echo "%{uke_camera_windows_stride_737_sha256} %{SOURCE527}" | sha256sum --strict --check
mkdir "$camera_modes_root"
tar -xJf "%{SOURCE527}" -C "$camera_modes_root"
camera_front_window=$camera_modes_root/kernel/patches/media/uke-ov08d10-wide-crop-737
camera_front_controls_root=$PWD/native-generated/uke-ov08d10-front-controls-737
echo "%{uke_camera_front_controls_737_sha256} %{SOURCE536}" | sha256sum --strict --check
mkdir "$camera_front_controls_root"
tar -xJf "%{SOURCE536}" -C "$camera_front_controls_root"
camera_front_controls=$camera_front_controls_root/kernel/patches/media/uke-ov08d10-front-controls-737
camera_front_followup=$camera_front_controls_root/kernel/patches/media/uke-ov08d10-live-format-and-3280-737
camera_rear_window=$camera_modes_root/kernel/patches/media/uke-ov13b10-uhd-crop-737
camera_raw_stride=$camera_modes_root/kernel/patches/media/uke-rdi860-packed-stride-737
camera_binned_calibration=$PWD/native-generated/uke-camera-binned-mode-and-calibration-cells-737
echo "%{uke_camera_binned_calibration_737_sha256} %{SOURCE534}" | sha256sum --strict --check
mkdir "$camera_binned_calibration"
tar -xJf "%{SOURCE534}" -C "$camera_binned_calibration"
camera_rear_digital_unity=$PWD/native-generated/uke-ov13b10-unity-digital-default-737
echo "%{uke_ov13b10_digital_unity_737_sha256} %{SOURCE566}" | sha256sum --strict --check
mkdir "$camera_rear_digital_unity"
tar -xJf "%{SOURCE566}" -C "$camera_rear_digital_unity"
camera_rear_binned=$camera_binned_calibration/kernel/patches/media/uke-ov13b10-binned-clock-737
camera_isp_cells=$camera_binned_calibration/kernel/patches/media/uke-camera-isp-calibration-dt-737
camera_ife860_root=$PWD/native-generated/uke-camera-ife860-processed-capture-737
echo "%{uke_camera_ife860_737_sha256} %{SOURCE535}" | sha256sum --strict --check
mkdir "$camera_ife860_root"
tar -xJf "%{SOURCE535}" -C "$camera_ife860_root"
camera_ife860=$camera_ife860_root/kernel/patches/media/uke-ife860-processed-capture-737
(cd "$camera_ife860"; sha256sum --strict -c SHA256SUMS)
camera_ife860_updates=$PWD/native-generated/uke-ife860-ipp-updates-737
echo "%{uke_camera_ife860_updates_737_sha256} %{SOURCE560}" | sha256sum --strict --check
mkdir "$camera_ife860_updates"
tar -xJf "%{SOURCE560}" -C "$camera_ife860_updates"
camera_ife860_clock=$PWD/native-generated/uke-ife860-pix-clock-737
echo "%{uke_camera_ife860_clock_737_sha256} %{SOURCE562}" | sha256sum --strict --check
mkdir "$camera_ife860_clock"
tar -xJf "%{SOURCE562}" -C "$camera_ife860_clock"
camera_ife860_crop=$PWD/native-generated/uke-ife860-nv12-crop-737
echo "%{uke_ife860_crop_737_sha256} %{SOURCE563}" | sha256sum --strict --check
mkdir "$camera_ife860_crop"
tar -xJf "%{SOURCE563}" -C "$camera_ife860_crop"
camera_ife860_wb_unity=$PWD/native-generated/uke-ife860-nv12-wb-unity-737
echo "%{uke_ife860_wb_unity_737_sha256} %{SOURCE565}" | sha256sum --strict --check
mkdir "$camera_ife860_wb_unity"
tar -xJf "%{SOURCE565}" -C "$camera_ife860_wb_unity"
camera_ife860_awb=$PWD/native-generated/uke-camera-awb-and-relative-focus-737
printf '%%s  %%s\n' "%{uke_ife860_awb_capture_737_sha256}" "%{SOURCE573}" | sha256sum --strict --check
mkdir "$camera_ife860_awb"
tar -xJf "%{SOURCE573}" -C "$camera_ife860_awb"
camera_ife860_awb_order=$PWD/native-generated/uke-ife860-awb-channel-order-737
printf '%%s  %%s\n' "%{uke_ife860_awb_channel_order_sha256}" "%{SOURCE574}" | sha256sum --strict --check
mkdir "$camera_ife860_awb_order"
tar -xJf "%{SOURCE574}" -C "$camera_ife860_awb_order"
camera_camss_ports=$PWD/native-generated/uke-camss-port-lifetime-737
printf '%%s  %%s\n' "%{uke_camss_port_lifetime_737_sha256}" "%{SOURCE575}" | sha256sum --strict --check
mkdir "$camera_camss_ports"
tar -xJf "%{SOURCE575}" -C "$camera_camss_ports"
camera_ipp_timing_assets=$PWD/native-generated/camera-ipp-timing
printf '%s  %s\n' 3ae81cc049487a730d1b9d79bf7e03221423c1fbbd167d541dbfae0093a6ec53 %{SOURCE593} | sha256sum -c --strict --quiet -
mkdir "$camera_ipp_timing_assets"
tar -xJf %{SOURCE593} -C "$camera_ipp_timing_assets"
camera_ipp_timing_assets=$camera_ipp_timing_assets/uke-camss-ipp-exposure-timing-737
camera_rt_cdm_assets=$PWD/native-generated/camera-rt-cdm
printf '%%s  %%s\n' "92c4eac373a52cafee466ecf621b27f334eb8d5fae61c4674216bbed3ef548cb" "%{SOURCE596}" | sha256sum --check --strict --quiet -
mkdir "$camera_rt_cdm_assets"
tar -xJf "%{SOURCE596}" -C "$camera_rt_cdm_assets"
camera_rt_cdm_assets=$camera_rt_cdm_assets/uke-camera-rt-cdm-737
camera_camss_line_map=$PWD/native-generated/uke-camss-vfe-line-map-737
printf '%%s  %%s\n' "%{uke_camss_vfe_line_map_sha256}" "%{SOURCE576}" | sha256sum --strict --check
mkdir "$camera_camss_line_map"
tar -xJf "%{SOURCE576}" -C "$camera_camss_line_map"
camera_awb_reopen=$PWD/native-generated/uke-ife860-awb-reopen-737
printf '%%s  %%s\n' "f6e43667826e2ee9a7b1aea04297237d28230cb08a31988fac4f31633cd6edf6" "%{SOURCE577}" | sha256sum --strict --check
mkdir "$camera_awb_reopen"
tar -xJf "%{SOURCE577}" -C "$camera_awb_reopen"
camera_wb_startup=$PWD/native-generated/uke-ife860-startup-wb-737
printf '%s  %s\n' "9d3bfd021e96e076385d231b98f04bba56d485a0006202aa80aee759c98db833" "%{SOURCE578}" | sha256sum --strict --check
mkdir "$camera_wb_startup"
tar -xJf "%{SOURCE578}" -C "$camera_wb_startup"
node "$camera_ife860/prepare-isp-config-views.mjs" \
    native-generated/normal-camss-assets/camss-config735.sh boot-recipe/src/boot/build-payload.sh
bash -n "$vi_checker"
bash -n native-generated/normal-camss-assets/camss-config735.sh
coresight_cpu_assets=$PWD/native-generated/uke-coresight-cpu-737
printf '%%s  %%s\n' 234221a6fab819d72b06f529f01497e6b53eb6d597d04d0e4d97ed2d890edfa1 "%{SOURCE591}" | sha256sum -c --strict
tar -xJf "%{SOURCE591}" -C "$PWD/native-generated"
(cd "$coresight_cpu_assets"; sha256sum -c --strict SHA256SUMS)
cpucp_ddr_assets=$PWD/native-generated/uke-cpucp-adaptive-ddr-737
printf '%%s  %%s\n' 5345834c8f15ebd8ca64f61243e7ba8452c9a4c7bcf60ff468abef3f5ffbf38c "%{SOURCE595}" | sha256sum -c --strict
tar -xJf "%{SOURCE595}" -C "$PWD/native-generated"
(cd "$cpucp_ddr_assets"; sha256sum -c --strict SHA256SUMS)
wcn6750_beacon_assets=$PWD/native-generated/uke-wcn6750-beacon-737
printf '%%s  %%s\n' 6dee0375724b7ea16c2adbfe2a0e39223f8f611047cad57d9ec956fad4a3ea22 "%{SOURCE594}" | sha256sum -c --strict
tar -xJf "%{SOURCE594}" -C "$PWD/native-generated"
(cd "$wcn6750_beacon_assets"; sha256sum -c --strict SHA256SUMS)
gem_wcn_defaults_assets=$PWD/native-generated/uke-gem-wcn-defaults-737
printf '%%s  %%s\n' 21c953218c947f29b78abe5abebe06b701d4daf9a8fa012f11153056b7346836 "%{SOURCE597}" | sha256sum -c --strict
tar -xJf "%{SOURCE597}" -C "$PWD/native-generated"
(cd "$gem_wcn_defaults_assets"; sha256sum -c --strict SHA256SUMS)
gem_wc_assets=$PWD/native-generated/uke-gem-wc-738
echo 96e18472b7529aaada941d85c42c68c690bbbba8300ca1c815b1548b13ccf97b "%{SOURCE651}" | sha256sum -c --strict
tar -xJf "%{SOURCE651}" -C "$PWD/native-generated"
wlan_pno_assets=$PWD/native-generated/uke-wlan-pno-738
echo af616091ffe90960431335be6e541c44de9947a266c57b1a96d43382685989b6 "%{SOURCE652}" | sha256sum -c --strict
tar -xJf "%{SOURCE652}" -C "$PWD/native-generated"
fastrpc_ready_assets=$PWD/native-generated/uke-fastrpc-ready-738
oss_controller_assets=$PWD/native-generated/oss-738
echo 1337496891a068c567226790341c1b7f607199c03b5ead951eb9899282f622e5 "%{SOURCE653}" | sha256sum -c --strict
tar -xJf "%{SOURCE653}" -C "$PWD/native-generated"
compressed_geometry_assets=$PWD/native-generated/uke-compressed-geometry-738
echo e068d7749a7ec2de4e388ab089ee76df5809d60d6c9843007e1c9871c4d1dbf4 "%{SOURCE654}" | sha256sum -c --strict
tar -xJf "%{SOURCE654}" -C "$PWD/native-generated"
oss_runtime_assets=$PWD/native-generated/uke-oss-runtime-738
echo 6acbf47958a8736beb780e98388829408f349d5183b1fcb15da4b6c2d1ab7c65 "%{SOURCE655}" | sha256sum -c --strict
tar -xJf "%{SOURCE655}" -C "$PWD/native-generated"
face_vault_assets=$PWD/native-generated/uke-face-vault-738
echo 53d1854862a94ba32892a190a62513eb813169ea6ce3c5d5d3a478285e5bb645 "%{SOURCE656}" | sha256sum -c --strict
tar -xJf "%{SOURCE656}" -C "$PWD/native-generated"
echo 7792bd772df26a46ae29cec3e5c9ace77d2484b59944aa35d943acb2ad0bca55 "%{SOURCE657}" | sha256sum -c --strict
echo 3627976572dd907d2bd0d4fcb538c813a976d7eefe43ebb6d90ae47dc8c5dab6 "%{SOURCE658}" | sha256sum -c --strict
echo fa9c9a6ab9dd07c47596a1bd90191d9b4dbff2327f338ed16f12ce9031770aa8 "%{SOURCE659}" | sha256sum -c --strict
echo 22be60653bdfd55d332b7a81e5ebf8b103262f86fc970731291161727509ba2a "%{SOURCE660}" | sha256sum -c --strict
tar -xJf "%{SOURCE660}" -C "$PWD/native-generated"
tar -xJf "%{SOURCE657}" -C "$PWD/native-generated"
stable_739_assets=$PWD/native-generated/uke-739
echo 59e4a4492710120c2bbbb4308a230137d40e5c3addfda656ef443153f02c5db6 "%{SOURCE661}" | sha256sum -c --strict
echo ff4e3ca3ca6b76bd2179479ee11d69a4b73f74ba8355f6c52050fa3310ddbfd8 "%{SOURCE662}" | sha256sum -c --strict
echo e4f51cd4ec8df2c8c3f8a449e83a2adcc5072edda4d1def9ef0dba09f0840291 "%{SOURCE663}" | sha256sum -c --strict
uke740ring=$(mktemp -d)
gpg --homedir "$uke740ring" --batch --import "%{SOURCE3}"
xz -dc "%{SOURCE661}" | gpg --homedir "$uke740ring" --batch --status-fd=1 --verify "%{SOURCE662}" - > "%{_topdir}/source-740-verification.txt"
grep -F "[GNUPG:] VALIDSIG 647F28654894E3BD457199BE38DBBDC86092693E " "%{_topdir}/source-740-verification.txt"
gpgconf --homedir "$uke740ring" --kill gpg-agent
find "$uke740ring" -depth -delete
tar -xJf "%{SOURCE663}" -C "$PWD/native-generated"
export UKE_LINUX740="%{SOURCE661}"
hwkm_luks_assets=$PWD/native-generated/uke-hwkm-luks-738
echo bba96a44bdc34dad4f4f866ea9b5846ca21a3abdbb2c91cf2fdc67719b3ef5f5 "%{SOURCE671}" | sha256sum -c --strict
tar -xJf "%{SOURCE671}" -C "$PWD/native-generated"
(cd "$hwkm_luks_assets"; sha256sum -c --strict SHA256SUMS)
bash "$hwkm_luks_assets/boot/install.sh" %{uke_boot_userspace}/base
camss_sf_icc_assets=$PWD/native-generated/uke-camss-sf-icc-737
printf '%%s  %%s\n' c45d933531a6701385d32c1b154bf1611eac651f8d907fad288c366f9094a9f3 "%{SOURCE598}" | sha256sum -c --strict
tar -xJf "%{SOURCE598}" -C "$PWD/native-generated"
(cd "$camss_sf_icc_assets"; sha256sum -c --strict SHA256SUMS)
ubwc_formats_assets=$PWD/native-generated/uke-ubwc-formats-737
printf '%%s  %%s\n' 45fb0c5a6dc45ecf6c85324da69f82ebe9f28746ad8293a5849531bff859b4cd "%{SOURCE599}" | sha256sum -c --strict
tar -xJf "%{SOURCE599}" -C "$PWD/native-generated"
(cd "$ubwc_formats_assets"; sha256sum -c --strict SHA256SUMS)
ife860_camera_ubwc_assets=$PWD/native-generated/uke-ife860-camera-ubwc-737
printf '%%s  %%s\n' 204941ed03fa53fe5e69e444c3ca32ba9e4a5ef3b736f89a2248555e1c9dc974 "%{SOURCE600}" | sha256sum -c --strict
tar -xJf "%{SOURCE600}" -C "$PWD/native-generated"
(cd "$ife860_camera_ubwc_assets"; sha256sum -c --strict SHA256SUMS)
ife860_camera_qc10c_assets=$PWD/native-generated/uke-ife860-camera-qc10c-737
printf '%%s  %%s\n' 19b77fdfb642f99372076a329f2697b598d827b20e9ed4795d930d98ba38913b "%{SOURCE601}" | sha256sum -c --strict
tar -xJf "%{SOURCE601}" -C "$PWD/native-generated"
(cd "$ife860_camera_qc10c_assets"; sha256sum -c --strict SHA256SUMS)
profile_boost_assets=$PWD/native-generated/uke-profile-boost-737
printf '%%s  %%s
' 6599e3f137706025d0de98772a9d5ba8ae68c701737159fb1f13fac896e91aca "%{SOURCE602}" | sha256sum -c --strict
tar -xJf "%{SOURCE602}" -C "$PWD/native-generated"
(cd "$profile_boost_assets"; sha256sum -c --strict SHA256SUMS)
deadline_wrap_assets=$PWD/native-generated/uke-msm-deadline-wrap-737
printf '%%s  %%s\n' c5a330860a125b2956b0b3765ea558522c4d0b7f9212d43e157c1de1b1756d55 "%{SOURCE603}" | sha256sum -c --strict
tar -xJf "%{SOURCE603}" -C "$PWD/native-generated"
(cd "$deadline_wrap_assets"; sha256sum -c --strict SHA256SUMS)
saver_deadline_assets=$PWD/native-generated/uke-saver-deadline-policy-737
printf '%%s  %%s\n' 406bc0de79a6ceda95b676564725cffb966798cbff8f56f9bc8831843c3e074c "%{SOURCE604}" | sha256sum -c --strict
tar -xJf "%{SOURCE604}" -C "$PWD/native-generated"
(cd "$saver_deadline_assets"; sha256sum -c --strict SHA256SUMS)
nv12_vig_assets=$PWD/native-generated/uke-dpu-nv12-vig-737
printf '%%s  %%s\n' ee009a0e2cdce53ec0b7e857d9bbb6f645d94b2ef959399682c24bd2ff042904 "%{SOURCE605}" | sha256sum -c --strict
tar -xJf "%{SOURCE605}" -C "$PWD/native-generated"
(cd "$nv12_vig_assets"; sha256sum -c --strict SHA256SUMS)
stable_738_assets=$PWD/native-generated/uke-linux-738-rebase
printf '%%s  %%s\n' f3f9cb3d8d1b57e527f5e71fa6e6d1f3c5449a5aa448f786dde4741e9fd4c4d8 "%{SOURCE606}" | sha256sum -c --strict
tar -xJf "%{SOURCE606}" -C "$PWD/native-generated"
(cd "$stable_738_assets"; sha256sum -c --strict SHA256SUMS)
saver_idle_assets=$PWD/native-generated/uke-saver-deadline-idle-738
printf '%%s  %%s\n' 597ac751f1fdd00c8ba507fb7bbd2fbdf9eb0cdd69bff37297f0cdd8d256de98 "%{SOURCE607}" | sha256sum -c --strict
tar -xJf "%{SOURCE607}" -C "$PWD/native-generated"
(cd "$saver_idle_assets"; sha256sum -c --strict SHA256SUMS)
scanout_default_assets=$PWD/native-generated/uke-scanout-default-738
printf '%%s  %%s\n' b8090a0604b0b22d539a735968b1b03778e01d637281bca6775c8af7a2019ff0 "%{SOURCE608}" | sha256sum -c --strict
tar -xJf "%{SOURCE608}" -C "$PWD/native-generated"
(cd "$scanout_default_assets"; sha256sum -c --strict SHA256SUMS)
video_scanout_pins_assets=$PWD/native-generated/uke-video-scanout-pins-738
printf '%%s  %%s\n' '2720e561d27b23980c6f2fa3e71d3e1b5c77028d29bdd335bdf8b7694a4a8473' "%{SOURCE637}" | sha256sum -c --strict
tar -xJf "%{SOURCE637}" -C "$PWD/native-generated"
(cd "$video_scanout_pins_assets"; sha256sum -c --strict SHA256SUMS)
dp_hpd_stability_assets=$PWD/native-generated/uke-dp-hpd-stability-738
printf '%%s  %%s\n' 69f47f629c31245e2723a2e83dfc6a38d577fbfd0850bf8f28e87b5bd2057e68 "%{SOURCE639}" | sha256sum -c --strict
tar -xJf "%{SOURCE639}" -C "$PWD/native-generated"
(cd "$dp_hpd_stability_assets"; sha256sum -c --strict SHA256SUMS)
nt36532_retry_watchdog_assets=$PWD/native-generated/uke-nt36532-retry-watchdog-738
printf '%%s  %%s\n' c74ac0b00c3aae798c648990a2f886107d41542377db730e0b496c63be37adb6 "%{SOURCE640}" | sha256sum -c --strict
tar -xJf "%{SOURCE640}" -C "$PWD/native-generated"
(cd "$nt36532_retry_watchdog_assets"; sha256sum -c --strict SHA256SUMS)
typec_detach_assets=$PWD/native-generated/uke-typec-detach-738
printf '%%s  %%s\n' 65446f6218dcbcc3c8b2add08816a08e276e7f4c7aad73e4f3b062e1853521e0 "%{SOURCE641}" | sha256sum -c --strict
tar -xJf "%{SOURCE641}" -C "$PWD/native-generated"
(cd "$typec_detach_assets"; sha256sum -c --strict SHA256SUMS)
pal_assets=$PWD/native-generated/uke-pal-rust-738
echo 8694f612034570556b1a2be3d386d9a8e4e47621530b12db6a7c1ca9d295b064 "%{SOURCE648}" | sha256sum -c --strict
tar -xJf "%{SOURCE648}" -C "$PWD/native-generated"
mipps_assets=$PWD/native-generated/uke-mipps-738
echo edd39eeb2b3895c0bb549a60b3ed18d46efd4cada9ca77ff07ff88c00e06a246 "%{SOURCE649}" | sha256sum -c --strict
tar -xJf "%{SOURCE649}" -C "$PWD/native-generated"
axion_layer=$PWD/native-generated/uke-axion-memory-738
echo 197cf91bb1a01020b34822063acec0e250db856cbb62130a59814eeb5c40c477 "%{SOURCE647}" | sha256sum -c --strict
tar -xJf "%{SOURCE647}" -C "$PWD/native-generated"
bash "$axion_layer/stage.sh" "$unified_proof_assets" "$shared_senemos_producer"
bash "$oss_controller_assets/stage.sh" "$unified_proof_assets"
echo 8a10c778cb488609e6d912330f8e2a1e5baf23b858f17948265bcbc5e60d4611 "%{SOURCE650}" | sha256sum -c --strict
proof_hook=$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh
echo 64e45f06d9309e2e54d478303340c0ebe1782f0a60c7912232db656873f693ad "$proof_hook" | sha256sum -c --strict
git -C "$unified_proof_assets" apply --whitespace=error-all "%{SOURCE650}"
echo fea3a6c13f54bdae319c47c549a9560093fa3504817f4acbfd6687a88569728f "$proof_hook" | sha256sum -c --strict
panel_layer=$PWD/native-generated/uke-keyboard-panel-738
echo bc04924029dbdaf716865deb8597ef1ab46e8da52e7f78db519c10de6b45001b "%{SOURCE646}" | sha256sum -c --strict
tar -xJf "%{SOURCE646}" -C "$PWD/native-generated"
detach_layer=$PWD/native-generated/uke-detach-738
echo c09ae48da08c9cc1f1ade112ff90852328e0513e44fc634a8daeb47e8d9d2e31 "%{SOURCE645}" | sha256sum -c --strict
tar -xJf "%{SOURCE645}" -C "$PWD/native-generated"
speaker_vi_assets=$PWD/native-generated/uke-speaker-vi-738
printf '%%s  %%s\n' 68a5c95ea168938da5d096de0f54c876e7e1d5e77b2c38e70897efbb472b49c2 "%{SOURCE642}" | sha256sum -c --strict
tar -xJf "%{SOURCE642}" -C "$PWD/native-generated"
(cd "$speaker_vi_assets"; sha256sum -c --strict SHA256SUMS)
video_scanout_assets=$PWD/native-generated/uke-o82-video-scanout-738
printf '%%s  %%s\n' eea42d9ca1d5cfa3ee618a12b008811cddd91b84b2dc91d451f9a6fc94fda952 "%{SOURCE609}" | sha256sum -c --strict
tar -xJf "%{SOURCE609}" -C "$PWD/native-generated"
(cd "$video_scanout_assets"; sha256sum -c --strict SHA256SUMS)
display_commit_assets=$PWD/native-generated/uke-display-commit-738
printf '%%s  %%s\n' f200dca2530f8ce4852da401ebe09eabb8d168cc318365ffc1c97e5a13fea5d3 "%{SOURCE610}" | sha256sum -c --strict
tar -xJf "%{SOURCE610}" -C "$PWD/native-generated"
(cd "$display_commit_assets"; sha256sum -c --strict SHA256SUMS)
camera_led_assets=$PWD/native-generated/uke-camera-led-738
printf '%%s  %%s\n' e0986d81c625c6df894a6d408477dccf1b4f2ba3ee2f9c47ba81c78f8139d41d "%{SOURCE611}" | sha256sum -c --strict
tar -xJf "%{SOURCE611}" -C "$PWD/native-generated"
(cd "$camera_led_assets"; sha256sum -c --strict SHA256SUMS)
camera_interval_assets=$PWD/native-generated/uke-camera-frame-interval-738
printf '%%s  %%s\n' d1536a0b0766191bf1a6f3cd8a3c0c61d068c9164e6d51b02204525e5b2bab78 "%{SOURCE618}" | sha256sum -c --strict
tar -xJf "%{SOURCE618}" -C "$PWD/native-generated"
camera_antibanding_assets=$PWD/native-generated/uke-camera-antibanding-738
printf '%%s  %%s\n' '2c92a2e628119e8170bcde27dae491dee9b72a51567d697f92a15696534a84ef' "%{SOURCE624}" | sha256sum --check --strict
tar -xJf "%{SOURCE624}" -C "$PWD/native-generated"
display_touch_recovery=$PWD/native-generated/uke-display-touch-recovery-738
printf '%%s  %%s\n' 5f1c4f12214b91a50c9b9c6934b898550f11141b0575b5d1e59cb2a5ceef05e1 "%{SOURCE619}" | sha256sum -c --strict
mkdir "$display_touch_recovery"
tar -xJf "%{SOURCE619}" -C "$display_touch_recovery"
cpucp_log_assets=$PWD/native-generated/uke-cpucp-log-738
printf '%%s  %%s\n' 686b41f76d09066574f42acdc96566ee7b39c4ba0d7985dbc38f84d14b64644b "%{SOURCE620}" | sha256sum -c --strict
tar -xJf "%{SOURCE620}" -C "$PWD/native-generated"
(cd "$cpucp_log_assets"; sha256sum -c --strict SHA256SUMS)
dual_display_peak=$PWD/native-generated/uke-dual-display-peak-738
printf '%%s  %%s\n' 81acd48946e750a1df12db52e4904252a1681421ce7bda870fa917277398384d "%{SOURCE621}" | sha256sum -c --strict
tar -xJf "%{SOURCE621}" -C "$PWD/native-generated"
(cd "$dual_display_peak"; sha256sum -c --strict SHA256SUMS)
uke_test_module_cert_build=()
%if "%{krel}" == "%{version}-%{normal_rpm_release}-unstable"
uke_test_module_cert=$PWD/native-generated/uke-test-module-cert-737
printf '%%s  %%s\n' 5d9bf99d0aa38c500e97ca14b81397821b69415e86f025b46b78d3d4d31885e2 "%{SOURCE613}" | sha256sum -c --strict
tar -xJf "%{SOURCE613}" -C "$PWD/native-generated"
uke_test_module_cert_build=(bash "$uke_test_module_cert/build-with-layer.sh" "$PWD" "$uke_test_module_cert")
%endif
uke_pogo_hid_assets=$PWD/native-generated/uke-pogo-attachment-hid
echo c27346fc651ffbbb27c23a7c6b3e46450ef8f8546c484d00ac0014da38a50fb0 "%{SOURCE615}" | sha256sum -c --strict
mkdir "$uke_pogo_hid_assets"
tar -xJf "%{SOURCE615}" -C "$uke_pogo_hid_assets"
uke_devel_assets=$PWD/native-generated/uke-kernel-devel
printf '%%s  %%s\n' dec5de206879293f9fdd99fe511694c5586fe5ef0cd0638d057b692b97effbfc "%{SOURCE614}" | sha256sum -c --strict
tar -xJf "%{SOURCE614}" -C "$PWD/native-generated"
ife860_crop_position_assets=$PWD/native-generated/uke-ife860-crop-position-738
printf '%%s  %%s\n' '794b887025539544293b27049764a07ec605e0a9ed174f4d71a1437297a7b079' "%{SOURCE626}" | sha256sum --check --strict
tar -xJf "%{SOURCE626}" -C "$PWD/native-generated"
bash -n boot-recipe/src/boot/build-payload.sh
qup_dfs_assets=$PWD/native-generated/uke-qup-dfs-737
printf '%%s  %%s\n' "%{uke_qup_dfs_737_sha256}" "%{SOURCE570}" | sha256sum -c --strict
mkdir "$qup_dfs_assets"
tar -xJf "%{SOURCE570}" -C "$qup_dfs_assets"
saver_graphics_assets=$PWD/native-generated/uke-saver-graphics-headroom-737
printf '%%s  %%s\n' 12d7e862218aa6138daadaef2ba88f843f6f9bae4875041ed4b8ab8bf8ca802f "%{SOURCE590}" | sha256sum -c --strict
tar -xJf "%{SOURCE590}" -C "$PWD/native-generated"
with_front_eeprom_delay=$PWD/native-generated/with-front-eeprom-delay.sh
cat > "$with_front_eeprom_delay" <<'UKE_FRONT_EEPROM_DELAY_WRAPPER'
#!/usr/bin/bash
# The signed historical camera source keeps its original EEPROM helper.
# Use the fitted delay only during the real Image build and its own validation.
set -Eeuo pipefail
[[ $# -ge 3 ]]
layer=$(realpath -e "$2")
cd -- "$1"
shift 2
printf '%%s  %%s\n' 2f5b1160b64a04473b30f65fefae340e99d10aee7f2b03c95929a52b716e4d2d "$layer" | sha256sum -c --strict
verify_parent() {
sha256sum -c --strict <<'UKE_EEPROM_DELAY_PREIMAGE' || return
8a27f3040ecb6da283415922558d07cd32ff974ddfab03feabcd0cfe5a5cad14  Documentation/devicetree/bindings/eeprom/at24.yaml
10b44a09cc85c68104e6bfbb1ef60712f8361cc501c3a6b4e8aa60686cb9714d  drivers/nvmem/at24.c
da0a8c3c1dfff9741dd599d5e3b3070ec1d048d4c880c056024be4eb78bdc0dd  native-profile/src/camera/eeprom/at24-vcc-readonly.h
8d975c344b18011cbf4b4e670292a08c46b4f91be1a6e2a76d4990f354ad72cb  native-profile/src/camera/eeprom/uke-front-eeprom-dt.h
85a3a927bd4573106c9c9c7e062735fcba4ed306917ced03b2d1b5992dfa2387  native-profile/tests/fixtures/at24-vcc-readonly-check.c
bb0051a50097f274725327775c764e750858a8b05527d58d037f0af0a00a2886  native-profile/tests/fixtures/front-eeprom-fdt-check.c
UKE_EEPROM_DELAY_PREIMAGE
    cmp native-profile/src/camera/eeprom/uke-front-eeprom-dt.h native-profile/src/boot/uke-front-eeprom-dt.h || return
    cmp native-profile/src/camera/eeprom/uke-front-eeprom-dt.h arch/arm64/kernel/uke-front-eeprom-dt.h || return
    cmp native-profile/src/camera/eeprom/at24-vcc-readonly.h drivers/nvmem/at24-vcc-readonly.h
}
copy_headers() {
    install -m644 native-profile/src/camera/eeprom/uke-front-eeprom-dt.h native-profile/src/boot/uke-front-eeprom-dt.h &&
    install -m644 native-profile/src/camera/eeprom/uke-front-eeprom-dt.h arch/arm64/kernel/uke-front-eeprom-dt.h &&
    install -m644 native-profile/src/camera/eeprom/at24-vcc-readonly.h drivers/nvmem/at24-vcc-readonly.h
}
restore_parent() {
    local status=$?
    trap - EXIT
    if ! git apply --reverse --check --whitespace=error "$layer" ||
       ! git apply --reverse --whitespace=error "$layer" ||
       ! copy_headers || ! verify_parent; then
        printf 'Unable to restore historical camera source after EEPROM delay\n' >&2
        exit 78
    fi
    exit "$status"
}
verify_parent
git apply --check --whitespace=error "$layer"
git apply --whitespace=error "$layer"
trap restore_parent EXIT
sha256sum -c --strict <<'UKE_EEPROM_DELAY_POSTIMAGE'
84e00a4777040c6cf7bbefd7639289767c7e3e772764e6d9ab25ecaa213c3294  Documentation/devicetree/bindings/eeprom/at24.yaml
6a1e07a503c7413f6187045a0f64cfd020ed0e37877fbac55f00f3b8fafd47d4  drivers/nvmem/at24.c
a34dd6c8d627deff5635d9ddb9f2181c3bad6e7fee62ab718ac69d4189b8cffe  native-profile/src/camera/eeprom/at24-vcc-readonly.h
883d3ad1ba98812bc4b905523c84f52bc4f89a5af6b90d440c2d40e3885525a8  native-profile/src/camera/eeprom/uke-front-eeprom-dt.h
4b1a331b7521ad898c6927804dd03bd34c640bbc432a1bc7dc29ea41d87a8c74  native-profile/tests/fixtures/at24-vcc-readonly-check.c
2d2b9c0b878953a49229e7e28abdc101349aef9a2a3ad7a2c48d153dabf82551  native-profile/tests/fixtures/front-eeprom-fdt-check.c
UKE_EEPROM_DELAY_POSTIMAGE
copy_headers
    cmp native-profile/src/camera/eeprom/uke-front-eeprom-dt.h native-profile/src/boot/uke-front-eeprom-dt.h
    cmp native-profile/src/camera/eeprom/uke-front-eeprom-dt.h arch/arm64/kernel/uke-front-eeprom-dt.h
    cmp native-profile/src/camera/eeprom/at24-vcc-readonly.h drivers/nvmem/at24-vcc-readonly.h
"$@"
UKE_FRONT_EEPROM_DELAY_WRAPPER
ssc_direct_wait_assets=$PWD/native-generated/ssc-direct-wait-assets
printf '%s  %s\n' bbd841fc268aec6a04c0efbc5f1999964ac236f37b2774be22bca54e178a618f %{SOURCE579} | sha256sum -c --strict --quiet -
mkdir "$ssc_direct_wait_assets"
tar -xJf %{SOURCE579} -C "$ssc_direct_wait_assets"
ssc_direct_wait_assets=$ssc_direct_wait_assets/uke-ssc-direct-wait-737
ssc_waveform_assets=$PWD/native-generated/ssc-waveform-assets
printf '%s  %s\n' 8728b84ca59b1a5fce838ba625ca1fd060c3d6dfe3dfa9185f3e97e916fb056d %{SOURCE592} | sha256sum -c --strict --quiet -
mkdir "$ssc_waveform_assets"
tar -xJf %{SOURCE592} -C "$ssc_waveform_assets"
ssc_waveform_assets=$ssc_waveform_assets/uke-sip1328-waveform-737
ssc_gyro_rate_assets=$PWD/native-generated/uke-ssc-gyro-rates-738
printf '%%s  %%s\n' 'bf566ee020156dcb989a6e54fc9326a8887b84a8d68ea54e1fb10feed1a9f4ad' "%{SOURCE625}" | sha256sum --check --strict
tar -xJf "%{SOURCE625}" -C "$PWD/native-generated"
o82_balance_assets=$PWD/native-generated/uke-o82-white-balance-738
printf '%%s  %%s\n' 'd590a9532141dcd5dd0bac50264f1b63ff9cbd3d4dbc9838cdd04ac695e18441' "%{SOURCE635}" | sha256sum --check --strict
mkdir "$o82_balance_assets"
tar -xJf "%{SOURCE635}" -C "$o82_balance_assets"
o82_private_balance_assets=$PWD/native-generated/uke-o82-private-balance-738
printf '%%s  %%s\n' '4737b120c68bc38eb7aae7c90043ccfa43b437368bca87c6c8b9bc0de1482ba6' "%{SOURCE636}" | sha256sum --check --strict
mkdir "$o82_private_balance_assets"
tar -xJf "%{SOURCE636}" -C "$o82_private_balance_assets"
ssc_gravity_capture=$PWD/native-generated/uke-ssc-gravity-capture-738
printf '%%s  %%s\n' '4adb41882e6c77731544f637dc1888e0863f808770d0112df74d49bf036d3f18' "%{SOURCE634}" | sha256sum --check --strict
tar -xJf "%{SOURCE634}" -C "$PWD/native-generated"
iris_live_layer_assets=$PWD/native-generated/uke-iris-live-layer-count-738
printf '%%s  %%s\n' '6ff3fff51298983b2ab9c1843f4f30a6260df90bfd251f7bab06b33e26512cf9' "%{SOURCE622}" | sha256sum -c --strict
mkdir "$iris_live_layer_assets"
tar -xJf "%{SOURCE622}" -C "$iris_live_layer_assets"
iris_ddr_continuity_assets=$PWD/native-generated/uke-iris-ddr-continuity-738
mkdir "$iris_ddr_continuity_assets"
printf '%%s  %%s\n' 'ba4ce469963520f0d731e3a5b2164fe01b494d0df2cfde496155256700adddd5' "%{SOURCE638}" | sha256sum -c --strict
tar -xJf "%{SOURCE638}" -C "$PWD/native-generated"
iris_qc10c_assets=$PWD/native-generated/uke-iris-qc10c-import-738
printf '%%s  %%s\n' 'dff567432d84401b355957a4dc7682afb4d4320aefedd7702343e035488ec5dc' "%{SOURCE623}" | sha256sum --check --strict
mkdir "$iris_qc10c_assets"
tar -xJf "%{SOURCE623}" -C "$iris_qc10c_assets"
camera_auto_flicker=$PWD/native-generated/uke-camera-automatic-flicker-738
printf '%%s  %%s\n' '1615956825866f1a73241d1ed2c75364c7c96aabda59148a5bd02cb3913dee23' "%{SOURCE627}" | sha256sum --check --strict
tar -xJf "%{SOURCE627}" -C "$PWD/native-generated"
audio_stereo_backend=$PWD/native-generated/uke-audioreach-compressed-stereo-738
printf '%%s  %%s\n' '24813b6ebc66a55e2abbf312a37fa881583a6efd33d5f031da577209e75b5938' "%{SOURCE628}" | sha256sum --check --strict
tar -xJf "%{SOURCE628}" -C "$PWD/native-generated"
audio_compressed_map=$PWD/native-generated/uke-audioreach-compressed-map-738
printf '%%s  %%s\n' '7d25b24273d7000bfb710f550470491c5d886adc951c8942ead20465004cf0c8' "%{SOURCE629}" | sha256sum --check --strict
tar -xJf "%{SOURCE629}" -C "$PWD/native-generated"
bash "$runtime_736_assets/build-with-runtime-layer.sh" "$PWD" %{_uke_out} "$runtime_736_assets" %{SOURCE0} %{SOURCE485} \
    bash "$candidate_assets/build-with-73629.sh" "$PWD" %{_uke_out} "$candidate_assets" \
        bash "$candidate_73630/build-with-73630.sh" "$PWD" %{_uke_out} "$candidate_73630" \
        bash "$dock_followup/build-with-dock-followups.sh" "$PWD" "$dock_followup" \
        bash "$typec_detach_assets/with-typec-detach.sh" "$PWD" "$typec_detach_assets" \
        bash "$late_followups/build-with-five-followups.sh" "$PWD" "$late_followups" \
        bash "$camera_discovery/camera-discovery.sh" run "$PWD" %{_uke_out} \
        bash "$camera_streams/camera-streams.sh" run "$PWD" %{_uke_out} \
        bash "$camera_calibration/camera-calibration.sh" run "$PWD" %{_uke_out} \
        bash "$camera_media_model/camera-media-model.sh" run "$PWD" %{_uke_out} \
        bash "$camera_independent/camera-independent-streams.sh" run "$PWD" %{_uke_out} \
        bash "$camera_crm_ack/camera-crm-ack.sh" run "$PWD" %{_uke_out} \
        bash "$camera_cci_cpas/camera-cci-cpas.sh" run "$PWD" %{_uke_out} \
        bash "$camera_cpas_fabric/camera-cpas-fabric.sh" run "$PWD" %{_uke_out} \
        bash "$camera_crm_timeout/camera-crm-timeout.sh" run "$PWD" %{_uke_out} \
        bash "$ufs_mcq/build-with-ufs-mcq.sh" "$PWD" "$ufs_mcq" \
        bash "$offline_switch_root/with-offline-switch-root.sh" "$PWD/boot-recipe" "$offline_switch_root" \
        bash "$wake_reliability/build-with-wake-reliability.sh" "$PWD" %{_uke_out} \
        bash "$o82_live_ambient/build-with-o82-live-ambient.sh" "$PWD" %{_uke_out} \
        bash "$gem_folio_assets/build-with-uke-gem-folio-policy.sh" "$PWD" %{_uke_out} \
        bash "$runtime_maintenance/with-runtime-maintenance.sh" "$PWD" %{_uke_out} \
        bash "$journal_assets/build-with-journal-fixes.sh" "$PWD" \
        bash "$kms_open_assets/with-kms-open.sh" "$PWD" \
        bash "$nfc_queue_assets/with-fm19511-workqueue.sh" "$PWD" \
        bash "$mic_read_assets/with-mic-read-start.sh" "$PWD" \
        bash "$cliffs_rgb/with-cliffs-rgb.sh" "$PWD" %{_uke_out} \
        bash "$wlan_ppdu/build-with-journal-fixes.sh" "$PWD" --ppdu-only \
        bash "$touch_motion/with-touch-motion.sh" "$PWD" %{_uke_out} \
        bash "$charge_pair_assets/build-with-charge-threshold-pair.sh" "$PWD" \
        bash "$charge_single_request/build-with-charge-threshold-pair.sh" "$PWD" \
        bash "$msm_lifetime_assets/build-with-retention.sh" "$PWD" %{_uke_out} \
        bash "$panel_wake_assets/build-with-layer.sh" "$PWD" "$panel_wake_assets" \
        bash "$wifi_direct_assets/build-with-layer.sh" "$PWD" "$wifi_direct_assets" \
        bash "$stable_737_assets/with-stable-source-rebase.sh" "$PWD" "$stable_737_assets" "%{_uke_out}/linux-7.3.7-rebase.tsv" \
        bash "$gpt_warning_assets/with-gpt-device-warnings.sh" "$PWD" "$gpt_warning_assets" \
        bash "$gpt_backup_assets/with-gpt-matched-backup.sh" "$PWD" "$gpt_backup_assets" \
        bash "$manual_pair_assets/with-manual-pair.sh" "$PWD" "$manual_pair_assets" \
        bash "$pump_observation_assets/with-charge-pump-observation.sh" "$PWD" "$pump_observation_assets" \
        bash "$charge_night_assets/with-charge-night-and-pump-meters.sh" "$PWD" "$charge_night_assets" \
        bash "$focus_pen_dock_assets/with-focus-pen-dock-preview.sh" "$PWD" "$focus_pen_dock_assets" \
        bash "$mifc_observation_assets/with-uke-mifc-observation.sh" "$PWD" "$mifc_observation_assets" \
        bash "$wired_checkpoint_assets/build-with-layer.sh" "$PWD" "$wired_checkpoint_assets" \
        bash "$manual_pair_temperature_assets/with-manual-pair-temperature.sh" "$PWD" "$manual_pair_temperature_assets" "$manual_pair_assets" \
        bash "$charge_settings_cadence_assets/with-settings-control-cadence.sh" "$PWD" \
        bash "$charge_glink_enqueue_assets/with-charge-glink-enqueue-and-usb-ready.sh" "$PWD" \
        bash "$mifc_authenticator_assets/with-uke-mifc-authenticator.sh" "$PWD" -- \
        bash "$mifc_peer_assets/build-with-peer-log.sh" "$PWD" -- \
        bash "$iris_au_slice_assets/with-iris-au-slices.sh" "$PWD" \
        bash "$camera_pr_assets/clk/uke-camcc-pll0-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/clk/uke-camcc-pll0-736" \
        bash "$camera_pr_assets/regulator/uke-rear-camera-rails-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/regulator/uke-rear-camera-rails-736" \
        bash "$camera_pr_assets/media/uke-camera-sync-state-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/media/uke-camera-sync-state-736" \
        bash "$camera_pr_assets/media/uke-ov08d10-gain-limit-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/media/uke-ov08d10-gain-limit-736" \
        bash "$camera_pr_assets/media/uke-ov13b10-crop-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/media/uke-ov13b10-crop-736" \
        bash "$camera_pr_assets/media/uke-ov13b10-flip-737/build-with-layer.sh" "$PWD" "$camera_pr_assets/media/uke-ov13b10-flip-737" \
        bash "$camera_pr_assets/media/uke-camera-rotation-736/build-with-layer.sh" "$PWD" "$camera_pr_assets/media/uke-camera-rotation-736" \
        bash "$camera_route_assets/build-with-layer.sh" "$PWD" "$camera_route_assets" \
        bash "$camera_flash_cleanup_assets/build-with-layer.sh" "$PWD" "$camera_flash_cleanup_assets" \
        bash "$camera_flash_assets/build-with-layer.sh" "$PWD" "$camera_flash_assets" \
        bash "$camera_flash_order_assets/build-with-layer.sh" "$PWD" "$camera_flash_order_assets" \
        bash "$camera_nvmem_assets/build-with-layer.sh" "$PWD" "$camera_nvmem_assets" \
        bash "$camera_lens_assets/build-with-layer.sh" "$PWD" "$camera_lens_assets" \
        bash "$camera_flash_devnode_assets/build-with-layer.sh" "$PWD" "$camera_flash_devnode_assets" \
        bash "$camera_front_window/build-with-layer.sh" "$PWD" "$camera_front_window" \
        bash "$camera_front_controls/build-with-layer.sh" "$PWD" "$camera_front_controls" \
        bash "$camera_front_followup/build-with-layer.sh" "$PWD" "$camera_front_followup" \
        bash "$camera_rear_window/build-with-layer.sh" "$PWD" "$camera_rear_window" \
        bash "$camera_raw_stride/build-with-layer.sh" "$PWD" "$camera_raw_stride" \
        bash "$camera_rear_binned/build-with-layer.sh" "$PWD" "$camera_rear_binned" \
        bash "$camera_rear_digital_unity/build-with-layer.sh" "$PWD" "$camera_rear_digital_unity" \
        bash "$camera_isp_cells/build-with-layer.sh" "$PWD" "$camera_isp_cells" \
        bash "$camera_ife860/build-with-layer.sh" "$PWD" "$camera_ife860" \
        bash "$camera_ife860_updates/build-with-layer.sh" "$PWD" "$camera_ife860_updates" \
        bash "$camera_ife860_clock/build-with-layer.sh" "$PWD" "$camera_ife860_clock" \
        bash "$camera_ife860_crop/build-with-layer.sh" "$PWD" "$camera_ife860_crop" \
        bash "$camera_ife860_wb_unity/build-with-layer.sh" "$PWD" "$camera_ife860_wb_unity" \
        bash "$camera_ife860_awb/build-with-layer.sh" "$PWD" "$camera_ife860_awb" \
        bash "$camera_ife860_awb_order/build-with-layer.sh" "$PWD" "$camera_ife860_awb_order" \
        bash "$camera_camss_ports/build-with-layer.sh" "$PWD" "$camera_camss_ports" \
        bash "$camera_camss_line_map/build-with-layer.sh" "$PWD" "$camera_camss_line_map" \
        bash "$camera_awb_reopen/build-with-layer.sh" "$PWD" "$camera_awb_reopen" \
        bash "$camera_wb_startup/build-with-layer.sh" "$PWD" "$camera_wb_startup" \
        bash "$camera_ipp_timing_assets/build-with-layer.sh" "$PWD" "$camera_ipp_timing_assets" \
        bash "$camera_rt_cdm_assets/build-with-layer.sh" "$PWD" "$camera_rt_cdm_assets" \
        bash "$cliffs_background_assets/packaging/native/build-with-cliffs-background-color.sh" "$PWD" %{_uke_out} \
            "$cliffs_background_assets/patches/display/0135-drm-msm-dpu-cliffs-crtc-background.patch" \
        bash "$camera_flash_assets/with-flash-config.sh" "$PWD" "$camera_flash_assets" \
        bash "$mifc_peer_assets/with-boot-config.sh" "$PWD" -- \
        bash "$with_front_eeprom_delay" "$PWD" %{SOURCE568} \
        bash "$qup_dfs_assets/build-with-layer.sh" "$PWD" "$qup_dfs_assets" \
        bash -euc 'bash "$1/check-dfs.sh" "$PWD"; shift; exec "$@"' qup-dfs "$qup_dfs_assets" \
        bash "$ssc_direct_wait_assets/with-ssc-direct-wait.sh" "$PWD" \
        bash "$ssc_waveform_assets/build-with-layer.sh" "$PWD" "$ssc_waveform_assets" \
        bash "$ssc_gyro_rate_assets/build-with-layer.sh" "$PWD" "$ssc_gyro_rate_assets" \
        bash "$saver_graphics_assets/build-with-saver-graphics-headroom.sh" "$PWD" %{_uke_out} \
        bash "$mifc_authenticator_assets/with-uke-mifc-config-check.sh" "$PWD" -- \
        bash "$coresight_cpu_assets/with-coresight-cpu.sh" "$PWD" \
        bash "$wcn6750_beacon_assets/with-wcn6750-beacon.sh" "$PWD" \
        bash "$cpucp_ddr_assets/with-cpucp-adaptive-ddr.sh" "$PWD" \
        bash "$gem_wcn_defaults_assets/with-defaults.sh" "$PWD" \
        bash "$gem_wc_assets/with-gem-wc.sh" "$PWD" \
        bash "$wlan_pno_assets/with-pno.sh" "$PWD" \
        bash "$fastrpc_ready_assets/with-ready.sh" "$PWD" \
        bash "$camss_sf_icc_assets/build-with-layer.sh" "$PWD" "$camss_sf_icc_assets" \
        bash "$ubwc_formats_assets/build-with-layer.sh" "$PWD" "$ubwc_formats_assets" \
        bash "$ife860_camera_ubwc_assets/build-with-layer.sh" "$PWD" "$ife860_camera_ubwc_assets" \
        bash "$ife860_camera_qc10c_assets/build-with-layer.sh" "$PWD" "$ife860_camera_qc10c_assets" \
        bash "$profile_boost_assets/build-with-profile-boost.sh" "$PWD" %{_uke_out} "$profile_boost_assets" \
        bash "$deadline_wrap_assets/build-with-deadline-wrap.sh" "$PWD" "$deadline_wrap_assets" \
        bash "$saver_deadline_assets/build-with-saver-deadline-policy.sh" "$PWD" %{_uke_out} "$saver_deadline_assets" \
        bash "$nv12_vig_assets/build-with-nv12-vig.sh" "$PWD" "$nv12_vig_assets" \
        bash "$stable_738_assets/with-stable-source-rebase.sh" "$PWD" "$stable_738_assets" "%{_uke_out}/linux-7.3.8-rebase.tsv" \
        bash "$dp_hpd_stability_assets/with-hpd-probe.sh" "$PWD" "$dp_hpd_stability_assets" \
        bash "$saver_idle_assets/build-with-deadline-policy.sh" "$PWD" "$saver_idle_assets" \
        bash "$scanout_default_assets/build-with-scanout-default.sh" "$PWD" "$scanout_default_assets" "$msm_lifetime_assets" \
        bash "$video_scanout_pins_assets/build-with-video-scanout-pins.sh" "$PWD" "$video_scanout_pins_assets" \
        bash "$video_scanout_assets/build-with-video-scanout.sh" "$PWD" "$video_scanout_assets" \
        bash "$display_commit_assets/build-with-display-workqueue.sh" "$PWD" "$display_commit_assets" \
        bash "$camera_led_assets/build-with-camera-led.sh" "$PWD" "$camera_led_assets" \
        bash "$battmgr_recovery_assets/build-with-layer.sh" "$PWD" "$battmgr_recovery_assets" \
        bash "$battmgr_threshold_uevent_assets/build-with-layer.sh" "$PWD" "$battmgr_threshold_uevent_assets" \
        bash "$uke_pogo_hid_assets/build-with-layer.sh" "$PWD" "$uke_pogo_hid_assets" \
        bash "$ife860_crop_position_assets/build-with-layer.sh" "$PWD" "$ife860_crop_position_assets" \
        bash "$camera_interval_assets/build-with-layer.sh" "$PWD" "$camera_interval_assets" \
        bash "$camera_antibanding_assets/build-with-layer.sh" "$PWD" "$camera_antibanding_assets" \
        bash "$display_touch_recovery/build-with-layer.sh" "$PWD" "$display_touch_recovery" \
        bash "$nt36532_retry_watchdog_assets/with-touch-watchdog.sh" "$PWD" "$nt36532_retry_watchdog_assets" \
        bash "$cpucp_log_assets/build-with-cpucp-log.sh" "$PWD" "$cpucp_log_assets" \
        bash "$dual_display_peak/build-with-peak.sh" "$PWD" "$dual_display_peak" \
        bash "$iris_live_layer_assets/with-iris-live-layers.sh" "$PWD" \
        bash "$iris_ddr_continuity_assets/with-iris-ddr-continuity.sh" "$PWD" \
        bash "$iris_qc10c_assets/with-qc10c-import.sh" "$PWD" \
        bash "$camera_auto_flicker/build-flicker-kernel-layer.sh" "$PWD" "$camera_auto_flicker" boot-recipe/src/boot/build-payload.sh \
        bash "$ssc_gravity_capture/with-ssc-gravity-capture.sh" "$PWD" "$ssc_gravity_capture" "$ssc_gyro_rate_assets/tests" \
        bash "$audio_stereo_backend/with-stereo-backend.sh" "$PWD" "$audio_stereo_backend" \
        bash "$audio_compressed_map/with-compressed-map.sh" "$PWD" "$audio_compressed_map" \
        bash "$o82_balance_assets/build-with-o82-white-balance.sh" "$PWD" %{_uke_out} \
        bash "$o82_private_balance_assets/with-o82-private-balance.sh" "$PWD" %{_uke_out} \
        bash "$speaker_vi_assets/with-speaker-vi.sh" "$PWD" "$speaker_vi_assets" \
        bash "$detach_layer/with-detach.sh" "$PWD" "$detach_layer" \
        bash "$panel_layer/with-panel.sh" "$PWD" "$panel_layer" \
        bash "$compressed_geometry_assets/with-wire.sh" "$PWD" \
        bash "$pal_assets/with-pal.sh" "$PWD" "$pal_assets" --copr \
        bash "$mipps_assets/with-mipps.sh" "$PWD" --copr \
        bash "$face_vault_assets/with-vault.sh" "$PWD" \
        bash "$hwkm_luks_assets/driver/with-hwkm-luks.sh" "$PWD" \
        bash "$stable_739_assets/with-source.sh" "$PWD" --proof "$unified_proof_assets" \
        bash "$oss_runtime_assets/with-runtime.sh" "$PWD" \
        bash "$stable_739_assets/with-source.sh" "$PWD" --floor \
        bash -ec 'axion_layer=$1; cd -- "$2"; shift 2; bash "$axion_layer/tests.sh" "$PWD"; exec "$@"' uke-axion-checks "$axion_layer" "$PWD" \
        bash "$axion_layer/with-axion.sh" "$PWD" \
        bash "%{SOURCE659}" "%{SOURCE658}" \
        bash "$PWD/native-generated/layer/apply.sh" \
        bash "$PWD/native-generated/uke-740/build-with-devel.sh" "$PWD" %{_uke_out} '%{krel}' %{_uke_devel} \
        "${uke_test_module_cert_build[@]}" \
        env UKE_CAMSS_MANAGER_REFERENCE=1 UKE_EXPORT_PROVISIONING_PROFILES=1 UKE_SHARED_ANDROID_BUILD_SOURCE="$shared_senemos_producer" UKE_SHARED_ANDROID_BUILD_INPUT="$shared_axion_inputs" UKE_SHARED_ANDROID_VBMETA_SHA256=c6087a6faf9485577cca422b86317117bb7c51783149c0dbe936e5fab20287a0 bash "$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh" boot-recipe/src/boot/build-payload.sh "$PWD" %{_uke_out} %{uke_boot_userspace}/base '%{krel}' "$jobs" fs19xx-vi-diagnostic
printf 'UKE_BUILD_STAGE through_link elapsed_s=%%d\n' "$((SECONDS-uke_build_start))"
bash "$unified_proof_assets/boot/image/prepare-android-device-mapper.sh" --verify "%{_uke_out}/.config"
test -s "%{_uke_out}/fs/crypto/keyring.o"
test -s "%{_uke_out}/mm/damon/reclaim.o"
test -s "%{_uke_out}/mm/damon/lru_sort.o"
bash "$pal_assets/check-linked.sh" "%{_uke_out}"
bash "$mipps_assets/check-linked.sh" "%{_uke_out}"
grep -Fxq CONFIG_CRYPTO_LIB_AES_GCM=y "%{_uke_out}/.config"
grep -Fxq CONFIG_SCSI_UFS_CRYPTO=y "%{_uke_out}/.config"
llvm-nm --defined-only "%{_uke_out}/drivers/soc/qcom/uke-face-vault.o" | grep -w face_ioctl
grep -w face_ioctl "%{_uke_out}/System.map"
grep -w uke_luks_ioctl "%{_uke_out}/System.map"
llvm-nm -u "%{_uke_out}/drivers/soc/qcom/uke-hwkm-luks.o" | grep -w blk_crypto_derive_sw_secret
grep -aFq "EVA HFI event" "%{_uke_out}/drivers/media/platform/qcom/sm7675-eva.ko"
grep -aFq "parmtype=uke_ss_link_pm:bool" "%{_uke_out}/drivers/usb/dwc3/dwc3.ko"
llvm-nm --defined-only "%{_uke_out}/sound/soc/qcom/qdsp6/q6apm-dai.o" | grep -w q6apm_compr_drain_work
llvm-nm --undefined-only "%{_uke_out}/drivers/media/platform/qcom/iris/iris_vb2.o" | grep -w v4l2_m2m_buf_remove_by_buf
llvm-nm --defined-only "%{_uke_out}/drivers/media/platform/qcom/iris/iris_venc.o" | grep -w iris_venc_raw_geometry
grep -Fxq CONFIG_HID_XIAOMI=y "%{_uke_out}/.config"
llvm-nm --defined-only "%{_uke_out}/drivers/hid/hid-xiaomi.o" | grep -w xiaomi_focus_event
llvm-nm --defined-only "%{_uke_out}/drivers/power/supply/qcom_battmgr.o" | grep -w uke_oem_charge_pump_snapshot_show
llvm-nm --defined-only "%{_uke_out}/drivers/power/supply/qcom_battmgr.o" | grep -w uke_oem_fg1_snapshot_show
bash "$camera_auto_flicker/check-flicker-kernel-module.sh" "%{_uke_out}" "%{krel}"
bash "$audio_stereo_backend/check-linked.sh" "%{_uke_out}" "%{krel}"
bash "$audio_compressed_map/check-linked.sh" "%{_uke_out}" "%{krel}"
llvm-nm --defined-only "%{_uke_out}/drivers/media/platform/qcom/camss/camss-vfe-880-pp.o" | grep -w vfe_880_set_crop_position
printf '%%s  %%s\n' '6cc67ef31181ec45b54260f30467ab5e11bd2c9a2a5ca80cb271d46c2b529b58' "%{_uke_devel}/include/uapi/linux/qcom-camss-config.h" | sha256sum --check --strict
for sensor in ov08d10 ov13b10; do
    for op in enum get set; do
        llvm-nm --defined-only "%{_uke_out}/drivers/media/i2c/$sensor.o" | grep -w "${sensor}_${op}_frame_interval"
    done
done
modinfo -F parmtype "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -Fx 'uke_o82_video_scanout:bool'
modinfo -F parmtype "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -Fx 'uke_display_commit_highpri:bool'
grep -aqF 'checksum_recovered=' "%{_uke_out}/drivers/input/touchscreen/nt36532-uke/nt36532-uke-touch.ko"
grep -Fx 'CONFIG_QCOM_CPUCP_MBOX=m' %{_uke_out}/.config
grep -Fx 'CONFIG_TRACING=y' %{_uke_out}/.config
cpucp_log_module=%{_uke_out}/drivers/soc/qcom/uke-cpucp-log.ko
llvm-readelf -h "$cpucp_log_module" | grep -E 'Machine:.*AArch64'
llvm-nm --defined-only "$cpucp_log_module" | grep -E ' [dD] __tracepoint_uke_cpucp_log_chunk$'
modinfo -F alias "$cpucp_log_module" | grep -F 'Cqcom,cpucp-log'
module_rel=kernel/drivers/soc/qcom/uke-cpucp-log.ko.zst
signed_cpucp_log="%{_uke_out}/boot-modules/lib/modules/%{krel}/$module_rel"
test -s "$signed_cpucp_log"
test -n "$(modinfo -F signer "$signed_cpucp_log")"
test ! -e "%{_uke_out}/boot-initramfs/usr/lib/modules/%{krel}/$module_rel"
llvm-nm --defined-only "%{_uke_out}/drivers/leds/leds-uke-rgb.ko" | grep -w uke_rgb_front_camera_active
llvm-nm --undefined-only "%{_uke_out}/drivers/media/platform/qcom/camss/camss-video.o" | grep -w __symbol_get
grep -Fx 'CONFIG_CORESIGHT_SOURCE_ETM4X=m' %{_uke_out}/.config
for component in coresight coresight-etm4x coresight-funnel coresight-tmc; do
    test -s "%{_uke_out}/drivers/hwtracing/coresight/$component.ko"
done
ssc_direct_wait_module=%{_uke_out}/drivers/iio/common/uke-ssc/uke-ssc.ko
llvm-readelf -h "$ssc_direct_wait_module" | grep -E 'Machine:.*AArch64'
llvm-nm --defined-only "$ssc_direct_wait_module" | grep -E ' [tT] uke_ssc_decode_flicker_wave$'
for symbol in prepare_to_wait_event finish_wait; do
    readelf -Ws "$ssc_direct_wait_module" | awk -v name="$symbol" '$7=="UND" && $8==name {found=1} END {exit !found}'
done
grep -Fx 'CONFIG_ARM64_ERRATUM_2738461=y' %{_uke_out}/.config
grep -Fx 'CONFIG_ARM64_WORKAROUND_BROKEN_AMU_CORECNT=y' %{_uke_out}/.config
grep -Fx 'CONFIG_V4L2_ISP=y' %{_uke_out}/.config
grep -Fx 'CONFIG_VIDEOBUF2_VMALLOC=y' %{_uke_out}/.config
bash "$camera_ife860_awb/check-linked-awb.sh" %{_uke_out}
grep -Eq ' [tT] vfe_start_metadata$' %{_uke_out}/System.map
for object in camss-video camss-vfe-780 camss-vfe-880-pp; do
    llvm-readelf -h "%{_uke_out}/drivers/media/platform/qcom/camss/$object.o" | grep -F 'AArch64'
done
grep -Eq ' [tT] msm_csid_set_stream_port$' %{_uke_out}/System.map
grep -Fx 'kernel/drivers/media/v4l2-core/v4l2-isp.ko' %{_uke_out}/modules.builtin
grep -Fx 'kernel/drivers/media/common/videobuf2/videobuf2-vmalloc.ko' %{_uke_out}/modules.builtin
llvm-readelf -h %{_uke_out}/drivers/media/v4l2-core/v4l2-isp.o | grep -E 'Machine:.*AArch64'
lens_object=%{_uke_out}/drivers/media/i2c/uke-cn3927v.o
readelf -h "$lens_object" | grep -E 'Machine:.*AArch64'
sha256sum "$lens_object" | sed 's|  .*|  drivers/media/i2c/uke-cn3927v.o|' > %{_uke_out}/uke-camera-rear-lens.sha256
(
    cd "%{_uke_out}"
    camera_mode_objects=(
        drivers/media/i2c/ov08d10.o
        drivers/media/i2c/ov13b10.o
        drivers/media/platform/qcom/camss/camss-video.o
        drivers/media/platform/qcom/camss/camss-vfe.o
        drivers/media/platform/qcom/camss/camss-vfe-690.o
        drivers/media/platform/qcom/camss/camss-vfe-780.o
        drivers/media/platform/qcom/camss/camss-vfe-880-pp.o
    )
    for object in "${camera_mode_objects[@]}"; do
        readelf -h "$object" | grep -E 'Machine:.*AArch64'
    done
    llvm-nm --defined-only drivers/media/i2c/ov08d10.o | grep -E ' [rR] uke_window_3264x1836$'
    llvm-nm --defined-only drivers/media/i2c/ov13b10.o | grep -E ' [rR] uke_mode_4208x2352_crop_regs$'
    llvm-nm --defined-only drivers/media/i2c/ov13b10.o | grep -E ' [rR] uke_mode_2104x1184_regs$'
    sha256sum "${camera_mode_objects[@]}" > uke-camera-fitted-modes.sha256
    readelf -h arch/arm64/kernel/uke-abl.o | grep -E 'Machine:.*AArch64'
    sha256sum arch/arm64/kernel/uke-abl.o drivers/media/i2c/ov13b10.o > uke-camera-binned-calibration.sha256
)
camss_object=%{_uke_out}/drivers/media/platform/qcom/camss/camss.o
readelf -h "$camss_object" | grep -E 'Machine:.*AArch64'
sha256sum "$camss_object" | sed 's|  .*|  drivers/media/platform/qcom/camss/camss.o|' > %{_uke_out}/uke-camera-disjoint-rdi.sha256
flash_objects=(
    arch/arm64/kernel/uke-abl.o
    drivers/leds/flash/leds-qcom-flash.ko
    drivers/media/v4l2-core/v4l2-flash-led-class.ko
)
for flash_config in CONFIG_LEDS_CLASS_FLASH=m CONFIG_LEDS_QCOM_FLASH=m CONFIG_V4L2_FLASH_LED_CLASS=m; do
    grep -Fx "$flash_config" %{_uke_out}/.config
done
for object in "${flash_objects[@]}"; do
    readelf -h "%{_uke_out}/$object" | grep -E 'Machine:.*AArch64'
done
modinfo -F depends "%{_uke_out}/${flash_objects[1]}" | tr ',_' '\n-' | grep -Fx v4l2-flash-led-class
(cd "%{_uke_out}"; sha256sum "${flash_objects[@]}") > %{_uke_out}/uke-camera-rear-flash.sha256
grep -Fx CONFIG_NVMEM=y %{_uke_out}/.config
rear_object=drivers/media/i2c/ov13b10.o
readelf -h "%{_uke_out}/$rear_object" | grep -E 'Machine:.*AArch64'
llvm-nm "%{_uke_out}/$rear_object" > %{_uke_out}/uke-rear-nvmem-symbols
grep -Fx '                 U devm_nvmem_register' %{_uke_out}/uke-rear-nvmem-symbols
grep -E ' [tT] ov13b10_uke_calibration_read$' %{_uke_out}/uke-rear-nvmem-symbols
(cd "%{_uke_out}"; sha256sum "$rear_object") > %{_uke_out}/uke-rear-nvmem.sha256
journal_out=%{_uke_out}/uke-journal-736
wcn6750_ath11k_out=%{_uke_out}/drivers/net/wireless/ath/ath11k
readelf -h "$wcn6750_ath11k_out/wmi.o" | grep -E 'Machine:.*AArch64'
llvm-nm --defined-only "$wcn6750_ath11k_out/wmi.o" | grep -E ' T ath11k_wmi_config_beacon_filter$'
llvm-nm --undefined-only "$wcn6750_ath11k_out/mac.o" | grep -E ' U ath11k_wmi_config_beacon_filter$'
llvm-strings "$wcn6750_ath11k_out/ath11k.ko" | grep -Fx 'parmtype=wcn6750_beacon_filter:bool'
# Initialized module-local booleans must be in data, not zero-filled BSS.
llvm-nm --defined-only "$wcn6750_ath11k_out/ath11k.ko" | grep -E ' d wcn6750_beacon_filter$'
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -E ' d uke_gem_large_folios$'
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -E ' d uke_o82_scanout_vma$'
modinfo -F parmtype "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -Fx uke_o82_video_scanout_pins:bool
llvm-nm --undefined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -E ' U qcom_uke_gpu_needs_deadline_boost$'
ubwc_formats_object=%{_uke_out}/drivers/gpu/drm/msm/disp/mdp_format.o
readelf -h "$ubwc_formats_object" | grep -F 'AArch64'
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" | grep -E ' [Tt] mdp_format_ubwc_plane_sizes$'
camss_sf_icc_object=%{_uke_out}/drivers/interconnect/qcom/qnoc-cliffs-usb.o
readelf -h "$camss_sf_icc_object" | grep -F 'AArch64'
llvm-nm --defined-only "$camss_sf_icc_object" | grep -E ' d qnm_camnoc_sf$'
grep -E ' d qnm_camnoc_sf$' %{_uke_out}/System.map
cpucp_observer=%{_uke_out}/drivers/firmware/arm_scmi/uke-cpucp-observe.ko
readelf -h "$cpucp_observer" | grep -E 'Machine:.*AArch64'
llvm-strings "$cpucp_observer" | grep -Fx 'parmtype=memlat_ddr_only:bool'
llvm-strings "$cpucp_observer" | grep -Fx 'memlat_ddr_adaptive_freq_raw'
wifi_direct_out=%{_uke_out}/uke-wifi-direct
wifi_direct_object=drivers/net/wireless/ath/ath11k/mac.o
mkdir -p "$wifi_direct_out"
readelf -h "%{_uke_out}/$wifi_direct_object" | grep -E 'Machine:.*AArch64'
llvm-strings "%{_uke_out}/$wifi_direct_object" > "$wifi_direct_out/mac.strings"
grep -Fxq 'WLAN.MSL.3.0-00642-QCABMSLSWPLZ-1.81982.7.102970.2' "$wifi_direct_out/mac.strings"
(cd "%{_uke_out}"; sha256sum "$wifi_direct_object") > "$wifi_direct_out/objects.sha256"
panel_wake_out=%{_uke_out}/uke-o82-panel-wake
mkdir -p "$panel_wake_out"
panel_wake_object=drivers/gpu/drm/panel/panel-xiaomi-o82.o
readelf -h "%{_uke_out}/$panel_wake_object" | grep -E 'Machine:.*AArch64'
(cd %{_uke_out}; sha256sum "$panel_wake_object") > "$panel_wake_out/object.sha256"
cp "$panel_wake_assets"/{preimages,postimages}.sha256 "$panel_wake_out/"
mkdir -p "$journal_out"
for object in sound/core/pcm_drm_eld.o drivers/gpu/drm/msm/dp/dp_display.o drivers/net/wireless/ath/ath11k/core.o; do
    readelf -h "%{_uke_out}/$object" | grep -E 'Machine:.*AArch64'
done
llvm-strings %{_uke_out}/sound/core/pcm_drm_eld.o >"$journal_out/eld.strings"
grep -Fq 'HDMI: short ELD buffer' "$journal_out/eld.strings"
llvm-nm --undefined-only %{_uke_out}/drivers/net/wireless/ath/ath11k/core.o >"$journal_out/ath11k.symbols"
grep -Eq ' U request_firmware_direct$' "$journal_out/ath11k.symbols"
(cd %{_uke_out}; sha256sum sound/core/pcm_drm_eld.o drivers/gpu/drm/msm/dp/dp_display.o drivers/net/wireless/ath/ath11k/core.o) >"$journal_out/objects.sha256"
cp "$journal_assets/SHA256SUMS" "$journal_out/source.sha256"
(cd "$kms_open_assets"; sha256sum ./*.patch ./*.sh) >"$journal_out/msm-kms-open-source.sha256"
(cd %{_uke_out}; sha256sum drivers/gpu/drm/msm/msm_drv.o) >"$journal_out/msm-kms-open-object.sha256"
llvm-nm --undefined-only %{_uke_out}/drivers/misc/fm19511-uke.o >"$journal_out/fm19511.symbols"
grep -Eq ' U system_percpu_wq$' "$journal_out/fm19511.symbols"
! grep -Eq ' U system_wq$' "$journal_out/fm19511.symbols"
(cd "$nfc_queue_assets"; sha256sum ./*.patch ./*.sh) >"$journal_out/fm19511-workqueue-source.sha256"
(cd %{_uke_out}; sha256sum drivers/misc/fm19511-uke.o) >"$journal_out/fm19511-workqueue-object.sha256"
llvm-nm %{_uke_out}/sound/soc/qcom/qdsp6/q6apm-dai.o >"$journal_out/mic-start.symbols"
grep -Eq ' [tT] q6apm_pcm_capture_start_work$' "$journal_out/mic-start.symbols"
grep -Eq ' U snd_pcm_stop_xrun$' "$journal_out/mic-start.symbols"
(cd "$mic_read_assets"; sha256sum ./*.patch ./*.sh ./*.c) >"$journal_out/mic-read-start-source.sha256"
(cd %{_uke_out}; sha256sum sound/soc/qcom/qdsp6/q6apm-dai.o) >"$journal_out/mic-read-start-object.sha256"
wlan_ppdu_object=drivers/net/wireless/ath/ath11k/dp_rx.o
readelf -h "%{_uke_out}/$wlan_ppdu_object" | grep -E 'Machine:.*AArch64'
(cd "$wlan_ppdu"; sha256sum ./0004-*.patch ./build-with-journal-fixes.sh) >"$journal_out/wlan-ppdu-source.sha256"
(cd %{_uke_out}; sha256sum "$wlan_ppdu_object") >"$journal_out/wlan-ppdu-object.sha256"
readelf -h %{_uke_out}/uke-offline-switch-root | grep -E 'Machine:.*AArch64'
llvm-strings %{_uke_out}/uke-offline-switch-root > %{_uke_out}/uke-offline-switch-root.strings
grep -Fx -- 'switch-root' %{_uke_out}/uke-offline-switch-root.strings
grep -Fx -- 'format=2' %{_uke_out}/uke-offline-switch-root.strings
if grep -Fx -- '--unit=uke-offline-charge.target' %{_uke_out}/uke-offline-switch-root.strings; then exit 1; fi
llvm-strings %{_uke_out}/drivers/ufs/core/ufshcd.o > %{_uke_out}/ufs-mcq-core.strings
grep -F "device returned status 0x%x, requeueing" %{_uke_out}/ufs-mcq-core.strings
grep -F "Using legacy single doorbell mode for platform compatibility" %{_uke_out}/ufs-mcq-core.strings
mkdir -p %{_uke_out}/uke-dock-followups
bash "$dock_followup/check-runtime-objects.sh" %{_uke_out} > %{_uke_out}/uke-dock-followups/candidate-objects.sha256
mkdir -p %{_uke_out}/uke-post31-reliability
bash "$late_followups/check-built-objects.sh" %{_uke_out} "$late_followups" \
    > %{_uke_out}/uke-post31-reliability/candidate-objects.sha256
bash "$candidate_73630/check-objects.sh" %{_uke_out} > %{_uke_out}/uke-73630/candidate-objects.sha256
bash "$candidate_assets/check-objects.sh" %{_uke_out} > %{_uke_out}/uke-73629/candidate-objects.sha256
cmp arch/arm64/kernel/uke-pstore-dt.h "$runtime_736_assets/compiled-ramoops-header"
bash "$early_touch_assets/apply.sh" restore-payload "$PWD"
bash "$early_adsp_assets/apply.sh" restore-payload "$PWD"
git apply --reverse --check --whitespace=error "$pmsg_overlay"
git apply --reverse --whitespace=error "$pmsg_overlay"
sha256sum -c --strict "$runtime_736_assets/pmsg-inherited-config.sha256"
grep -Fx 'CONFIG_PSTORE_PMSG=y' %{_uke_out}/.config
grep -Fx 'CONFIG_QCOM_PMIC_PDCHARGER_ULOG=y' %{_uke_out}/.config
grep -Fx 'kernel/drivers/soc/qcom/pmic_pdcharger_ulog.ko' %{_uke_out}/modules.builtin
grep -aFq 'uke_mifc_peer_log' %{_uke_out}/arch/arm64/boot/Image
grep -Fx 'CONFIG_PSTORE_RAM=y' %{_uke_out}/.config
test -s %{_uke_out}/fs/pstore/pmsg.o
llvm-nm %{_uke_out}/fs/pstore/pmsg.o | awk '$NF=="pstore_register_pmsg" {found=1} END {exit !found}'
bash "$o82_panel_proportion_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_ambient_sdr_resume_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_ambient_handoff_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_ambient_dt_gate_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_ambient_flicker_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_factory_p3_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_all_rates_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$o82_fitted_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$dsi_dsc_alpha_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$battery_status_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$latency_assets/apply.sh" verify "$PWD" %{_uke_out}
bash "$raw_mst_assets/prepare-uke-raw-mst-companion735.sh" verify "$PWD" %{_uke_out} "$raw_mst_assets"
bash "$mst_affected_assets/prepare-uke-mst-affected735.sh" verify "$PWD" %{_uke_out} "$mst_affected_assets"
bash "$atomic_dsi_assets/prepare-uke-atomic-dsi735.sh" verify "$PWD" %{_uke_out} "$atomic_dsi_assets"
bash "$mst_plan_assets/prepare-jh925-mst-plan735.sh" verify "$PWD" %{_uke_out} "$mst_plan_assets"
bash "$three_dsc_assets/prepare-jh925-three-dsc735.sh" verify "$PWD" %{_uke_out} "$three_dsc_assets"
bash "$transport_assets/prepare-jh925-transport735.sh" verify "$PWD" %{_uke_out} "$transport_assets"
# The following overlays retire the Hall hotplug work. Keep all other historical
# linked symbols, source hashes and inverse application checks in this verifier.
legacy_lid_verify=$lid_assets/prepare-jh925-lid-policy.sh
test "$(grep -Fc 'msm_dp_lid_modes_work$' "$legacy_lid_verify")" -eq 1
sed '/msm_dp_lid_modes_work/d' "$legacy_lid_verify" > "$atomic_dsi_assets/verify-historical-lid.sh"
if grep -Eq '[[:space:]][tT][[:space:]]+msm_dp_lid_(modes_work|event)([.[:space:]]|$)' "$atomic_dsi_assets/msm-atomic-dsi-symbols.txt"; then
    exit 1
fi
bash "$atomic_dsi_assets/verify-historical-lid.sh" verify "$PWD" %{_uke_out} "$lid_assets"
bash "$ambient_assets/check-linked.sh" "$PWD" %{_uke_out}
bash "$ambient_assets/apply.sh" "$PWD" --reverse
git apply --reverse --check --whitespace=error "$verity_assets/boot-config.patch"
git apply --reverse --whitespace=error "$verity_assets/boot-config.patch"
bash "$verity_assets/verify-modules.sh" %{_uke_out}/.config %{_uke_out}/boot-modules/lib/modules/%{krel} "%{krel}"
bash "$dock_assets/prepare-jh925-runtime.sh" verify "$PWD" %{_uke_out} "$dock_assets"
bash "$dock_followup/prepare-q6-legacy-check.sh" "$q6apm_queue_assets"
bash "$q6apm_queue_assets/q6apm-playback-dfl-check.sh" legacy "$PWD" %{_uke_out} '%{krel}'
bash -x "$eva_assets/check-eva-linked735.sh" "$PWD" %{_uke_out} "$eva_assets"
llvm-readelf -h "%{_uke_out}/drivers/firmware/qcom/qcom_scm.o" | grep -F AArch64
llvm-nm --defined-only "%{_uke_out}/drivers/firmware/qcom/qcom_scm.o" >"$keymaster_assets/scm-symbols.txt"
grep -E "[[:space:]]dev_attr_uke_keymaster$" "$keymaster_assets/scm-symbols.txt"
sha256sum -c --strict "$keymaster_assets/scm-after.sha256"
git apply --reverse --check --whitespace=error "$keymaster_assets/0001-qcom-scm-report-resident-uke-keymaster.patch"
git apply --reverse --whitespace=error "$keymaster_assets/0001-qcom-scm-report-resident-uke-keymaster.patch"
sha256sum -c --strict "$keymaster_assets/scm-before.sha256"
for object in drivers/gpu/drm/display/{drm_dp_mst_topology,drm_bridge_connector}.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/display/drm_bridge_connector.o" |
    grep -E '[[:space:]]drm_bridge_connector_hpd_probe_work$'
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" |
    grep -E '[[:space:]]T[[:space:]]+msm_dp_crtc_try_uncompressed$'
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/msm.ko" |
    grep -E '[[:space:]]T[[:space:]]+msm_dp_stream_chroma_format$'
strings "%{_uke_out}/drivers/gpu/drm/msm/dp/dp_display.o" | grep -F 'Failed to restore idle DP AUX'
llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.o" | grep -F AArch64
llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/display/drm_bridge_connector.o" | grep -F AArch64
for object in drivers/rtc/class.o drivers/rtc/rtc-pm8xxx.o arch/arm64/kernel/uke-abl.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
grep -aqF 'counter-only RTC cannot use a calendar backend' %{_uke_out}/drivers/rtc/rtc-pm8xxx.o
grep -aqF 'qcom,rtc-counter-only' %{_uke_out}/arch/arm64/kernel/uke-abl.o
grep -aqF 'qcom,rtc-counter-only' %{_uke_out}/arch/arm64/boot/Image
sha256sum -c --strict "$rtc_counter_assets/after.sha256"
for patch in "$rtc_counter_patch" "$rtc_bindings_patch"; do
    git apply --reverse --check --whitespace=error "$patch"
    git apply --reverse --whitespace=error "$patch"
done
sha256sum -c --strict "$rtc_counter_assets/before.sha256"
sha256sum -c --strict "$fixed_dsi_assets/after.sha256"
git apply --reverse --check --whitespace=error "$fixed_dsi_patch"
git apply --reverse --whitespace=error "$fixed_dsi_patch"
sha256sum -c --strict "$fixed_dsi_assets/before.sha256"
sha256sum -c --strict "$dpu_gamma_assets/after.sha256"
git apply --reverse --check --whitespace=error "$dpu_gamma_patch"
git apply --reverse --whitespace=error "$dpu_gamma_patch"
sha256sum -c --strict "$dpu_gamma_assets/before.sha256"
llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/panel/panel-xiaomi-o82.o" | grep -F AArch64
sha256sum -c --strict "$o82_preferred_assets/after.sha256"
git apply --reverse --check --whitespace=error "$o82_preferred_patch"
git apply --reverse --whitespace=error "$o82_preferred_patch"
sha256sum -c --strict "$o82_preferred_assets/before.sha256"
for ((index=${#dp_hbr3_usb_patches[@]}-1; index>=0; index--)); do
    patch=$dp_hbr3_usb_assets/${dp_hbr3_usb_patches[index]}
    git apply --reverse --check --whitespace=error "$patch"
    git apply --reverse --whitespace=error "$patch"
done
sha256sum -c --strict "$dp_hbr3_usb_assets/hbr3-before.sha256"
sha256sum -c --strict "$dp_hbr3_usb_assets/usb-pcs-before.sha256"
for patch in 0002-drm-msm-dp-guard-idle-link-maintenance.patch 0001-drm-msm-dp-restore-idle-sst-aux-on-cliffs.patch; do
    git apply --reverse --check --whitespace=error "$dp_idle_aux_assets/$patch"
    git apply --reverse --whitespace=error "$dp_idle_aux_assets/$patch"
done
sha256sum -c --strict "$dp_idle_aux_assets/idle-aux-before.sha256"
git apply --reverse --check --whitespace=error "$dp_sst422_assets/0003-drm-msm-dp-quiesce-stream-before-gating-pixel-clock.patch"
git apply --reverse --whitespace=error "$dp_sst422_assets/0003-drm-msm-dp-quiesce-stream-before-gating-pixel-clock.patch"
git apply --reverse --check --whitespace=error "$dp_sst422_assets/0002-drm-msm-dp-reset-only-with-link-clocks.patch"
git apply --reverse --whitespace=error "$dp_sst422_assets/0002-drm-msm-dp-reset-only-with-link-clocks.patch"
git apply --reverse --check --whitespace=error "$dp_sst422_assets/0001-drm-msm-dp-support-native-sdr-ycbcr422.patch"
git apply --reverse --whitespace=error "$dp_sst422_assets/0001-drm-msm-dp-support-native-sdr-ycbcr422.patch"
sha256sum -c --strict "$dp_sst422_assets/dp-preimage.sha256"
bash "$dp_sdr_dsc_assets/overlay/prepare-dp-sdr-dsc-fallback.sh" restore "$PWD"
bash "$dp_hpd_probe_assets/hpd-overlay/prepare-dp-hpd-probe.sh" restore "$PWD"
bash "$mst_link_budget_assets/overlay/prepare-mst-link-budget.sh" restore "$PWD"
for object in drivers/dma/qcom/gpi.o drivers/gpu/drm/msm/disp/dpu1/{dpu_core_perf,dpu_plane}.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/msm/msm_atomic.o" | grep -F AArch64
for object in dpu_crtc dpu_kms; do
    llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/msm/disp/dpu1/$object.o" | grep -F AArch64
done
llvm-nm --defined-only "%{_uke_out}/drivers/gpu/drm/msm/disp/dpu1/dpu_core_perf.o" |
    grep -E '[[:space:]]dpu_core_perf_atomic_check$'
for object in dp_ctrl dp_display dp_mst_drm; do
    llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/msm/dp/$object.o" | grep -F AArch64
done
grep -Fxq 'CONFIG_SM_CAMCC_7675=y' "%{_uke_out}/.config"
for object in drivers/media/i2c/uke-front-camera-id.o arch/arm64/kernel/uke-abl.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
llvm-nm "%{_uke_out}/drivers/media/i2c/uke-front-camera-id.o" > "$front_camera_id_assets/front-driver-symbols.txt"
grep -Eq ' U i2c_transfer$' "$front_camera_id_assets/front-driver-symbols.txt"
grep -Eq ' U pinctrl_select_state$' "$front_camera_id_assets/front-driver-symbols.txt"
grep -Fq 'uke-front-camera-identify' <(strings "%{_uke_out}/arch/arm64/kernel/uke-abl.o")
bash "$front_camera_id_assets/overlay/prepare-front-camera-id.sh" restore "$PWD"
llvm-readelf -h "%{_uke_out}/drivers/soc/qcom/pmic_glink_altmode.o" | grep -F AArch64
llvm-nm --defined-only "%{_uke_out}/drivers/soc/qcom/pmic_glink_altmode.o" >"$altmode_pan_assets/pan-symbols.txt"
grep -E "[[:space:]]pmic_glink_altmode_ack_worker$" "$altmode_pan_assets/pan-symbols.txt"
bash "$altmode_pan_assets/overlay/prepare-altmode-pan-lifecycle.sh" restore "$PWD"
bash "$altmode_ack_assets/overlay/prepare-altmode-ack-deadline.sh" restore "$PWD"
bash "$altmode_hpd_assets/overlay/prepare-altmode-hpd-route-error.sh" restore "$PWD"
llvm-readelf -h "%{_uke_out}/drivers/power/supply/qcom_battmgr.o" | grep -F AArch64
bash "$battmgr_deadline_assets/overlay/prepare-battmgr-deadline.sh" restore "$PWD"
bash "$mst_encoder_assets/overlay/prepare-mst-encoder-prepass.sh" restore "$PWD"
bash "$mst_rate_assets/overlay/prepare-mst-rate-governor.sh" restore "$PWD"
bash "$dp_attach_assets/overlay/prepare-dp-attach-ownership.sh" restore "$PWD"
bash "$mst_slot_assets/overlay/prepare-mst-slot-budget.sh" restore "$PWD"
bash "$dpu_atomic_assets/overlay/prepare-dpu-atomic-total.sh" restore "$PWD"
bash "$display_fault_assets/overlay/prepare-display-fault73531.sh" restore "$PWD"
for object in dp_aux dp_ctrl dp_display dp_mst_drm; do
    llvm-readelf -h "%{_uke_out}/drivers/gpu/drm/msm/dp/$object.o" | grep -F AArch64
done
bash "$usb_dp_assets/overlay/prepare-usb-dp-stability73531.sh" restore "$PWD"
for object in drivers/gpu/drm/msm/dp/dp_display.o drivers/gpu/drm/msm/dp/dp_mst_drm.o drivers/gpu/drm/display/drm_dp_mst_topology.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
bash "$juo_display_assets/overlay/prepare-juo-display73530.sh" restore "$PWD"
mst_controller_object="%{_uke_out}/drivers/gpu/drm/msm/dp/dp_mst_drm.o"
llvm-readelf -h "$mst_controller_object" | grep -F AArch64
llvm-nm "$mst_controller_object" > "$mst_controller_assets/linked-symbols.txt"
grep -E ' U drm_dp_mst_detect_port$' "$mst_controller_assets/linked-symbols.txt"
bash "$mst_controller_assets/overlay/prepare-mst-detect-controller.sh" restore "$PWD"
for object in drivers/regulator/qcom-rpmh-regulator-uke.o arch/arm64/kernel/uke-abl.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
    strings "%{_uke_out}/$object" | grep -Fx 'xiaomi,uke-front-vdig-demand-only'
done
bash "$front_vdig_assets/overlay/prepare-front-vdig-demand.sh" restore "$PWD"
ov08d10_object="%{_uke_out}/drivers/media/i2c/ov08d10.o"
llvm-readelf -h "$ov08d10_object" | grep -F AArch64
strings "$ov08d10_object" | grep -F 'failed to release sensor reset'
bash "$ov08d10_assets/overlay/prepare-ov08d10-reset73527.sh" restore "$PWD"
for object in drivers/soc/qcom/pmic_glink_altmode.o drivers/phy/qualcomm/phy-qcom-qmp-combo.o drivers/gpu/drm/msm/dp/dp_ctrl.o drivers/gpu/drm/msm/disp/dpu1/dpu_rm.o; do
    llvm-readelf -h "%{_uke_out}/$object" | grep -F AArch64
done
altmode_symbols="$pmic_safe_assets/linked-symbols.txt"
llvm-nm "%{_uke_out}/drivers/soc/qcom/pmic_glink_altmode.o" > "$altmode_symbols"
grep -E ' U mod_delayed_work_on$' "$altmode_symbols"
grep -E ' U disable_delayed_work_sync$' "$altmode_symbols"
printf 'Uke Type-C detach, HBR3 startup recovery and optional DSPP diagnostics compiled.\n'
bash "$dpu_optional_assets/overlay/prepare-dpu-optional-dspp.sh" restore "$PWD"
bash "$hbr3_recovery_assets/overlay/prepare-hbr3-fallback.sh" restore "$PWD"
bash "$pmic_safe_assets/overlay/prepare-safe-detach73527.sh" restore "$PWD"
bash "$hbr3_assets/overlay/check-hbr3-linked.sh.publication" %{_uke_out} "$PWD" '%{krel}'
bash "$hbr3_assets/overlay/prepare-hbr3-trial73526.sh" restore "$PWD"
sha256sum -c --strict "$fb5_assets/vi-composed.sha256"
fb5_vi_apply --reverse "$fb5_vi_layout"
fb5_vi_apply --reverse "$fb5_vi_transport"
sha256sum -c --strict "$fb5_assets/fb5-after.sha256"
git apply --reverse --check --whitespace=error "$fb5_patch"
git apply --reverse --whitespace=error "$fb5_patch"
sha256sum -c --strict "$fb5_assets/sound-before.sha256"
test ! -e sound/soc/qcom/qdsp6/uke-fs19xx-bsg.h
fb5_vi_apply "$fb5_vi_transport"
fb5_vi_apply "$fb5_vi_layout"
sha256sum -c --strict "$fb5_assets/vi-inherited.sha256"
bash "$pack_voltage_assets/overlay/prepare-pack-voltage73526.sh.publication" linked %{_uke_out} '%{krel}'
bash "$pack_voltage_assets/overlay/prepare-pack-voltage73526.sh" restore "$PWD"
bash "$display_cap_assets/overlay/prepare-display-cap-status735.sh" linked %{_uke_out} '%{krel}'
bash "$display_cap_assets/overlay/prepare-display-cap-status735.sh" restore "$PWD"
bash "$ktz_assets/prepare-ktz-minimum.sh" linked %{_uke_out} '%{krel}'
bash "$ktz_assets/prepare-ktz-minimum.sh" restore "$PWD"
bash "$gpi_assets/prepare-gpi.sh" linked %{_uke_out} '%{krel}'
bash "$gpi_assets/prepare-gpi.sh" restore "$PWD"
bash "$feedback_geni_assets/prepare-feedback-geni.sh" linked %{_uke_out} '%{krel}'
bash "$feedback_geni_assets/prepare-feedback-geni.sh" restore "$PWD"
bash "$root_probe_assets/prepare-normal-root-probe.sh" embedded %{_uke_out}/boot-initramfs.cpio.gz
gzip -dc %{_uke_out}/boot-initramfs.cpio.gz | cpio --quiet -it > native-generated/hwkm-luks-initrd.list
for entry in usr/libexec/uke-hwkm-luks usr/libexec/uke-hwkm-root usr/lib/systemd/system-generators/uke-hwkm-generator usr/lib/modules/%{krel}/kernel/drivers/md/dm-crypt.ko.zst; do
  sed "s|^[.]/||" native-generated/hwkm-luks-initrd.list | grep -Fx "$entry"
done
bash "$root_probe_assets/prepare-normal-root-probe.sh" restore "$PWD/boot-recipe" %{uke_boot_userspace} "$root_probe_rollback"
bash "$transport_charge_assets/prepare-normal-transport-charge.sh" linked %{_uke_out} '%{krel}'
bash "$burst_assets/prepare-battery-status-burst.sh" linked %{_uke_out} '%{krel}'
bash "$fcc_rproc_assets/prepare-fcc-remoteproc.sh.publication" linked %{_uke_out} '%{krel}'
bash "$epoch_assets/overlay/prepare-fixed-cap-epoch735.sh.publication" linked %{_uke_out} '%{krel}'
bash "$rgb_ssc_assets/overlay/prepare-rgb-ssc735.sh.publication" linked %{_uke_out} '%{krel}'
bash "$PWD/native-generated/uke-740/verify-touch-740.sh" "$touch_progress_assets/overlay/prepare-touch-watchdog735.sh.publication" %{_uke_out} '%{krel}'
bash "$touch_distinct_assets/overlay/prepare-touch-distinct735.sh" restore "$PWD"
bash "$touch_progress_assets/overlay/prepare-touch-watchdog735.sh" restore "$PWD"
bash "$rgb_ssc_assets/overlay/prepare-rgb-ssc735.sh" restore "$PWD"
bash "$epoch_assets/overlay/prepare-fixed-cap-epoch735.sh" restore "$PWD"

for adsp_object in sound/soc/qcom/qdsp6/q6apm-lpass-dais.o \
    drivers/remoteproc/qcom_q6v5_pas.o drivers/remoteproc/remoteproc_core.o; do
    llvm-readelf -h "%{_uke_out}/$adsp_object" | grep -F AArch64
done
llvm-nm "%{_uke_out}/sound/soc/qcom/qdsp6/q6apm-lpass-dais.o" |
    grep -E ' [tT] q6apm_lpass_dai_trigger$'
llvm-nm "%{_uke_out}/drivers/remoteproc/qcom_q6v5_pas.o" |
    grep -E ' [tT] qcom_pas_prepare_stop$'
grep -aFq 'RPROC_EVENT=recovered' "%{_uke_out}/arch/arm64/boot/Image"
sha256sum -c --strict "$adsp_assets/candidate.sha256"
for patch in "$adsp_recovery_patch" "$adsp_mic_patch"; do
    git apply --reverse --check --whitespace=error "$patch"
    git apply --reverse --whitespace=error "$patch"
done
sha256sum -c --strict "$adsp_assets/preimage.sha256"

bash "$fcc_rproc_assets/prepare-fcc-remoteproc.sh" restore "$PWD"
bash "$burst_assets/prepare-battery-status-burst.sh" restore "$PWD"
bash "$transport_charge_assets/prepare-normal-transport-charge.sh" restore "$PWD"
bash "$observation_assets/prepare-normal-observation-overlay.sh" linked %{_uke_out} '%{krel}'
bash "$observation_assets/prepare-normal-observation-overlay.sh" restore "$PWD"
bash "$camera_streams/check-camss-camera-builtins.sh" "$camss_assets" %{_uke_out} '%{krel}'
bash "$camss_assets/camss-late-layer735.sh" restore "$PWD"
mv -- "$vi_layer/migration-check-parent.sh" "$vi_checker"
old_display_link_check="$display_assets/prepare-normal-display.sh"
new_display_link_check="$display_assets/verify-linked-sst422.sh"
test "$(grep -Fc ' msm_dp_stream_is_yuv420$' "$old_display_link_check")" = 1
sed 's/msm_dp_stream_is_yuv420\$/msm_dp_stream_chroma_format$/' \
    "$old_display_link_check" > "$new_display_link_check"
test "$(grep -Fc ' msm_dp_stream_chroma_format$' "$new_display_link_check")" = 1
sed 's/msm_dp_stream_chroma_format\$/msm_dp_stream_is_yuv420$/' "$new_display_link_check" |
    cmp - "$old_display_link_check"
bash "$new_display_link_check" linked %{_uke_out} '%{krel}'
bash "$display_assets/prepare-normal-display.sh" restore "$PWD"
charge_module=%{_uke_out}/drivers/power/supply/qcom_battmgr.ko
test -s "$charge_module"
readelf -h "$charge_module" | grep -F AArch64
strings "$charge_module" > "$charge_layer/linked-exports.txt"
for field in uvdm_state_raw fg1_rsoc_raw batt_capacity_raw; do
    grep -Fx "uke_oem_$field" "$charge_layer/linked-exports.txt"
done
# UKE_CHARGE_BAND_EPOCH_RESTORE_BEGIN
sha256sum -c --strict --quiet "$battery_limit_assets/epoch-post.sha256"
git apply --reverse --check --whitespace=error "$epoch_patch"
git apply --reverse --whitespace=error "$epoch_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/epoch-pre.sha256"
# UKE_CHARGE_BAND_EPOCH_RESTORE_END
# UKE_BATTERY_POWER_OBSERVATION_RESTORE_BEGIN
grep -Fx uke_oem_batt_power_now_raw "$charge_layer/linked-exports.txt"
sha256sum -c --strict --quiet "$battery_limit_assets/power-post.sha256"
git apply --reverse --check --whitespace=error "$battery_power_patch"
git apply --reverse --whitespace=error "$battery_power_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/power-pre.sha256"
test ! -e Documentation/ABI/testing/sysfs-driver-qcom-battmgr-uke-power-raw
# UKE_BATTERY_POWER_OBSERVATION_RESTORE_END
# UKE_BATTERY_LIMIT_OBSERVATION_RESTORE_BEGIN
for field in batt_limit_raw batt_limit_max_raw; do
    grep -Fx "uke_oem_$field" "$charge_layer/linked-exports.txt"
done
sha256sum -c --strict --quiet "$battery_limit_assets/post.sha256"
git apply --reverse --check --whitespace=error "$battery_limit_patch"
git apply --reverse --whitespace=error "$battery_limit_patch"
sha256sum -c --strict --quiet "$battery_limit_assets/pre.sha256"
test ! -e Documentation/ABI/testing/sysfs-driver-qcom-battmgr-uke-limit-raw
# UKE_BATTERY_LIMIT_OBSERVATION_RESTORE_END
# UKE_THRESHOLD_OBSERVATION_RESTORE_BEGIN
sha256sum -c --strict --quiet "$threshold_assets/after.sha256"
git apply --reverse --check --whitespace=error "$threshold_patch"
git apply --reverse --whitespace=error "$threshold_patch"
sha256sum -c --strict --quiet "$threshold_assets/before.sha256"
# UKE_THRESHOLD_OBSERVATION_RESTORE_END
git apply --reverse --check --whitespace=error "$usb_type_patch"
git apply --reverse --whitespace=error "$usb_type_patch"
printf '%%s  %%s\n' 238500f7825481331b563bb95a836b639a80a4e286f663f1336d9598e9d42b51 "$usb_type_source" | sha256sum -c --strict --quiet -
bash "$charge_assets/normal-charge-layer.sh" restore "$PWD" "$charge_layer"
mv -- "$vi_layer/boot-payload-parent.sh" "$vi_boot"
grep -Fx 'CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC=y' %{_uke_out}/.config
grep -Fx '# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set' %{_uke_out}/.config
vi_module=%{_uke_out}/sound/soc/qcom/qdsp6/snd-q6apm.ko
test -s "$vi_module"
readelf -h "$vi_module" | grep -F AArch64
readelf -Ws "$vi_module" > "$vi_layer/linked-symbols.txt"
grep -E '[[:space:]]q6apm_vi_snapshot_show$' "$vi_layer/linked-symbols.txt"
grep -E '[[:space:]]q6apm_vi_halfword_stats_show$' "$vi_layer/linked-symbols.txt"
grep -E '[[:space:]]fs19xx_bsg_work$' "$vi_layer/linked-symbols.txt"
grep -E '[[:space:]]q6apm_fs19xx_bsg_reusable$' "$vi_layer/linked-symbols.txt"
grep -E '[[:space:]]uke_vi_session_close$' "$vi_layer/linked-symbols.txt"
[[ $(modinfo -F vermagic "$vi_module") == '%{krel} '* ]]
bash "$bsg_assets/apply-bsg-monitor735.sh" verify-and-restore "$PWD" %{_uke_out}
bash "$vi_assets/vi-layer.sh" restore "$PWD" "$vi_layer"
# Check linked providers and keep the panel outside the initramfs battery dependency chain.
o82_panel=%{_uke_out}/drivers/gpu/drm/panel/panel-xiaomi-o82.ko
o82_battery=%{_uke_out}/drivers/power/supply/qcom_battmgr.ko
test -s "$o82_panel"
test -s "$o82_battery"
nm --defined-only %{_uke_out}/vmlinux > "$followup/charge-screen-vmlinux.txt"
for entry in register unregister publish; do
    grep -E "[[:space:]]uke_o82_charge_screen_$entry\$" "$followup/charge-screen-vmlinux.txt"
done
modinfo -F depends "$o82_battery" | tr ',' '\n' > "$followup/charge-screen-battery-depends.txt"
if grep -Eq '(^|[-_])panel[-_]xiaomi[-_]o82($|[-_])' "$followup/charge-screen-battery-depends.txt"; then
    exit 1
fi
readelf -Ws "$o82_battery" > "$followup/charge-screen-battery-symbols.txt"
readelf -Ws "$o82_panel" > "$followup/charge-screen-panel-symbols.txt"
for entry in register unregister; do
    grep -E "[[:space:]]UND[[:space:]]+uke_o82_charge_screen_$entry\$" "$followup/charge-screen-battery-symbols.txt"
done
grep -E '[[:space:]]UND[[:space:]]+uke_o82_charge_screen_publish$' "$followup/charge-screen-panel-symbols.txt"
sha256sum -c --strict --quiet "$followup/charge-screen-prepared.sha256"
git apply --reverse --check --whitespace=error %{SOURCE296}
git apply --reverse --whitespace=error %{SOURCE296}
sha256sum -c --strict --quiet "$followup/charge-screen-preimage.sha256"
# Confirm the candidate objects, conservative gain, and fitted charger observation.
for module in sound/soc/qcom/qdsp6/snd-q6apm sound/soc/codecs/fs19xx drivers/power/supply/qcom_battmgr; do
    test -s "%{_uke_out}/$module.o"
    readelf -h "%{_uke_out}/$module.o" | grep -F AArch64 >/dev/null
done
grep -Fxq '# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set' %{_uke_out}/.config
grep -Fxq 'CONFIG_BATTERY_QCOM_BATTMGR_UKE_OEM_STATUS=y' %{_uke_out}/.config
grep -Fxq 'CONFIG_BATTERY_QCOM_BATTMGR_UKE_READY_PUBLICATION=y' %{_uke_out}/.config
bash "$mifc_authenticator_assets/check-linked-broker.sh" %{_uke_out} > "$followup/mifc-authenticator-linked.txt"
readelf -Ws %{_uke_out}/drivers/power/supply/qcom_battmgr.o > "$followup/linked-battmgr-symbols.txt"
grep -E '[[:space:]]qcom_battmgr_uke_publish_battery$' "$followup/linked-battmgr-symbols.txt"
strings %{_uke_out}/drivers/power/supply/qcom_battmgr.o | grep -Fx 'uke_oem_usb_typec_compliant_raw'
strings %{_uke_out}/drivers/power/supply/qcom_battmgr.o | grep -Fx "uke_charge_manual_pair"
strings %{_uke_out}/drivers/power/supply/qcom_battmgr.o | grep -Fx "uke_oem_charge_pump_mode_raw"
sha256sum -c --strict --quiet "$followup/linked-charge-config.sha256"
sha256sum -c --strict --quiet "$followup/linked-source.sha256"
cp -p "$battery_source" "$followup/battmgr-final.c"
strings %{_uke_out}/drivers/power/supply/qcom_battmgr.o > "$followup/charge-modes-linked.txt"
for field in adapter_id_raw adapter_svid_raw night_charging_raw sport_mode_raw smart_sic_mode_raw; do
    grep -Fx "uke_oem_$field" "$followup/charge-modes-linked.txt"
done
ucsi_observer=%{_uke_out}/drivers/usb/typec/ucsi/typec_ucsi.o
test -s "$ucsi_observer"
readelf -h "$ucsi_observer" | grep -F AArch64 >/dev/null
strings "$ucsi_observer" > "$followup/ucsi-observer-linked.txt"
grep -Fx 'uke_pd_source_details' "$followup/ucsi-observer-linked.txt"
grep -Fx 'uke_pd_contract' "$followup/ucsi-observer-linked.txt"
# Keep the historical cache sources available to the older link fixtures.
printf '%%s  %%s\n' b9f5cb832ab77f95a5702de3424d5b575aa3e3103283a63143d8d7e1ab4a41f3 "$ucsi_now_file" | sha256sum -c --strict --quiet -
git apply --reverse --check --whitespace=error "$ucsi_now_patch"
git apply --reverse --whitespace=error "$ucsi_now_patch"
sha256sum -c --strict --quiet "$followup/linked-ucsi-observer.sha256"
for field in fast_charge_mode_raw apdo_max_raw; do
    grep -Fx "uke_oem_$field" "$followup/charge-modes-linked.txt"
done
readelf -Ws %{_uke_out}/sound/soc/codecs/fs19xx.o > "$followup/alsa-state-linked.txt"
grep -E '[[:space:]]UND[[:space:]]+capable_noaudit$' "$followup/alsa-state-linked.txt"
git apply --reverse --check --whitespace=error %{SOURCE294}
git apply --reverse --whitespace=error %{SOURCE294}
printf '%s  %s\n' 3495370e97bf4ceef5e3907b264c182e8dcbda38ca724ff758311672c9e61ca2 "$feedback_codec" |
  sha256sum -c --strict --quiet -
# Historical link/layout fixtures inspect their signed source preimages.
for file in %{SOURCE292} %{SOURCE290}; do
    git apply --reverse --check --whitespace=error "$file"
    git apply --reverse --whitespace=error "$file"
done
git apply --reverse --check --whitespace=error %{SOURCE287}
git apply --reverse --whitespace=error %{SOURCE287}
git apply --reverse --check --whitespace=error %{SOURCE286}
git apply --reverse --whitespace=error %{SOURCE286}
git apply --reverse --check --whitespace=error %{SOURCE284}
git apply --reverse --whitespace=error %{SOURCE284}
git apply --reverse --check --whitespace=error %{SOURCE282}
git apply --reverse --whitespace=error %{SOURCE282}
git apply --reverse --check --whitespace=error %{SOURCE281}
git apply --reverse --whitespace=error %{SOURCE281}
for file in %{SOURCE279} %{SOURCE277} %{SOURCE275}; do
    git apply --reverse --check --whitespace=error "$file"
done
# Retain the qualified board defaults when the later config tests resolve their references.
git apply --check --whitespace=error %{SOURCE281}
git apply --whitespace=error %{SOURCE281}
git apply --include='*/Kconfig' --check --whitespace=error %{SOURCE284}
git apply --include='*/Kconfig' --whitespace=error %{SOURCE284}
git apply --check --whitespace=error %{SOURCE286}
git apply --whitespace=error %{SOURCE286}
sha256sum -c --strict --quiet "$followup/linked-charge-config.sha256"
cp -p "$apm_source" "$followup/q6apm-final.c"
cp -p "$feedback_codec" "$followup/fs19xx-final.c"
cp -p "$followup/q6apm-parent.c" "$apm_source"
cp -p "$followup/fs19xx-parent.c" "$feedback_codec"
cp -p "$followup/battmgr-parent.c" "$battery_source"
test -s %{_uke_out}/drivers/power/supply/qcom_battmgr.o
git apply --reverse --check --whitespace=error %{SOURCE273}
cp -p "$battery_source" "$battery_stage/candidate.c"
cp -p "$battery_stage/parent.c" "$battery_source"
# Modules have been linked, signed and staged. Retain their exact source
# separately while the historical package checks see the verified parent.
git apply --reverse --check --whitespace=error %{SOURCE270}
cp -p "$feedback_codec" "$feedback_stage/candidate.c"
cp -p "$feedback_stage/parent.c" "$feedback_codec"
printf '%s  %s\n' b85984dd3b06d4ae83dd3499b8372b7924209462c37a9017e868d441917b2927 "$feedback_codec" |
  sha256sum -c --strict --quiet -
# UKE_EARLY_PLYMOUTH734_LINKED_BEGIN
test -s %{_uke_out}/boot-initramfs/usr/lib64/plymouth/uke-physical.so
grep -Fxq 'Theme=senemos-uke' %{_uke_out}/boot-initramfs/etc/plymouth/plymouthd.conf
grep -Fxq 'CONFIG_FRAMEBUFFER_CONSOLE_DEFERRED_TAKEOVER=y' %{_uke_out}/.config
grep -Fxq '# CONFIG_LOGO is not set' %{_uke_out}/.config
grep -Fq 'quiet loglevel=1 rd.systemd.show_status=no systemd.show_status=no splash' %{_uke_out}/.config
# UKE_EARLY_PLYMOUTH734_LINKED_END
# UKE_SUPER_FULL7344_PROFILES_BEGIN
test "$(grep -c '^PASS: super root' super-root734-result/native-results.txt)" = 4
sha256sum -c --strict --quiet super-root734-result/source.sha256
bash full4/root15/tests/check-super-root-note734.sh %{_uke_out}/arch/arm64/boot/Image
test "$(stat -c%s %{_uke_out}/arch/arm64/boot/Image)" -le 96464896
for root_profile in userdata-super rescue;do
 %{_uke_out}/boot-image create-bootloader-compat %{_uke_out}/arch/arm64/boot/Image "%{_uke_out}/$root_profile.img" "$root_profile"
 %{_uke_out}/boot-image inspect "%{_uke_out}/$root_profile.img" | jq -e '.image_bytes==100663296 and .os_version_encoded==570425768 and .ramdisk_bytes==0 and .signature_bytes==0 and (.avb_footer_present|not)'
 %{_uke_out}/boot-image extract "%{_uke_out}/$root_profile.img" "%{_uke_out}/$root_profile-readback"
 cmp %{_uke_out}/arch/arm64/boot/Image "%{_uke_out}/$root_profile-readback"
 unlink "%{_uke_out}/$root_profile-readback"
done
jq -n --arg release '%{krel}' --arg raw "$(sha256sum %{_uke_out}/arch/arm64/boot/Image | cut -d' ' -f1)" \
 --arg userdata "$(sha256sum %{_uke_out}/userdata-super.img | cut -d' ' -f1)" \
 --arg rescue "$(sha256sum %{_uke_out}/rescue.img | cut -d' ' -f1)" \
 '{schema_version:1,kernel_release:$release,raw_image_sha256:$raw,capacity_bytes:100663296,
   seed_contract_bytes:4294967296,userdata_super_sha256:$userdata,rescue_sha256:$rescue,
   original_default_userdata_profile:true,kernel_capability_verified:true,physical_boot_tested:false}' > %{_uke_out}/super-profiles.json
unlink %{_uke_out}/userdata-super.img
unlink %{_uke_out}/rescue.img
# UKE_SUPER_FULL7344_PROFILES_END
bash native-hardware/packaging/native/prepare-native-hardware-full733.sh.publication "$uke_hwkm_parent" %{_uke_out} linked
bash ssc-time-reference-full/packaging/native/prepare-ssc-time-reference-full733.sh.publication "$PWD" %{_uke_out} linked
# UKE_CAMERA_FULL7346_HWKM_BEGIN
bash hwkm-early/packaging/native/prepare-hwkm-early733.sh.publication "$camera_full5_parent" %{_uke_out} linked
# UKE_CAMERA_FULL7346_HWKM_END
bash qtee-information/packaging/native/prepare-qtee-information733.sh.publication "$PWD" %{_uke_out} linked
mkdir "$vi_layer/legacy-config"
vi_config=$vi_layer/legacy-config/.config
camss_legacy_config="$vi_layer/camss-legacy.config"
bash "$camera_auto_flicker/project-flicker-config.sh" project "%{_uke_out}/camera-flicker-config.tsv" "$dock_assets/cec-legacy.config" > "$camera_auto_flicker/legacy.config"
bash "$camera_flash_assets/camera-stream-flash-config.sh" project "$camera_auto_flicker/legacy.config" > "$camera_streams/camera-legacy.config"
bash "$runtime_736_assets/project-native-pmsg.sh" "$camera_streams/camera-legacy.config" > "$runtime_736_assets/pmsg-legacy.config"
bash "$coresight_cpu_assets/project-config.sh" "$runtime_736_assets/pmsg-legacy.config" > "$coresight_cpu_assets/legacy.config"
bash "$mifc_peer_assets/project-config.sh" "$coresight_cpu_assets/legacy.config" > "$mifc_peer_assets/legacy.config"
android_storage_legacy="$mifc_peer_assets/legacy.config"
if grep -Fxq 'CONFIG_DM_DEFAULT_KEY=m' "$android_storage_legacy"; then
    bash "$unified_proof_assets/boot/image/prepare-android-device-mapper.sh" --project "$android_storage_legacy" > "$verity_assets/android-inverse.config"
    android_storage_legacy="$verity_assets/android-legacy.config"
    sed '/^# CONFIG_DM_DEFAULT_KEY is not set$/d' "$verity_assets/android-inverse.config" > "$android_storage_legacy"
fi
bash "$verity_assets/project-config.sh" "$android_storage_legacy" > "$verity_assets/legacy.config"
bash "$eva_assets/project-eva-config735.sh" "$verity_assets/legacy.config" resolved > "$eva_assets/proof/config.resolved"
bash "$camss_assets/camss-config735.sh" project "$eva_assets/proof/config.resolved" > "$camss_legacy_config"
sed 's/^CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC=y$/# CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC is not set/' "$camss_legacy_config" > "$vi_config"
diff -u "$vi_config" "$camss_legacy_config" > "$vi_layer/config-delta.patch" || test "$?" = 1
test "$(grep -Ec '^[+-](# )?CONFIG_' "$vi_layer/config-delta.patch")" = 2
node "$vi_assets/vi-boot-edit.mjs" - native-profile/packaging/native/prepare-storage-config-full733.sh.publication "$vi_layer/storage-linked-config.sh" storage
bash -n "$vi_layer/storage-linked-config.sh"
# olddefconfig must see the same ARM64 errata definitions as the linked Image.
UKE_VI_LEGACY_CONFIG="$vi_config" bash "$stable_737_assets/with-stable-source-rebase.sh" \
    "$PWD" "$stable_737_assets" "%{_uke_out}/linux-7.3.7-linked-kconfig.tsv" --arm64-kconfig-only \
    bash "$stable_738_assets/with-stable-source-rebase.sh" "$PWD" "$stable_738_assets" "%{_uke_out}/linux-7.3.8-linked-kconfig.tsv" --kconfig-only \
    bash "$mifc_authenticator_assets/with-uke-mi-fc2-linked-kconfig.sh" "$PWD" \
    "$mifc_authenticator_assets/0001-power-supply-uke-mi-fc2-authenticator.patch" -- \
    bash "$PWD/native-generated/uke-740/linked740.sh" "$vi_layer/storage-linked-config.sh" "$PWD" %{_uke_out} linked
for requirement in CONFIG_QCOM_UKE_ABL_DT=y CONFIG_PSI=y CONFIG_DRM_MSM=m \
    CONFIG_DRM_PANEL_XIAOMI_O82=m CONFIG_SM_DISPCC_8550=m \
    CONFIG_VIDEO_QCOM_IRIS=m CONFIG_SM_VIDEOCC_8550=m \
    CONFIG_DRM_FBDEV_EMULATION=y CONFIG_BACKLIGHT_KTZ8866=m \
    CONFIG_EXT4_FS=y CONFIG_F2FS_FS=y CONFIG_XFS_FS=y CONFIG_BTRFS_FS=y \
    CONFIG_QCOM_UKE_PLATFORM_PROFILE=y CONFIG_ACPI_PLATFORM_PROFILE=y \
    CONFIG_SND_SEQUENCER=m CONFIG_SND_SOC_UKE=m CONFIG_SND_SOC_FS19XX=m \
    CONFIG_PINCTRL_SM8650_LPASS_LPI=m CONFIG_PINCTRL_PALAWAN_LPASS_LPI=m CONFIG_FM19511_UKE=m \
    CONFIG_RC_CORE=m CONFIG_LIRC=y CONFIG_IR_SPI=m CONFIG_HW_RANDOM_QCOM=m \
    CONFIG_BLK_INLINE_ENCRYPTION=y CONFIG_SCSI_UFS_CRYPTO=y \
    CONFIG_QCOM_INLINE_CRYPTO_ENGINE=m; do
    grep -Fx "$requirement" %{_uke_out}/.config
done
grep -Fx '# CONFIG_PSI_DEFAULT_DISABLED is not set' %{_uke_out}/.config
test "$(cat %{_uke_out}/include/config/kernel.release)" = '%{krel}'
grep -aqF 'Linux version %{krel} ' %{_uke_out}/arch/arm64/boot/Image


# UKE_CAMERA_FULL7347_LINKED_BEGIN
sha256sum -c --strict --quiet camera-rom-report734-result/source.sha256
grep -aqF 'Uke camera ROM refusal:' %{_uke_out}/drivers/clk/qcom/camcc-sm7675.o
grep -aqF 'Uke camera ROM refusal:' %{_uke_out}/arch/arm64/boot/Image
(cd %{_uke_out};sha256sum drivers/clk/qcom/camcc-sm7675.o arch/arm64/boot/Image vmlinux) > camera-rom-report734-result/full-linked.sha256
# UKE_CAMERA_FULL7347_LINKED_END
# UKE_CAMERA_FULL7348_LINKED_BEGIN
sha256sum -c --strict --quiet camera-native7348-result/source.sha256
grep -aqF 'crm-native-plls' %{_uke_out}/drivers/clk/qcom/camcc-sm7675.o
grep -aqF 'crm-native-plls' %{_uke_out}/arch/arm64/boot/Image
(cd %{_uke_out};sha256sum drivers/clk/qcom/camcc-sm7675.o arch/arm64/boot/Image vmlinux) > camera-native7348-result/full-linked.sha256
# UKE_CAMERA_FULL7348_LINKED_END
# UKE_CAMERA_FULL7349_LINKED_BEGIN
sha256sum -c --strict --quiet camera-full7349-result/source.sha256
grep -aqF uke-front-calibration %{_uke_out}/arch/arm64/boot/Image
grep -aqF uke-front-calibration %{_uke_out}/arch/arm64/kernel/uke-abl.o
llvm-nm %{_uke_out}/drivers/clk/qcom/camcc-sm7675.o | awk '$NF=="qcom_sm7675_camcc_status"{found=1}END{exit !found}'
(cd %{_uke_out};sha256sum arch/arm64/kernel/uke-abl.o drivers/clk/qcom/camcc-sm7675.o drivers/media/platform/qcom/camss/{camss,camss-csiphy,camss-vfe-690,camss-vfe-780,camss-vfe-880-pp,camss-csid,camss-csid-gen3}.o arch/arm64/boot/Image vmlinux) > camera-full7349-result/full-linked.sha256
# UKE_CAMERA_FULL7349_LINKED_END
# UKE_CAMERA_FULL73410_LINKED_BEGIN
sha256sum -c --strict --quiet camera-full73410-result/source.sha256
grep -aqF uke-front-calibration %{_uke_out}/arch/arm64/boot/Image
cp camera-full7349-result/full-linked.sha256 camera-full73410-result/full-linked.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-full73410-result/full-linked.sha256")
# UKE_CAMERA_FULL73410_LINKED_END
# UKE_CAMERA_ICC_HF_FULL734_LINKED_BEGIN
sha256sum -c --strict --quiet camera-icc-hf734-result/full-source.sha256
for name in icc-rpmh qnoc-cliffs-usb; do
    object="%{_uke_out}/drivers/interconnect/qcom/$name.o"
    llvm-readelf -h "$object" | grep -F AArch64
    grep -Fx "kernel/drivers/interconnect/qcom/$name.ko" %{_uke_out}/modules.builtin
done
grep -aqF qnm_camnoc_hf %{_uke_out}/arch/arm64/boot/Image
(cd %{_uke_out}; sha256sum drivers/interconnect/qcom/{icc-rpmh,qnoc-cliffs-usb}.o arch/arm64/boot/Image vmlinux) > camera-icc-hf734-result/full-linked.sha256
# UKE_CAMERA_ICC_HF_FULL734_LINKED_END
# UKE_GUNYAH_WATCHDOG_FULL734_LINKED_BEGIN
llvm-readelf -h %{_uke_out}/drivers/watchdog/gunyah_wdt.o | grep -F AArch64
grep -Fx 'kernel/drivers/watchdog/gunyah_wdt.ko' %{_uke_out}/modules.builtin
(cd %{_uke_out}; sha256sum drivers/watchdog/gunyah_wdt.o arch/arm64/boot/Image vmlinux) > native-generated/gunyah-watchdog734/full-linked.sha256
# UKE_GUNYAH_WATCHDOG_FULL734_LINKED_END
printf 'UKE_BUILD_STAGE boot_bundle elapsed_s=%%d\n' "$((SECONDS-uke_build_start))"
%check
uke_check_start=$SECONDS
bash native-generated/early-charge/verify-early-charge.sh "%{_uke_out}/boot-initramfs.cpio.gz" \
    "%{_uke_out}/boot-image" "%{_uke_out}/linux.img" "%{_uke_out}/userdata.img"
cmp %{_uke_out}/Module.symvers "%{buildroot}%{_usrsrc}/kernels/%{krel}/Module.symvers"
cmp %{_uke_out}/.config "%{buildroot}%{_usrsrc}/kernels/%{krel}/.config"
bash native-generated/uke-kernel-devel/check.sh "%{buildroot}%{_usrsrc}/kernels/%{krel}" '%{krel}'
cmp native-generated/uke-coresight-cpu-737/uke-coresight-cpu-trace.conf \
    "%{buildroot}/usr/lib/modprobe.d/uke-coresight-cpu-trace-%{krel}.conf"
test ! -e "%{_uke_out}/boot-initramfs/usr/lib/modules/%{krel}/kernel/drivers/hwtracing/coresight/coresight-etm4x.ko.zst"
# Confirm both charging changes in the linked runtime, after restoring source layers.
charge_battery_module=%{_uke_out}/drivers/power/supply/qcom_battmgr.ko
charge_glink_module=%{_uke_out}/drivers/soc/qcom/pmic_glink.ko
llvm-readelf -h "$charge_battery_module" | grep -E 'Machine:.*AArch64'
llvm-readelf -h "$charge_glink_module" | grep -E 'Machine:.*AArch64'
llvm-nm --undefined-only "$charge_battery_module" | grep -E ' U pmic_glink_send_guarded$'
llvm-nm --defined-only "$charge_glink_module" | grep -E ' T pmic_glink_send_guarded$'
llvm-nm --undefined-only "$charge_battery_module" | grep -E ' U pmic_glink_client_session$'
llvm-nm --defined-only "$charge_glink_module" | grep -E ' T pmic_glink_client_session$'
grep -aFq 'restored charger RPC after PMIC transport replacement' "$charge_battery_module"
llvm-nm --undefined-only "$charge_glink_module" | grep -E ' U qcom_glink_trysend_atomic$'
grep -E ' [Tt] qcom_glink_trysend_atomic$' %{_uke_out}/System.map
llvm-objdump -dr --disassemble-symbols=qcom_battmgr_enable_worker "$charge_battery_module" |
    grep -E '[[:space:]]R_AARCH64_(CALL26|JUMP26)[[:space:]]+power_supply_changed$'
grep -Fx CONFIG_SM_GCC_CLIFFS=y %{_uke_out}/.config
grep -Fx kernel/drivers/clk/qcom/gcc-cliffs.ko %{_uke_out}/modules.builtin
llvm-readelf -h %{_uke_out}/drivers/clk/qcom/gcc-cliffs.o | grep -E 'Machine:.*AArch64'
llvm-readelf -h %{_uke_out}/drivers/clk/qcom/clk-rcg2.o | grep -E 'Machine:.*AArch64'
llvm-nm --defined-only %{_uke_out}/vmlinux | awk '$NF=="gcc_cliffs_dfs_clocks" { count++ } END { exit count!=1 }'
grep -Fx 'CONFIG_EFI_PARTITION=y' %{_uke_out}/.config
llvm-nm --undefined-only %{_uke_out}/block/partitions/efi.o | awk '$NF=="_dev_warn" { found=1 } END { exit !found }'
camera_streams=$PWD/native-generated/camera-streams
camss_assets=$PWD/native-generated/normal-camss-assets
# Signed RPM checks run in the required matching deploy-control build.
cmp %{_uke_out}/modules.builtin %{buildroot}/usr/lib/modules/%{krel}/modules.builtin
cmp %{_uke_out}/.config %{buildroot}/usr/lib/modules/%{krel}/config
bash native-generated/dm-verity/verify-modules.sh %{buildroot}/usr/lib/modules/%{krel}/config %{buildroot}/usr/lib/modules/%{krel} "%{krel}"
export SENEMOS_PUBLICATION_ABI='%{krel}'
# RPM executes this phase in a fresh shell after the build and install.
oss_controller_assets=$PWD/native-generated/oss-738
(cd "$oss_controller_assets"; sha256sum -c --strict SHA256SUMS)
bash "$oss_controller_assets/controllers.sh" --project-controllers "%{buildroot}/usr/lib/modules/%{krel}/config" >/dev/null
while IFS= read -r module; do
    llvm-readelf -h "%{_uke_out}/$module" | grep -F AArch64
    installed="%{buildroot}/usr/lib/modules/%{krel}/kernel/$module.zst"
    test -s "$installed"
    [[ $(modinfo -F vermagic "$installed") == "%{krel} "* ]]
    test -n "$(modinfo -F signer "$installed")"
done < "$oss_controller_assets/modules.list"
vi_layer=$PWD/native-generated/normal-vi-linked
mifc_authenticator_assets=$PWD/native-generated/uke-mi-fc2-authenticator-737
vi_config=$vi_layer/legacy-config/.config
test -s "$vi_config"
feedback_stage=$PWD/native-generated/fs19xx-feedback735
feedback_codec=$feedback_stage/candidate.c
feedback_module=%{_uke_out}/sound/soc/codecs/snd-soc-fs19xx.ko
printf '%s  %s\n' \
    b85984dd3b06d4ae83dd3499b8372b7924209462c37a9017e868d441917b2927 "$feedback_stage/parent.c" \
    6a3a88d307a91f89ad90c0a0e61c45bd3f2392f854bfc9ac38d045a576334bf1 "$feedback_codec" |
    sha256sum -c --strict --quiet -
for compiler in gcc clang; do
    CC="$compiler" bash %{SOURCE271} "$feedback_codec"
    CC="$compiler" SANITIZE=1 bash %{SOURCE271} "$feedback_codec"
done
llvm-readelf -h "$feedback_module" | grep -F AArch64
[[ $(modinfo -F vermagic "$feedback_module") == '%{krel} '* ]]
strings "$feedback_module" > "$feedback_stage/module-strings.txt"
grep -Fx 'Feedback Converter Status' "$feedback_stage/module-strings.txt"

(
set -o pipefail
check=native-generated/audio-power7352
git apply --reverse --check --whitespace=error %{SOURCE247}
bash native-generated/touch-ucsi735/overlay/check-layer.sh "$PWD" check native-generated/ucsi7353/prepared.sha256
for compiler in gcc clang; do
    CC="$compiler" bash native-generated/touch-ucsi735/overlay/ucsi-partner-pd-registration.sh "$PWD"
done
git apply --reverse --check --whitespace=error %{SOURCE254}
for compiler in gcc clang; do
    CC="$compiler" bash %{SOURCE248} "$PWD"
    CC="$compiler" bash %{SOURCE255} "$PWD" recheck
    CC="$compiler" bash %{SOURCE256} "$PWD"
done
for object in sound/soc/qcom/qdsp6/audioreach drivers/usb/typec/ucsi/{ucsi,psy,ucsi_glink}; do
    llvm-readelf -h "%{_uke_out}/$object.o" | grep -F AArch64
done
)
# UKE_SPEAKER_RGB_FULL734_CHECK_BEGIN
speaker_rgb_layer=$PWD/native-generated/speaker-rgb-input734/uke-speaker-rgb-source
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash "$speaker_rgb_layer/apply-speaker-rgb-full734.sh" "$PWD" "$speaker_rgb_layer" verify
# UKE_FS19XX_TELEMETRY734_CHECK_BEGIN
scenario_patch=$PWD/native-generated/scenario-layer/device-scenario.patch
(cd native-generated/scenario-layer; sha256sum -c --strict --quiet SHA256SUMS)
bash native-generated/scenario-layer/apply.sh "$PWD" verify
bash %{SOURCE261} "$PWD/native-generated/fs19xx-scenario735/parent" verify %{SOURCE259} %{SOURCE260}
git apply --reverse --check --whitespace=error %{SOURCE263}
iris_module=%{_uke_out}/drivers/media/platform/qcom/iris/qcom-iris.ko
llvm-readelf -h "$iris_module" | grep -F AArch64
llvm-nm --defined-only "$iris_module" | grep -E ' [Tt] iris_set_venc_slice_count$'
llvm-nm --defined-only "$iris_module" | grep -E ' [Tt] iris_set_layer_count_gen2$'
[[ $(modinfo -F vermagic "$iris_module") == '%{krel} '* ]]
bash %{SOURCE269} "$PWD" verify %{SOURCE240} %{SOURCE241} %{SOURCE242} %{SOURCE259} "$scenario_patch"
(
module="%{_uke_out}/sound/soc/qcom/qdsp6/snd-q6apm.ko"
[[ $(modinfo -F vermagic "$module") == '%{krel} '* ]]
llvm-readelf -h "$module" | grep -F AArch64
llvm-nm -g --defined-only "$module" > native-generated/fs19xx-telemetry734/apm-symbols.txt
for entry in enables prediction coil; do
    grep -E "[[:space:]]T[[:space:]]q6apm_fs19xx_read_$entry$" native-generated/fs19xx-telemetry734/apm-symbols.txt
done
strings "$module" > native-generated/fs19xx-telemetry734/apm-strings.txt
grep -Fx 'FS19xx DSP Prediction x10' native-generated/fs19xx-telemetry734/apm-strings.txt
grep -Fx 'FS19xx DSP Coil Temperature Q12' native-generated/fs19xx-telemetry734/apm-strings.txt
)
fs19xx_parent=$(bash %{SOURCE269} "$PWD" project %{SOURCE240} %{SOURCE241} %{SOURCE242} %{SOURCE259} "$scenario_patch")
bash "$PWD/native-generated/eva-runtime735/project-eva-smmu735.sh" "$PWD" "$fs19xx_parent" "$PWD/native-generated/eva-runtime735"
# UKE_FS19XX_TELEMETRY734_CHECK_END
for module in sound/soc/codecs/snd-soc-fs19xx drivers/leds/leds-uke-rgb; do
    [[ $(modinfo -F vermagic "%{_uke_out}/$module.ko") == '%{krel} '* ]]
done
# UKE_SPEAKER_RGB_FULL734_CHECK_END
# UKE_CAMERA_FULL73410_CHECK_BEGIN
sha256sum -c --strict --quiet camera-full73410-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-full73410-result/full-linked.sha256")
jq -e '.compiler_modes==4 and .actual_arm64_objects==1 and .readonly_helper_unchanged and .real_interconnect_tag_converter and (.physical_camera_accepted|not)' front-stage734-result/qualification.json
jq -e '.compiler_modes==4 and .board_predicate_projection and .phandles_remapped and (.contains_unit_data|not) and (.contains_eeprom_contents|not) and (.physical_camera_accepted|not)' front-observed734-result/qualification.json
# UKE_CAMERA_FULL73410_CHECK_END
# UKE_CAMERA_ICC_HF_FULL734_CHECK_BEGIN
sha256sum -c --strict --quiet camera-icc-hf734-result/full-source.sha256
(cd %{_uke_out}; sha256sum -c --strict --quiet "$OLDPWD/camera-icc-hf734-result/full-linked.sha256")
# UKE_CAMERA_ICC_HF_FULL734_CHECK_END
# UKE_GUNYAH_WATCHDOG_FULL734_CHECK_BEGIN
sha256sum -c --strict --quiet native-generated/gunyah-watchdog734/gunyah-watchdog-source/layer/post.sha256
(cd %{_uke_out}; sha256sum -c --strict --quiet "$OLDPWD/native-generated/gunyah-watchdog734/full-linked.sha256")
# UKE_GUNYAH_WATCHDOG_FULL734_CHECK_END
# UKE_CAMERA_FULL7349_CHECK_BEGIN
sha256sum -c --strict --quiet camera-full7349-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-full7349-result/full-linked.sha256")
jq -e '.compiler_modes==4 and .readonly_eeprom_only and .controller_then_quarantine_then_front and (.physical_camera_accepted|not)' front-eeprom734-result/qualification.json
# UKE_CAMERA_FULL7349_CHECK_END
# UKE_CAMERA_FULL7348_CHECK_BEGIN
sha256sum -c --strict --quiet camera-native7348-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-native7348-result/full-linked.sha256")
# UKE_CAMERA_FULL7348_CHECK_END
# UKE_CAMERA_FULL7347_CHECK_BEGIN
sha256sum -c --strict --quiet camera-rom-report734-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-rom-report734-result/full-linked.sha256")
# UKE_CAMERA_FULL7347_CHECK_END
# UKE_CAMERA_FULL7346_CHECK_BEGIN
camera_full5_parent=$(bash camera-full7346/camera-full5-legacy-view734.sh "$PWD")
sha256sum -c --strict --quiet camera-owner734-result/source.sha256 camera-owner734-result/retained.sha256
for family in owner rom startup floor composition caller;do
 test "$(wc -l < camera-owner734-result/$family-results.txt)" -ge 4
done
for marker in firmware-managed crm-rom crm-topology crm-startup crm-transport crm-attach;do
 grep -aqF "$marker" %{_uke_out}/drivers/clk/qcom/camcc-sm7675.o
done
llvm-readelf -h %{_uke_out}/drivers/clk/qcom/camcc-sm7675.o | grep -F AArch64
grep -Fx kernel/drivers/clk/qcom/camcc-sm7675.ko %{_uke_out}/modules.builtin
(cd %{_uke_out};sha256sum drivers/clk/qcom/camcc-sm7675.o arch/arm64/boot/Image vmlinux) > camera-owner734-result/full-linked.sha256
# UKE_CAMERA_FULL7346_CHECK_END
# UKE_DISPLAY_FULL7345_CHECK_BEGIN
test "$(grep -c '^PASS: display handoff' display-handoff734-result/native-results.txt)" = 4
sha256sum -c --strict --quiet display-handoff734-result/source.sha256
# UKE_DISPLAY_FULL7345_CHECK_END
# UKE_SUPER_FULL7344_CHECK_BEGIN
test "$(grep -c '^PASS: super root' super-root734-result/native-results.txt)" = 4
sha256sum -c --strict --quiet super-root734-result/source.sha256
bash full4/root15/tests/check-super-root-note734.sh %{_uke_out}/arch/arm64/boot/Image
test "$(jq -er .raw_image_sha256 %{_uke_out}/super-profiles.json)" = "$(sha256sum %{_uke_out}/arch/arm64/boot/Image | cut -d' ' -f1)"
test "$(jq -er .kernel_release %{_uke_out}/super-profiles.json)" = '%{krel}'
# UKE_SUPER_FULL7344_CHECK_END
# UKE_ABM_FULL7343_CHECK_BEGIN
test "$(grep -c '^PASS: native ABM' native-generated/abm734-native-results.txt)" = 4
sha256sum -c --strict --quiet abm734/src/display/abm734-post.sha256
llvm-nm %{_uke_out}/drivers/gpu/drm/msm/dsi/dsi_manager.o | awk '$NF=="qcom_uke_dsi_abm_register"{found=1}END{exit !found}'
llvm-nm %{_uke_out}/drivers/gpu/drm/panel/panel-xiaomi-o82.o | awk '$NF=="o82_abm_update"{found=1}END{exit !found}'
# UKE_ABM_FULL7343_CHECK_END
# UKE_STABLE734_FULL_CHECK_BEGIN
grep -Fxq 'CONFIG_LIVEPATCH=y' %{_uke_out}/.config
openssl x509 -in native-profile/src/livepatch/uke-livepatch-20261115.pem -outform DER | cmp - %{_uke_out}/certs/x509_certificate_list
%if "%{krel}" == "%{version}-%{normal_rpm_release}-unstable"
grep -Fxq 'CONFIG_MODULE_SIG_FORCE=y' %{_uke_out}/.config
test -s %{_uke_out}/module-signing.x509
cat %{_uke_out}/module-signing.x509 %{_uke_out}/certs/x509_certificate_list \
    native-generated/uke-test-module-cert-737/uke-test-cert.der > native-generated/uke-unstable-cert-list.der
perl -0777 -e '
    my ($certs, $image) = map {
        open my $file, "<:raw", $_ or die "$_: $!\n";
        scalar <$file>;
    } @ARGV;
    die "The expected certificate list was not linked into Image\n"
        unless defined $certs && length $certs && defined $image && index($image, $certs) >= 0;
' native-generated/uke-unstable-cert-list.der %{_uke_out}/arch/arm64/boot/Image
%endif
llvm-nm %{_uke_out}/vmlinux | awk '$NF=="klp_enable_patch"{found=1}END{exit !found}'
printf '%s  %s\n' "$(jq -er .after_encoder_sha256 native-profile/manifests/native-vrr734-20261115.json)" drivers/gpu/drm/msm/disp/dpu1/dpu_encoder.c | sha256sum -c --strict --quiet -
bash native-profile/tests/audio-identity734.sh "$PWD/native-profile" %{_uke_out}/sound/soc/qcom/uke-audio-card.ko
# UKE_STABLE734_FULL_CHECK_END
# UKE_CAMERA_FULL7346_VIEW_BEGIN
uke_hwkm_parent=$(bash camera-full7346/camera-hwkm-legacy-view7346.sh "$camera_full5_parent")
# UKE_CAMERA_FULL7346_VIEW_END
bash native-hardware/packaging/native/prepare-native-hardware-full733.sh.publication "$uke_hwkm_parent" %{_uke_out} check '%{buildroot}'
bash ssc-time-reference-full/packaging/native/prepare-ssc-time-reference-full733.sh.publication "$PWD" %{_uke_out} check '%{buildroot}'
# UKE_CAMERA_FULL7346_HWKM_BEGIN
bash hwkm-early/packaging/native/prepare-hwkm-early733.sh.publication "$camera_full5_parent" %{_uke_out} check '%{buildroot}'
# UKE_CAMERA_FULL7346_HWKM_END
bash qtee-information/packaging/native/prepare-qtee-information733.sh.publication "$PWD" %{_uke_out} check '%{buildroot}'
uke_native_parent=$(bash native-hardware/packaging/native/native-hardware-legacy-view733.sh "$uke_hwkm_parent")
bash native-profile/packaging/native/prepare-storage-config-full733.sh.publication "$PWD" %{_uke_out} check '%{buildroot}'
proximity_parent=$(bash native-profile/packaging/native/proximity-abi-legacy-view733.sh "$uke_native_parent")
heading_parent=$(bash native-profile/packaging/native/heading-legacy-view733.sh "$proximity_parent")
buffer_parent=$(bash native-profile/packaging/native/quaternion-buffer-legacy-view733.sh "$heading_parent")
quaternion_parent=$(bash native-profile/packaging/native/quaternion-legacy-view733.sh "$buffer_parent")
gravity_parent=$(bash native-profile/packaging/native/gravity-legacy-view733.sh "$quaternion_parent")
# UKE_FS19XX_TELEMETRY734_PROJECTION_BEGIN
fs19xx_gravity_parent=$(bash %{SOURCE269} "$gravity_parent" project %{SOURCE240} %{SOURCE241} %{SOURCE242} %{SOURCE259} "$scenario_patch")
# UKE_FS19XX_TELEMETRY734_PROJECTION_END
bash native-profile/packaging/native/check-dual-light-delivery733.sh.publication "$gravity_parent" %{_uke_out} linked
bash native-profile/packaging/native/check-dual-light-binding733.sh "$gravity_parent" objects
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-stable733.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-stable733.sh.publication "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-stop-deadline733.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-stop-deadline733.sh.publication "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# Preserve the signed parent source and lifetime checks. Match the linked object
# to the default workqueue selected by the final dock/audio source layer.
pcm_parent_check=native-profile/packaging/native/check-pcm-period733.sh.publication
pcm_runtime_check=native-generated/pcm-period-linked-dfl.sh
test ! -e "$pcm_runtime_check"
awk '
    /^for symbol in queue_work_on system_unbound_wq cancel_work_sync snd_pcm_period_elapsed;do$/ {
        print "if grep -Eq \" U system_unbound_wq\\$\" \"$work/imports\"; then"
        print "    echo \"Unexpected unbound PCM workqueue import in linked q6apm-dai.\" >&2"
        print "    exit 1"
        print "fi"
        sub(/system_unbound_wq/, "system_dfl_wq")
        changed++
    }
    { print }
    END { exit changed != 1 }
' "$pcm_parent_check" > "$pcm_runtime_check"
bash -n "$pcm_runtime_check"
bash "$pcm_runtime_check" "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-enable-readback733.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-enable-readback733.sh.publication "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
bash native-profile/packaging/native/check-memory-compression733.sh.publication "$gravity_parent" %{_uke_out} linked
bash native-profile/packaging/native/check-hall-initial733.sh.publication "$gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-protected-stop731.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-protected-stop731.sh "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-client-byte-ready731.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-client-byte-ready731.sh "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-client-data731.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-client-data731.sh "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
eva_assets=$PWD/native-generated/eva-runtime735
bash -x "$eva_assets/check-eva-linked735.sh" "$PWD" %{_uke_out} "$eva_assets"
test ! -e %{_uke_out}/boot-initramfs/usr/lib/modules/%{krel}/kernel/drivers/media/platform/qcom/sm7675-eva.ko.zst
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-oob-objects731.sh "$PWD" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-oob-objects731.sh "$fs19xx_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
bash "$mifc_authenticator_assets/with-uke-mi-fc2-linked-kconfig.sh" "$PWD" \
    "$mifc_authenticator_assets/0001-power-supply-uke-mi-fc2-authenticator.patch" -- \
    bash native-profile/tests/migration-boot-config-boundary731.sh.publication "$PWD" "$PWD/native-generated/normal-vi-linked/legacy-config"
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-migration-cohort731.sh "$gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
cohort=native-profile/packaging/native/check-migration-cohort731.sh.publication
awk '/^( "\$before\/[.]config" |bash .*nfc-cohort-config731[.]sh" )"\$out\/[.]config" / {
    sub(/"\$out\/[.]config"/, "\"$UKE_VI_LEGACY_CONFIG\"")
    matches++
} {print} END {exit matches!=2}' "$cohort" > "$vi_layer/migration-linked-config.sh"
bash -n "$vi_layer/migration-linked-config.sh"
# The audio projection shares arch/arm64 with the prepared source tree.
stable_738_assets=$PWD/native-generated/uke-linux-738-rebase
test "$PWD/arch/arm64/Kconfig" -ef "$fs19xx_gravity_parent/arch/arm64/Kconfig"
[[ $(realpath -e "$PWD/drivers/power/supply/Kconfig") == "$(realpath -e "$fs19xx_gravity_parent/drivers/power/supply/Kconfig")" ]]
stable_737_assets=$PWD/native-generated/uke-linux-737-rebase
UKE_VI_LEGACY_CONFIG="$vi_config" bash "$stable_737_assets/with-stable-source-rebase.sh" \
    "$PWD" "$stable_737_assets" "%{_uke_out}/linux-7.3.7-linked-cohort-kconfig.tsv" --arm64-kconfig-only \
    bash "$stable_738_assets/with-stable-source-rebase.sh" "$PWD" "$stable_738_assets" "%{_uke_out}/linux-7.3.8-linked-cohort-kconfig.tsv" --kconfig-only \
    bash "$mifc_authenticator_assets/with-uke-mi-fc2-linked-kconfig.sh" "$PWD" \
        "$mifc_authenticator_assets/0001-power-supply-uke-mi-fc2-authenticator.patch" -- \
    bash "$vi_layer/migration-linked-config.sh" "$fs19xx_gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
grep -Fxq 'CONFIG_SND_SOC_FS19XX_UKE_VI_DIAGNOSTIC=y' %{_uke_out}/.config
grep -Fxq '# CONFIG_SND_SOC_FS19XX_UKE_QUALIFIED_GAIN is not set' %{_uke_out}/.config
audio_firmware=%{buildroot}/usr/lib/firmware/%{krel}/qcom
bash native-generated/uke-73630-candidates/features/audioreach-compressed-playback/packaging/verify-compressed-topologies.sh \
    "$audio_firmware/sm7675" "$audio_firmware/uke%{uke_seed_version}-%{senemos_build_release}u/POCO-Pad-X1-tplg.bin"
protected_package=native-profile/tests/audio-protected-package-contract.sh.publication
protected_vi_package=$(mktemp native-profile/tests/audio-protected-package-vi.XXXXXXXX)
[[ $(grep -Fxc 'test -s "$first";cmp "$first" "$second"' "$protected_package") == 1 ]]
sed 's|^test -s "\$first";cmp "\$first" "\$second"$|test -s "$first";cmp "$firmware/sm7675/POCO-Pad-X1-VI-tplg.bin" "$second"|' "$protected_package" > "$protected_vi_package"
bash -n "$protected_vi_package"
bash "$protected_vi_package" "%{buildroot}" "%{_uke_out}" "$PWD/native-generated" "%{krel}"
rm -- "$protected_vi_package"
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-speaker-inclusion.sh "$PWD" linked %{_uke_out}
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-speaker-inclusion.sh.publication "$fs19xx_parent" linked %{_uke_out}
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-cumulative-camera731.sh "$gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash "$camera_streams/check-cumulative-camera-builtins.sh" \
    native-profile/packaging/native/check-cumulative-camera731.sh.publication "$fs19xx_gravity_parent" %{_uke_out}
# UKE_FS19XX_TELEMETRY734_RETAINED_END
# UKE_FS19XX_TELEMETRY734_PRIOR_CHECK:bash native-profile/packaging/native/check-camera-next731.sh "$gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_BEGIN
bash native-profile/packaging/native/check-camera-next731.sh "$fs19xx_gravity_parent" %{_uke_out} linked
# UKE_FS19XX_TELEMETRY734_RETAINED_END
cmp native-profile/src/camera/camcc-sm7675.c "$uke_native_parent/drivers/clk/qcom/camcc-sm7675.c"
cmp native-profile/src/camera/provider/sysfs-driver-camcc-sm7675 Documentation/ABI/testing/sysfs-driver-camcc-sm7675
dual_light_legacy=$(bash native-profile/packaging/native/dual-light-legacy-view733.sh "$gravity_parent")
cmp native-profile/src/sensors/uke-ssc-iio.c "$dual_light_legacy/drivers/iio/common/uke-ssc/uke-ssc-iio.c"
cmp native-profile/src/sensors/sysfs-driver-uke-ssc "$gravity_parent/Documentation/ABI/testing/sysfs-driver-uke-ssc"
llvm-nm %{_uke_out}/drivers/iio/common/uke-ssc/uke-ssc-iio.o > native-generated/ssc-observation-symbols.txt
for field in service_count lookup_fault suspended client_connected declared_sensors discovered_sensors ready_sensors registered_sensors last_error last_error_stage; do
 grep -Eq "[[:space:]]ssc_${field}_show$" native-generated/ssc-observation-symbols.txt
done
cmp native-profile/src/nfc/fm19511-uke.c drivers/misc/fm19511-uke.c
grep -Fx CONFIG_PM_SLEEP=y %{_uke_out}/.config
test -s %{_uke_out}/drivers/misc/fm19511-uke.o
llvm-nm -u %{_uke_out}/drivers/misc/fm19511-uke.o > native-generated/fm19511-undefined.txt
if grep -Eq ' (device_wakeup_enable|device_wakeup_disable|dev_pm_set_wake_irq|dev_pm_clear_wake_irq)$' native-generated/fm19511-undefined.txt; then exit 1; fi
grep -Eq ' pm_wakeup_dev_event$' native-generated/fm19511-undefined.txt
bash native-profile/tests/native-firewall-builtins-contract.sh native-profile/tests/native-firewall-contract.sh native-profile/configs/nfc-cdsp-reference.config
bash native-profile/tests/waydroid-network-built731.sh %{_uke_out} native-profile/configs/waydroid-network.config
bash native-profile/tests/nfc-cohort-config731.sh "$vi_config" native-generated/migration-manager-linked-waydroid/.config
test -s %{_uke_out}/drivers/hid/hid-nanosic-uke.o
grep -aqF "Cannot register pogo touchpad:" "%{_uke_out}/drivers/hid/hid-nanosic-uke.ko"
test -s %{_uke_out}/drivers/remoteproc/qcom_q6v5_pas.o

printf '%%s  %%s\n' a356b29e812917478125d512bc9740f0f95ad96131bc2eb0d2dd39137989a545 native-profile/src/boot/uke-pstore-dt.h \
    a6e07cdf0cdbf82f3c1ce935f7486600ad83e70c84b0686bcb50a4d28ab5a4d9 native-profile/tests/pstore-fdt731-contract.sh | sha256sum -c --strict --quiet -
cmp native-profile/src/boot/uke-pstore-dt.h boot-recipe/src/boot/uke-pstore-dt.h
cmp native-profile/tests/pstore-fdt731-contract.sh boot-recipe/tests/pstore-fdt731-contract.sh
bash native-profile/tests/pstore-fdt731-contract.sh
ramoops_assets=$PWD/native-generated/uke-736-runtime
bash "$ramoops_assets/apply-ramoops-mapping.sh" verify "$PWD" "$ramoops_assets"
test "$(grep -Fc 'ret = uke_pstore_graph(output);' arch/arm64/kernel/uke-abl.c)" = 1
grep -aqF 'max-reason' %{_uke_out}/arch/arm64/kernel/uke-abl.o
grep -aqF 'no-map' %{_uke_out}/arch/arm64/kernel/uke-abl.o
sha256sum -c --strict --quiet native-generated/nfc-cdsp-before-reference/historical-inputs.sha256
toolchain_assets=$PWD/native-generated/fedora-llvm-23.1.8/overlay
sha256sum -c --strict "$toolchain_assets/before.sha256"
git apply --check --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
git apply --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
sha256sum -c --strict "$toolchain_assets/after.sha256"
bash native-profile/tests/cdsp-pogo-toolchain-contract.sh native-generated/nfc-cdsp-before-reference/historical.config
bash native-profile/tests/cdsp-pogo-config-contract.sh native-generated/nfc-cdsp-before-reference/historical.config
sha256sum -c --strict "$toolchain_assets/after.sha256"
git apply --reverse --check --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
git apply --reverse --whitespace=error "$toolchain_assets/cdsp-pogo-accept-fedora-llvm-23.1.8.patch"
sha256sum -c --strict "$toolchain_assets/before.sha256"
bash native-profile/tests/governor-config-contract.sh native-generated/nfc-cdsp-before-reference/.config native-generated/nfc-cdsp-reference/.config
bash native-generated/with-front-eeprom-delay.sh "$PWD" %{SOURCE568} bash -euc '
    rpm -q dt-schema
    dt-doc-validate Documentation/devicetree/bindings/eeprom/at24.yaml
    CC=clang bash native-profile/tests/at24-vcc731-contract.sh native-generated/at24-before731 "$PWD"
    CC=clang bash native-profile/tests/front-eeprom-fdt731-contract.sh
'
grep -aqF 'vcc-power-on-delay-us' %{_uke_out}/arch/arm64/kernel/uke-abl.o
grep -aqF 'vcc-power-on-delay-us' %{_uke_out}/drivers/nvmem/at24.o
test -s %{_uke_out}/drivers/regulator/qcom-rpmh-regulator-uke.o
llvm-readelf -h %{_uke_out}/drivers/regulator/qcom-rpmh-regulator-uke.o | grep -F AArch64
# UKE_CAMERA_FULL7349_ADMISSION_BEGIN
# UKE_CAMERA_FULL7349_ADMISSION_END
test -s %{_uke_out}/drivers/nvmem/at24.o
llvm-readelf -h %{_uke_out}/drivers/nvmem/at24.o | grep -F AArch64
llvm-nm %{_uke_out}/drivers/nvmem/at24.o | awk '$NF=="at24_read" {found=1} END {exit !found}'
test -s %{_uke_out}/drivers/i2c/busses/i2c-qcom-cci.o
llvm-readelf -h %{_uke_out}/drivers/i2c/busses/i2c-qcom-cci.o | grep -F AArch64
llvm-nm %{_uke_out}/drivers/i2c/busses/i2c-qcom-cci.o | awk '$NF=="cci_probe" {found=1} END {exit !found}'
bash native-profile/tests/camcc-controller-linked731-check.sh.publication %{_uke_out} %{buildroot} '%{krel}'
bash "$camera_streams/check-camss-camera-builtins.sh" "$camss_assets" %{_uke_out} '%{krel}' %{buildroot}
bash "$camera_streams/check-camera-sensor-builtins.sh" %{_uke_out} %{buildroot} '%{krel}'
grep -Fx CONFIG_QCOM_GDSC=y %{_uke_out}/.config
test -s %{_uke_out}/drivers/clk/qcom/gdsc.o
llvm-readelf -h %{_uke_out}/drivers/clk/qcom/gdsc.o | grep -E 'Machine:.*AArch64'
bash native-profile/tests/touch-gesture-ack-package-contract.sh "$PWD" %{_uke_out}
bash native-profile/tests/ath11k-regulatory-status-package-contract.sh "$PWD" %{_uke_out}
bash native-profile/packaging/native/check-shipping-audio733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/check-avr-transaction733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/check-rproc-event733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/check-speaker-quad733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/check-proximity-input733.sh "$gravity_parent" %{_uke_out} linked
bash native-profile/packaging/native/check-rproc-count733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/prepare-mst-power-delivery733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/prepare-surround-full733.sh.publication "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/prepare-pcm-surround-full733.sh "$PWD" %{_uke_out} linked
bash native-profile/packaging/native/prepare-gravity-full733.sh.publication "$quaternion_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-quaternion-full733.sh.publication "$buffer_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-quaternion-buffer-full733.sh.publication "$heading_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-heading-full733.sh.publication "$proximity_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-proximity-abi-full733.sh.publication "$uke_native_parent" %{_uke_out} linked
charge_observe_parent=$(bash native-profile/packaging/native/charge-observe-legacy-view733.sh "$PWD")
charge_demand_parent=$(bash native-profile/packaging/native/charge-demand-legacy-view733.sh "$charge_observe_parent")
charge_standard_parent=$(bash native-profile/packaging/native/charge-standard-legacy-view733.sh "$charge_demand_parent")
battery_event_parent=$(bash native-profile/packaging/native/battery-event-legacy-view733.sh "$charge_standard_parent")
bash native-profile/packaging/native/prepare-charge-online-full733.sh.publication "$battery_event_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-battery-event-full733.sh.publication "$charge_observe_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-charge-standard-full733.sh.publication "$charge_demand_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-charge-demand-full733.sh.publication "$charge_observe_parent" %{_uke_out} linked
bash native-profile/packaging/native/prepare-charge-observe-full733.sh.publication "$PWD" %{_uke_out} linked
# Read-only inspections of independent objects. Reap every task on failure.
uke_check_pids=()
bash native-profile/tests/hardware1900-package-contract.sh "$PWD" %{_uke_out} &
uke_check_pids+=("$!")
bash native-profile/tests/nfc-ir-v2-package-contract.sh %{_uke_out} &
uke_check_pids+=("$!")
bash native-profile/tests/ssc-package-contract.sh %{_uke_out} &
uke_check_pids+=("$!")
grep -Fx 'CONFIG_ANDROID_BINDER_IPC=y' %{_uke_out}/.config
grep -Fx 'CONFIG_ANDROID_BINDERFS=y' %{_uke_out}/.config
grep -Fx 'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' %{_uke_out}/.config
grep -Fx 'CONFIG_MEMFD_CREATE=y' %{_uke_out}/.config
test -s %{_uke_out}/drivers/android/binder.o
test -s %{_uke_out}/drivers/android/binderfs.o
grep -Eq ' [tT] binder_init$' %{_uke_out}/System.map
grep -Eq ' [tT] init_binderfs$' %{_uke_out}/System.map
bash native-profile/tests/memlat-package-contract.sh %{_uke_out} &
uke_check_pids+=("$!")
uke_check_rc=0
for pid in "${uke_check_pids[@]}"; do wait "$pid" || uke_check_rc=1; done
test "$uke_check_rc" = 0
bash native-profile/tests/kernel-hardening-config-contract.sh %{_uke_out}/.config
test ! -e %{_uke_out}/certs/signing_key.pem

bash native-hardware/packaging/native/prepare-native-hardware-full733.sh.publication "$uke_hwkm_parent" %{_uke_out} sealed
bash ssc-time-reference-full/packaging/native/prepare-ssc-time-reference-full733.sh.publication "$PWD" %{_uke_out} sealed
# UKE_CAMERA_FULL7346_HWKM_BEGIN
bash hwkm-early/packaging/native/prepare-hwkm-early733.sh.publication "$camera_full5_parent" %{_uke_out} sealed
# UKE_CAMERA_FULL7346_HWKM_END
bash qtee-information/packaging/native/prepare-qtee-information733.sh.publication "$PWD" %{_uke_out} sealed

# UKE_CAMERA_FULL7346_SEALED_BEGIN
sha256sum -c --strict --quiet camera-owner734-result/source.sha256 camera-owner734-result/retained.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-owner734-result/full-linked.sha256")
cmp %{_uke_out}/arch/arm64/boot/Image %{buildroot}/usr/lib/modules/%{krel}/vmlinuz
# UKE_CAMERA_FULL7346_SEALED_END
bash native-generated/uke-740/recovery/check-pair.sh %{buildroot}/usr/lib/modules/%{krel}/vmlinuz %{buildroot}/usr/share/senemos/uke/%{krel}/recovery-v4.img
# Inherited installers compare the exact source record in the staging root.
# Publish the normal ABI's verified runtime record after those checks finish.
install -m644 native-generated/normal-source-composition.json %{buildroot}/usr/share/senemos/uke/%{krel}/source-composition.json
bash %{SOURCE398} %{_specdir}/%{name}.spec %{buildroot} %{krel} %{normal_parent_copr}
bash "$PWD/native-generated/q6apm-playback-queue735/q6apm-playback-delivery735.sh" restore "$PWD" %{_uke_out}
printf 'UKE_BUILD_STAGE package_checks elapsed_s=%%d\n' "$((SECONDS-uke_check_start))"
%install
uke_install_start=$SECONDS
proof=%{_uke_out}/unified-boot-proof
(cd "$proof" && sha256sum -c --strict --quiet SHA256SUMS)
cmp "$proof/modules.sha256" %{_uke_out}/modules.sha256
jq -e --arg profile axionos-2.9-20261123-uke '.proof_only == true and .payloads[1].profile_id == $profile and .android_bootstrap.profile_id == $profile and (.proof_source_commit | test("^[0-9a-f]{40}$"))' "$proof/unified-boot-manifest.json" > /dev/null
test "$(jq -er .module_certificate_sha256 "$proof/unified-boot-manifest.json")" = "$(sha256sum %{_uke_out}/module-signing.x509 | cut -d " " -f1)"
test "$(jq -er .proof_source_commit "$proof/unified-boot-manifest.json")" = 592aaf4e0e5663bb26f577c06272f5a13d26d1f4
grep -Fxq 'CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"' "$proof/.config"
printf 'Unified boot build checks passed\n'
export SENEMOS_PUBLICATION_ABI='%{krel}'
printf '%%s  %%s\n' 549a5827f2cab21b45a4be5bb740bffb35a2306a1bc4f5dcdbcdc5e414bbab9b %{SOURCE409} 6b8e63a13d9968f656220294d0c018f1757aaf65052aca20eda7b7c4af4dbb08 %{SOURCE410} 6561c6944c4d773f86eebe88f1310e303a4ea7569bd2dc222d44e72d064380f5 %{SOURCE411} | sha256sum -c --strict --quiet -
dtbo_receipt=$(mktemp)
rpm2cpio %{SOURCE411} |
    cpio -i --quiet --to-stdout './usr/share/uke-kernel-migration-check/recovered-dtbo-fold/qualification.txt' > "$dtbo_receipt"
grep -Fxq 'Native ARM64 package metadata, all content attributes, exact predecessor replacement and restoration in isolated RPM database passed.' "$dtbo_receipt"
grep -Fxq '6b8e63a13d9968f656220294d0c018f1757aaf65052aca20eda7b7c4af4dbb08  install-normal-recovered-dtbo.sh' "$dtbo_receipt"
grep -Fxq '549a5827f2cab21b45a4be5bb740bffb35a2306a1bc4f5dcdbcdc5e414bbab9b  uke-senemos-dtbo-1.0-1.fc46.aarch64.rpm' "$dtbo_receipt"
rm -- "$dtbo_receipt"
bash %{SOURCE410} %{SOURCE409} %{SOURCE204} %{buildroot}
# UKE_CAMERA_FULL73410_INSTALL_BEGIN
sha256sum -c --strict --quiet camera-full73410-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-full73410-result/full-linked.sha256")
front_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-front-stage73410
install -d "$front_support"
install -m644 %{SOURCE229} "$front_support/full-qualification.json"
install -m644 camera-full73410-result/*.sha256 "$front_support/"
for name in front-stage734 front-observed734;do
 install -d "$front_support/$name"
 install -m644 "$name-result/"{results.txt,qualification.json} "$front_support/$name/"
done
install -m644 front-stage734-result/{source.sha256,native-objects.sha256,disabled-results.txt} "$front_support/front-stage734/"
install -m644 front-observed734-result/profile.sha256 "$front_support/front-observed734/"
install -m644 camera-full73410/front-stage734/src/camera/front-stage734/{pre.sha256,post.sha256,late-stage.patch} "$front_support/front-stage734/"
# UKE_CAMERA_FULL73410_INSTALL_END
# UKE_CAMERA_ICC_HF_FULL734_INSTALL_BEGIN
icc_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-icc-hf734
install -d "$icc_support"
install -m644 camera-icc-hf734-result/{qualification.json,source.sha256,full-source.sha256,full-linked.sha256} "$icc_support/"
# UKE_CAMERA_ICC_HF_FULL734_INSTALL_END
# UKE_GUNYAH_WATCHDOG_FULL734_INSTALL_BEGIN
watchdog_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/gunyah-watchdog734
install -d "$watchdog_support"
install -m644 native-generated/gunyah-watchdog734/proof/usr/share/uke-gunyah-watchdog-source-check/{qualification.json,post.sha256} "$watchdog_support/"
install -m644 native-generated/gunyah-watchdog734/full-linked.sha256 "$watchdog_support/"
# UKE_GUNYAH_WATCHDOG_FULL734_INSTALL_END
# UKE_CAMERA_FULL7349_INSTALL_BEGIN
sha256sum -c --strict --quiet camera-full7349-result/source.sha256
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-full7349-result/full-linked.sha256")
receive_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-front7349
install -d "$receive_support"
install -m644 %{SOURCE226} "$receive_support/full-qualification.json"
install -m644 camera-full7349-result/*.sha256 "$receive_support/"
for name in camss-lite734 phy-power734 csid-irq734 csid-stream734 front-eeprom734;do
 install -d "$receive_support/$name"
 install -m644 "$name-result/"{source.sha256,native-objects.sha256,results.txt,qualification.json} "$receive_support/$name/"
done
install -m644 camera-full7349/src/camera/front-eeprom734/{pre.sha256,post.sha256,activation.patch} "$receive_support/front-eeprom734/"
# UKE_CAMERA_FULL7349_INSTALL_END
# UKE_CAMERA_FULL7348_INSTALL_BEGIN
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-native7348-result/full-linked.sha256")
sha256sum -c --strict --quiet camera-native7348-result/source.sha256
native_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-native7348
install -d "$native_support"
install -m644 %{SOURCE223} "$native_support/full-qualification.json"
install -m644 camera-native7348-result/*.sha256 "$native_support/"
for name in odd parent;do
 install -d "$native_support/$name"
 install -m644 camera-$name'734-result/'{source.sha256,native-objects.sha256,results.txt,qualification.json} "$native_support/$name/"
 install -m644 camera-full7348/camera-$name'734/'{source-commit,SHA256SUMS} "$native_support/$name/"
done
install -m644 camera-parent734-result/passive-results.txt "$native_support/parent/"
# UKE_CAMERA_FULL7348_INSTALL_END
# UKE_CAMERA_FULL7347_INSTALL_BEGIN
(cd %{_uke_out};sha256sum -c --strict --quiet "$OLDPWD/camera-rom-report734-result/full-linked.sha256")
sha256sum -c --strict --quiet camera-rom-report734-result/source.sha256
rom_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-rom-report734
install -d "$rom_support"
install -m644 %{SOURCE220} "$rom_support/full-qualification.json"
install -m644 camera-rom-report734-result/{source.sha256,parent-source.sha256,current-source.sha256,native-objects.sha256,reporter-results.txt,composition-results.txt,qualification.json,full-linked.sha256} "$rom_support/"
install -m644 camera-full7347/camera-rom-report734/{source-commit,SHA256SUMS} "$rom_support/"
# UKE_CAMERA_FULL7347_INSTALL_END
# UKE_CAMERA_FULL7346_INSTALL_BEGIN
camera_full5_parent=$(bash camera-full7346/camera-full5-legacy-view734.sh "$PWD")
camera_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/camera-native734
install -d "$camera_support"
install -m644 %{SOURCE217} "$camera_support/full-qualification.json"
install -m644 camera-owner734-result/{source.sha256,retained.sha256,native-objects.sha256,owner-results.txt,rom-results.txt,startup-results.txt,floor-results.txt,composition-results.txt,caller-results.txt,qualification.json} "$camera_support/"
install -m644 camera-owner734-result/parent-camcc-sm7675.c "$camera_support/parent-provider.c"
install -m644 camera-full7346/camera-owner734/{source-commit,SHA256SUMS} "$camera_support/"
# UKE_CAMERA_FULL7346_INSTALL_END
# UKE_DISPLAY_FULL7345_INSTALL_BEGIN
wake_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/wake-reliability
install -d "$wake_support"
install -m644 native-generated/wake-reliability/{before.sha256,after.sha256,objects.sha256,objects.log} "$wake_support/"
display_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/display-handoff734
install -d "$display_support"
install -m644 %{SOURCE214} "$display_support/full-qualification.json"
install -m644 display-handoff734-result/{source.sha256,native-objects.sha256,native-results.txt,qualification.json,parent-uke-dispcc-votes.c} "$display_support/"
# UKE_DISPLAY_FULL7345_INSTALL_END
# UKE_SUPER_FULL7344_INSTALL_BEGIN
super_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/super-root734
install -d "$super_support"
install -m644 %{SOURCE211} "$super_support/qualification.json"
install -m644 super-root734-result/{source.sha256,native-objects.sha256,native-results.txt} "$super_support/"
install -m644 boot-recipe/lock.json "$super_support/boot-source-lock.json"
install -Dm755 %{_uke_out}/boot-image %{buildroot}/usr/lib/senemos/kernel-updates/%{krel}/boot-image
install -m644 %{_uke_out}/super-profiles.json %{buildroot}/usr/lib/senemos/kernel-updates/%{krel}/
# UKE_SUPER_FULL7344_INSTALL_END
# UKE_ABM_FULL7343_INSTALL_BEGIN
abm_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support/abm734
install -d "$abm_support"
install -m644 %{SOURCE207} "$abm_support/qualification.json"
install -m644 abm734/src/display/{abm734-parent.sha256,abm734-post.sha256} native-generated/abm734-native-results.txt "$abm_support/"
# UKE_ABM_FULL7343_INSTALL_END
# UKE_STABLE734_FULL_INSTALL_BEGIN
build_support=%{buildroot}/usr/share/senemos/uke/%{krel}/build-support
install -d "$build_support"
install -m644 %{_uke_out}/Module.symvers "$build_support/"
install -m644 %{_uke_out}/include/generated/{utsrelease.h,compile.h} "$build_support/"
install -m644 %{SOURCE202} "$build_support/qualification.json"
install -m644 native-profile/src/livepatch/uke-livepatch-20261115.pem "$build_support/"
# UKE_STABLE734_FULL_INSTALL_END
# UKE_CAMERA_FULL7346_VIEW_BEGIN
uke_hwkm_parent=$(bash camera-full7346/camera-hwkm-legacy-view7346.sh "$camera_full5_parent")
# UKE_CAMERA_FULL7346_VIEW_END
uke_native_parent=$(bash native-hardware/packaging/native/native-hardware-legacy-view733.sh "$uke_hwkm_parent")
install -Dm644 native-profile/README.md %{buildroot}%{_docdir}/%{name}/%{krel}/README.md
install -Dm644 %{SOURCE7} %{buildroot}%{_docdir}/%{name}-singleboot/SINGLEBOOT.md
install -Dm644 %{SOURCE8} %{buildroot}%{_licensedir}/%{name}-singleboot/LICENSE
install -d %{buildroot}/usr/share/senemos/uke %{buildroot}/usr/lib/senemos
cat > %{buildroot}/usr/share/senemos/uke/singleboot.json <<'EOF'
{
  "schema_version": 1,
  "package": "%{name}-singleboot",
  "kernel_release": "%{krel}",
  "root_partition": "userdata",
  "root_filesystem": "f2fs",
  "boot_selector": "senemos.root=userdata",
  "boot_image": "/usr/lib/senemos/kernel-updates/%{krel}/userdata.img",
  "automatic_kernel_activation": false
}
EOF
ln -s kernel-updates/%{krel}/userdata.img %{buildroot}/usr/lib/senemos/default-boot.img
export ARCH=arm64 LLVM=1
mkdir -p %{buildroot}/usr/lib/modules
cp -a %{_uke_out}/boot-modules/lib/modules/%{krel} %{buildroot}/usr/lib/modules/
install -Dm644 native-generated/uke-coresight-cpu-737/uke-coresight-cpu-trace.conf \
    "%{buildroot}/usr/lib/modprobe.d/uke-coresight-cpu-trace-%{krel}.conf"
module_dir=%{buildroot}/usr/lib/modules/%{krel}
[[ $(stat -c '%%a' "$module_dir") == 755 && $(stat -c '%%a' "$module_dir/kernel") == 755 ]]
install -m644 %{_uke_out}/arch/arm64/boot/Image "$module_dir/vmlinuz"
install -m644 %{_uke_out}/.config "$module_dir/config"
install -m644 %{_uke_out}/System.map "$module_dir/System.map"
install -Dm755 native-generated/uke-hwkm-luks-738/uke-hwkm-offline "%{buildroot}/usr/libexec/senemos-uke/%{krel}/uke-hwkm-luks"
for file in root-policy root-setup root-shutdown root-convert; do
  install -Dm755 native-generated/uke-hwkm-luks-738/boot/$file "%{buildroot}/usr/libexec/senemos-uke/%{krel}/$file"
done
mkdir -p "$module_dir/dtb/qcom" "$module_dir/dtb/overlays"
install -m644 %{_uke_out}/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb "$module_dir/dtb/qcom/"
install -m644 native-generated/display.dtbo "$module_dir/dtb/overlays/uke-o82-oem-modes.dtbo"
install -m644 native-generated/uke-o82-builtin-p3.dtbo "$module_dir/dtb/overlays/uke-o82-builtin-p3.dtbo"
depmod -b %{buildroot} -m /usr/lib/modules -a %{krel}
identity=%{buildroot}/usr/share/senemos/uke/%{krel}
install -Dm644 %{_uke_out}/uke-recovery-pair/recovery-v4.unsigned "$identity/recovery-v4.img"
install -Dm644 %{_uke_out}/uke-camera-disjoint-rdi.sha256 "$identity/camera-disjoint-rdi-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-rear-lens.sha256 "$identity/camera-rear-lens-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-fitted-modes.sha256 "$identity/camera-fitted-modes-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-binned-calibration.sha256 "$identity/camera-binned-calibration-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-rear-flash.sha256 "$identity/camera-rear-flash-objects.sha256"
install -Dm644 %{_uke_out}/uke-rear-nvmem.sha256 "$identity/camera-rear-nvmem-objects.sha256"
mkdir -p "$identity"
bash native-profile/src/audio/desktop/install-policy.sh.publication '%{buildroot}' '%{krel}' '%{uke_seed_version}-%{senemos_build_release}u'
install -Dm644 native-generated/uke-camera-ife860-processed-capture-737/kernel/patches/media/uke-ife860-processed-capture-737/76-uke-camera-names.conf \
    %{buildroot}%{_datadir}/wireplumber/wireplumber.conf.d/76-uke-camera-names.conf
bash native-profile/packaging/native/prepare-surround-full733.sh.publication "$PWD" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-pcm-surround-full733.sh "$PWD" %{_uke_out} install '%{buildroot}'
bash native-generated/layer/algorithms/install-dp.sh '%{buildroot}' '%{uke_audio_driver}'
printf '%%s  %%s\n' 'e41e87ec9c43854d524ad279aebce592c9ae519c16792af6a7641a17726689c4' "%{SOURCE630}" | sha256sum --check --strict
speaker_policy=%{buildroot}%{_datadir}/wireplumber/wireplumber.conf.d/96-uke-speaker-direct-%{krel}.conf
jq --arg components 'mic:uke-4ch-v4 kernel:%{krel}' \
    '."monitor.alsa.rules"[].matches[] += {"alsa.components": $components}' "%{SOURCE630}" > "$speaker_policy"
chmod 0644 "$speaker_policy"
install -m644 native-profile/SHA256SUMS native-profile/source-commit native-profile/README.md "$identity/"
install -Dm644 "%{_uke_out}/stereo-backend-linked.sha256" "$identity/stereo-backend-linked.sha256"
install -Dm644 "%{_uke_out}/compressed-map-linked.sha256" "$identity/compressed-map-linked.sha256"
install -m644 native-profile/source-composition.json %{_uke_out}/module-signing.x509 "$identity/"
jq -e --argjson normal_parent '%{normal_parent_copr}' --arg abi '%{krel}' --arg source_rev '%{senemos_build_release}' --arg rev '%{normal_rpm_release}' --arg parent '%{source_krel}' '
    select(.upstream_version=="7.3.5" and .rpm_revision==$source_rev and .kernel_release==$parent)
    | .publication={family:"%{name}",parent_copr_build:11360575,normal_parent_copr_build:$normal_parent,audio_bsg_native_check_copr:11367541,audio_bsg_archive_sha256:"5837ce0c5a8902de2bae42a09e34f942c9b5df09afc8070b5028275b53bf810d",normal_touch_distinct_check_copr:11367713,normal_touch_distinct_archive_sha256:"a21fce194b00af6ae1bd760400e0fcf21f2d652a5fd0f6731234395468fa636f",touch_watchdog_check_copr:11367440,touch_watchdog_archive_sha256:"f05b7b80a073d5583972871af4e0631822f9b61147b5e9bfacc6d3bcc2f2b02c",fixed_cap_epoch_check_copr:11367291,fixed_cap_epoch_archive_sha256:"de582397521396819fe57dc4356162fef988b870b17d48fdeb7cff98ccb8a9c0",rgb_usb_attach_check_copr:11362629,ssc_accel_batch_check_copr:11365772,rgb_ssc_archive_sha256:"ec84360ce6335b4e285ced16f92720fc30bbfe8118e816ca0decda8105872d6c",fcc_observation_check_copr:11367029,rproc_wakeup_check_copr:11367147,fcc_rproc_archive_sha256:"deaac33f3aea860085447177864d8c136b1abc314d099c0e97557bd47290f150",battery_status_burst_check_copr:11366742,battery_status_burst_archive_sha256:"23686f0c6ddcc0d5780fef26ad04b10a35a9727c2e88bf8cfea784ea7240790f",gpi_combined_archive_sha256:"9a78ae2eb6a1b8d5ebf179cc53e7aa1d3cebd348c8b182699e7453aeea5c93f7",pstore_layout_check_copr:11366271,pstore_mapping_source_check_copr:11400641,backlight_minimum_check_copr:11362478,pstore_header_sha256:"a356b29e812917478125d512bc9740f0f95ad96131bc2eb0d2dd39137989a545",ramoops_runtime_header_sha256:"4f51a0e8e1ca681a927f9850543813f847cf08027993061e7f4b2e3d011b24c7",ktz_oem_minimum_archive_sha256:"a867c77b9e0541c26fb44b0fdc4d6bd10b2e8339b62f7075803752f3fbe60c04",feedback_layout_check_copr:11366032,geni_cleanup_check_copr:11365942,feedback_geni_archive_sha256:"e7842ecb237472c4df8a67db6111a95ff7cc3c9686ee62235210cc800f41aecf",audio_transport_check_copr:11365888,charge_policy_check_copr:11365780,transport_charge_archive_sha256:"60094e1242e5295e529535522ce2bf022043a5ffe788cd987c70c6a797bded1c",recovered_dtbo_rpm_sha256:"549a5827f2cab21b45a4be5bb740bffb35a2306a1bc4f5dcdbcdc5e414bbab9b",recovered_dtbo_qualification_copr:11365790,root_probe_archive_sha256:"ec8089f869207cffa482a66f94c936070cffce9a566f95a93da9fb61e2112f92",observation_archive_sha256:"6a83498907f2c772b5222ba6edbacc611e766a1070b3d336a1a76183dcc849a0",ucsi_fixed_contract_archive_sha256:"51a999c7fec2ed0782fbae29018289cbae0105b35cf2baff35683883a7291564",usb_type_archive_sha256:"38341d486c2e5d369bcf9548b4b76f11aae34072710c4d6967a8508372c62da6",battery_limit_archive_sha256:"7eea819b3b5f8b9952bc6f2641a9708f4e0d94a3a5e2e55a21d443d4a7074cf8",charge_band_epoch_archive_sha256:"997925be73a2539ec0b05c3cae5e7cfe01ffbabc43cb6c42cc11a4f3803816d5",threshold_observation_archive_sha256:"0159e8c92f449c84cd80a18f34c76edfa4833e243d16523253920b45a43c4dac",display_archive_sha256:"f93e2bef07dae46800cd2729ace96ebb9cacc8db34b171988b57d48fb0c544b1",source_kernel_release:.kernel_release,source_rpm_revision:$source_rev,charge_observation_archive_sha256:"e402a1b6969008f8525947cb1e2d77efe37460673396ad3a5938213ad73c8be2",vi_diagnostic_archive_sha256:"b8e5f7f4e475f2d70ca3e0ab01883249dc471daee5eb670a04edd15d2510a46f",display_latency_source_checks:[11378240,11378591,11378733,11379105,11379235,11379608,11379834],display_latency_archive_sha256:"c2ddbb4e4f10d8a89ca63e468f0cd5bedafee75922003a0241853cf0f36bd145",battery_publication_source_check_copr:11379998,battery_publication_archive_sha256:"67e111933e3139963b9a044298fc2e5445aa02e8540b2c7303926e001d3bcaf9"}
    | .publication += {hbr3_trial:true,hbr3_trial_check_copr:11368624,hbr3_trial_archive_sha256:"c757a4e1aaa9531d5c07aa3ff53b47a4fc694fb28ff64398084727206881e26d",pack_voltage_check_copr:11368497,pack_voltage_archive_sha256:"c1448ccd3c790aab1f00ce1da34e1c3e882b3acb2488187897b161b3680807c4"}
    | .publication += {detached_mux_retry_check_copr:11368876,detached_mux_retry_archive_sha256:"df46ad746cb2b65715570760dea24c8ea455fa7739f4087ac50158ac92befd71",hbr3_startup_recovery_check_copr:11368662,hbr3_startup_recovery_archive_sha256:"450881e6abcb7a6f63548c66f6b28e0f62b44dd1f43be84f053a969c5ab95c6b",dpu_optional_dspp_check_copr:11368711,dpu_optional_dspp_archive_sha256:"472b2fb86b3c3d485f15daaead5af2f2b5b3142cc57122f476ede5720fc9ca76"}
    | .publication += {ov08d10_reset_check_copr:11368979,ov08d10_reset_archive_sha256:"8726f3109396bd6cf9388c8c3c162066a928df5725cbb1a868ec0188e949109a"}
    | .publication += {front_vdig_demand_check_copr:11369315,mst_controller_pm_check_copr:11369258,mst_controller_pm_archive_sha256:"32f3662ba97bf4212d0428530c94bf6901f3dff43eefa1e28979f6ac424fd5db",front_vdig_demand_archive_sha256:"862de62ac0dbdac25dde1a478e7765936873f0237e7565e2b5f4b158fec7a4c4"}
    | .rpm_revision=$rev
    | .publication.altmode_ack_deadline_check_copr=11370569
    | .publication.altmode_ack_deadline_archive_sha256="24324c55214f3d5fad698687681b11095e6ace7ad5a3ef15cfe1c146d96829ef"
    | .publication += {dsi_dsc_sharing:"alpha",dsi_dsc_sharing_default:false,dsi_dsc_sharing_param:"msm.uke_dsi_dsc_sharing",dsi_dsc_sharing_archive_sha256:"a1a9a4eacb713717696667588695be88a9d7cc8a9d7244b619bd1ac0a0233b06"}
    | .publication += {o82_fitted_modes:["1920x1080","2560x1440"],o82_fitted_scanout:"3200x2136 DSC",o82_fitted_refresh_rates:[30,48,50,60,90,120,144],o82_all_rates_archive_sha256:"c6cf8029fab1a85e12f82f8ad902c45be375d8e29783c6a78815cd13eb67a8ce",o82_fitted_archive_sha256:"f9821514906336ca30f9e4250a351a7670774abac89c315e0d415f3e0955dede"}
    | .publication += {o82_edid_colorimetry:"verified fitted factory ICC to Display P3 D65",o82_edid_factory_p3_archive_sha256:"1a2776d778d4d246878d14b107b7f9581351a5c4e5624d6fcb4a3f8c3a07cd86"}
    | .publication += {o82_ambient_white_balance_default:true,ssc_flicker:"SIP1328 on-change, seven raw fields",o82_ambient_flicker_archive_sha256:"4824417ff3e00824adf58e1a582a7724cf026812ef4dc610389b603cc9dc2e06"}
    | .publication += {o82_ambient_normal_dt_start:true,o82_ambient_dt_gate_archive_sha256:"57a344c4f3c8892ca7fc16a4c8318013c89f5eec486e08b0323e09fb213c028e"}
    | .publication += {o82_ambient_sdr_lut_handoff:true,o82_ambient_lut_handoff_archive_sha256:"a80dd6a09173535e1ac539d16b9d5302844fe4274a465f591124450e823a1477"}
    | .publication += {o82_live_ambient_archive_sha256:"eaa42994a282e0b3cf2203a8c1196f99f8eb110eca3a6d251862129177b48f27",o82_ambient_allows_modeset:false}
    | .publication += {o82_white_balance_archive_sha256:"d590a9532141dcd5dd0bac50264f1b63ff9cbd3d4dbc9838cdd04ac695e18441",o82_white_balance_parent_copr:11474681}
    | .publication += {o82_private_balance_archive_sha256:"4737b120c68bc38eb7aae7c90043ccfa43b437368bca87c6c8b9bc0de1482ba6",o82_private_balance_parent_copr:11474945}
    | .publication += {video_scanout_pins_archive_sha256:"2720e561d27b23980c6f2fa3e71d3e1b5c77028d29bdd335bdf8b7694a4a8473",video_scanout_pins_parent_copr:11475491}
    | .publication += {iris_ddr_continuity_archive_sha256:"ba4ce469963520f0d731e3a5b2164fe01b494d0df2cfde496155256700adddd5",iris_ddr_continuity_parent_copr:11475933}
    | .publication += {gem_wc_archive_sha256:"96e18472b7529aaada941d85c42c68c690bbbba8300ca1c815b1548b13ccf97b"}
    | .publication += {wlan_pno_archive_sha256:"af616091ffe90960431335be6e541c44de9947a266c57b1a96d43382685989b6"}
    | .publication += {fastrpc_controllers_archive_sha256:"1337496891a068c567226790341c1b7f607199c03b5ead951eb9899282f622e5"}
    | .publication += {compressed_geometry_archive_sha256:"e068d7749a7ec2de4e388ab089ee76df5809d60d6c9843007e1c9871c4d1dbf4"}
    | .publication += {oss_runtime_archive_sha256:"6acbf47958a8736beb780e98388829408f349d5183b1fcb15da4b6c2d1ab7c65"}
    | .publication += {face_vault_archive_sha256:"53d1854862a94ba32892a190a62513eb813169ea6ce3c5d5d3a478285e5bb645"}
    | .publication += {linux_739_archive_sha256:"7792bd772df26a46ae29cec3e5c9ace77d2484b59944aa35d943acb2ad0bca55"}
    | .publication += {linux_740_archive_sha256:"59e4a4492710120c2bbbb4308a230137d40e5c3addfda656ef443153f02c5db6",uke_740_archive_sha256:"e4f51cd4ec8df2c8c3f8a449e83a2adcc5072edda4d1def9ef0dba09f0840291"}
    | .publication += {hwkm_luks_archive_sha256:"bba96a44bdc34dad4f4f866ea9b5846ca21a3abdbb2c91cf2fdc67719b3ef5f5"}
    | .publication += {dp_hpd_stability_archive_sha256:"69f47f629c31245e2723a2e83dfc6a38d577fbfd0850bf8f28e87b5bd2057e68",dp_hpd_stability_parent_copr:11476311}
    | .publication += {nt36532_retry_watchdog_archive_sha256:"c74ac0b00c3aae798c648990a2f886107d41542377db730e0b496c63be37adb6"}
    | .publication += {typec_detach_archive_sha256:"65446f6218dcbcc3c8b2add08816a08e276e7f4c7aad73e4f3b062e1853521e0",typec_detach_parent_copr:11476507}
    | .publication += {speaker_vi_archive_sha256:"68a5c95ea168938da5d096de0f54c876e7e1d5e77b2c38e70897efbb472b49c2",speaker_vi_parent_copr:11478431}
    | .publication += {o82_ambient_sdr_resume_ms:30000,o82_ambient_sdr_resume_archive_sha256:"d130016f423d0b5917d67aa0458f42f974272d0d39173a1c3292c5d55767c5de"}
    | .publication += {o82_fitted_modes:["2000x1335","2400x1602"],o82_fitted_aspect_ratio:"400:267",o82_fitted_aspect_archive_sha256:"c56b6b73978052cfe26be1b76d0d92fe1663ec0b893b4838b7c3dadd67b0011c"}
    | .publication += {mst_link_budget_check_copr:11370802,mst_link_budget_archive_sha256:"833bf1043c309d49c22962dc4d1478a27475635096274a143e8a4b353cacbaf9",dp_hpd_probe_check_copr:11370872,dp_hpd_probe_archive_sha256:"7b96228cd871f3b795c8d2af18beb8a6ae5f4889472cfa8e4f73037b86d5e276"}
    | .publication += {dp_sdr_dsc_fallback_check_copr:11370964,dp_sdr_dsc_fallback_archive_sha256:"4b9e8e03c058e1c8448c7cdf555d0e5a1b3965f60f04f3acf25ae6f4d0012504"}
    | .publication += {dp_sst422_teardown_check_copr:11371468,dp_sst422_teardown_archive_sha256:"048eddcf2bbed8f44e27b6e415835e8bc9204b0b898e0c5a71dd393afa00ffa8"}
    | .publication += {dp_idle_aux_check_copr:11371833,dp_idle_aux_archive_sha256:"9d670fde91a633bdc368ee5a8c3397aa169cb155b2e4b461538a57cd9212eefc"}
    | .publication += {dp_hbr3_usb_check_copr:11371940,dp_hbr3_usb_archive_sha256:"da453b13dc906cd83c4a6a132a842e3ade5809bee666223fdb72c18259967127"}
    | .publication += {dpu_linear_gamma_check_copr:11372164,dpu_linear_gamma_archive_sha256:"fa191fa776432d492f3fe8bda3c085a8108f72a0da74ff7e2badadafc209aa53"}
    | .publication += {o82_boot_preferred_check_copr:11372224,o82_boot_preferred_archive_sha256:"7969374688daf2e6911f111f4a4641abb8a882cd2ab5376134fd36ffcb8157f2"}
    | .publication += {dsi_fixed_depth_check_copr:11372326,dsi_fixed_depth_archive_sha256:"9fa039e2aec91e31c8b6d84e3fd8a8835ca6781d2e9a38ba4ff1f83f305b471e"}
    | .publication += {rtc_counter_boot_check_copr:11373542,rtc_counter_boot_archive_sha256:"bf7bb3394c5a781ce93625ebb958e82bddcac684c7f3030d128da520f4d78249"}
    | .publication += {altmode_pan_lifecycle_check_copr:11371099,altmode_pan_lifecycle_archive_sha256:"d4c5a832a51418dd5185867574153402b0ebf87ce337fd99541b3c32f2a12421",resident_keymaster_check_copr:11371009,resident_keymaster_archive_sha256:"5842896f227e28660f4dcfa3bc695b7b86b2e6b30a943970ca05d19bb4e540dc"}
    | .publication += {jh925_source_check_copr:11374401,jh925_archive_sha256:"b5ac79773932523aac938e024f880c0c8ac56da1aad1501232f4f589e2a1385c"}
    | .publication += {jh925_lid_check_copr:11374916,jh925_lid_archive_sha256:"7be3187f717d05f19103e7d07641540ff6a741d4c4674709c192bca33061528d"}
    | .publication += {jh925_transport_check_copr:11375136,jh925_transport_archive_sha256:"3d1831c21ba225a8b63caf3dc14dee742ea4bb1379aa98b6d5d34b16e42a8a99"}
    | .publication += {jh925_three_dsc_check_copr:11375219,jh925_three_dsc_archive_sha256:"2bf92bfdda034fbc888a7ac7dc723a43410ec37da2a15b1f7a235924bdb78132",o82_builtin_p3_check_copr:11375122}
    | .publication += {jh925_mst_plan_check_copr:11375310,jh925_mst_plan_archive_sha256:"6c8735aa5d7c1db3ac6864de8cd41f8493b756bdbc46128a7edfc8397369050f"}
    | .publication += {dsi_atomic_budget_check_copr:11375455,dsi_atomic_budget_archive_sha256:"8fb0ad964d3ad7728dc2388fa1d80b6c357282d44dbf49b41433295e1f11f951"}
    | .publication += {mst_affected_outputs_check_copr:11377382,mst_affected_outputs_archive_sha256:"e42d60b4ded95e0cc09764d58472ca914076ab1ad68887ea91da6032dfb7fac9"}
    | .publication += {eva_runtime_check_copr:11374774,eva_startup_check_copr:11375064,eva_runtime_archive_sha256:"7d2826ceec39eba5f2150f19c27697b89e8338bf5f341a3e1f9672bb69c5652c"}
    | .publication += {q6apm_playback_queue_check_copr:11374415,q6apm_playback_queue_archive_sha256:"c6ad6298f0db824dfaf786239b0cc7c7e58d58cd81cc2fce37a3a69a0b8c1275"}
    | .publication += {linux_stable_commit:"1a0388846138eda9f6eb4258ff227a223afc2f52",linux_stable_archive_sha256:"8183d475a76a0faffa92d6cd500af421f589dfd0300a0f1060bb875e11d45723",linux_stable_layer_sha256:"%{uke_linux_736_runtime_layer_sha256}",o82_hdr10_trial_default:false}
    | .publication += {cumulative_parent_copr_build:11401042,cliffs_vig_gamut_trial_default:false}
    | .publication += {verified_candidate_parent_copr:11402249,drm_fake_commit_copr:11402398,drm_fake_commit_kunit_copr:11402399,ufs_legacy_doorbell_copr:11402422,wet_touch_filter_copr:11402596,o82_lut_step_copr:11402557,pd_session_read_copr:11402722,candidate_layer_sha256:"dc06a39fdf6c0e6b50d6010b71a6ee06a721c518beba79abff7b89c6742e8225"}
    | .publication += {cumulative_73630_parent_copr:11402785,cumulative_73630_layer_sha256:"078b56804ea5f49cc122b0178e690a422bf4f0598505b4113bd06d9ce751347e"}
    | .publication += {cumulative_73631_parent_copr:11402944,cumulative_73631_layer_sha256:"11ced5191a022a4787fc89949fe0d766606f6e652109a59b23540b4f01797e96"}
    | .publication += {cumulative_73654_parent_copr:11416234,linux_stable_737_commit:"c75c928bb4af01748aa107d9fb254e7ac79c49a9",linux_stable_737_archive_sha256:"c4cbb90c12f90d59e49320b9ab0b5e7b7de0c15dd56ede5bc0c81ba16b30e59d",linux_stable_737_rebase_sha256:"%{uke_linux_737_rebase_sha256}",camera_prs:[67,68,69,70,71,72],camera_prs_commit:"a2e863dcb379b0a5a9e88cd22386335cd87d7c61",camera_prs_sha256:"%{uke_camera_prs_737_sha256}",ov13b10_flip_commit:"bf5fecab4fa1d8809390cc368b416027c4992cce"}
    | .publication += {cumulative_7371_parent_copr:11420355,camera_disjoint_rdi_sha256:"%{uke_camera_disjoint_rdi_737_sha256}"}
    | .publication += {cumulative_7372_parent_copr:11420776,camera_rear_flash_sha256:"%{uke_camera_rear_flash_737_sha256}"}
    | .publication += {cumulative_7373_parent_copr:11421338,camera_flash_order_sha256:"%{uke_camera_flash_order_737_sha256}",camera_rear_nvmem_source_check:11421511}
    | .upstream_version="%{version}"
    | .kernel_release=$abi' native-profile/source-composition.json > native-generated/normal-source-composition.json
install -Dm644 %{_uke_out}/uke-736-runtime/source.sha256 "$identity/linux-7.3.6-source.sha256"
install -Dm644 %{_uke_out}/uke-73629/candidate-source.sha256 "$identity/linux-7.3.6-29-candidate-source.sha256"
install -Dm644 %{_uke_out}/uke-73629/candidate-objects.sha256 "$identity/linux-7.3.6-29-candidate-objects.sha256"
install -Dm644 %{_uke_out}/uke-73630/candidate-source.sha256 "$identity/linux-7.3.6-30-candidate-source.sha256"
install -Dm644 %{_uke_out}/uke-73630/candidate-objects.sha256 "$identity/linux-7.3.6-30-candidate-objects.sha256"
install -Dm644 %{_uke_out}/uke-73630/qualified-features.tsv "$identity/linux-7.3.6-30-qualified-features.tsv"
install -Dm644 "%{uke_dock_followup_dir}/postimages.sha256" "$identity/linux-7.3.6-31-candidate-source.sha256"
install -Dm644 %{_uke_out}/uke-dock-followups/candidate-objects.sha256 "$identity/linux-7.3.6-31-candidate-objects.sha256"
install -Dm644 "%{uke_reliability_followup_dir}/postimages.sha256" "$identity/post31-reliability-source.sha256"
install -Dm644 "%{uke_reliability_followup_dir}/qualified-features.tsv" "$identity/post31-reliability-features.tsv"
install -Dm644 %{_uke_out}/uke-post31-reliability/candidate-objects.sha256 "$identity/post31-reliability-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-discovery/objects.sha256 "$identity/camera-discovery-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-discovery/source.sha256 "$identity/camera-discovery-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-streams/objects.sha256 "$identity/camera-streams-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-streams/source.sha256 "$identity/camera-streams-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-calibration/objects.sha256 "$identity/camera-calibration-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-calibration/source.sha256 "$identity/camera-calibration-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-media-model/objects.sha256 "$identity/camera-media-model-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-media-model/source.sha256 "$identity/camera-media-model-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-independent/objects.sha256 "$identity/camera-independent-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-independent/source.sha256 "$identity/camera-independent-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-crm-ack/objects.sha256 "$identity/camera-crm-ack-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-crm-ack/source.sha256 "$identity/camera-crm-ack-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-cci-cpas/objects.sha256 "$identity/camera-cci-cpas-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-cci-cpas/source.sha256 "$identity/camera-cci-cpas-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-cpas-fabric/objects.sha256 "$identity/camera-cpas-fabric-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-cpas-fabric/source.sha256 "$identity/camera-cpas-fabric-source.sha256"
install -Dm644 %{_uke_out}/uke-camera-crm-timeout/objects.sha256 "$identity/camera-crm-timeout-objects.sha256"
install -Dm644 %{_uke_out}/uke-camera-crm-timeout/source.sha256 "$identity/camera-crm-timeout-source.sha256"
install -Dm644 %{_uke_out}/uke-gem-folio-policy/source.sha256 "$identity/uke-gem-folio-policy-source.sha256"
for receipt in preimages.sha256 postimages.sha256 object.sha256; do
    install -Dm644 "%{_uke_out}/uke-o82-panel-wake/$receipt" "$identity/uke-o82-panel-wake-$receipt"
done
install -Dm644 %{_uke_out}/uke-journal-736/source.sha256 "$identity/uke-journal-736-source.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/objects.sha256 "$identity/uke-journal-736-objects.sha256"
install -Dm644 "%{_uke_out}/uke-wifi-direct/objects.sha256" "$identity/uke-wifi-direct-objects.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/msm-kms-open-source.sha256 "$identity/uke-msm-kms-open-source.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/msm-kms-open-object.sha256 "$identity/uke-msm-kms-open-object.sha256"
for receipt in pre.sha256 post.sha256 objects.sha256 validation.txt; do
    install -Dm644 "%{_uke_out}/uke-msm-fb-lifetime/$receipt" "$identity/uke-msm-fb-lifetime-$receipt"
done
install -Dm644 %{_uke_out}/uke-journal-736/fm19511-workqueue-source.sha256 "$identity/uke-fm19511-workqueue-source.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/fm19511-workqueue-object.sha256 "$identity/uke-fm19511-workqueue-object.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/mic-read-start-source.sha256 "$identity/uke-mic-read-start-source.sha256"
for receipt in preimage postimage object; do
    install -Dm644 "%{_uke_out}/uke-touch-motion/$receipt.sha256" "$identity/uke-touch-motion-$receipt.sha256"
done
install -Dm644 %{_uke_out}/uke-journal-736/mic-read-start-object.sha256 "$identity/uke-mic-read-start-object.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/wlan-ppdu-source.sha256 "$identity/uke-wlan-ppdu-source.sha256"
install -Dm644 %{_uke_out}/uke-journal-736/wlan-ppdu-object.sha256 "$identity/uke-wlan-ppdu-object.sha256"
install -Dm644 %{_uke_out}/uke-runtime-maintenance/source.sha256 "$identity/uke-runtime-maintenance-source.sha256"
install -Dm644 %{_uke_out}/uke-runtime-maintenance/objects.txt "$identity/uke-runtime-maintenance-objects.txt"
for receipt in preimages.sha256 postimages.sha256 objects.txt; do
    install -Dm644 "%{_uke_out}/uke-cliffs-rgb/$receipt" "$identity/uke-cliffs-rgb-$receipt"
done
install -Dm644 %{_uke_out}/uke-gem-folio-policy/objects.sha256 "$identity/uke-gem-folio-policy-objects.sha256"
install -Dm644 %{_uke_out}/uke-736-runtime/stable-replay.txt "$identity/linux-7.3.6-source-replay.txt"
proximity_parent=$(bash native-profile/packaging/native/proximity-abi-legacy-view733.sh "$uke_native_parent")
heading_parent=$(bash native-profile/packaging/native/heading-legacy-view733.sh "$proximity_parent")
buffer_parent=$(bash native-profile/packaging/native/quaternion-buffer-legacy-view733.sh "$heading_parent")
quaternion_parent=$(bash native-profile/packaging/native/quaternion-legacy-view733.sh "$buffer_parent")
bash native-profile/packaging/native/prepare-gravity-full733.sh.publication "$quaternion_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-quaternion-full733.sh.publication "$buffer_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-quaternion-buffer-full733.sh.publication "$heading_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-heading-full733.sh.publication "$proximity_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-proximity-abi-full733.sh.publication "$uke_native_parent" %{_uke_out} install '%{buildroot}'
charge_observe_parent=$(bash native-profile/packaging/native/charge-observe-legacy-view733.sh "$PWD")
charge_demand_parent=$(bash native-profile/packaging/native/charge-demand-legacy-view733.sh "$charge_observe_parent")
charge_standard_parent=$(bash native-profile/packaging/native/charge-standard-legacy-view733.sh "$charge_demand_parent")
battery_event_parent=$(bash native-profile/packaging/native/battery-event-legacy-view733.sh "$charge_standard_parent")
bash native-profile/packaging/native/prepare-charge-online-full733.sh.publication "$battery_event_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-battery-event-full733.sh.publication "$charge_observe_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-charge-standard-full733.sh.publication "$charge_demand_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-charge-demand-full733.sh.publication "$charge_observe_parent" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-charge-observe-full733.sh.publication "$PWD" %{_uke_out} install '%{buildroot}'
bash native-profile/packaging/native/prepare-storage-config-full733.sh.publication "$PWD" %{_uke_out} install '%{buildroot}'
install -m644 senemos-adaptation/source-lock.json senemos-applied-patches.txt "$identity/"
install -Dm644 native-generated/POCO-Pad-X1-AudioReach-tplg.bin \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/sm7675/POCO-Pad-X1-AudioReach-tplg.bin
install -Dm644 native-generated/POCO-Pad-X1-HDMI-tplg.bin \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/sm7675/POCO-Pad-X1-HDMI-tplg.bin
install -Dm644 native-generated/fs19xx-scenario735/candidate.tplg \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/sm7675/POCO-Pad-X1-tplg.bin
# AudioReach derives this lookup from the unnormalized ASoC driver name.
install -d %{buildroot}/usr/lib/firmware/%{krel}/qcom/uke%{uke_seed_version}-%{senemos_build_release}u
ln -s ../sm7675/POCO-Pad-X1-tplg.bin \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/uke%{uke_seed_version}-%{senemos_build_release}u/POCO-Pad-X1-tplg.bin
cmp native-generated/fs19xx-scenario735/candidate.tplg \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/uke%{uke_seed_version}-%{senemos_build_release}u/POCO-Pad-X1-tplg.bin
bash native-generated/normal-vi-linked/packaging/native/install-fs19xx-vi-topology735.sh \
    %{_uke_out}/.config native-generated/normal-vi-linked/accepted.conf native-generated/fs19xx-scenario735/candidate.tplg \
    %{buildroot}/usr/lib/firmware/%{krel}/qcom/sm7675 %{buildroot}/usr/lib/firmware/%{krel}/qcom/uke%{uke_seed_version}-%{senemos_build_release}u
bash native-generated/normal-vi-assets/vi-package-check.sh %{_uke_out}/.config native-generated/fs19xx-scenario735/candidate.tplg %{buildroot} '%{krel}' '%{uke_seed_version}-%{senemos_build_release}u'
audio_firmware=%{buildroot}/usr/lib/firmware/%{krel}/qcom
audio_layer=native-generated/uke-73630-candidates/features/audioreach-compressed-playback/packaging
bash "$audio_layer/install-compressed-topologies.sh" native-generated/normal-vi-linked/accepted.conf \
    native-generated/normal-vi-linked/tests/audio-fs19xx-vi-tap-topology.mjs \
    "$audio_firmware/sm7675" "$audio_firmware/uke%{uke_seed_version}-%{senemos_build_release}u/POCO-Pad-X1-tplg.bin"
install -d %{buildroot}/usr/lib/firmware/%{krel}/qcom/uke
test -z "$(find %{buildroot} -type f \( -name '*.py' -o -name '*.pyc' -o -name 'python*' \) -print -quit)"
bundle=%{buildroot}/usr/lib/senemos/kernel-updates/%{krel}
mkdir -p "$bundle"
selector=%{buildroot}/usr/lib/modules/%{krel}/uke-boot-selector
install -Dm0755 %{_uke_out}/boot-initramfs/usr/libexec/uke-boot-selector "$selector"
cmp %{_uke_out}/uke-boot-selector "$selector"
install -m644 %{_uke_out}/linux.img "$bundle/linux.img"
install -m644 %{_uke_out}/userdata.img "$bundle/userdata.img"
install -m644 %{_uke_out}/modules.sha256 "$bundle/modules.sha256"
install -m644 %{_uke_out}/boot-manifest "$bundle/manifest"
printf 'o82_private_color=5\n' >> "$bundle/manifest"
install -m644 %{SOURCE6} "$bundle/source-lock.json"
install -m644 %{uke_boot_userspace}/build-rpms.tsv "$bundle/build-rpms.tsv"
shared_request=%{_uke_out}/shared-android-build/final
shared_destination="$bundle/shared-signing-input"
(cd "$shared_request" && sha256sum -c --strict --quiet SHA256SUMS)
cmp "$shared_request/senemos-uke-unified.boot.img" "$bundle/linux.img"
install -d -m0755 "$shared_destination"
install -m0644 "$shared_request"/{unified-boot-manifest.json,.config,modules.sha256,SHA256SUMS} "$shared_destination/"
ln "$bundle/linux.img" "$shared_destination/senemos-uke-unified.boot.img"
(cd "$shared_destination" && sha256sum -c --strict --quiet SHA256SUMS)
provisioning=%{_uke_out}/provisioning-images
(cd "$provisioning" && sha256sum -c --strict --quiet SHA256SUMS)
install -d -m0755 "$bundle/provisioning-images"
install -m0644 "$provisioning"/{provision-{capture,write}.{img,json},SHA256SUMS} "$bundle/provisioning-images/"
(cd "$bundle/provisioning-images" && sha256sum -c --strict --quiet SHA256SUMS)
mkdir -p %{buildroot}/usr/share/licenses/%{name}-boot-%{version}-%{release}
cp -a %{uke_boot_userspace}/licenses/. %{buildroot}/usr/share/licenses/%{name}-boot-%{version}-%{release}/
cp -a boot-recipe/src/boot/licenses/. %{buildroot}/usr/share/licenses/%{name}-boot-%{version}-%{release}/

bash native-profile/tests/o82-profile-loader-contract.sh native-profile
bash native-profile/tests/o82-lutbus-contract.sh
bash native-profile/tests/o82-regdma-transport-contract.sh native-profile "$PWD"
bash native-profile/tests/o82-atomic-contract.sh native-profile "$PWD"
bash native-profile/tests/o82-atomic-package-contract.sh "$PWD" %{_uke_out}
bash native-hardware/packaging/native/prepare-native-hardware-full733.sh.publication "$uke_hwkm_parent" %{_uke_out} install '%{buildroot}'
bash ssc-time-reference-full/packaging/native/prepare-ssc-time-reference-full733.sh.publication "$PWD" %{_uke_out} install '%{buildroot}'
# UKE_CAMERA_FULL7346_HWKM_BEGIN
bash hwkm-early/packaging/native/prepare-hwkm-early733.sh.publication "$camera_full5_parent" %{_uke_out} install '%{buildroot}'
# UKE_CAMERA_FULL7346_HWKM_END
bash qtee-information/packaging/native/prepare-qtee-information733.sh.publication "$PWD" %{_uke_out} install '%{buildroot}'

install -Dm644 native-profile/src/audio/LICENSE.audioreach-topology "%{buildroot}%{_licensedir}/%{name}-%{version}-%{release}/LICENSE.audioreach-topology"

unified=%{buildroot}%{_datadir}/senemos/uke/%{krel}/unified
install -d -m0755 "$unified"
install -m0644 "$proof"/{senemos-uke-unified.boot.img,unified-boot-manifest.json,.config,modules.sha256,SHA256SUMS} "$unified/"
if test "$(jq -er .android_bootstrap.profile_id "$proof/unified-boot-manifest.json")" = axionos-2.9-20261123-uke; then install -m0755 "$proof/axion-boot-modules" "$unified/"; fi
(cd "$unified" && sha256sum -c --strict --quiet SHA256SUMS)

install -d "%{buildroot}%{_usrsrc}/kernels/%{krel}"
cp -a -- %{_uke_devel}/. "%{buildroot}%{_usrsrc}/kernels/%{krel}/"

printf 'UKE_BUILD_STAGE install elapsed_s=%%d\n' "$((SECONDS-uke_install_start))"
%files
%doc %{_docdir}/%{name}/%{krel}/README.md
%license COPYING
%license %{_licensedir}/%{name}-%{version}-%{release}/LICENSE.audioreach-topology

%files core
/usr/libexec/senemos-uke/%{krel}/uke-hwkm-luks
/usr/libexec/senemos-uke/%{krel}/root-policy
/usr/libexec/senemos-uke/%{krel}/root-setup
/usr/libexec/senemos-uke/%{krel}/root-shutdown
/usr/libexec/senemos-uke/%{krel}/root-convert
/usr/lib/modprobe.d/uke-coresight-cpu-trace-%{krel}.conf
%dir /usr/lib/modules/%{krel}
/usr/lib/modules/%{krel}/vmlinuz
/usr/lib/modules/%{krel}/uke-boot-selector
/usr/lib/modules/%{krel}/config
/usr/lib/modules/%{krel}/System.map
/usr/lib/modules/%{krel}/modules.builtin*
/usr/lib/modules/%{krel}/modules.order
/usr/share/senemos/uke/%{krel}/
/usr/lib/firmware/%{krel}/
%ghost %attr(0644,root,root) /usr/lib/firmware/%{krel}/qcom/uke/vpu30_2v.mbn
%dir /usr/share/alsa/ucm2/Qualcomm/sm7675
/usr/share/alsa/ucm2/Qualcomm/sm7675/*.conf
%dir /usr/share/alsa/ucm2/conf.d/sm7675
/usr/share/alsa/ucm2/conf.d/sm7675/*.conf
/usr/share/alsa/ucm2/Qualcomm/%{uke_audio_driver}/
/usr/share/alsa/ucm2/conf.d/%{uke_audio_driver}/
/usr/share/alsa/ucm2/Qualcomm/uke7_3_9-65u/
/usr/share/alsa/ucm2/conf.d/uke7_3_9-65u/
/usr/share/wireplumber/wireplumber.conf.d/75-uke-thp-not-camera.conf
%{_datadir}/wireplumber/wireplumber.conf.d/76-uke-camera-names.conf
/usr/share/wireplumber/wireplumber.conf.d/80-uke-microphone-array.conf
/usr/share/wireplumber/wireplumber.conf.d/95-uke-microphone-array-%{krel}.conf
%{_datadir}/wireplumber/wireplumber.conf.d/96-uke-speaker-direct-%{krel}.conf
%dir /usr/share/senemos/uke/audio
/usr/share/senemos/uke/audio/microphone-layout.json
%license /usr/share/licenses/uke-kernel-audio-%{krel}/LICENSE

/usr/lib/modules/%{krel}/kernel/
/usr/lib/modules/%{krel}/modules.alias*
/usr/lib/modules/%{krel}/modules.dep*
/usr/lib/modules/%{krel}/modules.devname
/usr/lib/modules/%{krel}/modules.softdep
/usr/lib/modules/%{krel}/modules.symbols*
/usr/lib/modules/%{krel}/modules.weakdep

/usr/lib/modules/%{krel}/dtb/

/usr/lib/senemos/kernel-updates/%{krel}/
%license /usr/share/licenses/%{name}-boot-%{version}-%{release}/

%files singleboot
%doc %{_docdir}/%{name}-singleboot/SINGLEBOOT.md
%license %{_licensedir}/%{name}-singleboot/LICENSE
/usr/lib/senemos/dtbo
%dir %{_docdir}/uke-senemos-dtbo
%doc %{_docdir}/uke-senemos-dtbo/formatter.json
%doc %{_docdir}/uke-senemos-dtbo/reference.json
%doc %{_docdir}/uke-senemos-dtbo/report.json
%license %{_licensedir}/uke-senemos-dtbo/NOTICE
/usr/share/senemos/uke/singleboot.json
/usr/lib/senemos/default-boot.img

%files devel
%doc native-generated/uke-kernel-devel/README.md
%license COPYING
%{_usrsrc}/kernels/%{krel}/

%changelog
* Fri Dec 25 2026 Uke Linux Maintainers - 7.4.0-9
- Handle terminated Android records before the full AVB metadata suffix.

* Fri Dec 25 2026 Uke Linux Maintainers - 7.4.0-8
- Load the Uke display bridge chain and pair Recovery 2.2.2.

* Fri Dec 25 2026 Uke Linux Maintainers - 7.4.0-7
- Recognize the signed Recovery archive after the Qualcomm vendor ramdisk.

* Thu Dec 24 2026 Uke Linux Maintainers - 7.4.0-6
- Bind standalone Recovery to the kernel and update Uke camera and FastRPC support.

* Thu Dec 24 2026 Uke Linux Maintainers - 7.4.0-5
- Expose read-only factory records to authorized local readers on Uke.

* Thu Dec 24 2026 Uke Linux Maintainers - 7.4.0-4
- Add a read-only IPCLite and SYNX ownership check before EVA firmware startup.
- Handle a terminated Android keymaster record and line spacing on Uke.

* Thu Dec 24 2026 Uke Linux Maintainers - 7.4.0-3
- Handle Uke boot record padding and restore initial bandwidth votes for the write-only RPMh transport.
- Report the first occupied IPCLite block on an EVA ownership refusal.

* Thu Dec 24 2026 Uke Linux Maintainers - 7.4.0-2
- Prepare idle IPCLite channels and verify the CVP handshake before EVA session setup.
- Restore dedicated SoundWire and TDM functions on Uke LPASS pins.

* Wed Dec 23 2026 Uke Linux Maintainers - 7.4.0-1
- Rebase the cumulative SM7675 kernel on Linux 7.4.

* Sat Dec 19 2026 Uke Linux Maintainers - 7.3.9-41
- Retain one bounded MSM GPU deadline boost window and release failed USB gadget endpoint claims.
- Use the first-setup-specific charge policy with external power.

* Fri Dec 18 2026 Uke Linux Maintainers - 7.3.9-9
- Integrate the locally qualified cumulative driver updates through the NT36532 startup baseline change.
- Quiesce verified logical swap before HWKM root encryption.
- Build with the current Fedora LLVM 23.1.8 cohort and retain the historical configuration contract.

* Fri Dec 18 2026 Uke Linux Maintainers - 7.3.9-8
- Preserve Iris HLG signaling and bind encoder regions to the raw queue lifecycle.
- Track PMK8550 key warnings without duplicating input or changing reset policy.

* Thu Dec 17 2026 Uke Linux Maintainers - 7.3.9-7
- Preserve the initial MXC request while skipping an unused GX voter and retry late Hall events.
- Confirm Wi-Fi Direct channel readiness before management traffic.

* Thu Dec 17 2026 Uke Linux Maintainers - 7.3.9-6
- Keep each USB power reading with the request that produced it.

* Thu Dec 17 2026 Uke Linux Maintainers - 7.3.9-5
- Retry one delayed SSC clock correlation and report gyro capture diagnostics.

* Thu Dec 17 2026 Uke Linux Maintainers - 7.3.9-3
- Account synchronous power transitions and update WN8030 delayed work.
- Check Uke USB PHY release on system sleep before classifying L2 diagnostics.
- Enable cpuset v1 and bounded wakeup sources for Android 17.
- Update the shared selector and check the Android userdata crypto profile.

* Thu Dec 17 2026 Uke Linux Maintainers - 7.3.9-2
- Bind the Uke OCP history decoder and retry empty PM7550BA current samples.

* Wed Dec 16 2026 Uke Linux Maintainers - 7.3.9-1
- Rebase on Linux 7.3.9 and update the cumulative Uke drivers and headers.

* Sun Dec 13 2026 Uke Linux Maintainers - 7.3.8-38
- Preserve the internal panel DSC pair during display handoff on compatible HDR links.
- Add boot-selected UFS HWKM unlock and offline ext4 conversion.
- Verify continuity of CAMSS receiver timestamps per PIX stream.

* Sun Dec 13 2026 Uke Linux Maintainers - 7.3.8-37
- Add opt-in UFS HWKM volume-bound LUKS2 unlocking.
- Report dual camera frame timing.

* Sun Dec 13 2026 Uke Linux Maintainers - 7.3.8-36
- Protect local face records using UFS hardware-wrapped keys and AES-GCM.
- Track per-interface network wake requests and count Wi-Fi TWT completions.
- Gate compute clients on FastRPC setup and serialize DSP capability queries.
- Add USB and Bluetooth game controller modules and the connbytes match.
- Size compressed audio payloads and validate DP link state and GEM backing.
- Withdraw the idle DisplayPort audio jack when a connected output turns off.
- Read external DisplayPort link status together and handle incomplete replies.
- Handle EVA system and active session faults in the HFI reply queue.
- Restore a completed Uke USB role after a transient runtime power failure.
- Add optional single-lane SuperSpeed U1 and U2 support for Uke gadget mode.
- Drain compressed audio once after the last submission and track failures.
- Remove rejected Iris buffers and validate visible crops and padded frame budgets.
- Correct DPU scanout timestamps at the first vertical front porch line.
- Keep the original GEM mapping count if a PRIME export fails.
- Handle unacknowledged ADC5 results and retry uncertain NT36532 charger transitions.
- Refresh camera decisions, sleep statistics, charge cancellation and external module headers.
- Keep the known UFS device queue limit if reading a unit descriptor fails.
- Convert ath11k scheduled scan delays to firmware milliseconds and reject overflow.
- Allow 10-bit HDR over native 4:2:2 when the Uke panel holds the DSC pair.
- Remove an unused CAMSS format lookup from the IFE860 capture path.
- Restore counters on aborted suspend, validate ADC data and qualify RPMh time.
- Recheck paired Hall events across cover and tablet-mode transitions.
- Release stale touch slots and recheck camera flicker after sensor restarts.
- Document the Rust camera API and check FFI visibility during the build.
- Export pump and FG1 snapshots and gate Focus Pen pressure by input lifecycle.
- Require the matching deployment inventory and preserve the boot archive format.

* Sat Dec 12 2026 Uke Linux Maintainers - 7.3.8-35
- Enable native WireGuard, USB MIDI and userfaultfd support.
- Report FUSE passthrough and check the Android TEE and idle profile.
- Include the Android shared memory compatibility interface.
- Use the Uke large folio mount for aligned write-combined render targets.
- Compare the last protected FS19xx coil reply with staged and preset references.

* Sat Dec 12 2026 Uke Linux Maintainers - 7.3.8-34
- Include the offline USB charger admission update.
- Check the staged FS19xx input format on demand and test the isolated encoder.
- Carry the panel, MiPPS, Android memory profile and boot selector updates.
- Build Senemos shared boot against the pinned AxionOS first-stage inputs.
- Include the verified AVB signing request in the existing boot package.

* Sat Dec 12 2026 Uke Linux Maintainers - 7.3.8-33
- Bound the four-channel speaker feedback diagnostic to five complete DSP blocks.

* Sat Dec 12 2026 Uke Linux Maintainers - 7.3.8-32
- Complete deferred Type-C detach after DisplayPort releases the PHY.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-31
- Prevent superseded deferred DisplayPort detection from publishing stale status.
- Include NT36532 checksum retry frames in watchdog accounting.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-30
- Keep the Cliffs UHD VP9 interconnect vote across short input gaps.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-29
- Add bounded opt-in imported NV12 scanout pin reuse.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-28
- Retain fitted O82 white balance in DPU state across compositor updates.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-27
- Expose separate red and blue reductions and adjustable ambient white balance for O82.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-26
- Expose clock-qualified SSC gravity acquisition timestamps and the fitted panel frame.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-24
- Use a release-scoped WirePlumber speaker rule to coexist with older kernel packages.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-23
- Use the native speaker PCM in the standard ALSA profile to avoid an extra sample copy.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-22
- Map the AudioReach compressed DMA ring before submitting data to the DSP.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-21
- Admit the stereo AudioReach compressed frontend to the protected speaker backend.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-19
- Allow native V4L2 clients to move an active IFE860 NV12 crop between frames.

* Fri Dec 11 2026 Uke Linux Maintainers - 7.3.8-18
- Expose the front and rear V4L2 power-line frequency controls and their events.
- Allow supported gyro sampling rates and opt-in acquisition timestamps.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-16
- Allow bounded temporal layer changes during Cliffs Iris encoding.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-15
- Derive the Uke dual-display peak interconnect vote from active scanout demand.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-14
- Add on-demand CPUCP firmware log capture through tracefs.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-13
- Retain active DPU bandwidth votes until scanout transitions complete.
- Retry an NT36532 matrix read once after a payload checksum failure.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-12
- Expose the fitted front and rear sensor frame intervals through V4L2.

* Thu Dec 10 2026 Uke Linux Maintainers - 7.3.8-11
- Preserve battery events when a charge threshold observation becomes stale.

* Wed Dec 09 2026 Uke Linux Maintainers - 7.3.8-10
- Restore battery and USB power reporting after charger service and transport recovery.

* Wed Dec 09 2026 Uke Linux Maintainers - 7.3.8-9
- Publish the Pogo keyboard and touchpad only while the fitted controller reports attachment.

* Wed Dec 09 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.8-8
- Package the matching ARM64 module development files for Fedora workstations.

* Wed Dec 09 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.8-7
- Include the Uke test certificate in unstable kernels and verify the linked certificate list.

* Mon Dec 07 2026 Uke Project <MCC45TR@users.noreply.github.com> - 7.3.8-4
- Expose the Uke video plane color pipeline through a boot policy.

* Mon Dec 07 2026 Uke Linux Maintainers - 7.3.8-3
- Enable bounded native framebuffer mapping retention by default on Uke.

* Mon Dec 07 2026 Uke Linux Maintainers - 7.3.8-2
- Skip MSM fence deadline work when the Uke power-saver policy forbids boosting.

* Mon Dec 07 2026 Uke Linux Maintainers - 7.3.8-1
- Rebase the cumulative Uke kernel on authenticated Linux 7.3.8 sources.
- Resolve SoundWire, QRTR and AudioReach overlap with existing Uke behavior.
- Carry forward NV12 admission to the opt-in Cliffs VIG color lookup path.

* Mon Dec 07 2026 Uke Linux Maintainers - 7.3.7-42
- Allow NV12 in the opt-in Cliffs VIG color lookup path with fixed CSC.

* Sun Dec 06 2026 Uke Linux Maintainers - 7.3.7-41
- Keep Power Saver graphics deadline assistance opt-in.
- Preserve corrected deadline tracking in Balanced and Performance.

* Sun Dec 06 2026 Uke Linux Maintainers - 7.3.7-40
- Compare MSM deadline fence sequence numbers across rollover.
- Skip deadline requests for fences the GPU has already retired.

* Sun Dec 06 2026 Uke Linux Maintainers - 7.3.7-39
- Give Power Saver bounded GPU headroom for pending frame deadlines.
- Let schedutil set CPU frequency adaptively in Performance.

* Sun Dec 06 2026 Uke Linux Maintainers - 7.3.7-38
- Add lossless packed 10-bit QC10C capture on the fitted IFE860.
- Match compressed capture geometry to the IFE860 pixel crop alignment.

* Sun Dec 06 2026 Uke Linux Maintainers - 7.3.7-37
- Add optional lossless QC08C camera output on the POCO Pad X1 IFE860 full pixel path.

* Sat Dec 05 2026 Uke Linux Maintainers - 7.3.7-36
- Add native DPU scanout for the Iris packed 10-bit UBWC format.
- Share the Qualcomm compressed layout between framebuffer admission and DPU programming.

* Sat Dec 05 2026 Uke Linux Maintainers - 7.3.7-35
- Restore the existing Uke camera command dispatcher's multimedia interconnect route.

* Sat Dec 05 2026 Uke Linux Maintainers - 7.3.7-34
- Default to large folios on eligible Uke GEM buffers and WCN6750 beacon filtering for eligible power-saving stations.

* Sat Dec 05 2026 Uke Linux Maintainers - 7.3.7-32
- Offer optional WCN6750 beacon filtering for managed Uke Wi-Fi stations.
- Read the adaptive DDR frequency on demand through the existing CPUCP observer.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-29
- Add a scoped Xiaomi MI FC2 verifier transport and receipt-bound firmware diagnostics.
- Carry the fitted IFE black level, white-balance, and focus ownership checks.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-26
- Allow Bayer white-balance statistics to start or restart during processed capture.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-25
- Preserve the RAW completion map when the processed camera path stops.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-24
- Keep SM7675 RAW and processed streams running independently on a shared CSI receiver.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-23
- Correct the IFE860 Bayer white-balance statistics channel order.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-22
- Capture IFE860 Bayer white-balance statistics and preserve frame timing evidence.
- Support calibrated relative focus for the rear camera via V4L2.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-21
- Recheck the MI FC2 observation scope at the native GLINK enqueue boundary.
- Republish USB power-supply readiness after PMIC notifications start.

* Fri Dec 04 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-20
- Use firmware DFS rates for the Cliffs QUP serial engine clocks and preserve their CX votes.
- Reject invalid DFS levels and discard incomplete rate tables after a failed register read.
- Require a valid pack temperature before increasing a manual charging ceiling.
- Keep prewrite charging settings reads independent from background observations.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-19
- Observe the fitted front EEPROM power-on wait before the first read.
- Describe the fitted front sensor analogue and digital gain steps exactly.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-18
- Start the fitted rear OV13B10 at unity digital gain and default its 720p preview to 30 frames per second.
- Retain the Xiaomi Uke charger-log endpoint and expose numeric MI peer metadata on demand.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-17
- Start the fitted IFE860 RAW10 path at unity white-balance gain to preserve highlight range.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-16
- Program separate luma and chroma crop windows for the fitted IFE860 main NV12 output.
- Publish read-only wired-source eligibility for the night charging checkpoint.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-15
- Size the fitted IFE860 pixel path clock for two pixels per cycle.
- Enforce the fitted torch minimum and keep peer shutdown transactional.
- Add read-only MI FC2 transport observations for authenticated sessions.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-14
- Stage grouped camera DMA and ISP writes before issuing the IPP register update.
- Admit optional IFE860 demosaic edge controls on Uke's processed camera path.
- Preserve complete Iris access units with configurable multi-slice encoding.
- Bind the Axion boot handoff to the signed Android system and verity state.

* Thu Dec 03 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-12
- Move normal installation requirements to the kernel metapackage so the core can be used in a standalone Fedora rescue image.
- Enable ICE wrapped-key selection during early AxionOS storage initialization.
- Expose the fitted paired rear flash as a guarded userspace torch control.

* Wed Dec 02 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-10
- Carry the Fedora and AxionOS shared boot image in the unstable core package.
- Package the signed boot module set verifier for AxionOS.

* Wed Dec 02 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-9
- Carry the Fedora and AxionOS shared boot image in the unstable core package.
- Preserve Android property service filesystem state and configure binderfs.

* Wed Dec 02 2026 Uke Linux <75160848+MCC45TR@users.noreply.github.com> - 7.3.7-7
- Build the shared boot packaging and PID 1 handoff proof.
- Build the signed Android verity, snapshot and metadata encryption targets.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-6
- Add the fitted front 3264x1836 and rear 4208x2352 capture windows.
- Support padded packed RAW10 pitch on the fitted full VFE860 receivers.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-5
- Add the fitted rear lens actuator and its private focus calibration cell.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-4
- Link the fitted rear camera flash after the PMXR2230 light overlay.
- Expose read-only rear camera calibration through the kernel NVMEM provider.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-3
- Associate the fitted PMXR2230 flash with the OV13B10 rear camera.
- Preserve the two torch brightness steps and require successful flash thermal and timeout programming.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-2
- Prefer separate CAMSS capture paths for the front and rear sensors.

* Wed Dec 02 2026 Uke Linux Maintainers - 7.3.7-1
- Rebase the cumulative Uke kernel on Linux 7.3.7.
- Build the Uke camera PLL0, rear rail, sync-state, gain, crop and rotation changes.
- Preserve OV13B10 crop offsets and propagate flip write errors.

* Tue Dec 01 2026 Uke Linux Maintainers - 7.3.6-54
- Apply the admitted explicit charge threshold pair in one firmware request.

* Tue Dec 01 2026 Uke Linux Maintainers - 7.3.6-53
- Enable bounded Wi-Fi Direct on the fitted Uke WCN6750 firmware.
- Release the reserved scan state if a remain-on-channel allocation fails.

* Tue Dec 01 2026 Uke Linux Maintainers - 7.3.6-52
- Narrow O82-42 power-up timer ranges at the existing minimum delays.
- Use the qualified OEM batch path for O82-36 and retain serial selection.

* Mon Nov 30 2026 Uke Linux Maintainers - 7.3.6-51
- Retain a bounded set of native scanout VMA references for framebuffer lifetime (opt-in).
- Recheck KMS VMA ownership after waiting for the GEM and VM locks.
- Preserve the explicit fitted charging pair source qualification.

* Mon Nov 30 2026 Uke Linux Maintainers - 7.3.6-48
- Recognize the ath11k PPDU ID layout indication.

* Mon Nov 30 2026 Uke Linux Maintainers - 7.3.6-47
- Add opt-in responsive tracking for an established single-finger drag.

* Mon Nov 30 2026 Uke Linux Maintainers - 7.3.6-46
- Start fitted Uke microphone reads when ALSA starts capture.

* Mon Nov 30 2026 Uke Linux Maintainers - 7.3.6-45
- Skip GPU initialization on opens of the separate MSM KMS device.
- Keep FM19511 IRQ clearing on the supported per-CPU queue.

* Sun Nov 29 2026 Uke Linux Maintainers - 7.3.6-43
- Expose the existing AUX DDC adapter for the physical DisplayPort connector.
- Recognize an empty DRM ELD cache before parsing sink capabilities.
- Look up the fitted WLAN API 2 files without invoking the optional userspace loader.

* Sun Nov 29 2026 Uke Linux - 7.3.6-42
- Shorten the measured Uke Iris last-owner autosuspend interval.
- Trace the existing UFS maintenance decisions at runtime suspend.

* Sun Nov 29 2026 Uke Linux Maintainers - 7.3.6-41
- Limit the Uke GEM large-folio trial to new display-sized shareable buffers.

* Sun Nov 29 2026 Uke Linux Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.6-40
- Reserve the O82 ambient color blocks during the regular modeset and prevent sensor updates from restarting the panel.

* Sun Nov 29 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.6-39
- Keep the minimum Uke MM0 vote during runtime display blanking.
- Reject display commits on failed runtime power acquisition and safely detach timed-out RPMh requests.
- Defer the Uke speaker card until AudioReach responds and record WCN6750 startup milestones.

* Sun Nov 29 2026 Uke Linux Maintainers - 7.3.6-36
- Confirm the pending camera CRM vote from its owned status during the interrupt wait.

* Sun Nov 29 2026 Uke Linux Maintainers - 7.3.6-35
- Publish each fitted camera sensor and CSI link as its own endpoint becomes ready.
- Manage the rear CCI fabric clocks with the controller and reject inaccessible hardware.

* Sun Nov 29 2026 Uke Linux Maintainers - 7.3.6-34
- Pair the native offline charging handoff with the matching Uke Control generator.
- Enable reviewed UFS MCQ queue handling on Uke.

* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-33
- Admit the fitted OV08D10 stream in the shared front pin contract.
- Follow the documented Uke CCI controller reset release sequence.

* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-32
- Add the fitted front and rear camera pipelines and rear calibration readout.
- Publish the camera models and mounting controls to Fedora libcamera.
- Retain the qualified post-.31 reliability changes.

* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-30
- Preserve O82 color during live size and refresh transitions.
- Refresh fitted charge protection from PMIC events.
- Correct CPU LMH readiness, GPU submit admission and touchscreen delay precision.
- Add the optional protected AudioReach compressed playback path.

* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-29
- Complete DRM fake commits without stalling later no-CRTC updates.
- Prefer the supported legacy UFS doorbell on the fitted Uke controller.
- Add an opt-in wet touch filter to the fitted NT36532 input driver.
- Bound changes to the O82 ambient color LUT.
- Expose three read-only fields from the fitted PD session.

* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-28
- Add the opt-in MSM GEM large-folio allocation trial.
- Notify the battery manager during orderly Uke shutdown and trace SysMon acknowledgements.
- Add bounded read-only CPUCP PERFSTAT descriptor discovery.
- Retry initial Cliffs SST link training on the same attachment.
* Sat Nov 28 2026 Uke Linux Maintainers - 7.3.6-27
- Recover retained Cliffs LUTDMA ownership before a new upload.
- Keep concurrent writeback separate from O82 physical link selection.
- Add an opt-in P010 VIG gamut stage and per-rectangle source exclusion.
- Retire unavailable Cliffs SST streams without waiting for idle.
* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-26
- Add O82 1200x801 at the existing physical panel refresh rates.
- Add an opt-in path that retains identical O82 scanout at a new render size.
- Add opt-in reuse of verified Cliffs primary and cursor source-pipe reservations.
- Publish pending frame state before direct display kickoff.
- Use a write-combined mapping without a linear alias for the fitted crash log.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-25
- Enable the fitted Cliffs Smart DMA 2.5 and optional source exclusion.
- Add fitted WB2 downscaling alongside WB1 capture.
- Preserve unset VIG color tables during plane-state duplication.
- Add the optional touchscreen terminal to initramfs emergency mode.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-24
- Add the paired VIG P010 transfer pipeline and preserve equivalent HDR tables.
- Apply the fitted Cliffs VBIF read limit and acknowledge the native XIN layout.
- Complete the native interconnect handoff on the admitted Uke hardware graph.
- Add paired destination scalers to the existing fitted O82 modes.
- Withhold the fitted AOSS CX vote request and retain DDR telemetry.
- Prepare emergency-only USB input with the admitted stock ADSP firmware.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-23
- Use atomic DSI DSC ownership in both DPU and DP MST.
- Offer 12 bpp MST DSC within the shared negotiated link budget.
- Expose read-only AOSS DDR bandwidth and CX power votes.
- Expose read-only fitted FG1 capacity values.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-22
- Compare the fitted O82 startup and PPS with the standard compression-disable sequence.
- Add the matched 60 Hz DSC transport control and native-raster RGB888 trials at 48 and 50 Hz.
- Add bounded read-only O82 receiver pixel-format diagnostics.
- Rank dedicated Cliffs hardware cursor planes above content planes.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-21
- Clear failed shared ring ownership and unwind partial preemption mappings.
- Select the fitted Uke A732 for a hardware priority trial and synchronize its suspend watchdog.
- Resolve declared V4L2 color defaults before signaling the encoder firmware.
- Revalidate an isolated Cliffs SST link without a physical reconnect.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-20
- Add Cliffs P010 Main10 input and coded colorimetry.
- Match Cliffs ROI metadata allocation and paired frame timestamp.
- Flush detached concurrent writeback with its real-time scanout.
- Enable bounded PMSG in the existing ramoops reservation.

* Fri Nov 27 2026 Uke Linux Maintainers - 7.3.6-19
- Add Cliffs Iris ROI, aligned frame intervals and opt-in external blur.
- Keep scanout DSC out of concurrent writeback and isolate its teardown.
- Apply the OEM read keepouts for the Cliffs QFPROM provider.

* Thu Nov 26 2026 Uke Linux Maintainers - 7.3.6-18
- Reset retained PCC and gamma on neutral Cliffs display modesets.
- Combine VIG plane color conversion, WB1 and DP SST capture, corrected FEC counters,
  Iris content-adaptive coding and Cliffs hardware cursor pipe selection.

* Thu Nov 26 2026 Uke Linux Maintainers - 7.3.6-17
- Expose the fitted SM7675 VIG matrices to DRM plane color pipelines.

* Thu Nov 26 2026 Uke Linux Maintainers - 7.3.6-16
- Add Cliffs RPMh v4 sleep counters and the Uke IMEM boot timing snapshot.

* Thu Nov 26 2026 Uke Linux Maintainers - 7.3.6-15
- Retry Cliffs SST link training when firmware HPD is backed by live AUX.

* Thu Nov 26 2026 Uke Linux Maintainers - 7.3.6-14
- Qualify a Cliffs SST link before publishing the connector for scanout.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-13
- Publish DisplayPort EDID from the locked probe and bound SST link recovery.
- Describe Cliffs concurrent writeback resources and pair the O82 ESD IRQs.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-12
- Add SM7675 VIG plane YCbCr encoding and range.
- Scope reported DisplayPort FEC counters to the active DSC stream.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-11
- Add opt-in adaptive RGB DSC for DisplayPort SST, a GMU idle-state trace, and a bounded GMU recovery wait.

* Wed Nov 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.6-10
- Add O82 opt-in receiver compression disable and a DSC timing comparison.

* Wed Nov 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.6-9
- Add an opt-in uncompressed RGB101010 trial for the fitted O82-42 at 30 Hz.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-7
- Use the fitted 30 Hz panel command group for native RGB888.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-6
- Qualify an opt-in O82 native-raster RGB888 mode at 30 Hz.

* Wed Nov 25 2026 Uke Linux Maintainers - 7.3.6-5
- Add an opt-in experimental RGB888 transport for the fitted O82-42.
- Qualify opt-in 10 bpp DisplayPort SST with the Uke OEM DTO ratio.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.6-4
- Add an opt-in fitted O82 DSC receiver-status probe.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.6-2
- Restore fitted bonded DSI stop ordering before shared CTL cleanup.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.6-1
- Replay the signed Linux 7.3.6 update on the cumulative Uke sources.
- Add opt-in O82 HDR10 and align fitted scanout buffer storage.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.5-67
- Match both fitted render modes to the native O82 panel aspect ratio.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.5-66
- Resume O82 color-only updates after compatible SDR ownership stabilizes.

* Tue Nov 24 2026 Uke Linux Maintainers - 7.3.5-65
- Resume O82 ambient corrections after compatible SDR gamut handoff.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-64
- Start fitted O82 ambient white balance during normal Plasma boots.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-63
- Enable bounded ambient white balance on DT-connected fitted O82 panels.
- Bind the firmware-owned SIP1328 optical flicker endpoint to native IIO.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-62
- Publish fitted O82 factory Display P3 D65 colorimetry through EDID.
- Expose the color profile to KWin without activating another hardware LUT.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-61
- Expose all seven qualified O82 refresh rates for both fitted EDID sizes.
- Keep each fitted mode on the corresponding native DSC transport timing.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-60
- Publish two lower-resolution O82 render modes through DSI EDID.
- Scale those modes to the existing native 60 Hz DSC scanout.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-59
- Reserve the internal DSI DSC pair from external MST by default.
- Offer alpha sharing through the msm.uke_dsi_dsc_sharing boot parameter.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-58
- Bound generic battery notifications while preserving explicit charge events.
- Reduce internal panel and external MST transition delays.
- Prevent pending-frame waits for MST encoders that failed to enable.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-57
- Preserve the unaffected raw MST stream during a single-stream modeset.

* Mon Nov 23 2026 Uke Linux Maintainers - 7.3.5-56
- Reserve the DSI DSC pair in the atomic MST plan and omit synthetic lid hotplugs.
- Keep existing MST streams running on unrelated internal panel updates.
- Verify historical MST source without requiring its retired Hall worker.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-55
- Select one closed-cover MST plan and reuse a verified HBR3 link training result.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-54
- Restore the fitted EVA firmware mappings and publish its crash-report buffer.
- Preserve the atomic MST source depth and order FEC training and decoder activation.
- Prefer three DSC blocks for a bandwidth-limited, closed-cover dual MST setup.
- Provide the validated O82 Display P3 D65 mode through the DSI EDID opt-in.
- Expose the fitted O82 sRGB and Display P3 D65 factory ICC profiles independently.
- Keep the existing native DSI EDID and skip neutral ambient DRM preparation.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-53
- Reserve DSC for the internal panel and budget MST streams together after lid closure.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-52
- Expose the fitted O82 factory ICC and add SSC-driven ambient white balance.
- Require every inherited kernel module to remain in the package.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-50
- Reassign the SM7675 DSC engines during full atomic modesets.
- Add an opt-in MST DSC and shared FEC path and enable DP AUX CEC.
- Publish PD source limits only for an available and current PDO table.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-49
- Add the fitted EVA controller, SMMU, power and HFI lifecycle to the native profile.
- Keep the exact FourSemi pack-voltage sender with the gain-223 profile.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-48
- Stop the Uke microphone DSP graph before powering down the codec path.
- Give the Uke ADSP one automatic recovery attempt with ordered DMA teardown.

* Sun Nov 22 2026 Uke Linux Maintainers - 7.3.5-47
- Keep the Uke PMIC counter from setting the absolute boot clock.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-43
- Restore AUX-only operation after the last display stream stops on Cliffs.
- Keep link maintenance off when only AUX is powered, and retain disconnect ownership.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-42
- Add native eight-bit DisplayPort YCbCr 4:2:2 for SDR modes above the RGB link budget.
- Avoid resetting the DisplayPort controller with its link clocks disabled.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-41
- Keep USB-C Alt Mode acknowledgements moving during DisplayPort AUX waits.
- Add a privileged version query for the resident Keymaster application.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-40
- Admit a validated uncompressed SDR format when DisplayPort cannot reserve DSC.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-39
- Defer DisplayPort connector detection on passive HPD bridges so MST replies can reach pending sideband requests.
- Reject MST payload allocation until the link has negotiated nonzero slot bandwidth.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-35
- Balance DisplayPort attachment power references and preserve the exact MST stream rate.
- Select distinct MST encoders during simultaneous connector validation.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-34
- Check all proposed real-time CRTC bandwidth reservations together before accepting a display configuration.
- Use the DisplayPort MST payload slot limit during mode and color-depth selection.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-33
- Validate QCOM GPI event-ring producer pointers and bound the reset-time stale-event scan.
- Compute DPU bandwidth and clock votes from the incoming visible planes and adjusted mode.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-32
- Keep AUX operational for an attached MST hub after all streams stop.
- Propagate the result of the final DisplayPort training attempt and handle unread AUX status.
- Use the same RGB bandwidth and depth rules in MST mode enumeration and atomic validation.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-31
- Prefer sink-advertised YCbCr 4:2:0 when RGB would fall below 8 bpc on SST.
- Allocate the MST max-bpc property before device registration.
- Keep virtual MST DDC adapters from enumerating the controller device tree.

* Sat Nov 21 2026 Uke Linux Maintainers - 7.3.5-30
- Register the fitted front camera digital supply without a boot proxy vote.
- Use the DisplayPort controller power reference for MST port detection.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-29
- Abort OV08D10 power-on and release resources when reset fails.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-28
- Retry one busy Type-C mux transition after an explicit detach.
- Retry HBR2 once after an early HBR3 link clock or PHY failure.
- Keep expected DPU mixer capacity refusals at debug level.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-27
- Embed the SM7675 HBR3 trial overlay in the Unstable build.
- Add a read-only battery voltage provider for speaker qualification.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-26
- Preserve Uke DSC resources for streams that require compression.
- Keep partial charge status coherent across battery and source changes.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-23
- Keep valid NT36532 frame repeats separate from firmware watchdog recovery.
- Keep the fixed charge band request in its verified settings generation.
- Trigger the RGB sequence on physical USB attachment.
- Share one native accelerometer sample across same-thread axis reads.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-22
- Expose the fitted charger FCC setting through a read-only query.
- Release the remote processor wakeup source after a duplicate crash report.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-20
- Use the built Linux version and RPM revision for the kernel ABI.
- Isolate the topology licence per installonly release.
- Preserve the signed GENI and GPI source changes.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-19
- Preserve the bootloader ramoops layout when the optional Linux reservation is unavailable.
- Restore the fitted KTZ8866 backlight minimum at the first lit step.
- Publish the cumulative normal 7.4.11 runtime ABI.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-18
- Decode the fitted packed speaker feedback without raising the gain ceiling.
- Clear completed GENI I2C DMA mappings before subsequent messages.
- Recognize the 7.4.10 runtime ABI in the boot and package admission checks.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-17
- Fold the verified DTBO payload into the normal singleboot package.
- Add protected feedback transport traces and fitted charging policy observations.

* Fri Nov 20 2026 Uke Linux Maintainers - 7.3.5-16
- Reduce root and battery queries and add protected feedback diagnostics.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-14
- Add gain-223 speaker feedback diagnostic with an independent normal runtime release.
- Restore guarded charging-state checks and expose fitted read-only gauge and authentication state.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-13
- Publish the current cumulative Linux sources as the normal kernel family.
- Use 7.4.5-senemos as the runtime ABI and retain build provenance.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-13
- Observe confirmed O82 panel state from the battery manager without an initramfs panel dependency.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-12
- Preserve ALSA state saving when amplifier diagnostic registers are restricted.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-11
- Report cached source PDO discovery, fitted fast charging mode and the APDO limit.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-10
- Ship the matching kernel, modules, DT and boot bundle under the existing core owner.
- Preserve the split names as versioned capabilities and retain installed fallback releases.
- Expose the fitted adapter identity and three OEM charging modes as guarded reads.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-9
- Publish the battery supply after coherent firmware identity reads.
- Preserve the existing SDP gate and expose the three fitted OEM USB source observations.

* Thu Nov 19 2026 Uke Linux Maintainers - 7.3.5-8
- Start the protected Uke feedback subgraph before playback.
- Keep the 223 boot volume and enable root-only OEM charger observations for Uke qualification.

* Thu Nov 19 2026 Uke contributors - 7.3.5-7
- Give Uke battery identity readers one shared initial firmware readiness budget.

* Thu Nov 19 2026 Uke contributors - 7.3.5-6
- Report protected FS19xx converter and data-out status through an on-demand read-only control.

* Thu Nov 19 2026 Uke contributors - 7.3.5-5
- Align protected speaker and VI subgraph directions with the AudioReach firmware ABI.
- Reuse the DMA-IOMMU aperture floor during Iris probe.
* Wed Nov 18 2026 Uke contributors - 7.3.5-3
- Refresh the cached USB-C source profile after a guarded connection recheck.
- Reject malformed source PDO segments before publishing the cached profile.

* Wed Nov 18 2026 Uke contributors - 7.3.5-2
- Use stock-sized AudioReach TDM parameter payloads for the speaker and VI endpoints.
- Expose cached USB-C PD contract metadata under the existing firmware policy.

* Wed Nov 18 2026 Uke contributors - 7.3.5-1
- Preserve cumulative Uke support on signed Linux 7.3.5.

* Wed Nov 18 2026 Uke contributors - 7.3.4-11
- Integrate early Plymouth, native watchdog, speaker shutdown and RGB demand handling.
# UKE_FS19XX_TELEMETRY734_CHANGELOG_BEGIN
- Bound speaker preset records and add on-demand DSP temperature diagnostics.
# UKE_FS19XX_TELEMETRY734_CHANGELOG_END

# UKE_CAMERA_FULL73410_HISTORY_BEGIN
* Tue Nov 17 2026 Uke contributors - 7.3.4-10
- Admit the read-only front gate after native interconnect tags and restored DT capacity.
- Qualify the unchanged helper against a board-only projection before linking the Image.

# UKE_CAMERA_FULL73410_HISTORY_END
# UKE_CAMERA_FULL7349_HISTORY_BEGIN
* Tue Nov 17 2026 Uke contributors - 7.3.4-9
- Admit the exact read-only front EEPROM route after controller boot qualification.
- Retain qualified lite VFE, scoped PHY supplies and CSID IRQ/stream lifecycle fixes.

# UKE_CAMERA_FULL7349_HISTORY_END
# UKE_CAMERA_FULL7348_HISTORY_BEGIN
* Tue Nov 17 2026 Uke contributors - 7.3.4-8
- Prepare local camera PLL parents before ROM decoding and retain the original odd postdivider field.

# UKE_CAMERA_FULL7348_HISTORY_END
# UKE_CAMERA_FULL7347_HISTORY_BEGIN
* Tue Nov 17 2026 Uke contributors - 7.3.4-7
- Preserve full6 and report the exact cached CRM ROM refusal before camera admission.

# UKE_CAMERA_FULL7347_HISTORY_END
# UKE_CAMERA_FULL7346_HISTORY_BEGIN
* Tue Nov 17 2026 Uke contributors - 7.3.4-6
- Admit firmware CRM through checked ROM, permanent IRQ ownership and inherited-vote synchronization, preserving cumulative full5.

# UKE_CAMERA_FULL7346_HISTORY_END
# UKE_DISPLAY_FULL7345_HISTORY_BEGIN
* Mon Nov 16 2026 Uke contributors - 7.3.4-5
- Keep the firmware MDP clock configuration until native takeover, preserving cumulative full4 and normal runtime clock parking.

# UKE_DISPLAY_FULL7345_HISTORY_END
# UKE_SUPER_FULL7344_HISTORY_BEGIN
* Mon Nov 16 2026 Uke contributors - 7.3.4-4
- Add explicit seed4 and read-only rescue boot profiles with qualified native callers and original Fedora initrd tools.

# UKE_SUPER_FULL7344_HISTORY_END
# UKE_ABM_FULL7343_HISTORY_BEGIN
* Mon Nov 16 2026 Uke contributors - 7.3.4-3
- Update CABC without cycling the powered O82 panel; keep the RGB desktop client outside lean rescue core.

# UKE_ABM_FULL7343_HISTORY_END
* Sun Nov 15 2026 Uke contributors - 7.3.4-2
- Add native VRR, battery LED events and signed livepatch support; physical qualification remains separate.

* Sun Nov 15 2026 Uke contributors - 7.3.3-28
- Add explicit once-only kernel QTEE TPM metadata discovery; preserve full27 features.
- Keep user ioctl restrictions, no TPM startup, no automatic firmware request.

* Sun Nov 15 2026 Uke contributors - 7.3.3-27
- Embed first-probe HWKM opt-in and retain qualified passive camera clocks.
- Preserve cumulative full26 features, source checks, signed modules and recovery.
- Keep hardware key, secure-boot, encrypted I/O and resume acceptance separate.

* Fri Nov 13 2026 Uke contributors - 7.3.3-26
- Add a root-only on-demand SSC counter reference for measured clock research.
- Retain all full25 hardware, configuration, checks and runtime package names.
- Keep acquisition-time, gravity-frame and physical admission closed.

* Fri Nov 13 2026 Uke contributors - 7.3.3-25
- Adopt complete native CAMCC resource ownership and preserve firmware refusal.
- Wait for real SSC streaming reports instead of replaying cached samples.
- Retain full24 checks through authenticated source views and seal actual ELFs.
- Keep physical camera, gravity frame and device acceptance separate.

* Wed Nov 11 2026 Uke contributors - 7.3.3-24
- Enable the qualified native filesystem and block encryption capability layer.
- Retain all other kernel settings,reference checks and protected223 features.
- Keep encrypted I/O,TEE key operations and encrypted boot unqualified.

* Wed Nov 11 2026 Uke contributors - 7.3.3-23
- Restore passive legacy protection reads and version explicit native observations.
- Preserve native demand capability,standard getters and the cumulative hardware baseline.

* Wed Nov 11 2026 Uke contributors - 7.3.3-22
- Refresh stale native protection snapshots on demand and preserve errors.
- Keep valid cache reads, the legacy guard and all cumulative hardware features.

* Wed Nov 11 2026 Uke contributors - 7.3.3-21
- Expose observed charge thresholds through standard power_supply getters.
- Preserve writer admission,all cumulative hardware features and recovery.

* Wed Nov 11 2026 Uke contributors - 7.3.3-20
- Forward native battery status events and retain reported zero cycles.
- Preserve fixed-cap controls,all cumulative hardware features and recovery.

* Wed Nov 11 2026 Uke contributors - 7.3.3-19
- Add an explicit fixed above-limit70/80 target reapplication.
- Preserve offline operation,quarantine,hardware features and recovery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-18
- Identify the native proximity input ABI before IIO discovery.
- Preserve raw sensor values,firmware ownership,audio,config and recovery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-17
- Expose admitted ROTV magnetic heading through the standard IIO channel.
- Share firmware demand and preserve raw quaternion ABI,audio,config and recovery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-16
- Size quaternion scan storage using the real IIO repeat-four alignment.
- Preserve prior hardware, scalar/vector layouts, protected audio and A/B recovery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-15
- Publish three firmware quaternion streams through standard atomic IIO reads.
- Preserve all prior hardware, protected audio, config and A/B recovery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-14
- Add one native SSC gravity and linear acceleration stream with standard IIO axes.
- Retain protected audio, existing sensor channels, production config and A/B delivery.

* Tue Nov 10 2026 Uke contributors - 7.3.3-13
- Fix semantic UCM IDs and bounded eight-channel PCM transport.
- Correct media lengths while preserving protected quad outputs and gain223.

* Tue Nov 10 2026 Uke contributors - 7.3.3-12
- Render six/eight program channels to four protected internal speakers.
- Freeze amplifier work across system sleep and retain the quad fallback.

* Mon Nov 09 2026 Uke contributors - 7.3.3-11
- Deliver qualified per-stream MST depth and responsive saver CPU QoS.
- Preserve SST, audio protection, cumulative checks and recovery interfaces.

* Sat Nov 07 2026 Uke contributors - 7.3.3-10
- Deliver PCM periods independently of ordered GPR command reception.
- Drain reports before PCM release; retain compressed and capture paths.
- Preserve all cumulative features, protected223 and existing admission.

* Sat Nov 07 2026 Uke contributors - 7.3.3-10
- Retain feedback through the finite muted APM STOP completion window.
- Publish configured mode after all four DAC mute readbacks complete.
- Preserve gain223, startup checks, all faults and cumulative features.

* Sat Nov 07 2026 Uke contributors - 7.3.3-10
- Classify healthy idle atomically while retaining output fault containment.
- Expose read-only O82 VRR floor ABI and both parameter type fields.
- Preserve complete12217, calibrated protection and automatic A/B staging.

* Sat Nov 07 2026 Uke contributors - 7.3.1-12217
- Mute output while retaining VI transport until protected DSP STOP completes.
- Preserve full12216 features, calibration/gain, failure erasure and automatic staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12216
- Accept the fitted GPR client byte and wait once for initial private readiness.
- Preserve full12215 DMA/DT, transport lifetime, protection, cumulative features and staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12215
- Accept the four defined GPR client-data bits while retaining true reserved-bit refusal.
- Preserve full12214 DMA/DT, transport lifetime, protection, cumulative features and staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12214
- Admit only the permanent Uke configuration supplier to the existing audio DMA context.
- Preserve full12213 final DT, transport, protection, cumulative features and staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12213
- Compose protected audio DMA after the selected native overlay.
- Preserve full12212 transport, protection, cumulative features and staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12212
- Transport whole protected configuration through dedicated shared memory.
- Preserve cumulative features, gain223, private identity and updater101 staging.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12211
- Negotiate remote intents for synchronous static APM configuration.
- Preserve complete12210, protected223 records and asynchronous transport.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12210
- Connect the speaker frontend before the protected MFC/RX chain.
- Retain complete12209 and all protected223/VI/IMCL and boot-header gates.
- Require updater101 for independent matching-array CRC maintenance.

* Fri Nov 06 2026 Uke contributors - 7.3.1-12209
- Select explicit bootloader compatibility metadata for alternating slots.
- Retain canonical zero-header support, protected223 and complete12207 hardware.
- Require updater100 for the corrected inactive checkpoint write barrier.

* Thu Nov 05 2026 Uke contributors - 7.3.1-12207
- Scope audio OPEN cleanup and retain unpublished CRM quarantine across s2idle.
- Preserve protected223 and every cumulative feature/admission gate.

* Thu Nov 05 2026 Uke contributors - 7.3.1-12206
- Retain complete12204 and all qualified native sensor, Hall, manager and protected223 additions.
- Preserve camera/HDR admission, automatic staging and persistent local preferences.

* Thu Nov 05 2026 Uke contributors - 7.3.1-12204
- Retain complete12203 and all qualified cumulative peer contributions.
- Restore exact OEM GCC camera configuration gates; keep physical admission separate.

* Thu Nov 05 2026 Uke contributors - 7.3.1-12203
- Retain complete12101 with touch, memory/v5, geometry and GMU corrections.
- Include qualified SSC transactions, CDSP ACTLR and OEM CAMCC gate order.
- Retain speaker admission, seamless staging and the local rollback preference.

* Wed Nov 04 2026 Uke contributors - 7.3.1-12101
- Preserve the complete11003 feature set and qualified SSC observations.
- Record existing CAMCC probe phases and gate readbacks without extra MMIO.
- Retain physical admission gates, seamless staging and local rollback choice.

* Wed Nov 04 2026 Uke contributors - 7.3.1-12101
- Preserve the qualified 11003 camera, NFC, networking, color and power sources.
- Expose read-only SSC discovery counts and generation-scoped failure stages.
- Retain seamless staging and the persistent local rollback preference.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-11003
- Preserve qualified CDSP/pogo, display color and read-only RTC admission.
- Leave NFC wake source and wake IRQ lifetime with the I2C core.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-7603
- Retain the isolated 7200 graph and add guarded CDSP and pogo transport.
- Keep firmware provisioning and physical acceptance separate.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-7200
- Isolate camera boot admission in an explicitly selected unstable family.
- Exclude the ordinary kernel family and provide the selected userdata profile.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6000
- Admit exact front GENI transport and a private read-only EEPROM provider.
- Retain shared VIO constraints and contain unported sensor/capture nodes.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6000
- Add explicit read-only EEPROM voltage ownership and failure containment.
- Preserve native CAMCC/CCI and keep EEPROM and sensor activation separate.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6000
- Initialize every supported CCI completion before controller reset and IRQ.
- Preserve guarded CAMCC, native CAMSS and the complete retained native cohort.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6000
- Link permanent Uke CAMCC with read-only CRM mode admission.
- Activate only the controller graph and contain unported OEM camera consumers.
- Preserve the secure RTC/SSC parent and keep full camera acceptance outstanding.

* Wed Nov 04 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6000
- Qualify CAMCC per-clock voltage callbacks and retained fault state.
- Compile GDSC controller-PM support without opting in any domain or activating camera DT.

* Wed Nov 04 2026 Uke contributors - 7.3.1-5000
- Use OEM acknowledged gesture setters without extra diagnostic queries.
- Retain coordinate readback, mandatory errors and the complete3000 cohort.
- Require actual-old sequence/query failures and corrected native checks.

* Wed Nov 04 2026 Uke contributors - 7.3.1-3000
- Report converted ath11k country status before logging and in refusals.
- Preserve regulatory decisions and the complete qualified2700 cohort.
- Require actual-old diagnostic failures, sanitizer and full module checks.

* Wed Nov 04 2026 Uke contributors - 7.3.1-2700
- Declare existing cached WCD939x controls read-only with valid ranges.
- Retain the complete1900 cohort and qualified SSC large reports.
- Require actual-old access/range failures, real getters and native module checks.

* Wed Nov 04 2026 Uke contributors - 7.3.1-1900
- Retain adaptive L3 capacity, secure RTC, SSC temperature and NFC infrared.
- Gate SSC on the bound ADSP supplier and link separate DPU REGDMA resources.
- Verify the resulting modules and both supplier DT resource tuples.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1800
- Bound adaptive L3 map requests to provider-admitted OEM points.
- Preserve transport/PM errors, strict provider checks and the complete1710 cohort.
- Compute config provenance from retained bytes and record the exact parent.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1710
- Combine native SSC sensor temperature with qualified NFC tag and IR updates.
- Preserve the millicelsius ABI, tag events and read-only memory access.
- Retain supplier variants, MEMLAT, touch recovery and Binder support.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1600
- Add exact Uke firmware admission and verified secure RTC offset persistence.
- Refuse uninitialized RTC calendars without changing PMIC time or SDAM.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1500
- Bind firmware-owned Uke SSC sensors to the native QMI/IIO consumer.
- Require exact API metadata and verify complete module linkage.
- Retain supplier variants, MEMLAT, touch recovery and Binder support.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1303
- Enable built-in Binder IPC and binderfs in the normal ARM64 kernel.
- Retain release1301 drivers, suppliers, touch recovery and boot policy.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1301
- Permit one verified native touch recovery per powered lifecycle.
- Re-arm on panel/PM restoration and expose value-free diagnostic counters.

* Tue Nov 03 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1300
- Select either O82 native panel and its NT36532 supplier at early boot.
- Validate the complete PMIC inventory before admitting PM8010.
- Check both DSI suppliers and retain foreign-panel refusal coverage.
- Require native NFC and infrared access with verified provider aliases.
- Sample OEM LLCC/L3 latency maps through native perf and ICC providers.

* Mon Nov 02 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1011
- Retain installed1010 drivers and scope local video firmware to the new kernel ABI.
- Require image-copy-free inactive-slot delivery without requesting reboot.

* Sun Nov 01 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1003
- Preserve the requested 30 Hz O82 floor and zero-brightness first frame.
- Retain the installed release116 power, startup and matching-family inputs.

* Sun Nov 01 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-115
- Encode the standard initial console in one deterministic source-built cpio.
- Preserve early-user files, permissions, symlinks and regular-file hardlinks.
- Describe policy-gated automatic slot staging and the absence of automatic reboot.

* Sun Nov 01 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-114
- Backport upstream sorting of combined LPASS RX/WSA register defaults.
- Retain all register values, cache types and release113 warning corrections.

* Sun Nov 01 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-113
- Check for the optional LLCC window before mapping it.
- Use the current per-CPU system queue for amplifier delayed work.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-106
- Make guarded automatic boot staging the singleboot package contract.
- Require the updater whose default enables verified inactive-slot delivery.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-105
- Deliver the kernel-owned microphone array through the requested unstable channel.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-104
- Correct the gain schema unit suffix and validation path before kernel compilation.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-103
- Apply bounded DT microphone gains before codec power-up, with register rollback on errors.
- Deliver one named four-channel input and matching desktop data with the kernel.
- Preserve legacy audio data and version new policy files for parallel-kernel rollback.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-102
- Preserve contiguous codec-DMA microphone IDs through the frontend converter.
- Require the corrected raw-channel capability for desktop capture.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-101
- Admit the unmodified TX negative-control source with its existing sign warning.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-100
- Track each TX decimator independently and mute every selected capture channel.
- Gate shared microphone desktop profiles on the corrected capture lifecycle.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-16
- Preserve selected 1/2/4-channel capture at 48 kHz S16_LE.
- Require exact contiguous TX decimator counts and masks matching the DMA format.
- Advertise the bounded microphone capability in the running ALSA card components.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-13
- Add the four OEM analog input/bias routes and native ADC output bridges.
- Keep strict mono admission and qualify the remaining inputs separately.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-10
- Match the 56-byte AudioReach read-completion V2 ABI and timestamp layout.
- Keep strict reply-size, status, token, address and data-size checks.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-9
- Match the component minimum to the restricted Uke mono capture frontend.
- Preserve other cards, graphs and playback limits; physical capture remains pending.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-6
- Connect mono capture to the actual native WCD939x ADC1 output widget.
- Reject the incompatible OEM aggregate output in the prepared-source FDT check.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-5
- Retain the release4 profile and add guarded mono microphone capture.
- Preserve four-channel speaker and stereo DisplayPort paths; hardware testing remains pending.

* Sat Oct 31 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-4
- Admit the optional Uke PM8010 N using validated firmware population and resources.
- Preserve populated variants, generic SPMI errors and the accepted rollback slot.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-3
- Admit 7.3.1 in the retained alternate KMS compile check without changing drivers.
- Check actual release admission before the full build with a shell-only fixture.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-2
- Bind the native stable port to the exact published 122-patch adaptation queue.
- Preserve the separate canonical 127-patch source profile and its provenance.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.1-1
- Move to signed upstream Linux 7.3.1 with the reviewed Uke patch queue.
- Retain final DNF singleboot staging and the accepted rollback slot.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-73
- Require final DNF singleboot staging and preserve the accepted rollback slot.
- Rebuild the exact release-60 driver sources with a distinct module ABI.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-60
- Preserve the reviewed drivers and update stop-proof regression fixture models.
- Run final-source AVR and video-disable contracts before kernel compilation.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-59
- Route boot RPM hooks through the guarded installed-profile transaction.
- Retain the reviewed scanout sources with a fresh kernel and signing identity.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-58
- Retain scanout and writeback pins until completion is proved.
- Check timer flush ordering, failed teardown and destination ownership in COPR.

* Fri Oct 30 2026 MCC45TR <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-57
- Unwind partial KMS initialization and drain display producers before teardown.
- Verify actual failure and concurrent-withdrawal paths in COPR.

* Fri Oct 30 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-56
- Keep color updates on the encoder's reserved control blocks and clear stale resources.
- Preserve caller modeset permission and validate the actual paths in COPR.

* Fri Oct 30 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-54
- Run the actual WLAN power-sequence fixture with independently managed storage.
- Validate the complete public source recipe on the COPR source worker.

* Fri Oct 30 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-53
- Require matching module signatures and retain only the build's public certificate.
- Enable integrity lockdown, FORTIFY, hardened usercopy, Yama and restricted logs.
- Verify every packaged module and reject unsigned, tampered and wrong-key controls.

* Fri Oct 30 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-52
- Install documentation under the exact kernel release so retained kernels can coexist.
- Mark the selection package as install-only alongside its matching payloads.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-49
- Hold DTO force ACK through stream setup and release it before video starts.
- Quiesce the SM7675 DTO before pixel-clock shutdown, including failed enables.
- Check actual ACK register sequencing, clock-domain guards and stream cleanup.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-48
- Match OEM external-stream timing control in the existing SM7675 setup path.
- Check compressed/plain programming and unrelated-bit preservation in the real packet fixture.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-47
- Trigger continuous PPS transmission with the OEM flush bit and clear stale one-shot mode.
- Check the actual flush register with both initial modes and unrelated bits retained.
- Use arithmetic three-byte line padding and model kernel power-of-two alignment correctly.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-46
- Program matching active and display data windows for compressed DisplayPort streams.
- Check real interface timing registers at FHD, QHD and UHD while retaining O82 timing coverage.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-45
- Program DSC packetizer words at eight bits per component while retaining PPS input depth.
- Force complete CRTC programming when selected stream packing or DSC parameters change.

* Thu Oct 29 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-44
- Hold the DRM device across attached DSC requests and refuse missing/unregistered bindings.
- Stop policy notifications and receiver monitoring before component teardown.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-43
- Recompute SST admission after training negotiates a lower lane count or rate.
- Preserve DSC eligibility for a bandwidth retry instead of latching a protocol fault.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-42
- Negotiate attached DSC policy through atomic state and DRM link-status recovery.
- Check receiver enable readback and monitor link, decoder and FEC state.
- Retain a failed-compression latch and separate source from physical acceptance.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-41
- Select the proposed upstream GEM nonblocking-reclaim control for Uke latency.
- Preserve inactive eviction and swap, and report completed shrinker progress.
- Retain VP9/BCL safeguards; the THP-only release40 trial was canceled.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-40
- Restrict the default transparent-hugepage policy to advised mappings.
- Reduce measured reclaim stalls during loaded internal-panel transitions.
- Retain release-39 VP9 and release-38 BCL safeguards and separate device gates.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-39
- Recycle valid empty VP9 non-display capture buffers in both output orders.
- Retain corrupt, overflow, firmware ownership and queue submission errors.
- Keep release-38 BCL protection and separate package from device validation.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-38
- Return ENODATA for an empty PM7550BA current ADC sample without renewing its cache.
- Preserve valid current samples, firmware thresholds and other PMIC descriptors.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-37
- Add native PM7550BA BCL hwmon with exact Uke revision and resource admission.
- Preserve unavailable voltage samples and serialize alarm work/wake cleanup.
- Backport the matching standard hwmon emergency attributes and ABI documentation.
- Retain existing thermal references; MEMLAT/CDSP/microphone acceptance remains open.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-36
- Bound the SM7675 ICC boot floor to its firmware LUT capacity.
- Preserve strict rejection of real client overvotes and existing platforms.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-35
- Use exported OF CPU lookup with balanced references for modular LLCC counters.
- Admit the exact OEM NFC L7E provider while retaining POCO-only tag transport.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-34
- Integrate the running release-33 audio and native touch source fixes.
- Preserve paired CPU/L3 bandwidth admission and complete-path OPP recovery.
- Add the count-only SM7675 LLCC perf provider with exclusive per-CPU events.
- Use a distinct tuple for the combined source lineage.

* Wed Oct 28 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-33
- Admit exact CPU/LLCC monitor resources with both OEM primary and L3 OPP votes.
- Preserve existing GEM requests while adding AMC/WAKE-only monitor votes.
- Use the shared L3 page and existing CPUfreq clock pair; reject unmet L3 floors.
- Retain OPP rollback/retry guards and require distinct physical acceptance.
* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-33
- Preserve held touch identities and qualify coherent new contact groups.
- Retain interior electrode coordinates and filter single-contact patch roll.
- Keep the matched release-31 audio corrections and reviewed L3/OPP safeguards.
- Original KDE and Qt remain unchanged; desktop cancellation and Focus input acceptance remain open.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-32
- Restore all owned OPP bandwidth requests after a failed multi-path vote.
- Retain rollback uncertainty and retry incomplete OPP/BWMON cached targets.
- Own the bandwidth snapshot with its paths and propagate allocation failures.
- Keep CPU/LLCC DT admission and physical acceptance open.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-31
- Reject invalid native L3 clocks and zero/descending frequency tables.
- Retain native frequency width and unwind failed ICC link allocation.
- Exercise actual L3 probe/set/remove ownership and errors during preparation.
- Paired CPU/LLCC votes, multi-path OPP recovery and physical acceptance remain open.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-30
- Derive native DDR BWMON OPPs from exact Uke frequencies and byte units.
- Preserve existing MC requests while adding AMC/WAKE-only monitor votes.
- Recover owned counter-read faults without committing a failed sample.
- CPU/LLCC secondary L3 voting and physical bandwidth/lifecycle checks remain open.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-29
- Restore the Cliffs NSP/crypto suppliers and two/three-rail proxy ownership.
- Preserve PAS stop errors and prepare target shutdown before client removal.
- Track each proxy enable reference when bulk rollback can itself fail.
- Retain real Sysmon ACKs and test retry and legacy paths during source preparation.
- Native CDSP activation and physical lifecycle acceptance remain unqualified.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-28
- Restore MDT, FastRPC buffer and remote transport lifetime guards in the 7.3 source queue.
- Bound ELF32 metadata copies and admit firmware geometry before PAS operations.
- Run actual-code host fault and sanitizer checks during source preparation.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-27
- Apply reset, pin and supply dependencies to the Type-C USBSS module.
- Retain the separate fixed USB2 driver dependency scope and check both real Kconfig stanzas.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-26
- Preserve the last applied BWMON bandwidth after failed OPP transactions.
- Exercise actual IRQ-thread vote errors, retries, OPP references and rearming on the host.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-25
- Reuse the reviewed LPASS providers and coordinated codec reset with the current speaker graph.
- Keep one exact SM7675 pin provider and preserve the speaker TDM mux slots.
- Preserve codec supplier errors and release partial reset children before power-down.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-24
- Map the admitted Cliffs MCQ configuration, operation and status regions separately.
- Bound capability-derived queues and unwind mapping failures before SDB fallback.
- Retain native main-IRQ completion handling and poll-queue exclusion.
- Preserve working SDB buffers and queue metadata until all MCQ DMA allocations commit.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-23
- Connect the exact firmware-initialized Uke RNG to the upstream TRNG driver.
- Admit the exact UFS ICE/HWKM resources and retain the native host clock/power path.
- Require matching resources and retain disabled or unqualified hardware paths.

* Tue Oct 27 2026 Uke Linux project <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-22
- Preserve SKU identity, report the processor and LPDDR5X, and describe SSC-owned sensors.
- Add the POCO-only FM19511 tag transport and Uke infrared through upstream LIRC.
- Remove unreferenced panel and false fingerprint templates; physical acceptance remains pending.

* Tue Oct 27 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-21
- Contain FS19xx clock, thermal, register and stream-lifecycle failures.
- Enforce the uncalibrated volume ceiling and propagate invalid AudioReach setup.
- Require the combined-card desktop policy; microphone capture remains unavailable.

* Mon Oct 26 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-18
- Process Uke THP matrices in kernel input with a live baseline and tracked multitouch slots.
- Read touch identity, dimensions and shared electrode mapping from DT; retain lost-IRQ recovery.
- Require native boot acceptance support and run input/lifecycle fixtures in the RPM build.
* Mon Oct 26 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-17
- Report touchscreen coordinates through native input and load shared model firmware directly.
- Remove the matched userspace touch processor from the kernel payload.
* Mon Oct 26 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-16
- Add two-stream RGB8 SDR MST with payload and shared-link failure cleanup.
- Bound DP training by negotiated Type-C lanes and preserve unchanged IRQ routing.

* Mon Oct 26 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-15
- Require a fresh FEC receiver event before admitting compressed DisplayPort.
- Exercise stale detection, failed status clearing and actual compressed TU calculations.

* Mon Oct 26 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-14
- Add default-off RGB DSC with checked FEC, bounded PPS registers and atomic resource state.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-13
- Drain serialized battery requests before marking the Uke transport suspended.
- Keep ambiguous delivery blocked and test the in-flight reply during suspend.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-12
- Keep initialized touch firmware for gesture entry after panel blanking.
- Enforce the advertised downstream HDMI TMDS budget for DP color selection.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-11
- Add checked gesture retention and selective lid-open dispatch for s2idle wake trials.
- Preserve the release-10 display, video, AUX and ELD changes.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-10
- Notify the registered Uke DP PCM ELD control when its cached bytes change.
- Retain the reviewed video prerequisites and receiver diagnostic interface.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-9
- Expose the standard DP AUX interface for receiver capability diagnostics.
- Retain the video implementation and reviewed OEM video configuration gates.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-8
- Restore the exact OEM video configuration gates before GCC registration.
- Propagate both register-write failures; retain release-6 native video integration.
- Keep the separate Main10 source work and physical codec acceptance open.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-6
- Integrate the checked native Cliffs Iris, VIDEOCC and shared SMMU path.
- Preserve the published release-4/5 display, USB and RGB source changes.
- Require private firmware before codec registration; target acceptance remains open.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-5
- Validate the registered LED device name instead of its optional input name.
- Cover the RGB supplier probe with NULL-name and identity refusal fixtures.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-4
- Keep the single internal and external Uke pipelines on separate CRTCs.
- Prefer the spare color mixer and preserve another stream's DSPP ownership.
- Bound UCSI debugfs responses to the negotiated protocol payload size.
- Own the RGB LED through a kernel consumer with battery and camera policy.
- Provide bounded color-test and HEX control ioctls without changing LPG electrical limits.
- Refuse competing multicolor sysfs writes while the consumer owns the LED.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-3
- Keep the temporary framebuffer out of the native DSI connector namespace.
- Use the SM7675 catalog mixer width for uncompressed display topology.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-2
- Integrate admitted PMXR2230 torch/RGB providers and bounded flash cleanup.
- Expose real torch brightness steps without raising the current ceiling.

* Sun Oct 25 2026 Senemos Contributors <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-1
- Prepare the matched normal and userdata family from the reviewed Linux 7.3 port.
- Initialize DSI and DP connector states through the Linux 7.3 factory.
- Preserve guarded activation and parallel module packaging.

* Sun Oct 25 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-12
- Carry the reviewed USB/DP routing, audio, HDR and lane-ceiling changes from 7.2.12.
- Retain the WLAN lifetime fix, early console and bounded boot observations.
- Preserve Linux 7.3 API adaptations and the non-activating unstable singleboot tuple.

* Sat Oct 24 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-11
- Avoid blocking optional SMMU fault capture behind GPU recovery's mutex.
- Check actual capture and fault-completion lock-cycle behavior before building.
- Use the buffered touch source exporter and first-valid-frame readiness.
- Preserve the existing unstable profile and device policies.

* Fri Oct 23 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-9
- Export the native touchscreen SPI alias for standard module autoload.
- Preserve SPI-core byte accounting after successful GENI GPI DMA transfers.
- Check the built alias and actual DMA callback success and failure paths.

* Fri Oct 23 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-8
- Scope fixed-board drivers and DTB compilation to Uke with explicit clock suppliers.
- Retain the family boot, touch, QRTR and singleboot contracts with early dependency validation.
* Fri Oct 23 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.0-7
- Carry the matched touch runtime and transport-ready QRTR handshake from mainline19.
- Retain Linux 7.3 compatibility changes and the registration-only audio baseline.
- Preserve the unstable ABI and absence of activation scriptlets.

* Fri Oct 23 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-18
- Pair the Uke SPI/IRQ capture driver and DT with its calibrated C++ processor.
- Validate the versioned processor digest with the matching module RPM.
- Invalidate completed touch buffers before system suspend.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-14
- Omit IOMMU attachment for the closed AudioReach registration profile.
- Supply the sequencer module required by the original Fedora ALSA load rule.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-13
- Skip PCM construction and teardown mappings in the registration-only profile.
- Check all four PCM/compressed lifecycle entry guards before packaging.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-12
- Register the Uke AudioReach card and frontends with PCM opens denied.
- Preserve disabled physical audio paths and version the frontend topology.
- Require the Fedora topology compiler subpackage on the build worker.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-11
- Expose the standard volume-down wake permission on the exact Uke PMIC node.
- Preserve the accepted audio-service, display and native profile source inputs.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-10
- Register native APM and PRM services while keeping physical audio paths disabled.
- Unwind failed router service publication before releasing the device.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-9
- Add a guarded native Uke CPU/GPU platform-profile QoS provider.
- Retain the standard legacy profile ABI on DT without enabling ACPI tables.
- Preserve hardware frequency tables, independent thermal limits and error rollback.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-8
- Admit required early drivers only from installed modules or the exact built-in inventory.
- Require the current-slot transaction consumer before manual userdata updates.

* Thu Oct 22 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-7
- Admit explicit F2FS, EXT4, XFS and single-device Btrfs userdata filesystems.
- Declare root-selector ABI v2 and retain F2FS-only offline growth.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-6
- Complete offline userdata expansion without post-root battery RPC dependencies.
- Keep the completed initrd check active and skip repeated filesystem tools.
- Report the Uke SM7675 SoC name without changing native CPU core identities.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-5
- Expand the provisioned F2FS userdata filesystem offline before mounting root.
- Preserve filesystem identity, the partition table and the selected-root guard.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-4
- Report the fixed O82 10-bpc transport through the standard connector property.
- Check connector state allocation, error propagation and foreign-panel exclusion.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-3
- Build singleboot metadata in the kernel family with exact matching dependencies.
- Identify the observed POCO SKU through the live OF model before userspace.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.12-1
- Carry the 98-patch Uke profile to signed Linux 7.2.12.
- Preserve matched boot payloads, guarded updates and separate device acceptance.

* Wed Oct 21 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-17
- Retain a versioned Image capability and require the guarded updater.
- Confirm the independent OEM SDP adapter before USB budget writes.
- Use the current per-CPU workqueue API without changing budget semantics.

* Tue Oct 20 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-16
- Restore the kernel primitives required by the original nftables firewall backend.
- Select one root filesystem type and a bounded userdata panic restart policy.
- Exclude conflicting root policy from embedded dracut defaults.

* Tue Oct 20 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-15
- Select the matched Cliffs7 cache source profile and defer GPU probe until its supplier binds.
- Forward exact slot identity and private userdata VRR arguments through the forced command line.
- Preserve the existing root profiles, charging policy and disabled audio profile.

* Tue Oct 20 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-12
- Bound APM basic replies and propagate readiness and PRM firmware errors
- Preserve APM unmap status and separate data/position buffer handles
- Correlate PRM replies with one pending token, opcode and parameter
- Bound graph events, DMA response payloads and period indices
- Drain dynamic GPR callbacks before port and graph state release
- Detach APR receive batches under the IRQ-safe queue lock
- Use a sleepable lock around compressed stream command submission
- Preserve 128 KiB token lengths and validate fragment submissions
- Reject failed or mismatched DMA completions without false progress
- Qualify graph OPEN, quarantine failed IDs and guard graph references
- Quiesce native audio services before topology and driver-data teardown
- Keep audio disabled; add actual-source response regression fixtures

* Tue Oct 20 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-11
- Expose cached UCSI GLINK request results, service epochs and event timestamps.
- Validate error/refusal bookkeeping without changing transport or routing policy.

* Tue Oct 20 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-10
- Gate Uke charging on qualified moisture, thermal and periodic fault checks.
- Add fixed owned input suspension and preserve unqualified physical status.

* Mon Oct 19 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-9
- Assert SCMI transfer allocation counts in the Clang package check.

* Mon Oct 19 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-8
- Validate the fixed SCMI list header before reading its count, including empty lists.

* Mon Oct 19 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-7
- Expose error-qualified cached SCMI protocol discovery without new firmware requests.
- Reject incomplete lists in diagnostic results and retain existing consumer behavior.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-29
- Add an explicit root-only, read-only firmware threshold query without control admission.
- Bound diagnostic GETs and reject active leases, lifecycle changes and partial results.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-27
- Accept observed UCSI type-2 notifications with opcode-specific validation.
- Exercise the actual callback's reply, notification and lifecycle boundaries.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-22
- Retain exact O82 live timing updates while AVR remains enabled.
- Update both AVR periods before their common timing flush without panel reset.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-21
- Register the single battery diagnostic group with the supported managed API.
- Remove unused getter snapshots while retaining coordinated generation checks.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-16
- Remove an unused legacy VA scalar flag that OF misinterprets as a GPIO provider.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-15
- Translate the Uke UART wake IRQ to the falling-edge trigger used by its OEM driver.
- Enable standard Bluetooth LE and BNEP support required by desktop Bluetooth services.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-14
- Stop O82 DSI video after both DPU timing engines and preserve panel OFF clocks.
- Preserve the five-frame watchdog budget at the experimental AVR floor.
- Correct the captured secondary SPMI resource address and vblank trace refcount.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-13
- Align host FDT fixtures to libfdt's eight-byte buffer contract on AArch64.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-12
- Latch EVO/OLE PLL settings on reset exit without waiting for an unavailable ACK.
- Preserve live PLL checks and propagate register-access failures.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-11
- Disable the exact empty secondary SPMI bus and zero-length OEM demura placeholders.
- Preserve populated controllers, nonzero reservations and all phandles.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-7
- Map OEM paired hall events to standard input switches without physical GPIO ownership.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-6
- Admit OEM charger and battery ADC conversions with standard current and temperature units.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-5
- Preserve SMP2P input history until a real remote restart.
- Test ordinary updates and both restart flag transitions.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-4
- Exclude PAS from the early module list until root firmware is available.

* Sun Oct 18 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-3
- Expose admitted PMIC voltage and temperature channels through standard Linux interfaces.
- Correct ADC5 Gen3 voltage types and processed units.

* Sat Oct 17 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-2
- Restore the source-built native boot bundle with versioned matching modules.
- Use integer releases and expose signed battery power from voltage/current.

* Sat Oct 17 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.11-1.4056.1
- Enable standard Bluetooth LE HID input and RFCOMM facilities.
- Use the Uke UART speed that completes stock QCA firmware transfer.

* Sat Oct 17 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.9-1.4054.3
- Consolidate the complete O82 source profile under the mainline package name.
- Give each numeric build its own module ABI and preserve installed fallback kernels.
- Keep boot writes unavailable until the public boot producer is accepted.

* Sat Oct 17 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.9-2
- Build the native54 live-refresh source and all seven-mode contract checks.
- Retain the compile-only boundary without a flashable boot container.

* Sat Oct 17 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.2.9-1
- Build the complete native O82 source profile in an isolated kernel namespace.
- Keep private initramfs and unreproducible boot containers out of COPR.

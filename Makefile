outdir ?= $(CURDIR)/build/srpm
source_worker := packaging/rpm/kernel/build-srpm.sh
KERNEL_OUT ?= $(CURDIR)/build/googlebookos
LLVM ?= 1
RUSTC ?= rustc
host_tools := build/host/normal-kernel-release build/host/inspect-embedded-initramfs \
	build/host/with-patch-layer build/host/set-unified-kernel-cmdline \
	build/host/check-source-layout build/host/performance-config \
	build/host/build-unified-initramfs build/host/source-fixture build/host/link-unified-image \
	build/host/with-stable-source-rebase build/host/build-srpm build/host/dock-source \
	build/host/make-initramfs-cpio build/host/build-fedora-payload build/host/prepare-fedora \
	build/host/stage-boot-modules build/host/stage-rescue-runtime build/host/graphics-probe \
	build/host/configure-kernel-feature build/host/pack-coresight \
	build/host/prepare-android-first-stage build/host/package-unified

.PHONY: host-tools validate verify-sources srpm googlebookos-prepare googlebookos-config googlebookos-build
host-tools: $(host_tools)

build/host/normal-kernel-release: tools/release/normal-kernel-release.rs
build/host/inspect-embedded-initramfs: tools/build/inspect-embedded-initramfs.rs
build/host/with-patch-layer: tools/release/with-patch-layer.rs tools/build/interrupt.rs
build/host/set-unified-kernel-cmdline: tools/build/set-unified-kernel-cmdline.rs
build/host/check-source-layout: tests/contracts/check-source-layout.rs
build/host/performance-config: tests/contracts/performance-config.rs
build/host/build-unified-initramfs: tools/build/build-unified-initramfs.rs
build/host/source-fixture: tests/contracts/source-fixture.rs
build/host/link-unified-image: tools/build/link-unified-image.rs tools/build/interrupt.rs
build/host/with-stable-source-rebase: tools/release/with-stable-source-rebase.rs tools/build/interrupt.rs
build/host/build-srpm: packaging/rpm/kernel/build-srpm.rs
build/host/dock-source: tests/contracts/dock-source.rs
build/host/make-initramfs-cpio: tools/build/make-initramfs-cpio.rs
build/host/build-fedora-payload: tools/build/build-fedora-payload.rs
build/host/prepare-fedora: tools/build/prepare-fedora.rs
build/host/stage-boot-modules: tools/build/stage-boot-modules.rs
build/host/stage-rescue-runtime: tools/build/stage-rescue-runtime.rs
build/host/graphics-probe: tests/graphics-cadence/graphics-probe.rs
build/host/configure-kernel-feature: tools/build/configure-kernel-feature.rs tools/build/interrupt.rs
build/host/pack-coresight: tools/build/pack-coresight.rs
build/host/prepare-android-first-stage: tools/build/prepare-android-first-stage.rs
build/host/package-unified: tools/build/package-unified.rs

$(host_tools):
	@mkdir -p "$(@D)"
	@set -eu; output=$$(mktemp "$@.XXXXXXXX"); trap 'rm -f -- "$$output"' EXIT; \
		$(RUSTC) --edition=2021 -D warnings -C opt-level=2 "$<" -o "$$output"; \
		mv -f -- "$$output" "$@"

validate: host-tools
	bash tests/contracts/check-source-layout.sh
	bash tests/contracts/android-mainline-review.sh
	bash tests/contracts/image-config.sh

verify-sources: host-tools
	sh $(source_worker) --verify-sources

srpm: host-tools
	sh $(source_worker) "$(outdir)"

googlebookos-prepare:
	bash tools/build/prepare-googlebookos-source.sh apply "$(KERNEL_SRC)"

googlebookos-config:
	bash tools/build/configure-googlebookos.sh configure "$(KERNEL_SRC)" "$(FEDORA_CONFIG)" "$(KERNEL_OUT)" "$(LLVM)"

googlebookos-build:
	bash tools/build/prepare-googlebookos-source.sh check "$(KERNEL_SRC)"
	bash tools/build/configure-googlebookos.sh check "$(KERNEL_SRC)" "$(FEDORA_CONFIG)" "$(KERNEL_OUT)" "$(LLVM)"
	+$(MAKE) -C "$(KERNEL_SRC)" O="$(abspath $(KERNEL_OUT))" ARCH=arm64 LLVM="$(LLVM)" LOCALVERSION= KCONFIG_CONFIG="$(abspath $(KERNEL_OUT))/.config" Image qcom/sm7675-xiaomi-uke.dtb modules

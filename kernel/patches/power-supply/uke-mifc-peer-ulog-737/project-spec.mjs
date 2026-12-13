// SPDX-License-Identifier: GPL-2.0-only
import { readFileSync } from 'node:fs';

const [specPath, sourceIndex, digest] = process.argv.slice(2);
if (process.argv.length !== 5 || !/^[1-9][0-9]{2}$/.test(sourceIndex) ||
    !/^[a-f0-9]{64}$/.test(digest))
    throw new Error('Expected a parent spec, a free three-digit source index and the capsule SHA-256');

const archive = 'uke-mifc-peer-ulog-737.tar.xz';
const source = '%{SOURCE' + sourceIndex + '}';
const reference = '%{uke_mifc_peer_ulog_sha256}';
const next = ' \\';
let spec = readFileSync(specPath, 'utf8');
if (spec.includes(archive) || new RegExp('^Source' + sourceIndex + ':', 'm').test(spec))
    throw new Error('The reader or requested source index already exists');

function insertAfter(anchor, addition) {
    if (spec.split(anchor).length !== 2)
        throw new Error('Expected one anchor: ' + anchor);
    spec = spec.replace(anchor, () => anchor + '\n' + addition);
}

function insertBefore(anchor, addition) {
    if (spec.split(anchor).length !== 2)
        throw new Error('Expected one anchor: ' + anchor);
    spec = spec.replace(anchor, () => addition + '\n' + anchor);
}

insertAfter('Source565: uke-ife860-nv12-wb-unity-737.tar.xz', [
    '%global uke_mifc_peer_ulog_sha256 ' + digest,
    'Source' + sourceIndex + ': ' + archive,
].join('\n'));

insertAfter('tar -xJf "%{SOURCE564}" -C "$wired_checkpoint_assets"', [
    'mifc_peer_assets=$PWD/native-generated/uke-mifc-peer-ulog-737',
    'echo "' + reference + ' ' + source + '" | sha256sum --strict --check',
    'mkdir "$mifc_peer_assets"',
    'tar -xJf "' + source + '" -C "$mifc_peer_assets"',
    '(cd "$mifc_peer_assets"; sha256sum --check --strict SHA256SUMS)',
].join('\n'));

insertBefore('        env UKE_CAMSS_MANAGER_REFERENCE=1 bash "$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh" boot-recipe/src/boot/build-payload.sh "$PWD" %{_uke_out} %{uke_boot_userspace}/base \'%{krel}\' "$jobs" fs19xx-vi-diagnostic',
    '        bash "$mifc_peer_assets/with-boot-config.sh" "$PWD" --' + next);
insertAfter('        bash "$wired_checkpoint_assets/build-with-layer.sh" "$PWD" "$wired_checkpoint_assets"' + next,
    '        bash "$mifc_peer_assets/build-with-peer-log.sh" "$PWD" --' + next);

insertAfter("grep -Fx 'CONFIG_PSTORE_PMSG=y' %{_uke_out}/.config", [
    "grep -Fx 'CONFIG_QCOM_PMIC_PDCHARGER_ULOG=y' %{_uke_out}/.config",
    "grep -Fx 'kernel/drivers/soc/qcom/pmic_pdcharger_ulog.ko' %{_uke_out}/modules.builtin",
    "grep -aFq 'uke_mifc_peer_log' %{_uke_out}/arch/arm64/boot/Image",
].join('\n'));

const legacy = 'android_storage_legacy="$runtime_736_assets/pmsg-legacy.config"';
if (spec.split(legacy).length !== 2)
    throw new Error('Expected one post-PMSG legacy configuration selection');
spec = spec.replace(legacy, () => [
    'bash "$mifc_peer_assets/project-config.sh" "$runtime_736_assets/pmsg-legacy.config" > "$mifc_peer_assets/legacy.config"',
    'android_storage_legacy="$mifc_peer_assets/legacy.config"',
].join('\n'));
process.stdout.write(spec);

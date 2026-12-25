// SPDX-License-Identifier: MIT
// Complete effective configuration comparison, with exactly eight changes.
import fs from 'node:fs';
import assert from 'node:assert/strict';
const [beforePath, afterPath, contractPath, recordPath, historicalPath] = process.argv.slice(2);
assert(beforePath && afterPath && contractPath && recordPath);
const expected = [
    ['CONFIG_BLK_INLINE_ENCRYPTION_FALLBACK', 'n', 'y'],
    ['CONFIG_CRYPTO_ESSIV', 'n', 'm'],
    ['CONFIG_CRYPTO_XTS', 'm', 'y'],
    ['CONFIG_DM_CRYPT', 'n', 'm'],
    ['CONFIG_DM_INLINECRYPT', 'n', 'm'],
    ['CONFIG_FS_ENCRYPTION', 'n', 'y'],
    ['CONFIG_FS_ENCRYPTION_ALGS', 'n', 'y'],
    ['CONFIG_FS_ENCRYPTION_INLINE_CRYPT', 'n', 'y'],
];
assert.deepEqual(JSON.parse(fs.readFileSync(contractPath)).changes, expected);
function parse(file) {
    const values = new Map();
    for (const line of fs.readFileSync(file, 'utf8').split('\n')) {
        const match = line.match(/^(CONFIG_[A-Z0-9_]+)=(.+)$/) || line.match(/^# (CONFIG_[A-Z0-9_]+) is not set$/);
        if (!match) continue;
        assert(!values.has(match[1]), 'Duplicate config symbol: ' + match[1]);
        values.set(match[1], match[2] ?? 'n');
    }
    assert(values.size > 1000, 'Incomplete effective config');
    return values;
}
function diff(before, after) {
    return [...new Set([...before.keys(), ...after.keys()])].sort().flatMap(key => {
        const old = before.get(key) ?? 'n', next = after.get(key) ?? 'n';
        return old === next ? [] : [[key, old, next]];
    });
}
const before = parse(beforePath), after = parse(afterPath);
if (historicalPath) {
    assert.deepEqual(diff(parse(historicalPath), before), [
        ["CONFIG_ARCH_HAS_CHECK_WX","n","y"],
        ["CONFIG_ARCH_HAS_DEBUG_WX","y","n"],
        ["CONFIG_ARCH_SUPPORTS_PER_VMA_LOCK","y","n"],
        ["CONFIG_ARCH_SUPPORTS_RMM","n","y"],
        ["CONFIG_ARM64_ERRATUM_2738461","n","y"],
        ["CONFIG_ARM64_WORKAROUND_BROKEN_AMU_CORECNT","n","y"],
        ["CONFIG_ARM_RMM_RSI","n","y"],
        ["CONFIG_BATTERY_QCOM_BATTMGR_UKE_MIFC_BROKER","n","y"],
        ["CONFIG_BPF_CRYPTO","n","y"],
        ["CONFIG_CC_OPT_ALLOW_STORE_DATA_RACES_PARAM","n","\"\""],
        ["CONFIG_CC_OPT_DIAGNOSTICS_SHOW_CONTEXT","n","\"\""],
        ["CONFIG_CC_OPT_DIAGNOSTICS_SHOW_INLINING_CHAIN","n","\"-fdiagnostics-show-inlining-chain\""],
        ["CONFIG_CC_OPT_NO_ADDRSIG","n","\"-fno-addrsig\""],
        ["CONFIG_CC_OPT_NO_ALLOW_STORE_DATA_RACES","n","\"\""],
        ["CONFIG_CC_OPT_STRICT_FLEX_ARRAYS","n","\"-fstrict-flex-arrays=3\""],
        ["CONFIG_CC_OPT_WENUM_CONVERSION","n","\"-Wenum-conversion\""],
        ["CONFIG_CC_OPT_WERROR_DESIGNATED_INIT","n","\"\""],
        ["CONFIG_CC_OPT_WNO_ADDRESS_OF_PACKED_MEMBER","n","\"-Wno-address-of-packed-member\""],
        ["CONFIG_CC_OPT_WNO_CONSTANT_LOGICAL_OPERAND","n","\"-Wno-constant-logical-operand\""],
        ["CONFIG_CC_OPT_WNO_DANGLING_POINTER","n","\"\""],
        ["CONFIG_CC_OPT_WNO_DEFAULT_CONST_INIT_UNSAFE","n","\"-Wno-default-const-init-unsafe\""],
        ["CONFIG_CC_OPT_WNO_FORMAT_OVERFLOW","n","\"-Wno-format-overflow\""],
        ["CONFIG_CC_OPT_WNO_FORMAT_OVERFLOW_NON_KPRINTF","n","\"-Wno-format-overflow-non-kprintf\""],
        ["CONFIG_CC_OPT_WNO_FORMAT_TRUNCATION_NON_KPRINTF","n","\"-Wno-format-truncation-non-kprintf\""],
        ["CONFIG_CC_OPT_WNO_PACKED_NOT_ALIGNED","n","\"\""],
        ["CONFIG_CC_OPT_WNO_STRINGOP_TRUNCATION","n","\"\""],
        ["CONFIG_CC_OPT_WNO_UNSEQUENCED_VOLATILE","n","\"\""],
        ["CONFIG_CC_OPT_WNO_UNTERMINATED_STRING_INITIALIZATION","n","\"-Wno-unterminated-string-initialization\""],
        ["CONFIG_CC_OPT_WVLA_LARGER_THAN","n","\"\""],
        ["CONFIG_CC_OPT_ZERO_INIT_PADDING_BITS","n","\"\""],
        ["CONFIG_CHECK_WX","n","y"],
        ["CONFIG_COREBOOT_CBMEM","n","m"],
        ["CONFIG_COREBOOT_FIRMWARE","n","y"],
        ["CONFIG_COREBOOT_TABLE","n","m"],
        ["CONFIG_CPU_LITTLE_ENDIAN","y","n"],
        ["CONFIG_GENERIC_PHY_MIPI_DPHY","n","y"],
        ["CONFIG_GOOGLE_CBMEM","m","n"],
        ["CONFIG_GOOGLE_COREBOOT_TABLE","m","n"],
        ["CONFIG_GOOGLE_FIRMWARE","y","n"],
        ["CONFIG_HAVE_KVM_MSI","y","n"],
        ["CONFIG_HAVE_KVM_READONLY_MEM","y","n"],
        ["CONFIG_HAVE_KVM_VCPU_RUN_PID_CHANGE","y","n"],
        ["CONFIG_HAVE_PREEMPT_DYNAMIC","y","n"],
        ["CONFIG_HAVE_PREEMPT_DYNAMIC_KEY","y","n"],
        ["CONFIG_I2C_ATR","n","m"],
        ["CONFIG_KVM_GENERIC_PRE_FAULT_MEMORY","n","y"],
        ["CONFIG_KVM_MMIO","y","n"],
        ["CONFIG_LD_OPT_FORCE_GROUP_ALLOCATION","n","\"--force-group-allocation\""],
        ["CONFIG_LD_OPT_NO_WARN_RWX_SEGMENTS","n","\"\""],
        ["CONFIG_MMU_GATHER_RCU_TABLE_FREE","y","n"],
        ["CONFIG_MMU_GATHER_TABLE_FREE","y","n"],
        ["CONFIG_NXP_IMX8QM_ERRATUM_ERR050104","n","y"],
        ["CONFIG_PER_VMA_LOCK","y","n"],
        ["CONFIG_PHY_QCOM_MIPI_CSI2","n","m"],
        ["CONFIG_PNFS_BLOCK","m","y"],
        ["CONFIG_PNFS_BLOCK_LAYOUT","n","y"],
        ["CONFIG_PNFS_SCSI_LAYOUT","n","y"],
        ["CONFIG_PTDUMP","n","y"],
        ["CONFIG_QCOM_QMI_TMD","n","m"],
        ["CONFIG_RCU_DEFER","n","y"],
        ["CONFIG_RUSTC_HAS_SPAN_FILE","y","n"],
        ["CONFIG_RUSTC_SUPPORTS_ARM64","y","n"],
        ["CONFIG_V4L2_ISP","n","m"],
        ["CONFIG_VIDEO_MAX96712","m","n"],
        ["CONFIG_VIDEO_MAX96724","n","m"],
        ["CONFIG_VIDEO_MAXIM_SERDES","n","m"],
    ], 'Unreviewed Linux 7.4.0 reference config difference');
}
const changes = diff(before, after);
assert.deepEqual(changes, expected, 'Unreviewed effective config difference');
for (const [key, value] of [
    ['CONFIG_SCSI_UFS_CRYPTO', 'y'], ['CONFIG_QCOM_INLINE_CRYPTO_ENGINE', 'm'],
    ['CONFIG_QCOMTEE', 'm'], ['CONFIG_MODULE_SIG_FORCE', 'y'],
    ['CONFIG_SECURITY_SELINUX', 'y'], ['CONFIG_EXT4_FS', 'y'], ['CONFIG_F2FS_FS', 'y'],
]) {
    assert.equal(before.get(key), value, 'Missing prerequisite: ' + key);
    assert.equal(after.get(key), value, 'Changed prerequisite: ' + key);
}
fs.writeFileSync(recordPath, JSON.stringify({ exact_changes: changes, all_other_effective_options_retained: true }, null, 2) + '\n');
console.log('Storage full config: exactly eight admitted changes; every other effective setting retained.');

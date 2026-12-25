# SPDX-License-Identifier: GPL-2.0-only
# Compare the OEM merge, early and post-SKU trees with an independent boot.
BEGIN {
    FS = OFS = "\t"
    hall = "/hall-tablet-mode"
    motor = "/soc/qcom,spmi@c42d000/qcom,pm7550ba@7/qcom,vibrator@df00"
    sleepnode = "/soc/qcom,smp2p_sleepstate"
    ocp = "/soc/regulator-ocp-notifier"
    tag = "/soc/qcom,qupv3_1_geni_se@8c0000/i2c@890000/ntag@57"
    scm = "/firmware/qcom_scm"
    firmware["/hypervisor"] = "qcom,gunyah-hypervisor-1.0|qcom,gunyah-hypervisor|simple-bus"
    firmware["/hypervisor/qcom,gunyah-vm"] = "qcom,gunyah-vm-id-1.0|qcom,gunyah-vm-id"
    firmware["/hypervisor/qcom,gh-watchdog"] = "qcom,gh-watchdog"
    rpc = "gunyah-resource-manager|qcom,resource-manager-1-0|qcom,resource-manager|qcom,gunyah-message-queue|qcom,gunyah-capability"
}
function reject(reason, p) {
    if (++failed <= 15) print "ABL check failed", reason, p > "/dev/stderr"
}
function active(s) {return s == "okay" || s == "ok"}
function value(v) {return length(v) ? v : "-"}
FILENAME == ARGV[1] {
    if (NF != 3 || $1 !~ /^\// || $2 == "" || $3 == "" || must[$1,$2,$3]++)
        reject("driver contract", $1)
    next
}
FILENAME == ARGV[2] {
    if ($1 !~ /^(stock|early|prepared)$/ || NF != 5 || $2 !~ /^\// ||
        $3 == "" || seen[$1,$2]++) reject("projection format", $2)
    paths[$2] = 1
    types[$1,$2] = $3
    states[$1,$2] = $4
    pin[$1,$2] = $5
    next
}
finished { reject("data after end"); next }
FNR == 1 {
    if ($1 != "uke-abl-v1" || NF != 6 || $2 != release || $3 !~ /^[0-9a-f]{16}$/ ||
        $5 !~ /^msm_drm[.]dsi_display0=qcom,mdss_dsi_o82_(36_02_0a|42_02_0b)_dualdsi_dsc_vid:?$/ ||
        $6 !~ /^[0-9a-f]{32}$/ ||
        $4 != 643 || (baseline && $2 != "7.3.8-38-unstable")) reject("target identity")
    boot = $3
    next
}
FNR == 2 {
    if ($1 != "sku" || NF != 3 || ($2 != "ukepgl" && $3 != "ukepgl") ||
        $2 !~ /^(ukepgl|-)$/ || $3 !~ /^(ukepgl|-)$/) reject("SKU")
    next
}
$1 == "node" {
    if (NF != 5 || $2 !~ /^\// || $3 == "" || seen["live",$2]++)
        reject("live node", $2)
    paths[$2] = 1
    types["live",$2] = $3
    states["live",$2] = $4
    pin["live",$2] = $5
    nodes++
    if ($2 ~ /^\/hypervisor\/qcom,resource-manager-rpc@[[:xdigit:]]+$/) {
        firmware[$2] = rpc
        managers++
    }
    next
}
$1 == "device" {
    if (NF != 4 || !seen["live",$2] || $3 == "" || $4 == "") reject("device format", $2)
    if ($4 != "-") {
        if (!active(states["live",$2])) reject("bound disabled node", $2)
        bindings[$2,$3,$4]++
        bound++
        owners[$2] = 1
    }
    devices[$2] = devices[$2] (devices[$2] == "" ? "" : ", ") $3 "=" $4
    total++
    next
}
$1 == "end" {
    if (NF != 3 || ("x" $2) != ("x" boot) || $3 != total+nodes) reject("capture continuity")
    finished = 1
    next
}
{ reject("record format") }
END {
    if (!finished || !total || !nodes || length(must) != 104) reject("incomplete capture")
    if (managers != 1) reject("Gunyah resource manager")
    for (p in firmware)
        if (types["live",p] != firmware[p] || !active(states["live",p]))
            reject("firmware-provided node", p)
    if (types["stock","/soc/xiaomi_hall"] != "xiaomi-hall" ||
        states["prepared","/soc/xiaomi_hall"] != "disabled" ||
        pin["prepared",hall] != "0000006400000001" ||
        pin["prepared","/hall-lid"] != "0000006300000001") reject("Hall route")
    if (states["early",tag] != "disabled" || states["prepared",tag] != "okay")
        reject("POCO NFC admission")
    if (types["stock",motor] != "qcom,qpnp-vibrator-ldo" ||
        types["early",motor] != types["stock",motor] ||
        types["prepared",motor] != types["stock",motor] ||
        types["live",motor] != types["stock",motor] ||
        states["stock",motor] != "okay" || states["early",motor] != "okay" ||
        states["prepared",motor] != "disabled" ||
        states["live",motor] != (baseline ? "okay" : "disabled") ||
        devices[motor] != (baseline ? "platform=-" : "") ||
        pin["live",motor] != pin["prepared",motor])
        reject("POCO motor template", motor)
    if (baseline) {
        if (pin["live",hall] != "-" || devices[sleepnode] != "platform=-" || devices[ocp] != "platform=-")
            reject("unexpected baseline")
    } else if (bindings[sleepnode,"platform","uke-adsp-sleepstate"] != 1)
        reject("ADSP sleep client", sleepnode)
    if (!baseline && bindings[ocp,"platform","uke-ocp"] != 1)
        reject("OCP history driver", ocp)
    for (key in must) {
        split(key,part,SUBSEP)
        if (bindings[key] != 1 || !active(states["prepared",part[1]]))
            reject("required " part[2] " driver " part[3],part[1])
    }
    for (p in paths) {
        # POCO identity changes only the two fitted statuses in this projection.
        if (types["early",p] != types["prepared",p] ||
            pin["early",p] != pin["prepared",p] ||
            (p != motor && p != tag && states["early",p] != states["prepared",p]))
            reject("unexpected SKU transition",p)
        a = types["stock",p]
        b = types["prepared",p]
        c = types["live",p]
        result = "match"
        if (b == "" && c == "") {
            result = "removed"
            removed++
        } else if (b == "" && (p in firmware)) {
            result = "firmware only"
        } else if (p == scm && b == "qcom,scm" && c == "qcom,scm-v1.1|qcom,scm" &&
                   active(states["live",p]) && active(states["prepared",p])) {
            result = "firmware compatible"
        } else if (baseline && p == motor) {
            result = "pending on candidate"
        } else if (b == "" || b != c || states["prepared",p] != states["live",p]) {
            reject("node mismatch",p)
            result = "mismatch"
        } else if (baseline && (p == hall || p == sleepnode || p == ocp)) {
            result = "pending on candidate"
        } else if (pin["live",p] != pin["prepared",p]) {
            reject("GPIO mismatch",p)
            result = "mismatch"
        } else matched++
        if (b != "" && a == "") added++
        else if (b != "" && (a != b || states["stock",p] != states["prepared",p])) changed++
        print p, value(a), value(states["stock",p]), value(states["early",p]),
              value(b), value(states["prepared",p]), value(c), value(states["live",p]),
              value(devices[p]), result
    }
    if (failed) exit 1
    print "Checked", nodes, "live nodes", matched, "exact projections", total, "device links",
          bound, "bound links", length(owners), "bound nodes", length(must), "required bindings",
          added, "added", changed, "changed", removed, "removed" > "/dev/stderr"
    if (baseline) print "Baseline only. Tablet-mode startup, ADSP sleep client, OCP history and PMIC motor exclusion pending." > "/dev/stderr"
}

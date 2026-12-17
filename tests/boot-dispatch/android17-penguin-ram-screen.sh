#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only fallback display test for the diskless probe. No attached storage.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 3 && $2 =~ ^[a-f0-9]{64}$ && $EUID != 0 ]] || {
    echo "Usage: $0 PROBE_DIR PROBE_IMAGE_SHA RAM_BUILD" >&2;exit 2
}
probe=$(realpath -e "$1")
build=$(realpath -e "$3")
font=$build/linux/lib/fonts/font_ter16x32.c
tag=$(<"$build/tag")
[[ $tag =~ ^[a-f0-9]{16}$ && $(<"$probe/tag") == "$tag" ]]
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
(( $(df -B1 --output=avail .|tail -1)>4*1024*1024*1024 ))
cp --reflink=auto "$probe/ram-probe.img" ram.img
echo "$2  ram.img"|sha256sum --strict --quiet -c -
unpack_bootimg --boot_img ram.img --out read >header
cmp read/kernel "$build/senemos-son/Image"
# Only the pixel layout follows Uke. All addresses belong to the virt guest.
awk '/^MemAvailable:/{ok=$2>5*1024*1024}END{exit !ok}' /proc/meminfo
opts=(-cpu max -smp 2 -m 1536M -accel tcg -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio)
timeout 10 "$qemu" -machine virt,gic-version=3,dumpdtb=virt.dtb "${opts[@]}"
fdtput -t s virt.dtb / compatible xiaomi,uke qcom,sm7675 qcom,cliffs linux,dummy-virt
r=/reserved-memory
fdtput -c virt.dtb "$r"
for key in '#address-cells' '#size-cells';do fdtput -t x virt.dtb "$r" "$key" 2;done
fdtput virt.dtb "$r" ranges
for key in "#address-cells" "#size-cells";do fdtput -t x virt.dtb /chosen "$key" 2;done
fdtput virt.dtb /chosen ranges
node=$r/framebuffer@90000000
fb=/chosen/framebuffer@90000000
fdtput -c virt.dtb "$node" "$fb"
fdtput virt.dtb "$node" no-map
for p in "$node" "$fb";do fdtput -t x virt.dtb "$p" reg 0 90000000 0 2000000;done
fdtput -t s virt.dtb "$fb" compatible simple-framebuffer
fdtput -t s virt.dtb "$fb" format a8r8g8b8
fdtput -t i virt.dtb "$fb" width 3200
fdtput -t i virt.dtb "$fb" height 2136
fdtput -t i virt.dtb "$fb" stride 12800
truncate -s 1536M guest.mem
timeout -k 2 60 "$qemu" -machine virt,gic-version=3,memory-backend=guest -object memory-backend-file,id=guest,mem-path=guest.mem,share=on,size=1536M "${opts[@]}" -kernel read/kernel -dtb virt.dtb >log 2>&1
grep -aFq 'Console: switching to colour frame buffer device 200x66' log
grep -aFq 'reboot: Restarting system' log
if grep -aqE 'Kernel panic|Oops:|BUG:|QTEE_VERSION_OK' log;then exit 1;fi
memory=guest.mem
offset=$((0x90000000-0x40000000))
# Last eight complete rows, 200 cells each. One 64-byte line per 16 pixels.
od -An -v -tx4 -w64 -j$((offset + 58*32*12800)) -N$((8*32*12800)) "$memory" |
gawk -v key="UKE_RAM_$tag " '
    ARGIND==1 && $1~/^0x/ {
        for (i=1;i<=8;i+=2) {
            code=int(n/32)
            bytes=substr($i,3,2) substr($(i+1),3,2)
            glyph[code]=glyph[code] bytes
            n++
        }
        next
    }
    ARGIND==2 {
        cell=(FNR-1)%200
        if (cell>=70) next
        row=int((FNR-1)/6400)
        bits=0
        for (i=1;i<=16;i++) {
            if ($i!="ff000000" && $i!="ffaaaaaa") bad=1
            bits=bits*2+($i=="ffaaaaaa")
        }
        raster[row,cell]=raster[row,cell] sprintf("%04x",bits)
    }
    END {
        if (bad || n!=8192 || FNR!=51200) exit 1
        for (c=32;c<127;c++) table[glyph[c]]=sprintf("%c",c)
        split("START NO_TEE RESTART",result)
        for (r=0;r<8;r++) {
            line=""
            for (j=0;j<70;j++) {
                symbol=table[raster[r,j]]
                line=line (symbol=="" ? "?" : symbol)
            }
            sub(/ +$/, "", line)
            if (index(line,"UKE_RAM_")) {
                sub(/^\[ *[0-9]+\.[0-9]+\] /, "", line)
                if (line != key result[++seen]) exit 1
            }
        }
        if (seen!=3) exit 1
    }' "$font" -
echo 'PASS visible START, NO_TEE and RESTART glyphs in SimpleDRM'

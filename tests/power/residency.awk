# SPDX-License-Identifier: MIT
# Keep arithmetic exact on hosts where awk uses IEEE binary64.
function invalid() { bad=1; exit 2 }
function uint(s) {
    return s ~ /^(0|[1-9][0-9]*)$/ && s+0 <= 9007199254740991
}
BEGIN { FS=OFS="\t"; split("aosd cxsd adsp cdsp wpss", names, " ") }
FNR==1 {
    sample++
    if (NF!=6 || $1!="uke-v1" || $2 !~ /^[0-9a-f]+$/ || length($2)!=64 ||
        $3 !~ /^7[.]3[.]8-[0-9]+-unstable$/ || $4 !~ /^[0-9]+[.][0-9][0-9]$/ ||
        !uint($5) || !uint($6)) invalid()
    if (sample==1) { boot=$2; kernel=$3; start=$4; ok=$5; fail=$6 }
    else {
        if (sample!=2 || "x"$2!="x"boot || kernel!=$3 || $4<=start ||
            $5<ok || $6<fail) invalid()
        elapsed=$4-start; resumed=$5-ok; failed=$6-fail
    }
    next
}
{
    cpu=($1 ~ /^cpu[0-7][.][0-9]+[.][A-Za-z0-9_-]+$/)
    if (NF!=3 || (!cpu && $1 !~ /^(aosd|cxsd|adsp|cdsp|wpss)$/)) invalid()
    if (cpu) {
        split($1,fields,"[.]")
        if (state[sample,fields[1],fields[2]]++) invalid()
        seen[sample,fields[1]]=1
    }
    if (found[sample,$1]++) invalid()
    if (!(uint($2) && uint($3)) && (cpu || $2!="-" || $3!="-")) invalid()
    if (sample==1) {
        order[++n]=$1; count[$1]=$2; duration[$1]=$3
    } else {
        if (!found[1,$1]) invalid()
        m++
        if ($2=="-" || count[$1]=="-") {
            result[$1]="unavailable"
        } else {
            if ($2<count[$1] || $3<duration[$1]) invalid()
            dc=$2-count[$1]; dt=$3-duration[$1]
            result[$1]=sprintf("%.0f\t%.0f\t%s",dc,dt,cpu?"us":"ticks")
        }
    }
}
END {
    if (bad || sample!=2 || !n || n!=m) exit 2
    for (i=0;i<8;i++) if (!seen[2,"cpu" i]) exit 2
    for (i in names) if (!found[2,names[i]]) exit 2
    printf "elapsed_s\t%.2f\tresumed\t%d\tfailed\t%d\n",elapsed,resumed,failed
    for (i=1;i<=n;i++) print order[i],result[order[i]]
    if (failed || (mode=="suspend" && !resumed)) exit 1
}

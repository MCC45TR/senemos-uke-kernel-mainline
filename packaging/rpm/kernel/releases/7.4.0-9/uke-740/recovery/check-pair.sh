#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Inspect an already verified kernel and the Android v4 carrier produced with it.
set -euo pipefail
export LC_ALL=C
[[ $# == 2 && -f $1 && -f $2 && ! -L $1 && ! -L $2 ]]
(( $(stat -c%s "$1") <= 96*1024*1024-4096 && $(stat -c%s "$2") <= 100*1024*1024 ))
grep -aFq 'Uke: verified recovery ramdisk, skipping embedded root' "$1"
size=$(od -An -j12 -N4 -tu4 -- "$2" | xargs)
[[ $size =~ ^[0-9]+$ ]]
(( size >= 4 && size <= 100*1024*1024-4096 ))
(( $(stat -c%s "$2") == ((size+4095)/4096+1)*4096 ))
# The production packer emits a zeroed header except for the magic, sizes and layout.
perl -e '
  my $n = shift;
  my $hdr = "ANDROID!" . pack("V9", 0, $n, 0, 1584, 0, 0, 0, 0, 4);
  $hdr .= "\0" x (4096 - length($hdr));
  my $bytes; read(STDIN, $bytes, 4096) == 4096 && $hdr eq $bytes or die "Invalid v4 header\n";
  seek(STDIN, 4096+$n, 0) or die;
  local $/;
  die "Nonzero padding\n" if <STDIN> =~ /[^\x00]/;
' "$size" < "$2"
prefix() { dd if="$2" bs=4096 skip=1 count="${1}B" status=none; }
prefix "$size" "$2" | zstd -tq
sum=$(prefix "$size" "$2"|sha256sum|cut -c1-64)
perl -0777 -e '
  my $size = shift;
  my $hash = shift;
  my $record = "UKE-RECOVERY-V1\0" . pack("V", $size) . pack("H*", $hash);
  my $image = scalar <>;
  my $offset = index($image,$record);
  die "Missing or ambiguous recovery pair\n" if $offset < 0 || index($image, $record, $offset+1) >= 0;
' "$size" "$sum" "$1"
printf 'Verified Recovery v1, %s bytes, %s\n' "$size" "$sum"


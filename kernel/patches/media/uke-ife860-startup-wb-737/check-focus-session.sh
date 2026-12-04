#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 ]]
tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
driver=$tree/drivers/media/i2c/uke-cn3927v.c
core=$tree/drivers/media/v4l2-core/v4l2-ctrls-core.c
sed -n '/^enum cn3927v_focus_control {$/,/^};$/p;
        /^struct cn3927v_session {$/,/^};$/p;
        /^static int cn3927v_try_ctrl(/,/^}/p;
        /^static struct cn3927v_session \*cn3927v_find_session(/,/^}/p;
        /^static int cn3927v_set_ctrl_fh(/,/^}/p;
        /^static int cn3927v_set_ctrl(/,/^}/p;
        /^static int cn3927v_open(/,/^}/p;
        /^static int cn3927v_close(/,/^}/p' "$driver" > "$work/actual-focus-session.inc"
sed -n '/^int try_or_set_cluster(/,/^}/p' "$core" > "$work/actual-cluster.c"
grep -Fq 'if (fh && master->ops && master->ops->s_ctrl_fh)' "$work/actual-cluster.c"
grep -Fq 'ret = master->ops->s_ctrl_fh(master, fh);' "$work/actual-cluster.c"
grep -Fq 'ret = call_op(master, s_ctrl);' "$work/actual-cluster.c"
"${UKE_TEST_CC:-gcc}" -std=gnu11 -Wall -Wextra -Werror -O1 \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$work" \
    "$assets/check-focus-session.c" -o "$work/check"
"$work/check"

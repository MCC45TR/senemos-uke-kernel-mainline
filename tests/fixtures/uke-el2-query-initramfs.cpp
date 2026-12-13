// SPDX-License-Identifier: MIT
#define UKE_EL2_QUERY_INITRAMFS
#define main initramfs_main
#include "../../boot/initramfs/uke-el2-entry-init.cpp"
#undef main

int main(int argc, char **argv)
{
    if (argc != 2)
        return 64;
    report_query(stdout, argv[1]);
}

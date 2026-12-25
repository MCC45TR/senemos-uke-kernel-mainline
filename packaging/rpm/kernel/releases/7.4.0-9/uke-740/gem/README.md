# Linux 7.4 MSM GEM integration

Run `integrate-740.sh PATH/uke-740 RELEASE` after staging the IO layer.
The wrapper uses the kernel's original msm_gem.h and checks the two driver
sources before application and after restoration. Imported GEM objects use
the DMA-BUF exporter's mmap method and SG table. Native buffers retain the
Uke page allocation, retry, folio and scanout paths.

Use `check.sh TREE` with a patched kernel tree for host-only regression tests.

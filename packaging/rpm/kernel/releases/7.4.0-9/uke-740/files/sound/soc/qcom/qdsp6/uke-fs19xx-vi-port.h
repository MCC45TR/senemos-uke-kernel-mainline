/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_FS19XX_VI_PORT_H
#define UKE_FS19XX_VI_PORT_H

#include <linux/dma-mapping.h>
#include <linux/soc/qcom/apr.h>

#include "uke-fs19xx-vi-read.h"

struct uke_vi_port;

struct uke_vi_port *uke_vi_port_open(gpr_device_t *gdev, struct device *dev);
/* A single 4 KiB buffer in the fitted Q6APM frontend's DMA domain. The
 * caller keeps the allocation pinned until close returns success.
 */
int uke_vi_port_map(struct uke_vi_port *vi, dma_addr_t address);
int uke_vi_port_register_format(struct uke_vi_port *vi);
/* Start only the private subgraph after mapping and format registration. */
int uke_vi_port_start(struct uke_vi_port *vi);
/* Return the PCM frame count and the layout associated with that completion. */
int uke_vi_port_read(struct uke_vi_port *vi, enum uke_vi_pcm_layout *layout);
/* Report whether the private CLOSE was confirmed, including on an error
 * when UNMAP subsequently fails or its handle was never established.
 */
int uke_vi_port_close(struct uke_vi_port *vi, bool *graph_closed);
void uke_vi_port_detach(struct uke_vi_port *vi);

#endif

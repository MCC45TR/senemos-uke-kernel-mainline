/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_PHY_UKE_DP_H
#define _LINUX_PHY_UKE_DP_H

#include <linux/of.h>
#include <linux/of_graph.h>

/*
 * Uke ships with a 5.4 Gbit/s ceiling. An HBR3 trial DT must provide
 * both the 8.1 Gbit/s endpoint and the matching 810 MHz link OPP.
 */
static inline bool uke_dp_hbr3_available(void)
{
	struct device_node *dp, *endpoint, *opps;
	u64 rate;
	int count;
	bool allowed = false;

	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return false;

	dp = of_find_compatible_node(NULL, NULL, "qcom,sm7675-dp");
	if (!dp)
		return false;
	if (!of_device_is_available(dp))
		goto put_dp;

	endpoint = of_graph_get_endpoint_by_regs(dp, 1, 0);
	if (!endpoint)
		goto put_dp;
	count = of_property_count_u64_elems(endpoint, "link-frequencies");
	if (of_device_is_available(endpoint) && count > 0 &&
	    !of_property_read_u64_index(endpoint, "link-frequencies",
					count - 1, &rate))
		allowed = rate == 8100000000ULL;
	of_node_put(endpoint);
	if (!allowed)
		goto put_dp;

	allowed = false;
	opps = of_parse_phandle(dp, "operating-points-v2", 0);
	if (!opps)
		goto put_dp;
	if (of_device_is_available(opps)) {
		for_each_available_child_of_node_scoped(opps, opp) {
			if (!of_property_read_u64(opp, "opp-hz", &rate) &&
			    rate == 810000000) {
				allowed = true;
				break;
			}
		}
	}
	of_node_put(opps);
put_dp:
	of_node_put(dp);
	return allowed;
}

#endif

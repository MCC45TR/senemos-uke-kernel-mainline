/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_PANEL_POLICY_H
#define UKE_PANEL_POLICY_H

enum uke_panel_state {
	UKE_DESKTOP,
	UKE_WITHDRAWN,
	UKE_OFFERED,
	UKE_RETURNING,
};

static inline int uke_panel_transition(enum uke_panel_state from,
				       enum uke_panel_state to, bool dp,
				       bool attached, bool forced)
{
	switch (to) {
	case UKE_WITHDRAWN:
		if (from != UKE_DESKTOP || forced || !attached)
			return -EBUSY;
		return dp ? 0 : -ENOLINK;
	case UKE_OFFERED:
		if (from != UKE_WITHDRAWN || !forced)
			return -EINVAL;
		if (!dp)
			return -ENOLINK;
		return attached ? -EAGAIN : 0;
	case UKE_RETURNING:
		return from == UKE_OFFERED ? 0 : -EINVAL;
	case UKE_DESKTOP:
		return from == UKE_RETURNING || from == UKE_WITHDRAWN ? 0 : -EINVAL;
	}
	return -EINVAL;
}
#endif

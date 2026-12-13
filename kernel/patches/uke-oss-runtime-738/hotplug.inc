// SPDX-License-Identifier: GPL-2.0-only
static int uke_memlat_online(unsigned, struct hlist_node *);
static bool hotplug;
static bool cancel_delayed_work_sync(struct delayed_work *w)
{
    assert(w == &p.work && !p.lock.held && !cpu_lock);
    if (hotplug) {
        assert(!p.cpu[1].event[0]);
        assert(!uke_memlat_online(1, &p.hp_node));
        hotplug = false;
    }
    cancelled++;
    return true;
}

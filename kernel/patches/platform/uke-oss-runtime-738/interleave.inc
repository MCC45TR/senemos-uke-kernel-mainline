// SPDX-License-Identifier: GPL-2.0-only
    for (unsigned int mask = 0; mask < 4; mask++) {
        reset();
        assert(!uke_memlat_online(0, &p.hp_node));
        p.vote[0] = 600000;
        p.vote[1] = 806400;
        fail_mask = mask;
        hotplug = true;
        assert(uke_memlat_suspend(&dev) == (mask ? -EIO : 0));
        assert(!hotplug && created == 8 && p.suspended == !mask);
        for (unsigned int i = 0; i < 8; i++)
            assert(events[i].alive && events[i].disabled == !mask);
        if (!mask)
            assert(!uke_memlat_resume(&dev));
        assert(queued == 1 && !p.suspended);
        fail_mask = 0;
        uke_memlat_sample(&p.work.work);
        for (unsigned int i = 0; i < 8; i++)
            assert(!events[i].disabled && events[i].reads == 1);
        uke_memlat_stop(&p);
        assert(created == released && destroyed == 1);
    }
    puts("MEMLAT hotplug during work cancellation: 4 cases passed");

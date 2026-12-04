// SPDX-License-Identifier: GPL-2.0-only
// GDK_BACKEND=wayland gjs -m motion-workload.js /path/to/draw-count
// Run as an ordinary client in the measured Wayland session. The receipt
// reports completed client draws for liveness. DRM delivery is measured separately.
import Gtk from 'gi://Gtk?version=4.0';
import GLib from 'gi://GLib';

const receipt = ARGV[0];
const app = new Gtk.Application({application_id: 'org.example.UkeCadenceExercise'});

app.connect('activate', () => {
    const window = new Gtk.ApplicationWindow({
        application: app,
        title: 'Cadence exercise',
        default_width: 680,
        default_height: 430,
    });
    const drawing = new Gtk.DrawingArea();
    let phase = 0;
    let draws = 0;

    drawing.set_draw_func((_area, cairo, width, height) => {
        cairo.setSourceRGB(0.14, 0.20, 0.29);
        cairo.paint();
        cairo.setSourceRGB(0.28, 0.72, 0.93);
        cairo.rectangle(phase * (width - 110), height / 3, 110, height / 3);
        cairo.fill();
        draws++;
        if (draws === 4 || draws % 32 === 0)
            GLib.file_set_contents(receipt, String(draws) + '\n');
    });
    drawing.add_tick_callback((area, clock) => {
        const fraction = (clock.get_frame_time() % 1600000) / 800000;
        phase = fraction <= 1 ? fraction : 2 - fraction;
        area.queue_draw();
        return GLib.SOURCE_CONTINUE;
    });

    window.set_child(drawing);
    window.present();
});
app.run([]);

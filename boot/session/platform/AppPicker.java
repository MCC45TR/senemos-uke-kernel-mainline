// SPDX-License-Identifier: MIT
package org.senemos.session;

import android.app.Activity;
import android.content.pm.LauncherActivityInfo;
import android.content.pm.LauncherApps;
import android.os.Bundle;
import android.os.Handler;
import android.os.Process;
import android.view.Display;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.ListView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// Internal SystemUI activity on its own private display. A remote Binder
// proxy cannot stand in for the in-process ticket of this launch.
public final class AppPicker extends Activity {
    abstract static class Ticket extends HostedSession.PickerTicket {
        final Handler worker;
        Ticket(Handler worker) { this.worker = worker; }
        abstract boolean active(boolean focused);
        abstract void launch(HostedSession.Choice selection);
    }

    private record Entry(HostedSession.Choice choice, String label) {}

    private Ticket ticket;
    private ListView list;
    private final ExecutorService loader = Executors.newSingleThreadExecutor();
    private volatile int revision;

    private boolean attached() {
        Display target = getDisplay();
        return ticket != null && target != null && target.isValid() &&
                ticket.display > Display.DEFAULT_DISPLAY && ticket.display == target.getDisplayId() &&
                (target.getFlags() & (Display.FLAG_PRIVATE | Display.FLAG_SECURE)) == Display.FLAG_PRIVATE;
    }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        Bundle extras = getIntent().getExtras();
        if (extras != null && extras.getBinder(HostedSession.EXTRA_TICKET) instanceof Ticket local)
            ticket = local;
        if (!attached()) {
            finish();
            return;
        }
        list = new ListView(this);
        list.setFilterTouchesWhenObscured(true);
        list.setSaveEnabled(false);
        setContentView(list);
    }

    @Override protected void onStart() {
        super.onStart();
        if (!attached()) {
            finish();
            return;
        }
        refresh();
    }

    @Override protected void onStop() {
        ++revision;
        if (list != null) {
            list.setOnItemClickListener(null);
            list.setAdapter(null);
        }
        super.onStop();
    }

    @Override protected void onDestroy() {
        ++revision;
        loader.shutdownNow();
        super.onDestroy();
    }

    private boolean showing(int current) {
        return current == revision && !isFinishing() && !isDestroyed() && attached();
    }

    private void refresh() {
        int current = ++revision;
        LauncherApps launcher = getSystemService(LauncherApps.class);
        if (launcher == null || !ticket.worker.post(() -> {
            if (current != revision || !ticket.active(false)) return;
            runOnUiThread(() -> {
                if (showing(current)) loader.execute(() -> load(launcher, current));
            });
        })) finish();
    }

    // Package and label lookups can block. Keep both UI and display handlers free.
    private void load(LauncherApps launcher, int current) {
        List<Entry> entries = new ArrayList<>();
        try {
            if (current != revision || ticket.display <= 0) return;
            for (LauncherActivityInfo app : launcher.getActivityList(null, Process.myUserHandle())) {
                if (revision != current || ticket.display <= 0) return;
                HostedSession.Choice choice = HostedSession.Choice.from(app);
                if (choice == null) continue;
                String label = app.getLabel().toString().replace('\n', ' ').replace('\r', ' ');
                entries.add(new Entry(choice, label));
            }
            entries.sort(Comparator.comparing(Entry::label, String.CASE_INSENSITIVE_ORDER)
                    .thenComparing(entry -> entry.choice.name()));
        } catch (RuntimeException e) {
            runOnUiThread(() -> { if (showing(current)) finish(); });
            return;
        }
        if (!ticket.worker.post(() -> {
            if (current != revision || !ticket.active(false)) return;
            runOnUiThread(() -> {
                if (!showing(current)) return;
                list.setAdapter(new Apps(entries));
                list.setOnItemClickListener((parent, view, position, id) -> {
                    if (!attached() || !hasWindowFocus() || current != revision || !list.isEnabled()) return;
                    list.setEnabled(false);
                    Entry selected = entries.get(position);
                    if (!ticket.worker.post(() -> choose(launcher, selected, current))) finish();
                });
                list.setEnabled(true);
            });
        })) runOnUiThread(() -> { if (showing(current)) finish(); });
    }

    private void choose(LauncherApps launcher, Entry selected, int current) {
        boolean accepted = false;
        try {
            if (current != revision || !ticket.active(true) || selected.choice.resolve(launcher) == null ||
                    current != revision || !ticket.active(true)) return;
            ticket.launch(selected.choice);
            accepted = true;
        } catch (RuntimeException ignored) {
            // Package and profile state may change while the picker is open.
        } finally {
            boolean reload = !accepted;
            runOnUiThread(() -> {
                if (!showing(current)) return;
                if (reload) refresh();
                else list.setEnabled(true);
            });
        }
    }

    private final class Apps extends BaseAdapter {
        final List<Entry> entries;
        Apps(List<Entry> entries) { this.entries = entries; }
        @Override public int getCount() { return entries.size(); }
        @Override public Entry getItem(int i) { return entries.get(i); }
        @Override public long getItemId(int i) { return i; }
        @Override public View getView(int i, View reuse, ViewGroup parent) {
            View row = reuse != null ? reuse : getLayoutInflater().inflate(
                    android.R.layout.simple_list_item_2, parent, false);
            TextView title = row.findViewById(android.R.id.text1);
            title.setSingleLine(true);
            title.setText(getItem(i).label);
            TextView subtitle = row.findViewById(android.R.id.text2);
            subtitle.setSingleLine(true);
            subtitle.setText(getItem(i).choice.name().getPackageName());
            return row;
        }
    }
}

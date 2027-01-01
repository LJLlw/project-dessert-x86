package org.dessert86.updater;

import android.app.Activity;
import android.content.Intent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;

import org.dessert86.updater.ui.M3;
import org.dessert86.updater.ui.M3Theme;

import java.util.ArrayList;
import java.util.List;

/** The third page of the home: the everyday settings, and at its lower end the way to the developer settings (DeveloperActivity). */
final class SettingsPage {
    private final Activity a;
    private final LinearLayout options;
    private BootOptions laptop;

    SettingsPage(Activity a, LinearLayout view, boolean wide) {
        this.a = a;
        options = column();
        List<View> left = new ArrayList<>();
        // Card 1: Automated Checks
        LinearLayout schedCard = card(a.getString(R.string.settings_automatic_checks), a.getString(R.string.settings_background_updates));
        schedCard.addView(checkTile(a.getString(R.string.settings_check_at_boot), Prefs.CHECK_BOOT, true,
                a.getString(R.string.settings_check_at_boot_help)));
        schedCard.addView(checkTile(a.getString(R.string.settings_check_daily), Prefs.CHECK_DAILY, true,
                a.getString(R.string.settings_check_daily_help)));
        schedCard.addView(M3.divider(a));
        schedCard.addView(checkTile(a.getString(R.string.settings_google_watch), Prefs.GOOGLE_WATCH, true,
                a.getString(R.string.settings_google_watch_help)));
        left.add(schedCard);

        // Card: automatic error reports (AutoReport)
        LinearLayout errCard = card(a.getString(R.string.settings_error_reports), a.getString(R.string.settings_automatic_error_reports));
        final TextView sent = M3.bodySmall(a, AutoReport.historyText(a));
        sent.setTextIsSelectable(true);
        errCard.addView(M3.switchTile(a, a.getString(R.string.settings_send_error_reports), Boolean.TRUE.equals(Prefs.autoReports(a)),
                a.getString(R.string.settings_send_error_reports_help), (sw, on) -> {
                    if (!on) { AutoReport.disable(a); return; }
                    new Thread(() -> {
                        try {
                            AutoReport.enable(a);
                        } catch (Exception e) {
                            a.runOnUiThread(() -> { sw.setChecked(false); sent.setText(a.getString(R.string.settings_could_not_turn_on, e.getMessage())); });
                        }
                    }).start();
                }, null, null));
        errCard.addView(M3.divider(a));
        TextView sentTitle = M3.titleSmall(a, a.getString(R.string.settings_sent_reports));
        sentTitle.setPadding(0, M3.dp(a, 8), 0, M3.dp(a, 4));
        errCard.addView(sentTitle);
        errCard.addView(sent);
        left.add(errCard);

        // Card 2: Storage Maintenance
        LinearLayout storageCard = card(a.getString(R.string.settings_storage), a.getString(R.string.settings_disk_maintenance));
        storageCard.addView(checkTile(a.getString(R.string.settings_prune_logs), Prefs.PRUNE_LOGS, false,
                a.getString(R.string.settings_prune_logs_help)));
        final TextView cacheMsg = M3.bodySmall(a, a.getString(R.string.settings_clear_caches_help));
        cacheMsg.setPadding(0, M3.dp(a, 8), 0, 0);
        cacheMsg.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        ViewGroup cacheRow = M3.buttonRow(a);
        cacheRow.setPadding(0, M3.dp(a, 12), 0, 0);
        cacheRow.addView(M3.outlinedButton(a, a.getString(R.string.settings_clear_app_caches), v -> clearCaches(v, cacheMsg)));
        storageCard.addView(cacheRow);
        storageCard.addView(cacheMsg);
        left.add(storageCard);

        // Card: Google builds (the Android system image, super.img), from Google's own download
        LinearLayout featCard = card(a.getString(R.string.settings_google_builds), a.getString(R.string.settings_google_system_image));
        featCard.addView(checkTile(a.getString(R.string.settings_download_google_builds), Prefs.EXP_GOOGLE, Prefs.GOOGLE_DIRECT_DEFAULT,
                a.getString(R.string.settings_download_google_builds_help)));
        left.add(featCard);

        // Card: Appearance (Project Dessert's colors, or the system's wallpaper colors)
        LinearLayout lookCard = card(a.getString(R.string.settings_appearance), a.getString(R.string.settings_colors));
        lookCard.addView(checkTile(a.getString(R.string.settings_use_system_colors), M3Theme.SYSTEM_COLORS, false,
                a.getString(R.string.settings_use_system_colors_help)));
        left.add(lookCard);

        // Card: where the app appears (launcher icon / Google's Settings entry)
        LinearLayout appCard = card(a.getString(R.string.settings_app_access), a.getString(R.string.settings_where_toolbox_appears));
        final boolean entry = Launcher.settingsEntry(a);
        final boolean[] quiet = {false};   // true while the switch is set to the real state (not a user's tap)
        final Switch[] hideSw = new Switch[1];
        final TextView[] hideMsg = new TextView[1];
        final LinearLayout hideTile = M3.switchTile(a, a.getString(R.string.settings_hide_from_app_list), Launcher.hidden(a), entry
                ? a.getString(R.string.settings_hide_from_app_list_help_available)
                : a.getString(R.string.settings_hide_from_app_list_help_unavailable),
                (sw, on) -> {
                    if (quiet[0]) return;
                    View tile = (View) sw.getParent();
                    M3.setTileEnabled(tile, false);
                    new Thread(() -> {
                        String m = Launcher.setHidden(a, on);
                        a.runOnUiThread(() -> {
                            hideMsg[0].setText(m);
                            quiet[0] = true;
                            hideSw[0].setChecked(Launcher.hidden(a));
                            quiet[0] = false;
                            M3.setTileEnabled(tile, Launcher.settingsEntry(a) || Launcher.hidden(a));
                        });
                    }).start();
                }, hideSw, hideMsg);
        M3.setTileEnabled(hideTile, entry || Launcher.hidden(a));
        appCard.addView(hideTile);
        left.add(appCard);

        LinearLayout first = column();
        for (View v : left) first.addView(v, below(16));
        LinearLayout dev = card(a.getString(R.string.settings_development), a.getString(R.string.settings_developer_settings));
        TextView about = M3.body(a, a.getString(R.string.settings_developer_settings_about));
        about.setPadding(0, 0, 0, M3.dp(a, 12));
        dev.addView(about);
        ViewGroup row = M3.buttonRow(a);
        row.addView(M3.tonalButton(a, a.getString(R.string.settings_developer_settings), v -> a.startActivity(new Intent(a, DeveloperActivity.class))));
        dev.addView(row);

        if (wide) {
            first.addView(dev, below(16));
            LinearLayout cols = new LinearLayout(a);
            cols.setBaselineAligned(false);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            lp.setMarginEnd(M3.dp(a, 24));
            cols.addView(first, lp);
            cols.addView(options, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
            view.addView(cols);
        } else {
            view.addView(first);
            view.addView(options);
            view.addView(dev, below(0));
        }

        TextView credit = M3.bodySmall(a, a.getString(R.string.settings_created_by));
        credit.setGravity(android.view.Gravity.CENTER_HORIZONTAL);
        credit.setPadding(0, M3.dp(a, 24), 0, 0);
        view.addView(credit, below(0));
    }

    /** The page is on the screen (again): the laptop's options are read the first time, and again after the developer page may have changed them. */
    void shown() {
        if (laptop == null) {
            laptop = new BootOptions(a, false);
            options.addView(laptop.card, below(16));
        } else laptop.reload();
    }

    private LinearLayout column() {
        LinearLayout l = new LinearLayout(a);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    private LinearLayout.LayoutParams below(int dp) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = M3.dp(a, dp);
        return lp;
    }

    private LinearLayout card(String label, String title) {
        LinearLayout card = M3.card(a, 24);
        card.addView(M3.eyebrow(a, label));
        TextView t = M3.titleLarge(a, title);
        t.setPadding(0, M3.dp(a, 4), 0, M3.dp(a, 8));
        card.addView(t);
        return card;
    }

    private void clearCaches(final View button, final TextView msg) {
        button.setEnabled(false);
        msg.setTextColor(M3Theme.onSurfaceVariant(a));
        msg.setText(a.getString(R.string.settings_clearing));
        new Thread(() -> {
            String text;
            boolean ok = false;
            try {
                Root.Result r = Root.call(a, "clear-cache", null, null);
                ok = r.ok;
                String mb = r.body.trim();
                text = !ok ? a.getString(R.string.settings_not_cleared, mb) : mb.matches("[1-9][0-9]*") ? a.getString(R.string.settings_mb_freed, mb) : a.getString(R.string.settings_nothing_to_clear);
            } catch (Exception e) {
                text = a.getString(R.string.settings_not_cleared, e.getMessage());
            }
            final String shown = text;
            final boolean good = ok;
            a.runOnUiThread(() -> {
                button.setEnabled(true);
                msg.setText(shown);
                msg.setTextColor(good ? M3Theme.success(a) : M3Theme.error(a));
            });
        }, "clear-cache").start();
    }

    private View checkTile(String label, final String key, boolean def, String help) {
        return M3.switchTile(a, label, Prefs.get(a).getBoolean(key, def), help, (sw, on) -> {
            Prefs.get(a).edit().putBoolean(key, on).apply();
            if (key.equals(Prefs.CHECK_BOOT) || key.equals(Prefs.CHECK_DAILY)) CheckJob.schedule(a, false);
            if (key.equals(M3Theme.SYSTEM_COLORS)) a.recreate();   // in the new colors
        }, null, null);
    }
}

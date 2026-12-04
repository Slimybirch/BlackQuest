package com.slimybirch.blackquest.ondevice;

import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.os.Build;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

// the launcher's Update: the newer release's apk downloaded to the app's cache, then handed to PackageInstaller,
// which asks the player to confirm. it installs over this one (settings, saves and hd textures stay) and the next
// launch builds the game again, the apk having changed. the release's apk is signed with the same key, or android
// refuses it and says so
final class Updater {
    static final String ACTION = "com.slimybirch.blackquest.UPDATE_STATUS";
    static volatile boolean busy;
    static volatile String status = "";
    static volatile int done, total;  // kB, for the progress bar

    private static final String PREFS = "launcher", RESTART = "restart_after_update";

    private Updater() {}

    // UpdatedReceiver: whether this replacement was the launcher's update (the mark, taken once). dev_restart in the
    // app's files folder stands in for it, for an adb install's test of the restart
    static boolean takeRestart(Context c) {
        boolean mark = c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(RESTART, false);
        if (mark) c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(RESTART, false).commit();
        File dev = new File(c.getExternalFilesDir(null), "dev_restart");
        if (dev.delete()) mark = true;
        return mark;
    }

    static void start(Context context, String url, String tag) {
        if (busy) return;
        busy = true;
        Context app = context.getApplicationContext();
        status = "Downloading " + tag + "...";
        done = total = 0;
        new Thread(() -> {
            File apk = new File(app.getCacheDir(), "update.apk");
            try {
                download(url, apk);
                status = "Installing " + tag + " (confirm on the next screen)...";
                // the mark for UpdatedReceiver: once the new apk is in, the game is built again and started
                app.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(RESTART, true).commit();
                install(app, apk);
            } catch (Exception e) {
                status = "Update failed: " + e.getMessage();
                busy = false;
            }
        }, "Update").start();
    }

    // the installer's answer, from BuildActivity's receiver (installed, android stops the app first: this is a failure's)
    static void finished(Context c, boolean installed, String message) {
        status = message;
        // not put in: no restart mark left over for a later install
        if (!installed) c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(RESTART, false).apply();
        busy = false;
    }

    private static void download(String url, File to) throws Exception {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setRequestProperty("User-Agent", "BlackQuest");
        try {
            if (c.getResponseCode() != 200) throw new Exception("GitHub answered " + c.getResponseCode());
            total = (int) (c.getContentLengthLong() / 1024);
            try (InputStream in = c.getInputStream(); OutputStream out = new FileOutputStream(to)) {
                byte[] buf = new byte[1 << 16];
                long n = 0;
                for (int r; (r = in.read(buf)) > 0;) {
                    if (Job.stopRequested) throw new Exception("stopped");
                    out.write(buf, 0, r);
                    n += r;
                    done = (int) (n / 1024);
                }
            }
        } finally {
            c.disconnect();
        }
    }

    private static void install(Context app, File apk) throws Exception {
        PackageInstaller pi = app.getPackageManager().getPackageInstaller();
        PackageInstaller.SessionParams p = new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
        p.setAppPackageName(app.getPackageName());
        int id = pi.createSession(p);
        try (PackageInstaller.Session s = pi.openSession(id)) {
            try (InputStream in = new FileInputStream(apk); OutputStream out = s.openWrite("base.apk", 0, apk.length())) {
                byte[] buf = new byte[1 << 16];
                for (int r; (r = in.read(buf)) > 0;) out.write(buf, 0, r);
                s.fsync(out);
            }
            // mutable: the installer fills in its status and the confirm screen's intent
            int flags = PendingIntent.FLAG_UPDATE_CURRENT | (Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0);
            PendingIntent pend = PendingIntent.getBroadcast(app, id, new Intent(ACTION).setPackage(app.getPackageName()), flags);
            s.commit(pend.getIntentSender());
        }
    }
}

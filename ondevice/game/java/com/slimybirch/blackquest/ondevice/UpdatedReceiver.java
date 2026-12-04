package com.slimybirch.blackquest.ondevice;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

// after the launcher's Update has put the new apk in (android's MY_PACKAGE_REPLACED, this app's own replacement): the
// game built again and started, as if the player had opened it (user 2026-12-04: the game restarting by itself after an
// update). The rebuild starts here, in the foreground service (allowed from this broadcast), and the launcher is
// brought up, which counts down and starts the game when it's built. Where the headset won't let an app open a screen
// by itself the build still runs, and opening the app (or the build's notification) goes on to the countdown. Only
// after an update the launcher started (Updater's mark): an adb install opens nothing
public class UpdatedReceiver extends BroadcastReceiver {
    // the build started here: the launcher counts down to the game when it's done, however it was opened
    static volatile boolean playWhenBuilt;

    @Override
    public void onReceive(Context c, Intent i) {
        if (!Intent.ACTION_MY_PACKAGE_REPLACED.equals(i.getAction()) || !Updater.takeRestart(c)) return;
        playWhenBuilt = true;
        if (!BuildService.running && Places.hasAccess()) {
            try {
                c.startForegroundService(new Intent(c, BuildService.class)
                        .putExtra(BuildService.EXTRA_GAME, true)
                        .putExtra(BuildService.EXTRA_HD, HdJob.findPack(c) != null));
                BuildService.running = true;
            } catch (RuntimeException ignored) {
                // not allowed now: the launcher starts the build when it's opened
            }
        }
        try {
            c.startActivity(new Intent(c, BuildActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (RuntimeException ignored) {
            // the headset keeps the app from opening by itself: the build's notification opens it
        }
    }
}

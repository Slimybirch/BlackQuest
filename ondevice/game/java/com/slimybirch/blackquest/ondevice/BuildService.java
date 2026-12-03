package com.slimybirch.blackquest.ondevice;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.os.PowerManager;

import java.util.ArrayList;
import java.util.List;

// the game's build and the hd conversion run here, in the foreground with the cpu kept awake: taking the headset off
// or closing the panel doesn't stop them
public class BuildService extends Service {
    static final String EXTRA_GAME = "game", EXTRA_CLEAN = "clean", EXTRA_HD = "hd", EXTRA_JOBS = "jobs";
    private static final String CHANNEL = "build";

    static volatile boolean running;
    // the service's own guard: the screen sets running as it asks for a start, before onStartCommand sees it
    private static volatile boolean busy;
    static volatile boolean gameOk;  // the last game build's result, for the screen to start the game after it

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Building", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, BuildActivity.class),
                PendingIntent.FLAG_IMMUTABLE);
        Notification n = new Notification.Builder(this, CHANNEL)
                .setContentTitle("BlackQuest")
                .setContentText("Building the game on the headset")
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentIntent(open)
                .setOngoing(true)
                .build();
        startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        if (intent == null || busy) return START_NOT_STICKY;

        List<Job> jobs = new ArrayList<>();
        boolean game = intent.getBooleanExtra(EXTRA_GAME, false);
        if (game) jobs.add(new GameBuilder(getApplicationContext(), intent.getBooleanExtra(EXTRA_CLEAN, false),
                intent.getIntExtra(EXTRA_JOBS, 0)));
        if (intent.getBooleanExtra(EXTRA_HD, false)) jobs.add(new HdJob(getApplicationContext()));
        running = busy = true;
        Job.stopRequested = false;
        Job.clearTail();
        new Thread(() -> {
            PowerManager pm = getSystemService(PowerManager.class);
            PowerManager.WakeLock wl = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "blackquest:build");
            wl.acquire(3 * 60 * 60 * 1000L);
            try {
                for (Job j : jobs) {
                    if (Job.stopRequested) break;
                    j.run();
                    if (j instanceof GameBuilder) {
                        gameOk = j.ok;
                        // no point converting textures for a game that didn't build: the player sees the failure
                        if (!j.ok) break;
                    }
                }
            } finally {
                if (wl.isHeld()) wl.release();
                running = busy = false;
                stopForeground(STOP_FOREGROUND_REMOVE);
                stopSelf();
            }
        }, "build").start();
        return START_NOT_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}

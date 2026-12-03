package com.slimybirch.blackquest.compiletest;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.IBinder;
import android.os.PowerManager;

// the test runs here, in the foreground with a partial wake lock: the headset idling or the panel closing don't stop it
public class CompileService extends Service {
    static final String EXTRA_CLEAN = "clean", EXTRA_DEBUG = "debug", EXTRA_IGNORE = "ignore", EXTRA_JOBS = "jobs";
    private static final String CHANNEL = "compile";

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Compile test", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class),
                PendingIntent.FLAG_IMMUTABLE);
        Notification n = new Notification.Builder(this, CHANNEL)
                .setContentTitle("BlackQuest Compile Test")
                .setContentText("Compiling the game's code on the headset")
                .setSmallIcon(android.R.drawable.stat_sys_download)
                .setContentIntent(open)
                .setOngoing(true)
                .build();
        startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC);
        if (intent == null || Pipeline.running) return START_NOT_STICKY;

        Pipeline p = new Pipeline(getApplicationContext(), intent.getBooleanExtra(EXTRA_CLEAN, false),
                intent.getBooleanExtra(EXTRA_DEBUG, true), intent.getBooleanExtra(EXTRA_IGNORE, false),
                intent.getIntExtra(EXTRA_JOBS, 0));
        Pipeline.running = true;
        new Thread(() -> {
            PowerManager pm = getSystemService(PowerManager.class);
            PowerManager.WakeLock wl = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "blackquest:compiletest");
            wl.acquire(6 * 60 * 60 * 1000L);
            try {
                p.run();
            } finally {
                if (wl.isHeld()) wl.release();
                stopForeground(STOP_FOREGROUND_REMOVE);
                stopSelf();
            }
        }, "pipeline").start();
        return START_NOT_STICKY;
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}

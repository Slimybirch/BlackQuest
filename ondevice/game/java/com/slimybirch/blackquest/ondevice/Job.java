package com.slimybirch.blackquest.ondevice;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.PowerManager;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.IOException;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicLong;

// one piece of work run by BuildService (the game's build, the hd conversion): its log file, the status and log tail
// the build screen polls, and a monitor of free memory and thermals beside it
abstract class Job implements Runnable {
    // what BuildActivity shows
    static volatile boolean stopRequested;
    static volatile String status = "";
    static volatile int progressDone, progressTotal;
    static volatile String unit = "";  // what the progress counts, for the readout ("files compiled")
    static volatile String logPath = "";
    private static final ArrayDeque<String> tail = new ArrayDeque<>();

    static String tailText() {
        synchronized (tail) {
            StringBuilder sb = new StringBuilder();
            for (String s : tail) sb.append(s).append('\n');
            return sb.toString();
        }
    }

    static void clearTail() {
        synchronized (tail) {
            tail.clear();
        }
    }

    final Context ctx;
    final String name;  // the log's name: logs/<name>-<time>.log and <name>-latest.log
    boolean ok;
    private PrintWriter log;
    private final long runStart = System.nanoTime();
    private final AtomicLong minAvailKb = new AtomicLong(Long.MAX_VALUE);
    private volatile boolean monitoring;

    Job(Context ctx, String name) {
        this.ctx = ctx;
        this.name = name;
    }

    abstract boolean work() throws Exception;

    @Override
    public void run() {
        progressDone = progressTotal = 0;
        unit = "";
        File logs = new File(ctx.getExternalFilesDir(null), "logs");
        logs.mkdirs();
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        File logFile = new File(logs, name + "-" + stamp + ".log");
        logPath = logFile.getPath();
        long t0 = System.currentTimeMillis();
        Thread monitor = null;
        try {
            log = new PrintWriter(new FileWriter(logFile), true);
            say("BlackQuest " + name + ", " + Build.MANUFACTURER + " " + Build.MODEL + ", android " + Build.VERSION.RELEASE
                    + ", " + Runtime.getRuntime().availableProcessors() + " cores, memory " + memKb("MemTotal") / 1024
                    + " MB (" + memKb("MemAvailable") / 1024 + " MB free)");
            monitoring = true;
            monitor = new Thread(this::monitor, "monitor");
            monitor.start();
            ok = work();
        } catch (Throwable e) {
            say("FAILED: " + e);
            for (StackTraceElement el : e.getStackTrace()) say("    at " + el);
            ok = false;
        } finally {
            monitoring = false;
            if (monitor != null) monitor.interrupt();
            say(String.format(Locale.US, "lowest system MemAvailable seen: %d MB",
                    minAvailKb.get() == Long.MAX_VALUE ? -1 : minAvailKb.get() / 1024));
            long ms = System.currentTimeMillis() - t0;
            status((ok ? "Done" : stopRequested ? "Stopped" : "Failed") + " (" + name + ", " + secs(ms) + ")");
            if (log != null) log.close();
            try {
                Files.copy(logFile.toPath(), new File(logs, name + "-latest.log").toPath(),
                        StandardCopyOption.REPLACE_EXISTING);
            } catch (IOException ignored) {
            }
        }
    }

    synchronized void say(String line) {
        String t = String.format(Locale.US, "[%8.1fs] %s", (System.nanoTime() - runStart) / 1e9, line);
        if (log != null) {
            log.println(t);
            log.flush();
        }
        synchronized (tail) {
            tail.addLast(t);
            while (tail.size() > 400) tail.removeFirst();
        }
    }

    void status(String s) {
        status = s;
        say("== " + s);
    }

    static synchronized void stepDone() {
        progressDone++;
    }

    static String secs(long ms) {
        return String.format(Locale.US, "%.1f s", ms / 1000.0);
    }

    // free memory every 2 s (its low point is the run's peak use), thermals and clocks every 15 s
    private void monitor() {
        PowerManager pm = ctx.getSystemService(PowerManager.class);
        long last = 0;
        while (monitoring) {
            long avail = memKb("MemAvailable");
            if (avail > 0) minAvailKb.accumulateAndGet(avail, Math::min);
            long now = System.currentTimeMillis();
            if (now - last >= 15000) {
                last = now;
                Intent b = ctx.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
                int temp = b == null ? -1 : b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1);
                String headroom = "";
                if (Build.VERSION.SDK_INT >= 30 && pm != null) {
                    float h = pm.getThermalHeadroom(10);
                    if (!Float.isNaN(h)) headroom = String.format(Locale.US, ", headroom %.2f", h);
                }
                say(String.format(Locale.US, "  [monitor] avail %d MB, thermal %d%s, battery %.1f C, %s", avail / 1024,
                        pm == null ? -1 : pm.getCurrentThermalStatus(), headroom, temp / 10.0, cpuFreqs()));
            }
            try {
                Thread.sleep(2000);
            } catch (InterruptedException e) {
                return;
            }
        }
    }

    // ---------------------------------------------------------------- helpers

    static long memKb(String key) {
        try (BufferedReader r = new BufferedReader(new FileReader("/proc/meminfo"))) {
            for (String l; (l = r.readLine()) != null; ) {
                if (l.startsWith(key + ":")) return Long.parseLong(l.replaceAll("[^0-9]", ""));
            }
        } catch (IOException | NumberFormatException ignored) {
        }
        return -1;
    }

    private static String cpuFreqs() {
        StringBuilder sb = new StringBuilder("MHz");
        for (int i = 0; i < 16; i++) {
            File f = new File("/sys/devices/system/cpu/cpu" + i + "/cpufreq/scaling_cur_freq");
            if (!f.exists()) break;
            try {
                sb.append(' ').append(Long.parseLong(readText(f).trim()) / 1000);
            } catch (Exception e) {
                sb.append(" ?");
            }
        }
        return sb.toString();
    }

    static String readText(File f) throws IOException {
        try (FileInputStream in = new FileInputStream(f)) {
            return new String(in.readAllBytes(), StandardCharsets.UTF_8);
        }
    }

    static void writeText(File f, String s) throws IOException {
        try (FileOutputStream o = new FileOutputStream(f)) {
            o.write(s.getBytes(StandardCharsets.UTF_8));
        }
    }

    static List<String> lastLines(File f, int n) {
        ArrayDeque<String> q = new ArrayDeque<>();
        try (BufferedReader r = new BufferedReader(new FileReader(f))) {
            for (String l; (l = r.readLine()) != null; ) {
                q.addLast(l);
                if (q.size() > n) q.removeFirst();
            }
        } catch (IOException ignored) {
        }
        return new ArrayList<>(q);
    }

    static void deleteTree(File f) {
        File[] kids = f.listFiles();
        // a symlink's target is never followed
        if (kids != null && !Files.isSymbolicLink(f.toPath()))
            for (File k : kids) deleteTree(k);
        f.delete();
    }
}

package com.slimybirch.blackquest.compiletest;

import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Environment;
import android.os.PowerManager;
import android.os.storage.StorageManager;
import android.os.storage.StorageVolume;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Date;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicLong;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

// the whole test: find the xbe, recompile it to c++, compile every partition with clang, link with lld, timing each
final class Pipeline implements Runnable {
    // the us xbe's sha1 with its certificate's region/media patch undone (tools/xbe_sha1.py, CertSha1 in
    // native/game_files.cpp): the release config/game.toml was written for
    static final String EXPECTED_SHA1 = "c5bfed25449c8212d7a976f15246e87ead57713f";

    // what the activity shows, polled
    static volatile boolean running;
    static volatile boolean stopRequested;
    static volatile String status = "Idle. Tap Run.";
    static volatile int progressDone, progressTotal;
    static volatile String logPath = "";
    private static final ArrayDeque<String> tail = new ArrayDeque<>();

    static String tailText() {
        synchronized (tail) {
            StringBuilder sb = new StringBuilder();
            for (String s : tail) sb.append(s).append('\n');
            return sb.toString();
        }
    }

    final Context ctx;
    final boolean clean, debugInfo, ignoreMismatch;
    final int jobsWanted;  // 0: picked from the cores and free memory

    private final File tc, work, gen, obj, libDir;
    private PrintWriter log;
    private final long runStart = System.nanoTime();
    private final AtomicLong minAvailKb = new AtomicLong(Long.MAX_VALUE);
    private volatile boolean monitoring;

    Pipeline(Context ctx, boolean clean, boolean debugInfo, boolean ignoreMismatch, int jobs) {
        this.ctx = ctx;
        this.clean = clean;
        this.debugInfo = debugInfo;
        this.ignoreMismatch = ignoreMismatch;
        this.jobsWanted = jobs;
        File files = ctx.getFilesDir();
        tc = new File(files, "tc");
        work = new File(files, "work");
        gen = new File(work, "generated/game");
        obj = new File(work, debugInfo ? "obj-g" : "obj");
        libDir = new File(ctx.getApplicationInfo().nativeLibraryDir);
    }

    // ---------------------------------------------------------------- log

    private synchronized void say(String line) {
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

    private void status(String s) {
        status = s;
        say("== " + s);
    }

    private static String secs(long ms) {
        return String.format(Locale.US, "%.1f s", ms / 1000.0);
    }

    // ---------------------------------------------------------------- run

    @Override
    public void run() {
        running = true;
        stopRequested = false;
        progressDone = progressTotal = 0;
        synchronized (tail) {
            tail.clear();
        }
        File logs = new File(ctx.getExternalFilesDir(null), "logs");
        logs.mkdirs();
        String stamp = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(new Date());
        File logFile = new File(logs, "run-" + stamp + ".log");
        logPath = logFile.getPath();
        long total0 = System.currentTimeMillis();
        boolean ok = false;
        Thread monitor = null;
        try {
            log = new PrintWriter(new FileWriter(logFile), true);
            header();
            monitoring = true;
            monitor = new Thread(this::monitor, "monitor");
            monitor.start();
            ok = steps();
        } catch (Throwable e) {
            say("FAILED: " + e);
            for (StackTraceElement el : e.getStackTrace()) say("    at " + el);
        } finally {
            monitoring = false;
            if (monitor != null) monitor.interrupt();
            long total = System.currentTimeMillis() - total0;
            say(String.format(Locale.US, "lowest system MemAvailable seen: %d MB",
                    minAvailKb.get() == Long.MAX_VALUE ? -1 : minAvailKb.get() / 1024));
            status((ok ? "DONE" : stopRequested ? "STOPPED" : "FAILED") + " in " + secs(total) + ". Log: " + logPath);
            if (log != null) log.close();
            // latest.log: the last run's log at a fixed name
            try {
                Files.copy(logFile.toPath(), new File(logs, "latest.log").toPath(),
                        java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            } catch (IOException ignored) {
            }
            running = false;
        }
    }

    private void header() {
        say("BlackQuest Compile Test");
        say("device: " + Build.MANUFACTURER + " " + Build.MODEL + ", android " + Build.VERSION.RELEASE + " (sdk "
                + Build.VERSION.SDK_INT + ")" + (Build.VERSION.SDK_INT >= 31 ? ", soc " + Build.SOC_MODEL : ""));
        say("cores: " + Runtime.getRuntime().availableProcessors() + ", " + cpuInfo());
        say(String.format(Locale.US, "memory: total %d MB, available %d MB", memKb("MemTotal") / 1024,
                memKb("MemAvailable") / 1024));
        say(String.format(Locale.US, "free space in app storage: %d MB", ctx.getFilesDir().getUsableSpace() >> 20));
        say("options: " + (clean ? "clean run" : "resume") + ", " + (debugInfo ? "-g (as the real build)" : "no -g")
                + ", jobs " + (jobsWanted > 0 ? jobsWanted : "auto") + (ignoreMismatch ? ", sha1 mismatch allowed" : ""));
        say("nativeLibraryDir: " + libDir);
    }

    private boolean steps() throws Exception {
        if (clean) {
            status("Clean: removing earlier output");
            deleteTree(work);
        }
        work.mkdirs();

        long t = System.currentTimeMillis();
        status("Unpacking the toolchain");
        unpack();
        say("step unpack: " + secs(System.currentTimeMillis() - t));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        status("Checking the tools run");
        if (!checkTools()) return false;
        say("step tools: " + secs(System.currentTimeMillis() - t));

        t = System.currentTimeMillis();
        status("Finding default.xbe");
        File xbe = findXbe();
        if (xbe == null) return false;
        say("step xbe: " + secs(System.currentTimeMillis() - t));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        status("Recompiling the xbe to C++ (xbe_recomp)");
        if (!recompile(xbe)) return false;
        long recompMs = System.currentTimeMillis() - t;
        say("step recompile: " + secs(recompMs));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        if (!compileAll()) return false;
        long compileMs = System.currentTimeMillis() - t;
        say("step compile: " + secs(compileMs));
        if (stopRequested) return false;

        t = System.currentTimeMillis();
        status("Linking (lld)");
        if (!link()) return false;
        long linkMs = System.currentTimeMillis() - t;
        say("step link: " + secs(linkMs));
        say(String.format(Locale.US, "SUMMARY recompile %s, compile %s, link %s, recompile+compile+link %s",
                secs(recompMs), secs(compileMs), secs(linkMs), secs(recompMs + compileMs + linkMs)));
        return true;
    }

    // ---------------------------------------------------------------- toolchain

    // assets/toolchain.zip into files/tc, once per version of it (assets/toolchain.ver)
    private void unpack() throws IOException {
        String ver;
        try (InputStream in = ctx.getAssets().open("toolchain.ver")) {
            ver = new String(in.readAllBytes(), StandardCharsets.UTF_8).trim();
        }
        File stampFile = new File(tc, ".ver");
        if (stampFile.exists() && readText(stampFile).trim().equals(ver)) {
            say("toolchain " + ver + " already unpacked");
            return;
        }
        deleteTree(tc);
        tc.mkdirs();
        int files = 0;
        long bytes = 0;
        byte[] buf = new byte[1 << 16];
        String root = tc.getCanonicalPath() + File.separator;
        try (ZipInputStream z = new ZipInputStream(ctx.getAssets().open("toolchain.zip"))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                File f = new File(tc, e.getName());
                if (!f.getCanonicalPath().startsWith(root)) throw new IOException("bad entry " + e.getName());
                if (e.isDirectory()) {
                    f.mkdirs();
                    continue;
                }
                f.getParentFile().mkdirs();
                try (OutputStream o = new FileOutputStream(f)) {
                    for (int n; (n = z.read(buf)) > 0; ) {
                        o.write(buf, 0, n);
                        bytes += n;
                    }
                }
                files++;
            }
        }
        writeText(stampFile, ver);
        say(String.format(Locale.US, "toolchain %s unpacked: %d files, %d MB", ver, files, bytes >> 20));
    }

    private String exe(String name) {
        return new File(libDir, "lib" + name + ".so").getPath();
    }

    // exec straight from nativeLibraryDir (what the compile uses), and through a symlink in the app's data, reported
    private boolean checkTools() throws IOException {
        File out = new File(work, "tool-check.txt");
        String[][] checks = {
                {exe("clang"), "--version"},
                {exe("lld"), "-flavor", "gnu", "--version"},
                {exe("xbe_recomp")},  // prints its usage and exits 1: it runs
        };
        for (String[] argv : checks) {
            Spawn.Result r = Spawn.run(argv, out);
            String text = readText(out).trim();
            say(new File(argv[0]).getName() + " exit " + r.code + ": " + text.replace('\n', ' '));
            if (r.code < 0 || r.code >= 126) {
                say("FAILED: cannot run " + argv[0] + " (exec blocked or missing)");
                return false;
            }
        }
        File bin = new File(ctx.getFilesDir(), "bin");
        bin.mkdirs();
        File link = new File(bin, "clang");
        int s = Spawn.symlink(exe("clang"), link.getPath());
        if (s != 0) {
            say("symlink test: symlink() failed, errno " + -s);
        } else {
            Spawn.Result r = Spawn.run(new String[] {link.getPath(), "--version"}, out);
            say("symlink test: exec through " + link + " -> exit " + r.code
                    + (r.code == 0 ? " (works)" : " (" + readText(out).trim() + ")"));
        }
        return true;
    }

    // ---------------------------------------------------------------- the xbe

    private List<File> searchFolders() {
        List<File> out = new ArrayList<>();
        File shared = new File(Environment.getExternalStorageDirectory(), "Black");
        out.add(shared);
        out.add(new File(shared, "assets"));
        // the game's own app folder: android 11+ hides other apps' Android/data, tried anyway
        out.add(new File(Environment.getExternalStorageDirectory(), "Android/data/com.slimybirch.blackquest/files/assets"));
        StorageManager sm = ctx.getSystemService(StorageManager.class);
        if (sm != null && Build.VERSION.SDK_INT >= 30) {
            for (StorageVolume v : sm.getStorageVolumes()) {
                File root = v.getDirectory();
                if (v.isPrimary() || root == null || !Environment.MEDIA_MOUNTED.equals(v.getState())) continue;
                out.add(new File(root, "Black"));
                out.add(new File(root, "Black/assets"));
            }
        }
        return out;
    }

    private File findXbe() throws Exception {
        say("all files access: " + (Build.VERSION.SDK_INT >= 30 ? Environment.isExternalStorageManager() : "n/a"));
        List<File> candidates = new ArrayList<>();
        List<File> isos = new ArrayList<>();
        for (File dir : searchFolders()) {
            File[] list = dir.listFiles();
            say("looking in " + dir + (list == null ? " (not readable or missing)" : ""));
            if (list == null) continue;
            Arrays.sort(list);
            for (File f : list) {
                String n = f.getName().toLowerCase(Locale.US);
                if (n.equals("default.xbe") && f.isFile()) candidates.add(f);
                else if (n.endsWith(".iso") && f.isFile()) isos.add(f);
            }
        }
        String firstMismatch = null;
        for (File f : candidates) {
            String sha = certSha1(Files.readAllBytes(f.toPath()));
            say("found " + f + ", sha1 (cert patch undone) " + sha + (sha.equals(EXPECTED_SHA1) ? " MATCH" : " MISMATCH"));
            if (sha.equals(EXPECTED_SHA1)) return f;
            if (firstMismatch == null) firstMismatch = f.getPath();
        }
        File extracted = new File(work, "default.xbe");
        for (File iso : isos) {
            say("reading default.xbe from " + iso);
            try {
                long base = Xdvdfs.extract(iso, "default.xbe", extracted);
                String sha = certSha1(Files.readAllBytes(extracted.toPath()));
                say(String.format(Locale.US, "  partition at 0x%X, %d bytes, sha1 %s %s", base, extracted.length(), sha,
                        sha.equals(EXPECTED_SHA1) ? "MATCH" : "MISMATCH"));
                if (sha.equals(EXPECTED_SHA1)) return extracted;
                if (firstMismatch == null) {
                    File keep = new File(work, "mismatch.xbe");
                    extracted.renameTo(keep);
                    firstMismatch = keep.getPath();
                }
            } catch (IOException e) {
                say("  " + e.getMessage());
            }
        }
        if (firstMismatch != null) {
            if (ignoreMismatch) {
                say("WARNING: no xbe matches the US release's sha1 " + EXPECTED_SHA1 + "; going on with " + firstMismatch
                        + " as asked (the config's addresses are the US build's: the recompile may fail)");
                return new File(firstMismatch);
            }
            say("FAILED: the xbe found is not the US release's (expected sha1 " + EXPECTED_SHA1
                    + "). A Europe disc is converted by the game at run time, not here. Tick 'run even if the sha1 "
                    + "doesn't match' to try anyway.");
            return null;
        }
        say("FAILED: no default.xbe or .iso found. Put default.xbe (or the disc image) in /storage/emulated/0/Black, "
                + "and give the app all files access.");
        return null;
    }

    // the sha1 with the certificate's allowed media and region set back to the us release's, as CertSha1 does
    static String certSha1(byte[] xbe) throws Exception {
        byte[] d = xbe;
        if (d.length >= 0x11C && d[0] == 'X' && d[1] == 'B' && d[2] == 'E' && d[3] == 'H') {
            long base = le32(d, 0x104), cert = le32(d, 0x118);
            long off = cert - base;
            if (cert >= base && off + 0xA4 <= d.length) {
                d = d.clone();
                put32(d, (int) off + 0x9C, 0x202);
                put32(d, (int) off + 0xA0, 1);
            }
        }
        MessageDigest md = MessageDigest.getInstance("SHA-1");
        StringBuilder sb = new StringBuilder();
        for (byte b : md.digest(d)) sb.append(String.format("%02x", b & 0xFF));
        return sb.toString();
    }

    private static long le32(byte[] d, int o) {
        return (d[o] & 0xFFL) | (d[o + 1] & 0xFFL) << 8 | (d[o + 2] & 0xFFL) << 16 | (d[o + 3] & 0xFFL) << 24;
    }

    private static void put32(byte[] d, int o, int v) {
        for (int i = 0; i < 4; i++) d[o + i] = (byte) (v >> (8 * i));
    }

    // ---------------------------------------------------------------- recompile

    private int partitions() throws IOException {
        Matcher m = Pattern.compile("(?m)^partitions\\s*=\\s*(\\d+)").matcher(readText(new File(tc, "config/game.toml")));
        if (!m.find()) throw new IOException("no partitions in game.toml");
        return Integer.parseInt(m.group(1));
    }

    private boolean recompile(File xbe) throws Exception {
        String sha = certSha1(Files.readAllBytes(xbe.toPath()));
        File done = new File(gen, ".done");
        if (done.exists() && readText(done).trim().equals(sha) && new File(gen, "x86_func_mapping.cpp").exists()) {
            say("recompiled code for this xbe already there (resume): skipped. 'Clean run' redoes it");
            return true;
        }
        gen.mkdirs();
        File out = new File(work, "recomp.txt");
        Spawn.Result r = Spawn.run(new String[] {exe("xbe_recomp"), new File(tc, "config/game.toml").getPath(),
                xbe.getPath(), gen.getPath(), "--xdk", new File(tc, "sdk/xdk").getPath()}, out);
        for (String line : lastLines(out, 20)) say("  | " + line);
        say(String.format(Locale.US, "xbe_recomp: exit %d, %s wall, %s user, %s sys, peak %d MB", r.code,
                secs(r.wallMs), secs(r.userMs), secs(r.sysMs), r.rssKb / 1024));
        if (r.code != 0) {
            say("FAILED: xbe_recomp exit " + r.code);
            return false;
        }
        writeText(done, sha);
        return true;
    }

    // ---------------------------------------------------------------- compile

    private int pickJobs() {
        int cores = Runtime.getRuntime().availableProcessors();
        if (jobsWanted > 0) return jobsWanted;
        // each clang peaks near 350 MB with -g on the largest partition (measured on the pc, same target); a
        // margin for the arm64 build and the rest of the system
        long perJobMb = debugInfo ? 700 : 500;
        long availMb = memKb("MemAvailable") / 1024;
        int byMem = (int) Math.max(1, (availMb - 1024) / perJobMb);
        return Math.max(1, Math.min(cores, byMem));
    }

    private List<String> compileArgs(File src, File o) {
        File sys = new File(tc, "sysroot"), res = new File(tc, "clang/19");
        List<String> a = new ArrayList<>(Arrays.asList(exe("clang"), "--driver-mode=g++", "-no-canonical-prefixes",
                "--target=aarch64-none-linux-android29", "--sysroot=" + sys, "-resource-dir=" + res,
                // the root CMakeLists.txt's include dirs that the generated code can reach (native/ and src/ hold
                // only the host's headers, which it never includes)
                "-I" + new File(tc, "compat"), "-I" + new File(tc, "sdk/harness/compat"),
                "-I" + new File(tc, "sdk/runtime"), "-I" + gen,
                // the ndk toolchain's flags for a release (RelWithDebInfo) build, then the generated sources' own
                "-DANDROID", "-fdata-sections", "-ffunction-sections", "-funwind-tables", "-fstack-protector-strong",
                "-D_FORTIFY_SOURCE=2", "-Wformat", "-Werror=format-security", "-O2"));
        if (debugInfo) a.add("-g");
        a.addAll(Arrays.asList("-DNDEBUG", "-std=gnu++20", "-fPIC", "-fno-strict-aliasing", "-fsigned-char", "-pthread",
                "-O2", "-w", "-fno-strict-aliasing", "-fsigned-char", "-c", src.getPath(), "-o", o.getPath()));
        return a;
    }

    private boolean compileAll() throws Exception {
        obj.mkdirs();
        int parts = partitions();
        List<File> sources = new ArrayList<>();
        sources.add(new File(gen, "x86_func_mapping.cpp"));
        for (int i = 0; i < parts; i++) sources.add(new File(gen, "x86_recomp." + i + ".cpp"));
        for (File s : sources)
            if (!s.exists()) throw new IOException("missing " + s);
        // biggest first, so the long ones don't end up alone at the end
        sources.sort((x, y) -> Long.compare(y.length(), x.length()));
        List<File> todo = new ArrayList<>();
        for (File s : sources) {
            File o = objFor(s);
            if (o.exists() && o.lastModified() >= s.lastModified()) continue;
            todo.add(s);
        }
        int jobs = pickJobs();
        progressTotal = sources.size();
        progressDone = sources.size() - todo.size();
        say(String.format(Locale.US, "compile: %d sources, %d already built (resume), %d to do, %d jobs",
                sources.size(), sources.size() - todo.size(), todo.size(), jobs));
        say("compile command (first): " + String.join(" ", compileArgs(sources.get(0), objFor(sources.get(0)))));
        status("Compiling " + todo.size() + " files with " + jobs + " jobs");
        AtomicInteger failed = new AtomicInteger();
        AtomicLong maxRss = new AtomicLong(), cpuMs = new AtomicLong();
        ExecutorService pool = Executors.newFixedThreadPool(jobs);
        for (File s : todo) {
            pool.execute(() -> {
                if (stopRequested || failed.get() > 3) return;
                File o = objFor(s);
                File tmp = new File(o.getPath() + ".tmp");
                File out = new File(obj, s.getName() + ".txt");
                Spawn.Result r = Spawn.run(compileArgs(s, tmp).toArray(new String[0]), out);
                maxRss.accumulateAndGet(r.rssKb, Math::max);
                cpuMs.addAndGet(r.userMs + r.sysMs);
                if (r.code == 0 && tmp.renameTo(o)) {
                    synchronized (Pipeline.class) {
                        progressDone++;
                    }
                    status = "Compiling: " + progressDone + " / " + progressTotal;
                    say(String.format(Locale.US, "  %-24s %7s wall %7s user  peak %4d MB  src %4d KB  obj %5d KB",
                            s.getName(), secs(r.wallMs), secs(r.userMs), r.rssKb / 1024, s.length() >> 10,
                            o.length() >> 10));
                } else {
                    tmp.delete();
                    if (!stopRequested) failed.incrementAndGet();
                    say(String.format(Locale.US, "  %-24s FAILED exit %d after %s, peak %d MB%s", s.getName(), r.code,
                            secs(r.wallMs), r.rssKb / 1024, r.code == 137 ? " (killed: out of memory?)" : ""));
                    for (String line : lastLines(out, 30)) say("    | " + line);
                }
            });
        }
        pool.shutdown();
        while (!pool.awaitTermination(1, TimeUnit.SECONDS)) {
            if (stopRequested) Spawn.killAll();
        }
        say(String.format(Locale.US, "compile: peak per clang %d MB, cpu time of the clangs run %s", maxRss.get() / 1024,
                secs(cpuMs.get())));
        if (stopRequested) return false;
        if (failed.get() > 0) {
            say("FAILED: " + failed.get() + " file(s) did not compile");
            return false;
        }
        return true;
    }

    private File objFor(File src) {
        return new File(obj, src.getName() + ".o");
    }

    // ---------------------------------------------------------------- link

    // the ndk driver's own ld.lld line for a -shared c++ library (clang -###), with the toolchain's paths; the
    // generated code calls into the runtime and the game's host, which aren't built here, so undefined symbols stay
    private boolean link() throws Exception {
        File sys = new File(tc, "sysroot"), res = new File(tc, "clang/19");
        String lib = new File(sys, "usr/lib/aarch64-linux-android").getPath();
        String builtins = new File(res, "lib/linux/libclang_rt.builtins-aarch64-android.a").getPath();
        File so = new File(work, debugInfo ? "libgame_test-g.so" : "libgame_test.so");
        List<String> a = new ArrayList<>(Arrays.asList(exe("lld"), "-flavor", "gnu", "--sysroot=" + sys, "-EL",
                "--fix-cortex-a53-843419", "-z", "now", "-z", "relro", "-z", "max-page-size=16384", "--hash-style=gnu",
                "--eh-frame-hdr", "-m", "aarch64linux", "-shared", "-o", so.getPath(), lib + "/29/crtbegin_so.o",
                "-L" + new File(res, "lib/linux/aarch64"), "-L" + lib + "/29", "-L" + lib, "--build-id=sha1",
                "--gc-sections"));
        File[] objs = obj.listFiles((d, n) -> n.endsWith(".o"));
        if (objs == null || objs.length == 0) throw new IOException("no objects");
        Arrays.sort(objs);
        for (File o : objs) a.add(o.getPath());
        a.addAll(Arrays.asList("-Bstatic", "-lc++", "-Bdynamic", "-lm", builtins, "-l:libunwind.a", "-ldl", "-lc",
                builtins, "-l:libunwind.a", "-ldl", lib + "/29/crtend_so.o"));
        File out = new File(work, "link.txt");
        Spawn.Result r = Spawn.run(a.toArray(new String[0]), out);
        for (String line : lastLines(out, 30)) say("  | " + line);
        say(String.format(Locale.US, "lld: exit %d, %s wall, %s user, peak %d MB, %s %d KB", r.code, secs(r.wallMs),
                secs(r.userMs), r.rssKb / 1024, so.getName(), so.length() >> 10));
        if (r.code != 0) {
            say("FAILED: link exit " + r.code);
            return false;
        }
        return true;
    }

    // ---------------------------------------------------------------- monitoring

    // free memory every 2 s (its low point is the run's peak use), thermals every 15 s
    private void monitor() {
        PowerManager pm = ctx.getSystemService(PowerManager.class);
        long lastThermal = 0;
        while (monitoring) {
            long avail = memKb("MemAvailable");
            if (avail > 0) minAvailKb.accumulateAndGet(avail, Math::min);
            long now = System.currentTimeMillis();
            if (now - lastThermal >= 15000) {
                lastThermal = now;
                Intent b = ctx.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
                int temp = b == null ? -1 : b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, -1);
                int level = b == null ? -1 : b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
                String headroom = "";
                if (Build.VERSION.SDK_INT >= 30 && pm != null) {
                    float h = pm.getThermalHeadroom(10);
                    if (!Float.isNaN(h)) headroom = String.format(Locale.US, ", headroom %.2f", h);
                }
                say(String.format(Locale.US, "  [monitor] avail %d MB, thermal status %d%s, battery %.1f C %d%%, %s",
                        avail / 1024, pm == null ? -1 : pm.getCurrentThermalStatus(), headroom, temp / 10.0, level,
                        cpuFreqs()));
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

    private static String cpuInfo() {
        StringBuilder sb = new StringBuilder("max MHz");
        for (int i = 0; i < 16; i++) {
            File f = new File("/sys/devices/system/cpu/cpu" + i + "/cpufreq/cpuinfo_max_freq");
            if (!f.exists()) break;
            try {
                sb.append(' ').append(Long.parseLong(readText(f).trim()) / 1000);
            } catch (Exception e) {
                sb.append(" ?");
            }
        }
        return sb.toString();
    }

    private static String cpuFreqs() {
        StringBuilder sb = new StringBuilder("cur MHz");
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

    private static List<String> lastLines(File f, int n) {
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
        // a symlink's target is never followed: listFiles on it would walk into nativeLibraryDir
        if (kids != null && !Files.isSymbolicLink(f.toPath()))
            for (File k : kids) deleteTree(k);
        f.delete();
    }
}

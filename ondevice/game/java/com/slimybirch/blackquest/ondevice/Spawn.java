package com.slimybirch.blackquest.ondevice;

import java.io.File;
import java.util.HashSet;
import java.util.Set;

// the tools run as child processes through libspawn.so, which gives back wait4's peak memory and cpu times
final class Spawn {
    static {
        System.loadLibrary("blackquest_spawn");
    }

    static native int start(String[] argv, String output);
    static native long[] await(int pid);
    static native void kill(int pid);
    static native int symlink(String target, String link);

    static final class Result {
        int code;        // exit code, 128 + signal when killed, < 0 when it never started
        long rssKb;      // the child's peak resident memory
        long userMs, sysMs, wallMs;
    }

    private static final Set<Integer> live = new HashSet<>();

    static Result run(String[] argv, File output) {
        Result r = new Result();
        long t0 = System.nanoTime();
        int pid = start(argv, output.getPath());
        if (pid <= 0) {
            r.code = pid == 0 ? -1 : pid;
            return r;
        }
        synchronized (live) {
            live.add(pid);
        }
        long[] a = await(pid);
        synchronized (live) {
            live.remove(pid);
        }
        r.wallMs = (System.nanoTime() - t0) / 1000000;
        r.code = (int) a[0];
        r.rssKb = a[1];
        r.userMs = a[2];
        r.sysMs = a[3];
        return r;
    }

    // stop: every tool still running
    static void killAll() {
        synchronized (live) {
            for (int pid : live) kill(pid);
        }
    }
}

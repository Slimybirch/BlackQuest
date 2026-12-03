package com.slimybirch.blackquest.ondevice;

import java.io.File;
import java.io.IOException;
import java.util.List;

// HdCompare's way into the package-private converter, and a pixel diff of two ktx2s' first levels
public final class HdConvertAccess {
    public interface Reader extends HdConvert.ImageReader {}

    public static List<String[]> readMap(List<String> lines) { return HdConvert.readMap(lines); }

    public static File findReplacements(File pack) { return HdConvert.findReplacements(pack); }

    public static byte[] convertOne(File src, Reader r) throws IOException { return HdConvert.convertOne(src, HdConvert.CAP, r); }

    // the largest channel difference of the decoded first levels, -1 when their size or format differ
    public static int maxPixelDiff(byte[] a, byte[] b) {
        int[] ha = head(a), hb = head(b);
        if (ha[0] != hb[0] || ha[1] != hb[1] || ha[2] != hb[2]) return -1;
        byte[] pa = HdConvert.decode(level0(a), ha[1], ha[2], ha[0]), pb = HdConvert.decode(level0(b), hb[1], hb[2], hb[0]);
        int max = 0;
        for (int i = 0; i < pa.length; i++) max = Math.max(max, Math.abs((pa[i] & 0xFF) - (pb[i] & 0xFF)));
        return max;
    }

    private static int i32(byte[] b, int o) { return (b[o] & 0xFF) | (b[o + 1] & 0xFF) << 8 | (b[o + 2] & 0xFF) << 16 | (b[o + 3] & 0xFF) << 24; }

    private static int[] head(byte[] k) { return new int[] {i32(k, 12), i32(k, 20), i32(k, 24)}; }

    private static byte[] level0(byte[] k) {
        int off = i32(k, 80), len = i32(k, 88);
        byte[] l = new byte[len];
        System.arraycopy(k, off, l, 0, len);
        return l;
    }
}

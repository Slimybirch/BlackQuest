package com.slimybirch.blackquest.compiletest;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

// one file from the root of an xbox disc image (xdvdfs), as tools/xdvdfs.py reads it
final class Xdvdfs {
    private static final byte[] MAGIC = "MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII);
    // game partition at 0 (a plain xiso), redump, xgd3, xgd1 video offsets
    private static final long[] PARTITIONS = {0, 0x18300000L, 0xFD90000L, 0x2080000L};

    // the partition's offset it was found at, or throws
    static long extract(File iso, String want, File out) throws IOException {
        try (RandomAccessFile f = new RandomAccessFile(iso, "r")) {
            long base = -1;
            byte[] head = new byte[28];
            for (long part : PARTITIONS) {
                if (part + 32 * 2048 + 28 > f.length()) continue;
                f.seek(part + 32 * 2048);
                f.readFully(head);
                boolean ok = true;
                for (int i = 0; i < MAGIC.length; i++) ok &= head[i] == MAGIC[i];
                if (ok) {
                    base = part;
                    break;
                }
            }
            if (base < 0) throw new IOException("not an Xbox disc image");
            ByteBuffer hb = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
            long rootSector = hb.getInt(20) & 0xFFFFFFFFL, rootSize = hb.getInt(24) & 0xFFFFFFFFL;
            if (rootSize > (64 << 20)) throw new IOException("bad root directory size");
            byte[] table = new byte[(int) rootSize];
            f.seek(base + rootSector * 2048);
            f.readFully(table);
            long[] hit = walk(ByteBuffer.wrap(table).order(ByteOrder.LITTLE_ENDIAN), 0, want.toLowerCase(), 0);
            if (hit == null) throw new IOException(want + " not found in " + iso.getName());
            f.seek(base + hit[0] * 2048);
            byte[] buf = new byte[1 << 20];
            long left = hit[1];
            try (FileOutputStream o = new FileOutputStream(out)) {
                while (left > 0) {
                    int n = f.read(buf, 0, (int) Math.min(buf.length, left));
                    if (n < 0) throw new IOException("short read in " + iso.getName());
                    o.write(buf, 0, n);
                    left -= n;
                }
            }
            return base;
        }
    }

    // the directory table is a binary tree of entries at 4-byte offsets: {left, right, sector, size, attr, name}
    private static long[] walk(ByteBuffer t, int off, String want, int depth) {
        if (depth > 4096 || off * 4 + 14 > t.capacity()) return null;
        int left = t.getShort(off * 4) & 0xFFFF, right = t.getShort(off * 4 + 2) & 0xFFFF;
        if (left == 0xFFFF) return null;
        long sector = t.getInt(off * 4 + 4) & 0xFFFFFFFFL, size = t.getInt(off * 4 + 8) & 0xFFFFFFFFL;
        int nlen = t.get(off * 4 + 13) & 0xFF;
        if (off * 4 + 14 + nlen > t.capacity()) return null;
        byte[] name = new byte[nlen];
        for (int i = 0; i < nlen; i++) name[i] = t.get(off * 4 + 14 + i);
        if (new String(name, StandardCharsets.ISO_8859_1).toLowerCase().equals(want)) return new long[] {sector, size};
        for (int next : new int[] {left, right}) {
            if (next == 0) continue;
            long[] r = walk(t, next, want, depth + 1);
            if (r != null) return r;
        }
        return null;
    }
}

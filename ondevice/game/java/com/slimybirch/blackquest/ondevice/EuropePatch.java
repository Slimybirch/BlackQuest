package com.slimybirch.blackquest.ondevice;

import java.io.ByteArrayOutputStream;

// europe.patch applied to the Europe xbe, as ConvertEurope in native/game_files.cpp does: the headset recompiles the
// US xbe, which the build's addresses are for
final class EuropePatch {
    static final String EUROPE_SHA1 = "796ad8369354e48aa15644d4707dd70bd3bc3b4c";  // the plain sha1, as game_files.cpp

    private final byte[] from, patch;
    private int at;
    private boolean failed;
    private long read;
    private final ByteArrayOutputStream out = new ByteArrayOutputStream();

    private EuropePatch(byte[] from, byte[] patch) {
        this.from = from;
        this.patch = patch;
    }

    // the US xbe, or null when the patch is missing or doesn't fit
    static byte[] apply(byte[] europe, byte[] patch) {
        if (patch == null || patch.length == 0) return null;
        EuropePatch p = new EuropePatch(europe, patch);
        while (p.at < patch.length)
            if (!p.block()) return null;
        return p.out.toByteArray();
    }

    private int nextByte() {
        if (at >= patch.length) {
            failed = true;
            return 0;
        }
        return patch[at++] & 0xFF;
    }

    // 7 bits a byte, low first
    private long number() {
        long n = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            int b = nextByte();
            n |= (long) (b & 0x7F) << shift;
            if (b < 0x80) return n;
        }
        failed = true;
        return 0;
    }

    // bytes copied from the Europe xbe with a few of them changed, new bytes, then a move of the read position
    private boolean block() {
        long copy = number();
        if (read > from.length || copy > from.length - read) return false;
        byte[] chunk = new byte[(int) copy];
        System.arraycopy(from, (int) read, chunk, 0, (int) copy);
        long changes = number();
        long pos = 0;
        for (long i = 0; i < changes && !failed; i++) {
            pos += number();
            if (pos >= copy) return false;
            chunk[(int) pos] += (byte) nextByte();
            pos++;
        }
        out.write(chunk, 0, chunk.length);
        long added = number();
        for (long i = 0; i < added && !failed; i++) out.write(nextByte());
        return moveRead(read + copy) && !failed;
    }

    // even moves forward by half, odd back by half plus one
    private boolean moveRead(long fromEnd) {
        long move = number();
        long distance = move >>> 1;
        if (distance > from.length) return false;
        if ((move & 1) == 0) {
            read = fromEnd + distance;
            return true;
        }
        if (distance >= fromEnd) return false;
        read = fromEnd - distance - 1;
        return true;
    }
}

// pc check of the headset's hd converter (HdConvert.java): every pair of tools/hd_map.txt converted with java's PNG
// decoder in place of android's, compared byte for byte with the Builder's (HdPack.cs) output, and for a difference
// by the decoded pixels of its first level.
// javac -d <tmp> ondevice/game/java/.../HdConvert.java ondevice/scripts/HdCompare.java
// java -cp <tmp> HdCompare <pack> <hd_map.txt> <the Builder's textures_hd>
import com.slimybirch.blackquest.ondevice.HdConvertAccess;

import java.awt.image.BufferedImage;
import java.io.File;
import java.nio.file.Files;
import java.util.List;
import javax.imageio.ImageIO;

public class HdCompare {
    public static void main(String[] a) throws Exception {
        File pack = new File(a[0]);
        List<String[]> pairs = HdConvertAccess.readMap(Files.readAllLines(new File(a[1]).toPath()));
        File ref = new File(a[2]);
        File dir = HdConvertAccess.findReplacements(pack);
        int same = 0, close = 0, differ = 0, missing = 0;
        long t0 = System.nanoTime();
        for (String[] p : pairs) {
            File src = new File(dir, p[1]);
            File want = new File(ref, p[0] + ".ktx2");
            if (!src.exists() || !want.exists()) {
                missing++;
                continue;
            }
            byte[] got = HdConvertAccess.convertOne(src, (f, size) -> {
                BufferedImage img = ImageIO.read(f);
                size[0] = img.getWidth();
                size[1] = img.getHeight();
                byte[] px = new byte[size[0] * size[1] * 4];
                for (int y = 0; y < size[1]; y++)
                    for (int x = 0; x < size[0]; x++) {
                        int c = img.getRGB(x, y), o = (y * size[0] + x) * 4;
                        px[o] = (byte) (c >> 16);
                        px[o + 1] = (byte) (c >> 8);
                        px[o + 2] = (byte) c;
                        px[o + 3] = (byte) (c >>> 24);
                    }
                return px;
            });
            byte[] exp = Files.readAllBytes(want.toPath());
            if (java.util.Arrays.equals(got, exp)) {
                same++;
                continue;
            }
            int max = HdConvertAccess.maxPixelDiff(got, exp);
            if (max >= 0 && max <= 8) close++;
            else differ++;
            System.out.println((max >= 0 && max <= 8 ? "close  " : "DIFFER ") + p[1] + " -> " + p[0] + ".ktx2, max channel diff " + max);
        }
        System.out.printf("%d pairs: %d identical, %d pixel-close (<= 8), %d differ, %d missing; %.1f s%n", pairs.size(),
                same, close, differ, missing, (System.nanoTime() - t0) / 1e9);
        System.exit(differ > 0 ? 1 : 0);
    }
}

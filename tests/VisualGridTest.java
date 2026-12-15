package org.ew4.rebuild;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.Arrays;
import java.util.zip.CRC32;

/** Host-side checks of the exact decoder used by the Android renderer. */
public final class VisualGridTest {
    private static void reject(byte[] raw, int id, int count, long crc) {
        try {
            VisualGrid.read(new ByteArrayInputStream(raw), id, count, crc);
        } catch (IOException expected) {
            return;
        }
        throw new AssertionError("bad table accepted");
    }

    private static void rejectIndex(VisualGrid grid, int cell, int field) {
        try {
            grid.get(cell, field);
        } catch (IndexOutOfBoundsException expected) {
            return;
        }
        throw new AssertionError("bad grid coordinate");
    }

    public static void main(String[] args) throws Exception {
        byte[] raw = Files.readAllBytes(Paths.get(args[0]));
        byte[] expected = Files.readAllBytes(Paths.get(args[1]));
        int id = Integer.parseInt(args[2]), count = expected.length / 10;
        CRC32 checksum = new CRC32();
        checksum.update(expected);
        long crc = checksum.getValue();
        VisualGrid grid = VisualGrid.read(new ByteArrayInputStream(raw), id, count, crc);
        byte[] copy = expected.clone();
        VisualGrid legacy = VisualGrid.legacy(copy);
        Arrays.fill(copy, (byte) 0);
        if (grid.length() != count || legacy.length() != count) throw new AssertionError("row count");
        for (int i = 0; i < expected.length; ++i) {
            int tile = i / 10, field = i % 10;
            int value = grid.get(tile, field);
            if (value != (expected[i] & 255) || legacy.get(tile, field) != value)
                throw new AssertionError("changed byte at " + i);
            if ((field == 2 || field == 3 || field == 6 || field == 7) && (byte) value != expected[i])
                throw new AssertionError("signed offset");
        }
        rejectIndex(grid, count, 0);
        rejectIndex(grid, 0, 10);
        rejectIndex(grid, 1, -1);
        rejectIndex(grid, -1, 0);
        reject(raw, id + 1, count, crc);
        reject(raw, id, count + 1, crc);
        reject(raw, id, count, crc ^ 1);
        reject(Arrays.copyOf(raw, raw.length - 1), id, count, crc);
        reject(Arrays.copyOf(raw, raw.length + 1), id, count, crc);
        raw[raw.length - 1] ^= 1;
        reject(raw, id, count, crc);
        raw[raw.length - 1] ^= 1;
        raw[0] ^= 1;
        reject(raw, id, count, crc);
        System.out.println(id + " " + count);
    }
}

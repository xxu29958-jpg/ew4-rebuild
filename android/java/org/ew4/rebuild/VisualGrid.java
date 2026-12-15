package org.ew4.rebuild;

import java.io.DataInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.zip.CRC32;

/** Immutable artwork fields, never a source of terrain or movement rules. */
final class VisualGrid {
    static final int FIELDS = 10;
    private static final int MAGIC = 0x56475231; // VGR1
    private final byte[] data;

    private VisualGrid(byte[] data) {
        this.data = data;
    }

    static int byteCount(int count) throws IOException {
        if (count <= 0 || count > Integer.MAX_VALUE / FIELDS)
            throw new IOException("Invalid visual cell count");
        return count * FIELDS;
    }

    static VisualGrid legacy(byte[] cells) throws IOException {
        if (byteCount(cells.length / FIELDS) != cells.length)
            throw new IOException("Incomplete visual cell");
        return new VisualGrid(cells.clone());
    }

    static VisualGrid read(InputStream stream, int mapId, int count, long checksum) throws IOException {
        DataInputStream input = new DataInputStream(stream);
        if (mapId <= 0 || input.readInt() != MAGIC || input.readInt() != mapId || input.readInt() != count)
            throw new IOException("Wrong visual cell table for " + mapId);
        byte[] data = new byte[byteCount(count)];
        input.readFully(data);
        if (input.read() != -1) throw new IOException("Trailing visual cell data");
        CRC32 crc = new CRC32();
        crc.update(data);
        if (crc.getValue() != checksum) throw new IOException("Wrong visual cell checksum for " + mapId);
        return new VisualGrid(data);
    }

    int length() {
        return data.length / FIELDS;
    }

    int get(int tile, int field) {
        if (tile < 0 || tile >= length() || field < 0 || field >= FIELDS)
            throw new IndexOutOfBoundsException("Visual cell " + tile + ", field " + field);
        return data[tile * FIELDS + field] & 255;
    }
}

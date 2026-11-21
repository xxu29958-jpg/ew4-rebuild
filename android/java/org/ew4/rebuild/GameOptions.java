package org.ew4.rebuild;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import org.json.*;

/** Player settings. The committed AI choice applies when the next order is planned. */
final class GameOptions {
    final int music, sound, speed;
    final boolean grid, enhancedAi;

    GameOptions(int music, int sound, int speed, boolean grid, boolean enhancedAi) {
        if (music < 0 || music > 100 || sound < 0 || sound > 100 || speed < 1 || speed > 5)
            throw new IllegalArgumentException("Invalid game options");
        this.music = music;
        this.sound = sound;
        this.speed = speed;
        this.grid = grid;
        this.enhancedAi = enhancedAi;
    }

    static GameOptions fromJson(JSONObject data) throws JSONException {
        return new GameOptions(data.getInt("music"), data.getInt("sound"), data.getInt("speed"),
                               data.getBoolean("grid"), !data.has("enhancedAi") || data.getBoolean("enhancedAi"));
    }

    static GameOptions load(File directory, GameOptions defaults) throws IOException, JSONException {
        File file = new File(directory, "options.json");
        if (!file.exists())
            return defaults;
        JSONObject data = new JSONObject(new String(Files.readAllBytes(file.toPath()), StandardCharsets.UTF_8));
        if (data.getInt("version") != 1)
            throw new IOException("Unsupported game options version");
        return fromJson(data);
    }

    void save(File directory) throws IOException, JSONException {
        JSONObject data = new JSONObject().put("version", 1).put("music", music).put("sound", sound)
                              .put("speed", speed).put("grid", grid).put("enhancedAi", enhancedAi);
        File pending = new File(directory, "options.pending");
        try (FileOutputStream output = new FileOutputStream(pending)) {
            output.write(data.toString().getBytes(StandardCharsets.UTF_8));
            output.getFD().sync();
        }
        // Atomic replacement either retains the complete previous settings or publishes the complete new ones.
        // A failure leaves the pending evidence and is surfaced to the user; it never publishes in memory.
        Files.move(pending.toPath(), new File(directory, "options.json").toPath(),
                   StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    float animationRate(boolean computer) {
        // Original 0x9f250: only computer turns at levels 4 and 5 accelerate battle time.
        return computer && speed > 3 ? (speed - 1) * .5f : 1f;
    }

    long cameraDuration() {
        // Original velocity table is per nominal 60 Hz tick, not per millisecond.
        return Math.round(1000f / (60 * new float[] {.012f, .015f, .020f, .020f, .020f}[speed - 1]));
    }
}

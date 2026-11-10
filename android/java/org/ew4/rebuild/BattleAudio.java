package org.ew4.rebuild;

import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.media.*;
import android.util.Log;
import java.io.IOException;
import java.util.*;
import org.json.*;

/** Short original sound assets. Lifecycle and audio focus never drive game commands. */
final class BattleAudio {
    private final SoundPool pool;
    private final AudioManager manager;
    private final AudioFocusRequest focus;
    private final HashMap<String, Integer> samples = new HashMap<>();
    private final HashSet<Integer> ready = new HashSet<>(), streams = new HashSet<>();
    private boolean focused, interrupted;

    BattleAudio(Context context, JSONArray files) throws IOException, JSONException {
        manager = (AudioManager)context.getSystemService(Context.AUDIO_SERVICE);
        AudioAttributes attributes = new AudioAttributes.Builder()
                                         .setUsage(AudioAttributes.USAGE_GAME)
                                         .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                                         .build();
        pool = new SoundPool.Builder().setMaxStreams(8).setAudioAttributes(attributes).build();
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK)
                    .setAudioAttributes(attributes)
                    .setOnAudioFocusChangeListener(change -> {
                        if (change < 0) {
                            interrupted = true;
                            stop();
                            Log.i("EW4Audio", "Focus lost; current sounds stopped");
                        }
                    })
                    .build();
        pool.setOnLoadCompleteListener((p, sample, status) -> {
            if (status == 0) {
                ready.add(sample);
                Log.i("EW4Audio", "Loaded sample=" + sample);
            } else
                Log.e("EW4Audio", "Cannot decode sample=" + sample + " status=" + status);
        });
        try {
            for (int i = 0; i < files.length(); i++) {
                String name = files.getString(i);
                try (AssetFileDescriptor asset = context.getAssets().openFd("visual/" + name)) {
                    int sample = pool.load(asset, 1);
                    if (sample == 0)
                        throw new IOException("Cannot load original sound: " + name);
                    samples.put(name, sample);
                }
            }
        } catch (IOException | JSONException failure) {
            pool.release();
            throw failure;
        }
    }

    void beginAction() { interrupted = false; }

    void play(String name, long sequence, long at) {
        if (name.isEmpty() || interrupted)
            return;
        Integer sample = samples.get(name);
        if (sample == null || !ready.contains(sample)) {
            Log.w("EW4Audio", "Sound unavailable at action time: " + name);
            return;
        }
        if (!focused) {
            focused = manager.requestAudioFocus(focus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
            if (!focused) {
                interrupted = true;
                Log.i("EW4Audio", "Audio focus denied; action remains visual only");
                return;
            }
        }
        int stream = pool.play(sample, 1, 1, 1, 0, 1);
        if (stream == 0)
            Log.w("EW4Audio", "Playback rejected: " + name);
        else {
            streams.add(stream);
            Log.i("EW4Audio", "Played " + name + " sequence=" + sequence + " at=" + at + " stream=" + stream);
        }
    }

    void stop() {
        for (int stream : streams)
            pool.stop(stream);
        if (!streams.isEmpty())
            Log.i("EW4Audio", "Stopped action streams=" + streams.size());
        streams.clear();
        if (focused) {
            manager.abandonAudioFocusRequest(focus);
            focused = false;
        }
    }

    void release() {
        stop();
        pool.release();
    }
}

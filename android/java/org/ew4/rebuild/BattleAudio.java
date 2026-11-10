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
    private final Context context;
    private MediaPlayer music;
    private String musicSession = "", musicFile = "";
    private boolean foreground, prepared;
    private float musicVolume = .5f, soundVolume = .5f;
    private final AudioManager manager;
    private final AudioFocusRequest focus;
    private final HashMap<String, Integer> samples = new HashMap<>();
    private final HashSet<Integer> ready = new HashSet<>(), streams = new HashSet<>();
    private boolean focused, interrupted;

    BattleAudio(Context context, JSONArray files) throws IOException, JSONException {
        this.context = context;
        manager = (AudioManager)context.getSystemService(Context.AUDIO_SERVICE);
        AudioAttributes attributes = new AudioAttributes.Builder()
                                         .setUsage(AudioAttributes.USAGE_GAME)
                                         .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                                         .build();
        pool = new SoundPool.Builder().setMaxStreams(8).setAudioAttributes(attributes).build();
        focus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                    .setAudioAttributes(attributes)
                    .setOnAudioFocusChangeListener(change -> {
                        if (change < 0) {
                            interrupted = true;
                            focused = false;
                            stopStreams();
                            pauseMusic();
                            Log.i("EW4Audio", "Focus lost; playback paused");
                        } else if (change == AudioManager.AUDIOFOCUS_GAIN) {
                            focused = true;
                            resumeMusic();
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
        if (name.isEmpty() || interrupted || !foreground || soundVolume == 0)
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
        int stream = pool.play(sample, soundVolume, soundVolume, 1, 0, 1);
        if (stream == 0)
            Log.w("EW4Audio", "Playback rejected: " + name);
        else {
            streams.add(stream);
            Log.i("EW4Audio", "Played " + name + " sequence=" + sequence + " at=" + at + " stream=" + stream);
        }
    }

    private void stopStreams() {
        for (int stream : streams)
            pool.stop(stream);
        if (!streams.isEmpty())
            Log.i("EW4Audio", "Stopped action streams=" + streams.size());
        streams.clear();
    }

    void stop() {
        stopStreams();
        if (music == null && focused) {
            manager.abandonAudioFocusRequest(focus);
            focused = false;
        }
    }

    void volumes(int background, int effects) {
        musicVolume = background / 100f;
        soundVolume = effects / 100f;
        for (int stream : streams)
            pool.setVolume(stream, soundVolume, soundVolume);
        if (music != null)
            music.setVolume(musicVolume, musicVolume);
        if (musicVolume == 0)
            pauseMusic();
        else
            resumeMusic();
        Log.i("EW4Audio", "Volumes music=" + background + " effects=" + effects);
    }

    void foreground(boolean value) {
        foreground = value;
        if (value)
            resumeMusic();
        else {
            stopStreams();
            pauseMusic();
            if (focused) {
                manager.abandonAudioFocusRequest(focus);
                focused = false;
            }
        }
    }

    void scene(String session, int ended, String selectedMusic, long sequence) {
        String key = session + ":" + sequence + (ended == 0 ? ":defeat" : "");
        if (key.equals(musicSession))
            return;
        musicSession = key;
        if (music != null) {
            music.release();
            music = null;
        }
        prepared = false;
        if (session.isEmpty() || selectedMusic.isEmpty()) {
            musicFile = "";
            stop();
            return;
        }
        // C++ chooses once and commits its random-state change before publishing this event.
        if (!selectedMusic.matches("battle[1-4]\\.mp3"))
            throw new IllegalArgumentException("Invalid battle music event");
        musicFile = ended == 0 ? "defeat_music.mp3" : selectedMusic;
        MediaPlayer next = new MediaPlayer();
        music = next;
        try (AssetFileDescriptor asset = context.getAssets().openFd("visual/" + musicFile)) {
            next.setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME)
                                        .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build());
            next.setDataSource(asset.getFileDescriptor(), asset.getStartOffset(), asset.getLength());
            next.setLooping(ended != 0);
            next.setVolume(musicVolume, musicVolume);
            next.setOnPreparedListener(player -> {
                if (player != music)
                    return;
                prepared = true;
                Log.i("EW4Audio", "Music prepared " + musicFile);
                resumeMusic();
            });
            next.setOnErrorListener((player, what, extra) -> {
                Log.e("EW4Audio", "Music failed " + musicFile + " what=" + what + " extra=" + extra);
                if (player == music) {
                    prepared = false;
                    music = null;
                }
                player.release();
                return true;
            });
            next.prepareAsync();
        } catch (IOException failure) {
            music = null;
            next.release();
            Log.e("EW4Audio", "Music resource failed " + musicFile, failure);
        }
    }

    private void pauseMusic() {
        if (music != null && prepared && music.isPlaying()) {
            music.pause();
            Log.i("EW4Audio", "Music paused " + musicFile);
        }
    }

    private void resumeMusic() {
        if (!foreground || music == null || !prepared || musicVolume == 0)
            return;
        if (!focused)
            focused = manager.requestAudioFocus(focus) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
        if (focused && !music.isPlaying()) {
            music.start();
            Log.i("EW4Audio", "Music started " + musicFile);
        }
    }

    void release() {
        foreground(false);
        if (music != null) {
            music.release();
            music = null;
        }
        pool.release();
    }
}

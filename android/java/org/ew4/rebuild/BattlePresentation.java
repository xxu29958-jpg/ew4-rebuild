package org.ew4.rebuild;

import android.graphics.*;
import android.os.SystemClock;
import java.io.IOException;
import java.util.*;
import org.json.*;

/** A disposable animation of a committed command. Never changes or saves game state. */
final class BattlePresentation {
    final long sequence, started, duration;
    final int source, target;
    final boolean moving, counter;
    final int[] actor, receiver, path;
    private final BattlefieldArt art;
    private final BattleAudio audio;
    private final BattleEffects effects;
    private final String actorNation, receiverNation;
    private final int width;
    private final boolean world;
    private final float rate;
    private final long attackTime, counterTime;
    private final long[] actorClips, receiverClips;
    private final JSONArray damage;

    static int[] integers(JSONArray data) throws JSONException {
        if (data == null)
            return new int[0];
        int[] values = new int[data.length()];
        for (int i = 0; i < values.length; i++)
            values[i] = data.getInt(i);
        return values;
    }

    BattlePresentation(BattlefieldArt art, BattleAudio audio, JSONObject event, JSONObject countries, int width,
                       float rate, long cameraDelay)
        throws JSONException, IOException {
        this.art = art;
        this.audio = audio;
        this.width = width;
        world = art.tacticalOcean(width);
        this.rate = rate;
        sequence = event.getLong("sequence");
        source = event.getInt("source");
        target = event.getInt("target");
        moving = event.getString("kind").equals("move");
        counter = event.optBoolean("counter");
        actor = integers(event.getJSONArray("actor"));
        receiver = integers(event.optJSONArray("receiver"));
        path = integers(event.optJSONArray("path"));
        damage = event.optJSONArray("damage");
        actorNation = countries.optString(Integer.toString(actor[2]));
        receiverNation = receiver.length == 0 ? "" : countries.optString(Integer.toString(receiver[2]));
        if (moving && (path.length < 2 || path[0] != source || path[path.length - 1] != target))
            throw new JSONException("Committed movement has an invalid presentation path");
        actorClips = moving ? new long[3] : clips(actor, actorNation);
        receiverClips = !moving && counter ? clips(receiver, receiverNation) : new long[3];
        attackTime = actorClips[0];
        counterTime = receiverClips[0];
        effects = moving ? null : new BattleEffects(art, audio, sequence);
        if (effects != null) {
            effects.add(actor, actorNation, width, 0);
            if (counter)
                effects.add(receiver, receiverNation, width, attackTime);
            if (audio != null)
                audio.beginAction();
        }
        long animationDuration = moving ? (path.length - 1) * 180L
            : Math.max(Math.max(total(actorClips), attackTime + total(receiverClips)), effects.duration) + 650;
        duration = cameraDelay + Math.max(1, (long)Math.ceil(animationDuration / rate));
        started = SystemClock.uptimeMillis() + cameraDelay;
        android.util.Log.i("EW4Presentation", "started sequence=" + sequence + " duration=" + duration + " rate=" + rate);
    }

    private long[] clips(int[] unit, String nation) throws JSONException, IOException {
        return new long[] {Math.max(1, art.motionDuration(unit, nation, "attack")),
                           art.motionDuration(unit, nation, "reload"), art.motionDuration(unit, nation, "finish")};
    }
    private final FieldAftermath aftermath=new FieldAftermath();
    private long total(long[] clips) { return clips[0] + clips[1] + clips[2]; }
    void stop() {
        if (audio != null)
            audio.stop();
    }
    boolean replaces(int tile) { return tile == source || tile == target; }
    private float x(int tile) { return BattlefieldArt.worldX(tile, width); }
    private float y(int tile) { return BattlefieldArt.worldY(tile, width); }

    private void drawUnit(Canvas canvas, int[] unit, String nation, float x, float y, long time, long[] clips,
                          int playerCountry, int playerGroup) throws JSONException, IOException {
        int saved = canvas.save();
        canvas.translate(x, y);
        if (world) canvas.scale(BattlefieldArt.WORLD_FORMATION_SCALE,BattlefieldArt.WORLD_FORMATION_SCALE);
        String kind = moving && time >= 0 ? "move" : "ready";
        long frameTime = Math.max(0, time);
        if (time >= 0 && clips != null) {
            String[] names = {"attack", "reload", "finish"};
            for (int i = 0; i < clips.length; i++) {
                if (frameTime < clips[i]) {
                    kind = names[i];
                    break;
                }
                frameTime -= clips[i];
            }
        }
        art.unit(canvas, unit, nation, kind, frameTime);
        art.unitStatus(canvas, unit, playerCountry, playerGroup, false, world);
        canvas.restoreToCount(saved);
    }

    void draw(Canvas canvas, Map<Integer, int[]> settled, int playerCountry, int playerGroup)
        throws JSONException, IOException {
        long now = SystemClock.uptimeMillis();
        if (now < started) {
            // Show the command's initial participants while the camera arrives.
            // Settlement already happened; never replay it after this display wait.
            drawUnit(canvas, actor, actorNation, x(source), y(source), -1, null, playerCountry, playerGroup);
            if (receiver.length != 0 && receiver[4] >= 0)
                drawUnit(canvas, receiver, receiverNation, x(target), y(target), -1, null,
                         playerCountry, playerGroup);
            return;
        }
        long elapsed = Math.max(0, (long)((now - started) * rate));
        if (moving) {
            float step = Math.min(path.length - 1.001f, elapsed / 180f);
            int index = Math.max(0, (int)step);
            float fraction = Math.max(0, Math.min(1, step - index));
            int from = path[index], to = path[index + 1];
            actor[1] = settled.get(fraction < .5f ? from : to)[1];
            if (x(from) != x(to))
                actor[19] = x(to) > x(from) ? 1 : 0;
            drawUnit(canvas, actor, actorNation, x(from) + (x(to) - x(from)) * fraction,
                     y(from) + (y(to) - y(from)) * fraction, elapsed, null, playerCountry, playerGroup);
            return;
        }
        // Keep the struck unit available to perform its already-settled counterattack, even if it dies.
        // This affects presentation only; settlement and RNG already completed in C++.
        int[] finalActor = settled.get(source), finalReceiver = settled.get(target);
        long defenderResolved = attackTime + counterTime;
        boolean actorAlive = finalActor != null && finalActor[4] >= 0;
        boolean receiverAlive = finalReceiver != null && finalReceiver[4] >= 0;
        if (elapsed < defenderResolved || actorAlive)
            drawUnit(canvas, elapsed >= defenderResolved && actorAlive ? finalActor : actor, actorNation,
                     x(source), y(source), elapsed, actorClips, playerCountry, playerGroup);
        if (elapsed < defenderResolved || receiverAlive)
            drawUnit(canvas, elapsed >= defenderResolved && receiverAlive ? finalReceiver : receiver,
                     receiverNation, x(target), y(target), counter ? elapsed - attackTime : -1,
                     counter ? receiverClips : null, playerCountry, playerGroup);
        effects.draw(canvas, elapsed);
        if (receiver.length>4 && receiver[4]>=0 && !receiverAlive)
            aftermath.draw(canvas,x(target),y(target),elapsed-defenderResolved,receiver[1]==1);
        if (counter && actor[4]>=0 && !actorAlive)
            aftermath.draw(canvas,x(source),y(source),elapsed-defenderResolved,actor[1]==1);
        for (int i = 0; damage != null && i < damage.length(); i++) {
            JSONArray step = damage.getJSONArray(i);
            int tile = step.getInt(0), amount = step.getInt(1);
            long at = tile == source ? defenderResolved : attackTime;
            long age = elapsed - at;
            if (age < 0 || age > 650)
                continue;
            String number = "-" + amount;
            art.text(canvas, "font_char_3", number, x(tile) - art.textWidth("font_char_3", number) / 2,
                     y(tile) - 40 - age / 45f, Color.WHITE);
        }
    }
}

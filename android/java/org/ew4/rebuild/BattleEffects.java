package org.ew4.rebuild;

import android.graphics.*;
import android.util.Log;
import java.io.IOException;
import java.util.*;
import org.json.*;

/**
 * Original effect data with independent presentation-only particles and random draws.
 * Particle interpolation/physics are provisional until matched against original frames.
 */
final class BattleEffects {
    private static final String[] COLORS = {"r", "g", "b", "a"};
    private static final int[] COLOR_SHIFTS = {16, 8, 0, 24};
    private final BattlefieldArt art;
    private final BattleAudio audio;
    private final long sequence;
    private float scale=1;
    private final ArrayList<Cue> cues = new ArrayList<>();
    long duration;

    BattleEffects(BattlefieldArt art, BattleAudio audio, long sequence) {
        this.art = art;
        this.audio = audio;
        this.sequence = sequence;
    }

    long add(int[] unit, String nation, int width, long start) throws JSONException, IOException {
        scale=art.tacticalOcean(width)?BattlefieldArt.WORLD_FORMATION_SCALE:1;
        JSONArray timeline = art.effectTimeline(unit, nation);
        float[] anchor = art.effectAnchor(unit, nation);
        CampaignInfantry figure=art.infantryFigure(nation,unit[17],art.tacticalOcean(width));
        CampaignForces force=art.forces(nation,art.tacticalOcean(width));
        PointF muzzle=figure!=null || force!=null ? new PointF() : null;
        long originalDuration = art.originalEffectDuration();
        Random random = new Random(sequence * 1000003L + unit[0]);
        long firstCue = Long.MAX_VALUE;
        for (int i = 0; i < timeline.length(); i++) {
            JSONObject event = timeline.getJSONObject(i);
            Cue cue = new Cue();
            cue.at = start + Math.round(event.getDouble("at") * 1000);
            cue.worldX = BattlefieldArt.worldX(unit[0], width);
            cue.worldY = BattlefieldArt.worldY(unit[0], width);
            cue.x = anchor[0] + (float)event.getDouble("x");
            cue.y = anchor[1] + (float)event.getDouble("y");
            if (muzzle!=null) {
                int files=CampaignForces.visibleCount(unit[17],unit[18],unit[5],unit[6]);
                if (figure!=null) figure.gunfire(muzzle,unit[17],files,unit[19]!=0,i);
                else force.gunfire(muzzle,unit[17],files,unit[19]!=0,i);
                cue.x=2*muzzle.x;
                cue.y=2*muzzle.y;
            }
            cue.sound = event.getString("sound");
            String effect = event.getString("name");
            if (!effect.isEmpty() || !cue.sound.isEmpty()) firstCue=Math.min(firstCue,cue.at-start);
            if (!effect.isEmpty() && originalDuration > 0) {
                cue.originalDuration = originalDuration;
                duration = Math.max(duration, cue.at + originalDuration);
            } else if (!effect.isEmpty()) {
                JSONArray emitters = art.particles(effect);
                for (int e = 0; e < emitters.length(); e++) {
                    Emitter emitter = new Emitter(emitters.getJSONObject(e));
                    double emitted = 0;
                    int count = 0;
                    // Integrate the source emission-rate curve at fixed 10 ms intervals,
                    // independent of frame rate. This does not consume the battle RNG.
                    for (double t = 0; t < emitter.duration; t += .01) {
                        double end = Math.min(t + .01, emitter.duration);
                        emitted +=
                            (emitter.emission.value(t, "quantity") + emitter.emission.value(end, "quantity")) *
                            (end - t) / 2;
                        while (count < (int)emitted) {
                            Particle particle = new Particle(emitter, end, event.getDouble("rot"), random);
                            cue.particles.add(particle);
                            duration = Math.max(duration, cue.at + (long)Math.ceil((end + particle.life) * 1000));
                            count++;
                        }
                    }
                }
            }
            duration = Math.max(duration, cue.at);
            cues.add(cue);
        }
        Log.i("EW4Effects", "sequence=" + sequence + " tile=" + unit[0] + " cues=" + timeline.length());
        return firstCue == Long.MAX_VALUE ? 0 : firstCue;
    }

    void draw(Canvas canvas, long elapsed) throws JSONException, IOException {
        for (Cue cue : cues) {
            long age = elapsed - cue.at;
            if (age < 0)
                continue;
            if (!cue.fired) {
                cue.fired = true;
                if (audio != null && age < 150)
                    audio.play(cue.sound, sequence, cue.at);
                else if (!cue.sound.isEmpty())
                    Log.w("EW4Audio", "Skipped late sound " + cue.sound + " age=" + age);
            }
            int saved = canvas.save();
            canvas.translate(cue.worldX, cue.worldY);
            canvas.scale(scale,scale);
            if (cue.originalDuration > 0 && age < cue.originalDuration)
                art.originalEffect(canvas, age, cue.x * .5f, cue.y * .5f);
            canvas.scale(.5f, .5f);
            canvas.translate(cue.x, cue.y);
            for (Particle particle : cue.particles)
                particle.draw(canvas, age / 1000d);
            canvas.restoreToCount(saved);
        }
    }

    private static final class Cue {
        long at;
        long originalDuration;
        float worldX, worldY, x, y;
        String sound;
        boolean fired;
        final ArrayList<Particle> particles = new ArrayList<>();
    }

    private static final class Track {
        final JSONObject[] nodes;
        final double[] positions;
        Track(JSONArray data, String position) throws JSONException {
            nodes = new JSONObject[data.length()];
            positions = new double[data.length()];
            for (int i = 0; i < nodes.length; i++) {
                nodes[i] = data.getJSONObject(i);
                positions[i] = nodes[i].getDouble(position);
            }
        }
        double value(double position, String channel) {
            if (position <= positions[0])
                return nodes[0].optDouble(channel, 1);
            for (int i = 1; i < nodes.length; i++)
                if (position < positions[i]) {
                    double fraction = (position - positions[i - 1]) / (positions[i] - positions[i - 1]);
                    return nodes[i - 1].optDouble(channel, 1) * (1 - fraction) +
                        nodes[i].optDouble(channel, 1) * fraction;
                }
            return nodes[nodes.length - 1].optDouble(channel, 1);
        }
        double integral(double end, String channel, boolean acceleration) {
            double sum = 0, start = 0;
            for (int i = 0; start < end; i++) {
                double stop = i < positions.length ? Math.min(end, positions[i]) : end;
                if (stop <= start)
                    continue;
                double a = value(start, channel), b = value(stop, channel), length = stop - start;
                double area = (a + b) * length / 2;
                sum += acceleration ? (end - start) * area - length * length * (a / 2 + (b - a) / 3) : area;
                start = stop;
            }
            return sum;
        }
    }

    private static final class Emitter {
        final JSONObject data;
        final Track emission, lifetime;
        final String image;
        final boolean add, area;
        final double duration, width, height, emitterWidth, emitterHeight;
        Emitter(JSONObject data) throws JSONException {
            this.data = data;
            duration = data.getDouble("life");
            JSONObject settings = data.getJSONObject("settings"), sprite = data.getJSONObject("image");
            area = settings.getString("type").equals("area");
            emitterWidth = settings.optDouble("width", 0);
            emitterHeight = settings.optDouble("height", 0);
            image = sprite.getString("file");
            add = sprite.getString("blend").equals("add");
            width = sprite.getDouble("width");
            height = sprite.getDouble("height");
            emission = new Track(data.getJSONArray("timetrack"), "time");
            lifetime = new Track(data.getJSONArray("lifetrack"), "life");
        }
        double range(String name, Random random) throws JSONException {
            JSONArray pair = data.getJSONArray(name + "Range");
            double min = pair.getDouble(0), max = pair.getDouble(1);
            return min + (max - min) * random.nextDouble();
        }
    }

    private final class Particle {
        final Emitter emitter;
        final double born, life, angle, rotation, speed, gravity, scale, rotationSpeed, x, y;
        final double[] color = new double[4];
        Particle(Emitter emitter, double born, double direction, Random random) throws JSONException {
            this.emitter = emitter;
            this.born = born;
            life = emitter.range("life", random);
            angle = Math.toRadians(emitter.range("angle", random) + direction);
            rotation = emitter.range("rotangle", random) + direction;
            speed = emitter.range("speed", random);
            gravity = emitter.range("gravity", random);
            scale = emitter.range("scale", random);
            rotationSpeed = emitter.range("rotspeed", random);
            double localX = emitter.area ? (random.nextDouble() - .5) * emitter.emitterWidth : 0;
            double localY = emitter.area ? (random.nextDouble() - .5) * emitter.emitterHeight : 0;
            double radians = Math.toRadians(direction);
            x = localX * Math.cos(radians) - localY * Math.sin(radians);
            y = localX * Math.sin(radians) + localY * Math.cos(radians);
            for (int i = 0; i < 4; i++)
                color[i] = emitter.range(COLORS[i], random);
        }
        void draw(Canvas canvas, double elapsed) throws JSONException, IOException {
            double age = elapsed - born;
            if (age < 0 || age >= life)
                return;
            double fraction = age / life;
            Track curve = emitter.lifetime;
            double distance = speed * life * curve.integral(fraction, "speed", false);
            double fall = gravity * life * life * curve.integral(fraction, "gravity", true);
            float size = (float)(scale * curve.value(fraction, "scale"));
            int rgba = 0;
            for (int i = 0; i < 4; i++) {
                int component = (int)Math.max(0, Math.min(255, color[i] * curve.value(fraction, COLORS[i])));
                rgba |= component << COLOR_SHIFTS[i];
            }
            int saved = canvas.save();
            canvas.translate((float)(x + Math.cos(angle) * distance),
                             (float)(y + Math.sin(angle) * distance + fall));
            canvas.rotate((float)(rotation + rotationSpeed * life * curve.integral(fraction, "rotspeed", false)));
            art.particle(canvas, emitter.image, (float)emitter.width * size, (float)emitter.height * size, rgba,
                         emitter.add);
            canvas.restoreToCount(saved);
        }
    }
}

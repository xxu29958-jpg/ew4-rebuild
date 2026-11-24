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
    private final JSONArray damage, captured;
    private boolean aimCounter;
    private int[] counterFormation;
    private final FieldMotion.Track track;
    private final FieldMotion.Shot shot, returnShot;
    private final long launch, counterLaunch;
    private final long endTime;
    private long deferredTime;
    private final Paint marks=new Paint(Paint.ANTI_ALIAS_FLAG);
    private float roll;
    private float shake;
    private final FieldMotion.Files files=new FieldMotion.Files();
    private float obstacleX,obstacleY,clearance,retreat;
    private final FieldMotion.Pennant pennant=new FieldMotion.Pennant();
    private static final String[] CLIPS = {"attack","reload","finish"};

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
        if (!moving && world && x(source)!=x(target)) {
            int direction=x(target)>x(source) ? 1 : 0;
            if (actor[17]<14 && art.forces(actorNation,world)!=null)
                actor[19]=direction;
            aimCounter=counter && receiver[17]<14 && art.forces(receiverNation,world)!=null;
            if (receiver.length > 19 && receiver[17]<14 && art.forces(receiverNation,world)!=null)
                receiver[19]=1-direction;
        }
        if (moving && (path.length < 2 || path[0] != source || path[path.length - 1] != target))
            throw new JSONException("Committed movement has an invalid presentation path");
        actorClips = moving ? new long[3] : clips(actor, actorNation);
        receiverClips = !moving && counter ? clips(receiver, receiverNation) : new long[3];
        captured=event.optJSONArray("captured");
        track=event.has("track") ? new FieldMotion.Track(event.getJSONArray("track")) : null;
        shot=event.optJSONObject("shot")==null ? null : new FieldMotion.Shot(event.getJSONObject("shot"),sequence);
        returnShot=event.optJSONObject("returnShot")==null ? null : new FieldMotion.Shot(event.getJSONObject("returnShot"),sequence);
        effects = moving ? null : new BattleEffects(art, audio, sequence);
        if (effects != null) {
            launch=effects.add(actor,actorNation,width,0);
            attackTime=shot==null ? actorClips[0] : launch+shot.flight;
            counterLaunch=counter ? effects.add(receiver,receiverNation,width,attackTime) : 0;
            counterTime=returnShot==null ? receiverClips[0] : counterLaunch+returnShot.flight;
            if (audio != null)
                audio.beginAction();
        } else {
            launch=counterLaunch=attackTime=counterTime=0;
        }
        long animationDuration = moving ? (path.length-1)*180L + (captured!=null && captured.length()>0 ? 400 : 0)
            : Math.max(Math.max(total(actorClips),attackTime+Math.max(counterTime,total(receiverClips))),effects.duration)+650;
        duration = cameraDelay + Math.max(1, (long)Math.ceil(animationDuration / rate));
        started = SystemClock.uptimeMillis() + cameraDelay;
        endTime = started + duration - cameraDelay;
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
    long remainingDisplayTime() {
        long remaining=endTime+(long)Math.ceil(deferredTime/(double)rate)-SystemClock.uptimeMillis();
        if ((shot!=null && !shot.arrived) || (returnShot!=null && !returnShot.arrived))
            return Math.max(24,remaining);
        return Math.max(0,remaining);
    }
    private float x(int tile) { return BattlefieldArt.worldX(tile, width); }
    private float y(int tile) { return BattlefieldArt.worldY(tile, width); }

    private void drawUnit(Canvas canvas, int[] unit, String nation, float x, float y, long time, long[] clips,
                          int playerCountry, int playerGroup) throws JSONException, IOException {
        boolean entrenched = !moving && unit.length > 26 && unit[9] < 0 && unit[26] >= 0 && unit[1] != 1;
        float fortPhi = entrenched
                ? TrenchRenderer.groundAngleBetween(unit[0], unit[0] == target ? source : target, width) : 0f;
        int fortSoil = entrenched ? art.soilColor(x, y) : 0;

        int saved = canvas.save();
        canvas.translate(x, y);
        if (entrenched) {
            art.trenches.drawDirectionalParapet(canvas, unit, fortSoil, fortPhi, true, false, 0);
        }
        int bodySave = canvas.save();
        if (entrenched) canvas.translate(0f, 4.2f);
        float fScale = (world ? BattlefieldArt.WORLD_FORMATION_SCALE : 1f) * (entrenched ? 0.88f : 1f);
        canvas.scale(fScale, fScale);
        String kind = moving && time >= 0 ? "move" : "ready";
        long frameTime = Math.max(0, time);
        if (time >= 0 && clips != null) {
            for (int i = 0; i < clips.length; i++) {
                if (frameTime < clips[i]) {
                    kind = CLIPS[i];
                    break;
                }
                frameTime -= clips[i];
            }
        }
        int model=canvas.save();
        if (world && time>=0) {
            if (moving) {
            shake = 0f;
                canvas.rotate(roll);
                if (unit[1]!=1) canvas.translate(0,-1.6f*(float)Math.abs(Math.sin(time/54.0)));
            } else {
                boolean primary=unit[0]==source;
                FieldMotion.Shot firing=primary ? shot : returnShot;
                long muzzle=primary ? launch : counterLaunch;
                float facing=unit[19]!=0 ? 1f : -1f;
                if (firing!=null) {
                    float response=FieldMotion.spring(time-muzzle);
                    canvas.translate(-facing*6f*firing.recoil*response,0);
                    if (firing.broadside) canvas.rotate(-facing*5f*firing.recoil*response);
                } else if (unit[4]<=1 && clips!=null && clips[0]>0 && time<clips[0]) {
                    float charge=(float)Math.sin(Math.PI*time/clips[0]);
                    canvas.translate(facing*charge*(unit[4]==1 ? 15f : 8f),-1.5f*charge);
                }
            }
        }
        int type=unit[17];
        if (world && unit[1]!=1 && (type<5 || (type>=6 && type<=8)) && (clearance>0 || retreat>0)) {
            int count=CampaignForces.visibleCount(type,unit[18],unit[5],unit[6]);
            files.place(type,count,obstacleX,obstacleY,clearance,retreat);
            art.unit(canvas,unit,nation,kind,frameTime,0,0,0,world,files);
        } else art.unit(canvas, unit, nation, kind, frameTime, world);
        if (track!=null && moving && time>=0 && (unit[1]==1 || unit[11]>=0)) {
            int color=unit[2]==playerCountry ? 0xff80b6db : unit[3]==playerGroup ? 0xffa2c49b : 0xffdd8271;
            pennant.draw(canvas,time,roll,unit[19]!=0 ? 1 : -1,color);
        }
        canvas.restoreToCount(model);
        canvas.restoreToCount(bodySave);
        if (entrenched) {
            art.trenches.drawDirectionalParapet(canvas, unit, fortSoil, fortPhi, false, true, 0);
        }
        int stSave = canvas.save();
        if (world) canvas.scale(BattlefieldArt.WORLD_FORMATION_SCALE, BattlefieldArt.WORLD_FORMATION_SCALE);
        art.unitStatus(canvas, unit, playerCountry, playerGroup, false, world, nation);
        canvas.restoreToCount(stSave);
        canvas.restoreToCount(saved);
    }

    float currentShake() { return shake; }
    void draw(Canvas canvas, Map<Integer, int[]> settled, int playerCountry, int playerGroup)
        throws JSONException, IOException {
        drawAt(canvas,settled,playerCountry,playerGroup,SystemClock.uptimeMillis());
    }
    void drawAt(Canvas canvas,Map<Integer,int[]> settled,int playerCountry,int playerGroup,long now)
        throws JSONException, IOException {
        if (now < started) {
            shake = 0f;
            // Show the command's initial participants while the camera arrives.
            // Settlement already happened; never replay it after this display wait.
            drawUnit(canvas, actor, actorNation, x(source), y(source), -1, null, playerCountry, playerGroup);
            if (receiver.length != 0 && receiver[4] >= 0)
                drawUnit(canvas, receiver, receiverNation, x(target), y(target), -1, null,
                         playerCountry, playerGroup);
            return;
        }
        long requested=Math.max(0,(long)((now-started)*rate)-deferredTime);
        long elapsed=shot==null ? requested : shot.drawableTime(requested,launch);
        if (returnShot!=null) elapsed=returnShot.drawableTime(elapsed,attackTime+counterLaunch);
        // Preserve a visible flight and impact across slow frames. Units, effects,
        // damage text and the answering shot all follow this presentation clock.
        deferredTime+=requested-elapsed;
        if (moving) {
            shake = 0f;
            float step = Math.min(path.length-1, elapsed/180f);
            int index = Math.min(path.length-2,(int)step);
            float fraction = Math.max(0, Math.min(1, step - index));
            int from = path[index], to = path[index + 1];
            actor[1] = settled.get(fraction < .5f ? from : to)[1];
            if (x(from) != x(to))
                actor[19] = x(to) > x(from) ? 1 : 0;
            float phase=step/(path.length-1);
            float px=track==null ? x(from)+(x(to)-x(from))*fraction : track.x(phase);
            float py=track==null ? y(from)+(y(to)-y(from))*fraction : track.y(phase);
            roll=track==null ? 0 : track.roll(phase);
            clearance=0;
            if (track!=null && actor[1]!=1 && phase>0 && phase<1) {
                // Friendly occupied hexes are traversable. Separate the individual
                // figures around the formation actually standing on this part of the route.
                int crossing=fraction<.5f ? from : to;
                int[] occupant=settled.get(crossing);
                if (crossing!=source && crossing!=target && occupant!=null && occupant[4]>=0) {
                    float scale=BattlefieldArt.WORLD_FORMATION_SCALE;
                    obstacleX=(x(crossing)-px)/scale*(actor[19]!=0 ? 1 : -1);
                    obstacleY=(y(crossing)-py)/scale+4;
                    clearance=(occupant[4]==1 ? 19 : 15)*Math.max(0,1-2*Math.abs(step-Math.round(step)));
                }
            }
            if (track!=null && actor[1]==1 && phase>0 && phase<1) {
                marks.setColor(0xaae4f2ef);
                marks.setStrokeWidth(1.4f);
                float tail=Math.max(0,phase-.12f/(path.length-1));
                float dx=track.x(tail)-px, dy=track.y(tail)-py;
                canvas.drawLine(px,py+3,px+dx-dy*.35f,py+3+dy+dx*.35f,marks);
                canvas.drawLine(px,py+3,px+dx+dy*.35f,py+3+dy-dx*.35f,marks);
            }
            drawUnit(canvas, actor, actorNation, px,py,elapsed,null,playerCountry,playerGroup);
            if (captured!=null && phase==1) {
                marks.setStyle(Paint.Style.STROKE);
                marks.setStrokeWidth(2);
                marks.setColor(0xffe5c67d);
                for (int i=0;i<captured.length();i++) {
                    int tile=captured.getJSONArray(i).getInt(0);
                    canvas.drawCircle(x(tile),y(tile),18+(elapsed-(path.length-1)*180)/32f,marks);
                }
                marks.setStyle(Paint.Style.FILL);
            }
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
        if (elapsed < defenderResolved || receiverAlive) {
            float recoil=0;
            if (world && elapsed>=attackTime && receiverAlive) {
                float direction=x(target)>=x(source) ? 1 : -1;
                recoil=direction*FieldMotion.spring(elapsed-attackTime)*6;
                if (finalReceiver[15]==-3 && receiver[15]!=-3) {
                    float retreat=Math.min(1,(elapsed-attackTime)/600f);
                    recoil+=direction*10*(float)Math.sin(Math.PI*retreat);
                }
            }
            int[] displayed=elapsed>=attackTime && receiverAlive ? finalReceiver : receiver;
            if (aimCounter && displayed==finalReceiver && elapsed<defenderResolved && displayed[19]!=receiver[19]) {
                if (counterFormation==null) {
                    counterFormation=displayed.clone();
                    counterFormation[19]=receiver[19];
                }
                displayed=counterFormation;
            }
            if (world && receiverAlive && finalReceiver[15]==-3 && receiver[15]!=-3 &&
                elapsed>=defenderResolved && elapsed<defenderResolved+600)
                retreat=(float)Math.sin(Math.PI*(elapsed-defenderResolved)/600);
            drawUnit(canvas, displayed,
                     receiverNation, x(target)+recoil, y(target), counter ? elapsed - attackTime : -1,
                     counter ? receiverClips : null, playerCountry, playerGroup);
            retreat=0;
        }
        effects.draw(canvas, elapsed);
        if (shot!=null) shot.draw(canvas,elapsed-launch,receiver[1]==1);
        if (returnShot!=null) returnShot.draw(canvas,elapsed-attackTime-counterLaunch,actor[1]==1);
        float activeShake = shot == null ? 0f : shot.impactShake(elapsed - launch);
        if (activeShake == 0f && returnShot != null) {
            activeShake = returnShot.impactShake(elapsed - attackTime - counterLaunch);
        }
        shake = activeShake;
        if (receiver.length>4 && receiver[4]>=0 && !receiverAlive)
            aftermath.draw(canvas,x(target),y(target),elapsed-defenderResolved,receiver[1]==1);
        if (counter && actor[4]>=0 && !actorAlive)
            aftermath.draw(canvas,x(source),y(source),elapsed-defenderResolved,actor[1]==1);
        marks.setTypeface(Typeface.create("serif", Typeface.BOLD));
        marks.setTextAlign(Paint.Align.CENTER);
        for (int i = 0; damage != null && i < damage.length(); i++) {
            JSONArray step = damage.getJSONArray(i);
            int tile = step.getInt(0), amount = step.getInt(1);
            if (amount<=0) continue;
            long at = tile == source ? defenderResolved : attackTime;
            long age = elapsed - at;
            if (age < 0 || age > 720)
                continue;
            float progress = age / 720f;
            float easeOut = 1f - (1f - progress) * (1f - progress);
            float pop = age < 90 ? 0.72f + 0.38f * (age / 90f) : 1.0f;
            int alpha = progress > 0.72f ? Math.round(255f * (1f - progress) / 0.28f) : 255;
            String number = "-" + amount;
            float bx = x(tile), by = y(tile) - 34f - easeOut * 16f;
            marks.setTextSize(13.5f);
            float bw = Math.max(24f, marks.measureText(number) + 10f);
            int dSave = canvas.save();
            canvas.translate(bx, by);
            canvas.scale(pop, pop);
            marks.setStyle(Paint.Style.FILL);
            marks.setColor(0x660b0705);
            marks.setAlpha(Math.round(alpha * 0.42f));
            canvas.drawRoundRect(-bw * 0.5f + 0.8f, -8.5f, bw * 0.5f + 0.8f, 8.2f, 3.2f, 3.2f, marks);
            marks.setColor(0xff841d17);
            marks.setAlpha(Math.round(alpha * 0.92f));
            canvas.drawRoundRect(-bw * 0.5f, -9.5f, bw * 0.5f, 7.0f, 3.2f, 3.2f, marks);
            marks.setStyle(Paint.Style.STROKE);
            marks.setStrokeWidth(0.95f);
            marks.setColor(0xffe7c473);
            marks.setAlpha(alpha);
            canvas.drawRoundRect(-bw * 0.5f, -9.5f, bw * 0.5f, 7.0f, 3.2f, 3.2f, marks);
            marks.setStyle(Paint.Style.FILL);
            marks.setColor(0xfffff3d6);
            marks.setAlpha(alpha);
            canvas.drawText(number, 0f, 3.2f, marks);
            canvas.restoreToCount(dSave);
        }
        marks.setAlpha(255);
    }
}

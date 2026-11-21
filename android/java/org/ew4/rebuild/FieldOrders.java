package org.ew4.rebuild;

import android.graphics.*;
import android.util.SparseIntArray;
import java.util.Set;
import org.json.*;

/** Non-committing preview of the exact predecessor chain returned by the movement search. */
final class FieldOrders {
    private final Paint pen=new Paint(Paint.ANTI_ALIAS_FLAG);
    private final SparseIntArray indices=new SparseIntArray();
    private final Path path=new Path();
    private final Path reachable=new Path(), perimeter=new Path(), hostile=new Path(), cell=new Path();
    private int[] tiles={}, parents={};
    private int distance;
    void load(JSONArray nodes) throws JSONException {
        indices.clear(); path.rewind(); distance=0;
        tiles=new int[nodes.length()];parents=new int[nodes.length()];
        for(int i=0;i<nodes.length();i++){
            JSONArray node=nodes.getJSONArray(i);
            tiles[i]=node.getInt(0);parents[i]=node.getInt(1);
            if(parents[i]>=i || (parents[i]<0 && i!=0))throw new JSONException("Invalid movement predecessor "+i);
            indices.put(tiles[i],i);
        }
    }
    boolean preview(int target,int width) {
        int index=indices.get(target,-1);
        if(index<=0)return false;
        path.rewind();distance=0;
        while(index>=0){
            float x=BattlefieldArt.worldX(tiles[index],width),y=BattlefieldArt.worldY(tiles[index],width);
            if(distance==0)path.moveTo(x,y);else path.lineTo(x,y);
            index=parents[index];distance++;
        }
        distance--;return true;
    }
    int steps(){return distance;}
    void setDestinations(Set<Integer> destinations,Set<Integer> targets,int width) {
        hostile.rewind();
        for(int id:targets){
            BattlefieldBackground.tileShape(cell,BattlefieldArt.worldX(id,width),BattlefieldArt.worldY(id,width));
            hostile.addPath(cell);
        }
        reachable.rewind();
        perimeter.rewind();
        for (int id:destinations) {
            float x=BattlefieldArt.worldX(id,width), y=BattlefieldArt.worldY(id,width);
            BattlefieldBackground.tileShape(cell,x,y);
            reachable.addPath(cell);
            for (int side=0;side<6;side++) {
                if (!destinations.contains(BattlefieldBackground.neighbor(id,side,width)))
                    BattlefieldBackground.appendSide(perimeter,x,y,side);
            }
        }
    }

    void drawReach(Canvas canvas) {
        if (reachable.isEmpty() && hostile.isEmpty()) return;
        pen.setStyle(Paint.Style.FILL);pen.setColor(0x654baee8);
        canvas.drawPath(reachable,pen);
        pen.setStyle(Paint.Style.STROKE);pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeWidth(1.35f);pen.setColor(0xd2c6f5ff);canvas.drawPath(reachable,pen);
        pen.setStrokeWidth(3.9f);pen.setColor(0xff245581);canvas.drawPath(perimeter,pen);
        pen.setStrokeWidth(1.65f);pen.setColor(0xffeffaff);canvas.drawPath(perimeter,pen);
        pen.setStyle(Paint.Style.FILL);pen.setColor(0x67e35935);canvas.drawPath(hostile,pen);
        pen.setStyle(Paint.Style.STROKE);pen.setStrokeWidth(2.1f);pen.setColor(0xffffae6c);canvas.drawPath(hostile,pen);
    }
    void draw(Canvas canvas){
        if(distance==0)return;
        pen.setStyle(Paint.Style.STROKE);pen.setStrokeJoin(Paint.Join.ROUND);pen.setStrokeCap(Paint.Cap.ROUND);
        pen.setStrokeWidth(4.2f);pen.setColor(0xff3b5149);canvas.drawPath(path,pen);
        pen.setStrokeWidth(2.1f);pen.setColor(0xffffde9f);canvas.drawPath(path,pen);
    }
    void attackTarget(Canvas canvas,float x,float y){
        pen.setStyle(Paint.Style.STROKE);pen.setStrokeCap(Paint.Cap.ROUND);
            for(int i=0;i<4;i++){
                pen.setStrokeWidth(3.8f);pen.setColor(0xfffbdfad);
                canvas.drawArc(x-23,y-17,x+23,y+17,19+90*i,39,false,pen);
                pen.setStrokeWidth(2);pen.setColor(0xff9e4233);
                canvas.drawArc(x-23,y-17,x+23,y+17,19+90*i,39,false,pen);
            }
    }
}


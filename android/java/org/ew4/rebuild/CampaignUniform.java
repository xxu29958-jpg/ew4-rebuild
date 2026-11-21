package org.ew4.rebuild;

import android.graphics.*;

/** Dress references and the scope of each reconstruction are in the 1805 map credits. */
enum CampaignUniform {
    STOCK, ZHOUSHAN, JINGASA, JEOLLIP, MARATHA_RIDER, AKALI, HAITI_PRIVATE, BAVARIAN_LINE;

    static CampaignUniform forArmy(String country, int army) {
        if (country.equals("mhr") && army==6) return MARATHA_RIDER;
        if (country.equals("sik") && army==8) return AKALI;
        if (country.equals("bav") && army==1) return BAVARIAN_LINE;
        // These references depict ordinary foot soldiers. Guard and mounted
        // formations retain their own kit until their dress is separately identified.
        if (army < 0 || army > 2) return STOCK;
        switch (country) {
            case "chi": return ZHOUSHAN;
            case "jap": return JINGASA;
            case "kor": return JEOLLIP;
            case "hai": return HAITI_PRIVATE;
            default: return STOCK;
        }
    }

    enum Part {
        HEADGEAR, FACE, JACKET, SLEEVE, BREECHES, HAND, OTHER;

        static Part from(String sprite) {
            String name = sprite.toLowerCase(java.util.Locale.ROOT);
            if (name.contains("hat") || name.contains("帽")) return HEADGEAR;
            if (name.contains("face") || name.contains("脸")) return FACE;
            if (name.contains("coat") || name.contains("衣服")) return JACKET;
            if (name.contains("thigh") || name.contains("hip") || name.contains("大腿")) return BREECHES;
            if (name.contains("arm upper") || name.contains("arm low") || name.contains("袖")) return SLEEVE;
            if (name.contains("hand") || name.contains("手部")) return HAND;
            return OTHER;
        }
    }

    boolean hasPlate(Part part) {
        return (this == ZHOUSHAN || this == HAITI_PRIVATE) && (part == Part.JACKET || part == Part.FACE);
    }

    void fitPart(Part part, RectF rect) {
        if (this == STOCK) return;
        if (part == Part.HEADGEAR) headBounds(rect);
        if (part == Part.JACKET && this == ZHOUSHAN) {
            rect.inset(-.055f * rect.width(),0);
            rect.bottom += .40f * rect.height();
        }
    }

    private void headBounds(RectF rect) {
        boolean wrapped = this == AKALI || this == MARATHA_RIDER;
        float width = Math.max(rect.width(),rect.height()) * (wrapped ? .86f : 1.14f);
        float height = width * (this == JINGASA ? .41f : this == AKALI || this == HAITI_PRIVATE ? 1.12f : .59f);
        float center = rect.centerX(), brim = rect.bottom;
        rect.set(center-width/2,brim-height,center+width/2,brim);
    }

    void drawCap(Canvas c, RectF box, Bitmap cap, Paint ink, Path path) {
        if (this == ZHOUSHAN) {
            ink.setColor(0xffffffff);
            c.drawBitmap(cap,null,box,ink);
            return;
        }
        int saved = c.save();
        c.translate(box.left,box.top);
        c.scale(box.width()/32,box.height()/18);
        path.rewind();
        if (this == AKALI || this == MARATHA_RIDER) {
            int cloth = this==AKALI ? 0xff263b55 : 0xffead9b0;
            ink.setColor(cloth);
            path.moveTo(1,13); path.quadTo(1,5,10,3); path.quadTo(18,-3,24,3);
            path.quadTo(32,6,31,14); path.quadTo(20,21,1,13);
            c.drawPath(path,ink);
            ink.setColor(this==AKALI ? 0xffa0a2a0 : 0xffb7986f);
            c.drawLine(3,12,25,5,ink); c.drawLine(7,15,29,8,ink);
            if (this==AKALI) c.drawLine(4,11,29,11,ink);
        } else if (this == BAVARIAN_LINE) {
            ink.setColor(0xff303134); c.drawOval(4,4,28,17,ink);
            ink.setColor(0xff28282a); c.drawOval(0,13,20,17,ink);
            path.moveTo(4,9); path.quadTo(3,1,12,0); path.quadTo(28,-1,31,13);
            path.lineTo(29,17); path.quadTo(23,6,13,7); path.close();
            ink.setColor(0xff483e32); c.drawPath(path,ink);
            ink.setColor(0xffbe9d5c); c.drawOval(6,8,11,14,ink);
        } else if (this == HAITI_PRIVATE) {
            // The 1805 Rainsford frontispiece shows a swept plume, front cockade and narrow peak.
            ink.setColor(0xff594f43);
            path.moveTo(19,12); path.quadTo(21,5,31,0); path.quadTo(30,7,20,13);
            c.drawPath(path,ink);
            ink.setColor(0xffdbd2b8); c.drawLine(20,11,29,2,ink);
            path.rewind(); path.moveTo(2,16); path.quadTo(5,8,14,9);
            path.quadTo(23,8,25,17); path.quadTo(16,15,2,17); path.close();
            ink.setColor(0xff333539); c.drawPath(path,ink);
            ink.setColor(0xffcfc9b6); c.drawOval(9,10,16,14,ink);
            ink.setColor(0xff48423c); c.drawOval(10,10.7f,15,13.4f,ink);
        } else if (this == JINGASA) {
            path.moveTo(0,14); path.quadTo(6,11,14,1); path.quadTo(16,-1,19,2);
            path.quadTo(26,11,32,14); path.quadTo(19,20,0,14);
            ink.setColor(0xff262d31); c.drawPath(path,ink);
            ink.setColor(0xff535857); c.drawLine(15,3,5,13,ink);
            ink.setColor(0xff865747); c.drawArc(0,10,32,17,4,168,false,ink);
        } else {
            ink.setColor(0xff25272b); c.drawOval(0,10,32,17,ink);
            path.moveTo(8,12); path.quadTo(8,0,15,0); path.quadTo(22,0,24,12); path.close();
            c.drawPath(path,ink);
            ink.setColor(0xffa14d3f); c.drawLine(9,10,23,10,ink);
        }
        c.restoreToCount(saved);
    }
}

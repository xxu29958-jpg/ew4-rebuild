package org.ew4.rebuild;

import android.graphics.*;
import android.view.View;
import org.json.*;

/** Read-only overlay; the native interpreter owns the cursor and game state. */
final class TutorialOverlay extends View {
    private final MainActivity owner;
    private final BattlefieldArt art;
    private final boolean dialogue;
    TutorialOverlay(MainActivity owner, BattlefieldArt art, boolean dialogue) {
        super(owner);
        this.owner = owner;
        this.art = art;
        this.dialogue = dialogue;
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_YES);
    }
    @Override
    protected void onDraw(Canvas canvas) {
        JSONObject state = owner.tutorialState();
        if (state == null) {
            setContentDescription(null);
            return;
        }
        float scale = owner.tutorialScale();
        int[] origin = new int[2];
        getLocationOnScreen(origin);
        int saved = canvas.save();
        canvas.scale(scale, scale);
        try {
            JSONObject mark = state.optJSONObject("highlight");
            RectF rect = mark == null ? null : owner.tutorialHighlight(mark);
            if (rect != null) {
                rect.offset(-origin[0], -origin[1]);
                rect.set(rect.left / scale, rect.top / scale, rect.right / scale, rect.bottom / scale);
                art.uiBox(canvas, "framebox_bold.png", rect, 3);
            }
            String wait = state.optString("wait");
            RectF target = wait.equals("wait area") ? owner.tutorialBounds("area", state.optInt("id"))
                           : wait.equals("wait ui")
                               ? owner.tutorialBounds(state.optString("target"), state.optInt("row", -1))
                               : null;
            if (target != null) {
                float x = (target.centerX() - origin[0]) / scale;
                float y = (target.centerY() - origin[1]) / scale;
                art.uiNatural(canvas, "tutorials_point.png", x - 12, y - 12);
            }
            String text = state.optString("text");
            if (dialogue && !text.isEmpty()) {
                float left = (getWidth() / scale - 325) / 2;
                float top = getHeight() / scale - 83;
                art.uiBox(canvas, "board_dialog_ex.png", new RectF(left, top, left + 325, top + 83), 8);
                art.namedPortrait(canvas, "Napoleon.png", new RectF(left + 10, top + 7, left + 88, top + 85));
                art.text(canvas, "font_text_2", "拿破仑", left + 92, top + 8, Color.DKGRAY);
                art.text(canvas, art.textLayout("font_text_1", text, 220), left + 90, top + 27, Color.DKGRAY);
            }
            String description = "教程步骤 " + state.optInt("cursor") + " " + text +
                                 (wait.equals("wait touch") ? " 点击继续" : "");
            if (!description.contentEquals(getContentDescription() == null ? "" : getContentDescription()))
                setContentDescription(description);
        } catch (Exception error) {
            android.util.Log.e("EW4Tutorial", "Drawing failed", error);
            setContentDescription("教程绘制失败 " + error.getMessage());
        } finally {
            canvas.restoreToCount(saved);
        }
        postInvalidateDelayed(80);
    }
    @Override
    public boolean performAccessibilityAction(int action, android.os.Bundle arguments) {
        if (action == android.view.accessibility.AccessibilityNodeInfo.ACTION_CLICK) {
            owner.tutorialTouch();
            return true;
        }
        return super.performAccessibilityAction(action, arguments);
    }
}

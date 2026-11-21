package org.ew4.rebuild;

import android.graphics.Rect;
import android.os.Bundle;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeProvider;
import java.util.ArrayList;

final class BattlefieldAccessibility extends AccessibilityNodeProvider {
    interface Tiles {
        Iterable<Integer> ids();
        boolean visible(int id);
        boolean hasPreview(int id);
        String description(int id);
        Rect tileBounds(int id);
        boolean previewOrder(int id);
        void clickTile(int id);
    }

    private final View view;
    private final Tiles tiles;

    BattlefieldAccessibility(View view, Tiles tiles) {
        this.view = view;
        this.tiles = tiles;
    }

    @Override
    public AccessibilityNodeInfo createAccessibilityNodeInfo(int virtualId) {
        AccessibilityNodeInfo node = AccessibilityNodeInfo.obtain();
        node.setPackageName(view.getContext().getPackageName());
        node.setEnabled(true);
        node.setVisibleToUser(true);
        int[] loc = new int[2];
        view.getLocationOnScreen(loc);
        if (virtualId == View.NO_ID) {
            node.setSource(view);
            node.setClassName("android.view.ViewGroup");
            node.setContentDescription("战场地图");
            node.setBoundsInScreen(
                new Rect(loc[0], loc[1], loc[0] + view.getWidth(), loc[1] + view.getHeight()));
            for (int id : tiles.ids())
                if (tiles.visible(id))
                    node.addChild(view, id + 1);
            return node;
        }
        int id = virtualId - 1;
        if (!tiles.visible(id))
            return null;
        node.setSource(view, virtualId);
        node.setParent(view);
        node.setClassName("android.widget.Button");
        node.setClickable(true);
        node.addAction(AccessibilityNodeInfo.ACTION_CLICK);
        if (tiles.hasPreview(id)) {
            node.setLongClickable(true);
            node.addAction(new AccessibilityNodeInfo.AccessibilityAction(
                AccessibilityNodeInfo.ACTION_LONG_CLICK, "查看行军或交战预览"));
        }
        node.setContentDescription(tiles.description(id));
        Rect local = tiles.tileBounds(id);
        node.setBoundsInParent(local);
        local.offset(loc[0], loc[1]);
        node.setBoundsInScreen(local);
        return node;
    }
    @Override
    public boolean performAction(int virtualId, int action, Bundle args) {
        if (action == AccessibilityNodeInfo.ACTION_LONG_CLICK && virtualId > 0)
            return tiles.previewOrder(virtualId - 1);
        if (action == AccessibilityNodeInfo.ACTION_CLICK && virtualId > 0) {
            tiles.clickTile(virtualId - 1);
            return true;
        }
        return false;
    }
    @Override
    public java.util.List<AccessibilityNodeInfo> findAccessibilityNodeInfosByText(String query,
                                                                                  int id) {
        ArrayList<AccessibilityNodeInfo> result = new ArrayList<>();
        for (int tile : tiles.ids())
            if (tiles.visible(tile) && tiles.description(tile).contains(query))
                result.add(createAccessibilityNodeInfo(tile + 1));
        return result;
    }
}

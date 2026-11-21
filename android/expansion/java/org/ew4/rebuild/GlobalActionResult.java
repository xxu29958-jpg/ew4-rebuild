package org.ew4.rebuild;

import org.json.JSONObject;

final class GlobalActionResult {
    private GlobalActionResult() {}
    static String message(String json) {
        if (json == null || json.isEmpty()) {
            return "";
        }
        try {
            return new JSONObject(json).optString("message", "");
        } catch (Throwable ignored) {
            return "";
        }
    }

    static boolean succeeded(String json) {
        if (json == null || json.isEmpty()) {
            return false;
        }
        try {
            return new JSONObject(json).optBoolean("ok", false);
        } catch (Throwable ignored) {
            return false;
        }
    }

}

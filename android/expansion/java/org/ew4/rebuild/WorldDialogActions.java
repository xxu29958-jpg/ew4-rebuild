package org.ew4.rebuild;

interface WorldDialogActions {
    void showNoticeFromActionJson(String json);
    void syncUiStateNow();
    void showToast(String message);
    void playSoundSafe(String sound);
}

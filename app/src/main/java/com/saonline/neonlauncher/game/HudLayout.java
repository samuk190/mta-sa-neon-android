package com.saonline.neonlauncher.game;

final class HudLayout {
    static final int TOP_LEFT = 0;
    static final int BOTTOM_LEFT = 2;
    static final int BOTTOM_RIGHT = 3;
    static final int FOLLOW_CHAT = 4;
    static final int MIN_CHAT_PERCENT = 60;
    static final int MAX_CHAT_PERCENT = 150;
    static final int DEFAULT_CHAT_PERCENT = 100;

    private HudLayout() {}

    static int clamp(int value, int minimum, int maximum) {
        return Math.max(minimum, Math.min(value, maximum));
    }

    static int left(int anchor, int viewport, int width, int margin) {
        return left(anchor, viewport, width, margin, margin);
    }

    static int left(int anchor, int viewport, int width, int leftMargin, int rightMargin) {
        return (anchor & 1) == 0 ? leftMargin : Math.max(leftMargin, viewport - rightMargin - width);
    }

    static int top(int anchor, int viewport, int height, int margin) {
        return top(anchor, viewport, height, margin, margin);
    }

    static int top(int anchor, int viewport, int height, int topMargin, int bottomMargin) {
        return anchor < BOTTOM_LEFT ? topMargin : Math.max(topMargin, viewport - bottomMargin - height);
    }

    static int besideChat(int preferred, int height, int chatTop, int chatHeight, int anchor,
                          int viewport, int margin, int gap) {
        return besideChat(preferred, height, chatTop, chatHeight, anchor, viewport, margin, margin, gap);
    }

    static int besideChat(int preferred, int height, int chatTop, int chatHeight, int anchor,
                          int viewport, int topMargin, int bottomMargin, int gap) {
        if (preferred + height <= chatTop || preferred >= chatTop + chatHeight) return preferred;
        int above = chatTop - gap - height;
        int below = chatTop + chatHeight + gap;
        boolean fitsAbove = above >= topMargin;
        boolean fitsBelow = below + height <= viewport - bottomMargin;
        if (fitsBelow && (anchor < BOTTOM_LEFT || !fitsAbove)) return below;
        if (fitsAbove) return above;
        return preferred;
    }

    // Room kept under the focused input so the button below it stays above the keyboard,
    // and the least room kept above it, both as a fraction of the canvas height.
    static final float KEYBOARD_BELOW_ANCHOR = 0.22f;
    static final float KEYBOARD_ABOVE_ANCHOR = 0.08f;

    /**
     * Vertical pan, in pixels (zero or negative), that lifts the canvas so the point at anchorY and the
     * KEYBOARD_BELOW_ANCHOR band under it fit above a keyboard of the given inset. The canvas keeps scale 1.
     * The pan never moves the canvas bottom above the keyboard top and never pushes the anchor off the top.
     */
    static float keyboardPan(int height, int inset, float anchorY) {
        if (height <= 0 || inset <= 0 || !Float.isFinite(anchorY)) return 0f;
        float covered = Math.min(inset, height - 1);
        float visible = height - covered;
        float anchor = Math.max(0f, Math.min(anchorY, height));
        float pan = visible - (anchor + height * KEYBOARD_BELOW_ANCHOR);
        if (pan >= 0f) return 0f;
        pan = Math.max(pan, -covered);
        float keepAnchorBelowTop = anchor - height * KEYBOARD_ABOVE_ANCHOR;
        return Math.max(pan, -Math.max(0f, keepAnchorBelowTop));
    }
}

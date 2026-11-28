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

    static float keyboardScale(int height, int inset) {
        return height <= 0 ? 1f : clamp(height - inset, 1, height) / (float) height;
    }
}

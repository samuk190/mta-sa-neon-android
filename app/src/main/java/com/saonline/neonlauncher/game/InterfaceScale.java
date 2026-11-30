package com.saonline.neonlauncher.game;

/** Logical pixels shared by server layouts, the DX canvas and cursor hit tests. */
public final class InterfaceScale {
    public static final int DEFAULT_PERCENT = 100;
    public static final int MIN_PERCENT = 50;
    public static final int MAX_PERCENT = 150;
    public static final int STEP_PERCENT = 5;
    // guiGetScreenSize on a phone is never shorter than this at 100%. Server panels are written for desktop
    // screens (World RPG checks its interfaces at 1280x720) and size themselves from the screen height; a
    // density-based 384 px height shrank them below the scale their fixed pixel offsets were written for.
    public static final int DESKTOP_HEIGHT = 720;

    private InterfaceScale() {}

    public static int clampPercent(int percent) {
        int clamped = Math.max(MIN_PERCENT, Math.min(MAX_PERCENT, percent));
        return MIN_PERCENT + Math.round((clamped - MIN_PERCENT) / (float) STEP_PERCENT) * STEP_PERCENT;
    }

    /**
     * Physical pixels per logical pixel. The density-independent size is kept when its short side already
     * reaches DESKTOP_HEIGHT (tablets); otherwise the short side becomes DESKTOP_HEIGHT logical pixels, and a
     * screen with fewer physical pixels than that keeps one logical pixel per physical pixel, as desktop does.
     * The interface scale setting multiplies the result: above 100% the interface is larger.
     */
    public static float pixelsPerLogical(int width, int height, float density, int percent) {
        if (!(density > 0f) || !Float.isFinite(density)) density = 1f;
        float desktop = Math.max(1, Math.min(width, height)) / (float) DESKTOP_HEIGHT;
        float base = Math.max(1f, Math.min(density, desktop));
        return base * clampPercent(percent) / 100f;
    }

    public static int logicalSize(int physicalPixels, float pixelsPerLogical) {
        return Math.max(1, Math.round(Math.max(1, physicalPixels) / pixelsPerLogical));
    }

    public static float toLogical(float coordinate, int physicalSize, int logicalSize) {
        return physicalSize > 0 && logicalSize > 0 ? coordinate * logicalSize / physicalSize : coordinate;
    }
}

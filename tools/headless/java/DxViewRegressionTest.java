package com.saonline.neonlauncher.game;

import android.graphics.Canvas;
import android.graphics.Typeface;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Map;

/** Executes the real MtaDxView methods against small Android test doubles. */
public final class DxViewRegressionTest {
    private static int checks;
    private static void check(boolean value) {
        checks++;
        if (!value) throw new AssertionError("DX view check " + checks);
    }
    public static void main(String[] args) throws Exception {
        MtaDxView view = new MtaDxView(null);
        view.setFrame("B 3\nG 7 16 16 1 0\nR 0 0 8 8 4294967295\nG\nB 0\n");
        view.setFrame("R 0 0 1 1 4294967295\n");
        view.onDraw(new Canvas());
        check(Canvas.draws.get(0).equals("RT:SRC"));
        check(Canvas.draws.get(1).equals("screen:SRC_OVER"));

        Field field = MtaDxView.class.getDeclaredField("MEMORY");
        field.setAccessible(true);
        Map<?,?> memory = (Map<?,?>)field.get(null);
        view.setFrame("G 8 16 16 1 0\nR 0 0 8 8 4294967295\nG\n");
        view.setFrame("D 8\n");
        view.onDraw(new Canvas());
        check(!memory.containsKey("rt:8"));
        view.setFrame("G 9 16 16 1 0\nR 0 0 8 8 4294967295\nG\n");
        view.setFrame("D 9\n");
        view.setFrame("");
        check(view.getVisibility() == android.view.View.VISIBLE);
        view.onDraw(new Canvas());
        check(!memory.containsKey("rt:9"));
        // After the queue drains, an idle empty frame must use INVISIBLE (not GONE)
        // so Android keeps full edge-to-edge MATCH_PARENT layout dimensions.
        view.setFrame("");
        check(view.getVisibility() == android.view.View.INVISIBLE);

        Canvas color = new Canvas();
        view.setFrame("B 0\nR 0 0 8 8 4278190335\nB 1\nR 0 0 8 8 4294901760\n");
        view.onDraw(color);
        check(color.pixel == 0xffff0000); // Opaque red replaces blue; saturated ADD would yield magenta.

        Path font = Files.createTempFile("dx-view-font", ".ttf");
        Method lookup = MtaDxView.class.getDeclaredMethod("typefaceFor",String.class,boolean.class);
        lookup.setAccessible(true);
        try {
            Files.write(font,"version-one".getBytes(StandardCharsets.UTF_8));
            Typeface old = (Typeface)lookup.invoke(null,"@font:1:" + font,false);
            Files.write(font,"version-two".getBytes(StandardCharsets.UTF_8));
            Typeface fresh = (Typeface)lookup.invoke(null,"@font:2:" + font,false);
            check(old.version.equals("version-one"));
            check(fresh.version.equals("version-two"));
            check(old != fresh);
        } finally { Files.deleteIfExists(font); }

        Canvas bottom = new Canvas();
        view.setFrame("X 0 0 100 300 1 1 4294967295 1 0 2 0 0 0 0 0 0 100 x\\ny\n");
        view.onDraw(bottom);
        check(bottom.textY.size() == 2);
        check(bottom.textY.get(0) == 100f && bottom.textY.get(1) == 200f);
        Canvas center = new Canvas();
        view.setFrame("X 0 0 100 300 1 1 4294967295 1 0 1 0 0 0 0 0 0 100 x\n");
        view.onDraw(center);
        check(center.textY.size() == 1 && center.textY.get(0) == 100f);

        check(MtaDxView.fontHeight("@gui:default-normal",12,false) > 0f);
        check(MtaDxView.fontHeight("@gui:default-normal",24,false) == 2f * MtaDxView.fontHeight("@gui:default-normal",12,false));
        check(MtaDxView.fontHeight("@font:invalid:/does-not-exist.ttf",12,false) == 0f);
        check(MtaDxView.fontHeight("@gui:default-normal",Float.NaN,false) == 0f);

        Canvas label = new Canvas();
        view.setFrame("F 12 0 @gui:default-normal\nY 10 20 110 120 4294967295 2 2 0 abcd\nF\nX 0 0 100 30 1 1 4294967295 0 0 0 0 0 0 0 0 0 0 DX\n");
        view.onDraw(label);
        check(label.texts.size() == 2);
        Canvas.TextDraw gui = label.texts.get(0), dx = label.texts.get(1);
        check(gui.size == 12f && gui.face == Typeface.DEFAULT);
        check(gui.alignment == android.text.Layout.Alignment.ALIGN_OPPOSITE && gui.width == 24);
        check(gui.x == 86f && Math.abs(gui.y - 105.6f) < 0.001f);
        check(label.clips.size() == 1); // Labels always clip, independently of the later DX call.
        check(dx.size == 15f && dx.face == Typeface.DEFAULT_BOLD && dx.x == 0 && dx.y == 0);

        Canvas wrapping = new Canvas();
        view.setFrame("F 12 1 @gui:default-bold-small\nY 10 20 34 120 4294967295 1 0 1 abcde\nF\n");
        view.onDraw(wrapping);
        gui = wrapping.texts.get(0);
        check(gui.face == Typeface.DEFAULT_BOLD && gui.size == 12f);
        check(gui.width == 24 && gui.lines == 2 && gui.x == 10f && gui.y == 20f);
        check(gui.alignment == android.text.Layout.Alignment.ALIGN_CENTER);

        Canvas literal = new Canvas();
        view.setFrame("F 12 0 @gui:default-normal\nY 0 0 200 200 4294967295 0 1 0 #ff0000\\n2\\n3\\n4\\n5\\\\n\nF\n");
        view.onDraw(literal);
        gui = literal.texts.get(0);
        check(gui.lines == 5 && gui.value.equals("#ff0000\n2\n3\n4\n5\\n"));
        check(gui.y == 64f); // 5 logical lines at 14.4 px have a 72 px block, centered in 200.
        check(gui.alignment == android.text.Layout.Alignment.ALIGN_NORMAL);
        Canvas oversized = new Canvas();
        view.setFrame("F 12 0 @gui:default-normal\nY 0 0 100 10 4294967295 0 1 0 x\nF\n");
        view.onDraw(oversized);
        check(oversized.texts.get(0).y == -1f); // CEGUI rounds by truncating offset + 0.5, even below zero.

        Canvas fieldCanvas = new Canvas();
        view.setFrame("F 200 0 @gui:default-normal\nT 10 20 110 40 1.00 4294967295 0 large-font\nF\nX 0 0 100 30 1 1 4294967295 0 0 0 0 0 0 0 0 0 0 next\n");
        view.onDraw(fieldCanvas);
        check(fieldCanvas.clips.size() == 1 && fieldCanvas.clips.get(0).left == 10f && fieldCanvas.clips.get(0).bottom == 40f);
        check(fieldCanvas.texts.size() == 2 && fieldCanvas.texts.get(1).x == 0f && fieldCanvas.texts.get(1).y == 0f);

        Path pinnedFile = Files.createTempFile("gui-font-live", ".ttf");
        String liveSource = "@font:9000:" + pinnedFile;
        try {
            Files.write(pinnedFile,"pinned-one".getBytes(StandardCharsets.UTF_8));
            check(MtaDxView.fontHeight(liveSource,12f,false) > 0f);
            Typeface live = (Typeface)lookup.invoke(null,liveSource,false);
            Files.write(pinnedFile,"pinned-two".getBytes(StandardCharsets.UTF_8));
            for (int i = 0; i < 80; i++) lookup.invoke(null,"@font:" + (9100 + i) + ":" + pinnedFile,false);
            check(lookup.invoke(null,liveSource,false) == live && live.version.equals("pinned-one"));
            view.setFrame("D 9000\n");
            view.setFrame(""); // A replaced deletion frame still releases its GUI font.
            view.onDraw(new Canvas());
            for (int i = 0; i < 80; i++) lookup.invoke(null,"@font:" + (9200 + i) + ":" + pinnedFile,false);
            check(lookup.invoke(null,liveSource,false) != live);
        } finally { Files.deleteIfExists(pinnedFile); }
        // A 1440p phone (density 3.75) reports a desktop-height screen, not its 832x384 dp size.
        float phone=InterfaceScale.pixelsPerLogical(3120,1440,3.75f,100);
        check(InterfaceScale.logicalSize(3120,phone)==1560 && InterfaceScale.logicalSize(1440,phone)==720);
        // Portrait gives the same factor (short side).
        check(InterfaceScale.pixelsPerLogical(1440,3120,3.75f,100)==phone);
        // A tablet whose dp height already reaches 720 keeps the dp size: 2560x1600 at density 2 is 1280x800.
        float tablet=InterfaceScale.pixelsPerLogical(2560,1600,2f,100);
        check(InterfaceScale.logicalSize(2560,tablet)==1280 && InterfaceScale.logicalSize(1600,tablet)==800);
        // A 1280x600 phone never draws more logical than physical pixels.
        float small=InterfaceScale.pixelsPerLogical(1280,600,2f,100);
        check(InterfaceScale.logicalSize(1280,small)==1280 && InterfaceScale.logicalSize(600,small)==600);
        // The setting still scales the interface: 150% on the phone is 1040x480, 50% is 3120x1440.
        check(InterfaceScale.logicalSize(1440,InterfaceScale.pixelsPerLogical(3120,1440,3.75f,150))==480);
        check(InterfaceScale.logicalSize(1440,InterfaceScale.pixelsPerLogical(3120,1440,3.75f,50))==1440);
        check(InterfaceScale.clampPercent(99)==100 && InterfaceScale.clampPercent(-1)==50);
        check(InterfaceScale.clampPercent(900)==150);
        check(InterfaceScale.logicalSize(1920,InterfaceScale.pixelsPerLogical(1920,1080,Float.NaN,100))==1920);
        for(int percent=50;percent<=150;percent+=5) {
            int logical=InterfaceScale.logicalSize(3120,InterfaceScale.pixelsPerLogical(3120,1440,3.75f,percent));
            float cursor=InterfaceScale.toLogical(1560,3120,logical);
            check(Math.abs(cursor/logical-0.5f)<0.00001f);
        }
        MtaDxView scaled=new MtaDxView(null);
        Canvas scaledScreen=new Canvas();
        Canvas.rectangles.clear();
        scaled.setFrame("C\nV 832 384\nG 700 64 64 1 0\nR 0 0 8 8 4294967295\nG\nR 100 100 20 20 4294967295\nF 12 0 @gui:default-normal\nY 100 100 200 140 4294967295 0 0 0 gui\nF\nX 100 150 300 180 1 1 4294967295 0 0 0 0 0 0 0 0 0 0 dx\n");
        scaled.onDraw(scaledScreen);
        check(Canvas.rectangles.size()==2);
        check(Canvas.rectangles.get(0).target && Canvas.rectangles.get(0).right==8f);
        check(!Canvas.rectangles.get(1).target && Canvas.rectangles.get(1).right==450f);
        check(scaledScreen.texts.get(0).size==45f && scaledScreen.texts.get(1).size==56.25f);
        float[] touched=new float[3];
        scaled.setCursorListener((action,x,y)->{touched[0]=action;touched[1]=x;touched[2]=y;});
        android.view.MotionEvent touch=android.view.MotionEvent.obtain(0,0,0,1560,720,0);
        check(scaled.onTouchEvent(touch));touch.recycle();
        check(touched[0]==0 && touched[1]==416f && touched[2]==192f);
        // Retained old offscreen work must not carry an old viewport into the latest frame.
        scaled.setFrame("V 832 384\nG 701 64 64 1 0\nR 0 0 8 8 4294967295\nG\n");
        scaled.setFrame("C\nV 1664 768\nX 0 0 100 30 1 1 4294967295 0 0 0 0 0 0 0 0 0 0 new\n");
        Canvas latest=new Canvas();scaled.onDraw(latest);
        check(latest.texts.get(0).size==28.125f);
        touch=android.view.MotionEvent.obtain(0,0,1,1560,720,0);
        scaled.onTouchEvent(touch);touch.recycle();
        check(touched[0]==1 && touched[1]==832f && touched[2]==384f);

        check(HudLayout.left(HudLayout.TOP_LEFT, 800, 200, 12) == 12);
        check(HudLayout.left(HudLayout.BOTTOM_RIGHT, 800, 200, 12) == 588);
        check(HudLayout.top(HudLayout.BOTTOM_RIGHT, 400, 100, 12) == 288);
        check(HudLayout.besideChat(12, 40, 12, 140, HudLayout.TOP_LEFT, 400, 12, 8) == 160);
        check(HudLayout.besideChat(348, 40, 288, 100, HudLayout.BOTTOM_RIGHT, 400, 12, 8) == 240);
        // Keyboard pan: scale stays 1, the canvas translates up, touches map back through the same pan.
        // The test view is 3120x1440 physical showing a 1560x720 logical frame (2 px per logical px).
        MtaDxView kb = new MtaDxView(null);
        kb.setCursorListener((action, x, y) -> {touched[0] = action; touched[1] = x; touched[2] = y;});
        kb.setFrame("C\nV 1560 720\nR 500 440 300 200 4294967295\n");
        Canvas.rectangles.clear();
        kb.onDraw(new Canvas());
        Canvas.RectDraw rest = Canvas.rectangles.get(0);
        float restTop = rest.top, restBottom = rest.bottom, restLeft = rest.left, restRight = rest.right;
        check(Math.abs(restTop - 880f) <= 2f && Math.abs(restBottom - 1280f) <= 2f);
        kb.setKeyboardInset(800, 0);
        // No tap yet: the pan anchors to the middle of the canvas.
        float prePan = kb.keyboardPanY();
        check(prePan == HudLayout.keyboardPan(1440, 800, 720f) && prePan < 0f);
        touch = android.view.MotionEvent.obtain(0, 0, 0, 1300, 1000 + prePan, 0);
        check(kb.onTouchEvent(touch)); touch.recycle();
        check(touched[0] == 0 && touched[1] == 650f && touched[2] == 500f);
        float panAfterTap = kb.keyboardPanY();
        check(panAfterTap == HudLayout.keyboardPan(1440, 800, 1000f) && panAfterTap < 0f);
        Canvas.rectangles.clear();
        kb.onDraw(new Canvas());
        Canvas.RectDraw form = Canvas.rectangles.get(0);
        check(form.left == restLeft && form.right == restRight);
        check(Math.abs(form.top - (restTop + panAfterTap)) < 0.01f && Math.abs(form.bottom - (restBottom + panAfterTap)) < 0.01f);
        check(Math.abs((form.bottom - form.top) - (restBottom - restTop)) < 0.01f);
        // The tapped point and the band under it are above the keyboard (640 px visible).
        check(1000f + panAfterTap >= 0f && 1000f + 0.22f * 1440 + panAfterTap <= 1440f - 800f + 0.5f);
        // A tap on the panned input lands on the same logical element.
        touch = android.view.MotionEvent.obtain(0, 0, 0, 1300, 1000 + panAfterTap, 0);
        check(kb.onTouchEvent(touch)); touch.recycle();
        check(touched[0] == 0 && touched[1] == 650f && Math.abs(touched[2] - 500f) < 0.01f);
        touch = android.view.MotionEvent.obtain(0, 0, 1, 1300, 1200 + panAfterTap, 0);
        check(kb.onTouchEvent(touch)); touch.recycle();
        check(touched[0] == 1 && Math.abs(touched[2] - 600f) < 0.01f);
        kb.setKeyboardInset(0, 0);
        check(kb.keyboardPanY() == 0f);
        Canvas.rectangles.clear();
        kb.onDraw(new Canvas());
        check(Canvas.rectangles.get(0).top == restTop && Canvas.rectangles.get(0).bottom == restBottom);
        // Without a tap, a touch the game received anchors the pan; with neither, the middle does.
        MtaDxView noTap = new MtaDxView(null);
        noTap.setKeyboardInset(800, 0);
        check(noTap.keyboardPanY() == HudLayout.keyboardPan(1440, 800, 720f));
        float middlePan = noTap.keyboardPanY();
        noTap.noteTouchY(1100f);
        check(noTap.keyboardPanY() == HudLayout.keyboardPan(1440, 800, 1100f - middlePan));

        // Pan math.
        check(HudLayout.keyboardPan(1080, 0, 540f) == 0f);
        check(HudLayout.keyboardPan(0, 600, 540f) == 0f);
        check(HudLayout.keyboardPan(1080, 600, Float.NaN) == 0f);
        // Anchor high on the screen: input and the band under it already fit above the keyboard.
        check(HudLayout.keyboardPan(1080, 600, 100f) == 0f);
        // Landscape phone, keyboard over 600 of 1080: lift so anchor + 22% of the height fits in 480.
        float pan = HudLayout.keyboardPan(1080, 600, 540f);
        check(Math.abs(pan - (480f - 540f - 1080f * 0.22f)) < 0.01f);
        check(540f + pan >= 0f && 540f + 1080f * 0.22f + pan <= 480f + 0.01f);
        // Never pans past the canvas: bottom edge stays at or below the keyboard top, anchor stays on screen.
        for (int inset = 1; inset < 1080; inset += 37) {
            for (float anchor = 0f; anchor <= 1080f; anchor += 27f) {
                float p = HudLayout.keyboardPan(1080, inset, anchor);
                check(p <= 0f && p >= -inset);
                check(anchor + p >= -0.01f);
            }
        }
        // A keyboard taller than the canvas or an anchor outside it stays inside the clamp.
        check(HudLayout.keyboardPan(1080, 5000, 1080f) >= -1079f);
        check(HudLayout.keyboardPan(1080, 600, -50f) == 0f);
        check(HudLayout.keyboardPan(1080, 600, 5000f) == HudLayout.keyboardPan(1080, 600, 1080f));

        // Legacy IME below API 30: the window shrank to 1440 px of a 2000 px screen. The canvas keeps its
        // full-screen scale (2000/720 vertically) and pans inside the shrunken view.
        MtaDxView legacy = new MtaDxView(null);
        legacy.setFrame("C\nV 1560 720\nR 0 0 10 10 4294967295\n");
        legacy.setCursorListener((action, x, y) -> {touched[0] = action; touched[1] = x; touched[2] = y;});
        legacy.onDraw(new Canvas());
        legacy.setKeyboardInset(560, 2000);
        touch = android.view.MotionEvent.obtain(0, 0, 0, 100, 1300 + legacy.keyboardPanY(), 0);
        legacy.onTouchEvent(touch); touch.recycle();
        float legacyPan = legacy.keyboardPanY();
        check(legacyPan == HudLayout.keyboardPan(2000, 560, 1300f) && legacyPan < 0f && legacyPan >= -560f);
        Canvas.rectangles.clear();
        legacy.onDraw(new Canvas());
        check(Math.abs(Canvas.rectangles.get(0).bottom - (10f * 2000f / 720f + legacyPan)) <= 2f);
        check(Math.abs(touched[2] - 1300f * 720f / 2000f) < 0.01f);
        touch = android.view.MotionEvent.obtain(0, 0, 0, 100, 1300 + legacyPan, 0);
        legacy.onTouchEvent(touch); touch.recycle();
        check(Math.abs(touched[2] - 1300f * 720f / 2000f) < 0.01f);

        // Asymmetric display-cutout margins (e.g. left camera punch-hole in landscape).
        check(HudLayout.left(HudLayout.TOP_LEFT, 2400, 300, 120, 16) == 120);
        check(HudLayout.left(HudLayout.BOTTOM_RIGHT, 2400, 300, 120, 16) == 2084);
        check(HudLayout.top(HudLayout.TOP_LEFT, 1080, 120, 48, 24) == 48);
        check(HudLayout.top(HudLayout.BOTTOM_RIGHT, 1080, 120, 48, 24) == 936);
        check(HudLayout.besideChat(48, 40, 48, 200, HudLayout.TOP_LEFT, 1080, 48, 24, 10) == 258);
        check(HudLayout.besideChat(1016, 40, 856, 200, HudLayout.BOTTOM_RIGHT, 1080, 48, 24, 10) == 806);

        // S/E clip-rect stack (used by gui-scrollpane) + unbalanced S recovery in finally.
        Canvas clipCanvas = new Canvas();
        view.setFrame("S 10 20 110 220\nR 15 25 30 30 4294967295\nE\nS 5 5 50 50\nR 10 10 10 10 4294967295\n");
        view.onDraw(clipCanvas);
        check(clipCanvas.clips.size() == 2);
        check(clipCanvas.clips.get(0).left == 10f && clipCanvas.clips.get(0).top == 20f
                && clipCanvas.clips.get(0).right == 110f && clipCanvas.clips.get(0).bottom == 220f);
        check(clipCanvas.clips.get(1).left == 5f && clipCanvas.clips.get(1).bottom == 50f);

        // Negative width/height drawImage flips with normalized destination rect and RGB-only tint + alpha.
        check(MtaDxView.storePixels("tx:flip", new int[] {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF}, 2, 2));
        Canvas.bitmaps.clear();
        view.setFrame("I 100 80 -40 -20 0 0 -1 -1 2147483647 0 0 0 tx:flip\n");
        view.onDraw(new Canvas());
        check(Canvas.bitmaps.size() == 1);
        Canvas.BitmapDraw flipDraw = Canvas.bitmaps.get(0);
        check(flipDraw.left == 60f && flipDraw.right == 100f && flipDraw.top == 60f && flipDraw.bottom == 80f);
        check(flipDraw.scaleX < 0f && flipDraw.scaleY < 0f);
        check(flipDraw.alpha == 0x7F && flipDraw.colorFilter == null);

        // A non-finite or negative inset never produces a non-finite pan or touch.
        scaled.setKeyboardInset(-5, 0);
        check(scaled.keyboardPanY() == 0f);
        touch = android.view.MotionEvent.obtain(0, 0, 0, 1560, 720, 0);
        check(scaled.onTouchEvent(touch)); touch.recycle();
        check(Float.isFinite(touched[1]) && Float.isFinite(touched[2]));

        // Non-finite pixel sizes and DX coordinates must sanitize safely instead of propagating NaN/Infinity.
        check(MtaDxView.measureLine("hello", Float.POSITIVE_INFINITY, "", false) == 0f);
        check(MtaDxView.measureLine("hello", Float.NaN, "", false) == 0f);
        Canvas.rectangles.clear();
        view.setFrame("R NaN Infinity 10 10 4294967295\n");
        view.onDraw(new Canvas());
        check(Canvas.rectangles.size() == 1);
        Canvas.RectDraw sanitizedRect = Canvas.rectangles.get(0);
        check(Float.isFinite(sanitizedRect.left) && Float.isFinite(sanitizedRect.top)
                && Float.isFinite(sanitizedRect.right) && Float.isFinite(sanitizedRect.bottom));

        // Legacy T command must ignore non-positive / non-finite scales cleanly.
        Canvas badScale = new Canvas();
        view.setFrame("T 10 10 200 60 0 4294967295 0 hidden\nT 10 10 200 60 -2 4294967295 0 hidden2\nT 10 10 200 60 NaN 4294967295 0 hidden3\n");
        view.onDraw(badScale);
        check(badScale.textY.isEmpty());

        System.out.println("DxViewRegressionTest: " + checks + " checks, 0 failures");
    }
}

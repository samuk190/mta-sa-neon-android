package com.saonline.neonlauncher.game;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.util.Log;
import android.view.MotionEvent;
import android.view.ScaleGestureDetector;
import android.view.View;

import java.io.IOException;
import java.io.InputStream;
import java.util.Locale;

/** Built-in F11 map. The stock image covers -3000 to 3000 on both world axes. */
public final class PlayerMapView extends View {
    private static final float STOCK_WORLD_SIZE = 6000f;
    private static final float STOCK_WORLD_HALF = STOCK_WORLD_SIZE / 2f;
    // MTA Neon extends valid world coordinates to [-10000, 10000); keep stock map_1024.png
    // aligned to [-3000, 3000] while expanding square F11 bounds for registered custom tiles.
    private static final float EXTENDED_WORLD_HALF = 10000f;
    private static final float RADAR_TILE_SIZE = 500f;

    public interface Host {
        String snapshot();
        void onClose();
    }

    private final Host host;
    private final float density;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint strokePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint mapPaint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Paint badgePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF mapBounds = new RectF();
    private final RectF stockBounds = new RectF();
    private final RectF recenterButton = new RectF();
    private final RectF badgeRect = new RectF();
    private final Path arrowPath = new Path();
    private final ScaleGestureDetector scale;
    private Bitmap mapImage;
    private boolean mapImageLoaded;
    private String snapshot = "";
    private float zoom = 1f;
    private float panX;
    private float panY;
    private float worldMinX = -STOCK_WORLD_HALF;
    private float worldMaxX = STOCK_WORLD_HALF;
    private float worldMinY = -STOCK_WORLD_HALF;
    private float worldMaxY = STOCK_WORLD_HALF;
    private float lastPlayerX;
    private float lastPlayerY;
    private boolean hasPlayerPose;
    private boolean pendingAutoCenter = true;
    private float lastX;
    private float lastY;
    private boolean dragging;
    private int cutoutLeft;
    private int cutoutTop;
    private int cutoutRight;
    private int cutoutBottom;

    public PlayerMapView(Context context, Host host) {
        super(context);
        this.host = host;
        this.density = context.getResources().getDisplayMetrics().density;
        setBackgroundColor(Color.rgb(111, 137, 170));
        strokePaint.setStyle(Paint.Style.STROKE);
        strokePaint.setStrokeCap(Paint.Cap.ROUND);
        strokePaint.setStrokeJoin(Paint.Join.ROUND);
        badgePaint.setColor(Color.argb(176, 14, 18, 24));
        textPaint.setColor(Color.WHITE);
        textPaint.setFakeBoldText(true);
        scale = new ScaleGestureDetector(context, new ScaleGestureDetector.SimpleOnScaleGestureListener() {
            @Override
            public boolean onScaleBegin(ScaleGestureDetector detector) {
                dragging = true;
                return true;
            }

            @Override
            public boolean onScale(ScaleGestureDetector detector) {
                dragging = true;
                float oldZoom = zoom;
                float newZoom = Math.max(0.5f, Math.min(6f, oldZoom * detector.getScaleFactor()));
                if (newZoom != oldZoom) {
                    float oldPpu = pixelsPerWorldUnit(oldZoom);
                    float newPpu = pixelsPerWorldUnit(newZoom);
                    if (oldPpu > 0f && newPpu > 0f) {
                        float focusDx = detector.getFocusX() - getWidth() * 0.5f;
                        float focusDy = detector.getFocusY() - getHeight() * 0.5f;
                        panX += focusDx * (1f / oldPpu - 1f / newPpu);
                        panY -= focusDy * (1f / oldPpu - 1f / newPpu);
                    }
                    zoom = newZoom;
                    invalidate();
                }
                return true;
            }
        });
    }

    public void setCutoutInsets(int left, int top) {
        setCutoutInsets(left, top, cutoutRight, cutoutBottom);
    }

    public void setCutoutInsets(int left, int top, int right, int bottom) {
        if (cutoutLeft == left && cutoutTop == top && cutoutRight == right && cutoutBottom == bottom) return;
        cutoutLeft = left;
        cutoutTop = top;
        cutoutRight = right;
        cutoutBottom = bottom;
        invalidate();
    }

    public void resetViewToPlayer() {
        pendingAutoCenter = true;
        if (hasPlayerPose) {
            panX = lastPlayerX;
            panY = lastPlayerY;
            pendingAutoCenter = false;
        }
        invalidate();
    }

    public void refresh() {
        String next = host.snapshot();
        snapshot = next == null ? "" : next;
        parsePlayerPose(snapshot);
        if (pendingAutoCenter && hasPlayerPose) {
            panX = lastPlayerX;
            panY = lastPlayerY;
            pendingAutoCenter = false;
        }
        invalidate();
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        if (mapImage != null) {
            if (!mapImage.isRecycled()) mapImage.recycle();
            mapImage = null;
        }
        mapImageLoaded = false;
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        scale.onTouchEvent(event);
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_POINTER_DOWN) {
            dragging = true;
            return true;
        }
        if (action == MotionEvent.ACTION_POINTER_UP && event.getPointerCount() == 2) {
            int remainingPointer = 1 - event.getActionIndex();
            lastX = event.getX(remainingPointer);
            lastY = event.getY(remainingPointer);
            return true;
        }
        if (action == MotionEvent.ACTION_CANCEL) {
            dragging = false;
            return true;
        }
        if (event.getPointerCount() == 1 && !scale.isInProgress()) {
            if (action == MotionEvent.ACTION_DOWN) {
                lastX = event.getX();
                lastY = event.getY();
                dragging = false;
            } else if (action == MotionEvent.ACTION_MOVE) {
                float dx = event.getX() - lastX;
                float dy = event.getY() - lastY;
                if (!dragging && Math.hypot(dx, dy) > dp(4f)) dragging = true;
                if (dragging) {
                    float ppu = pixelsPerWorldUnit(zoom);
                    if (ppu > 0f) {
                        panX -= dx / ppu;
                        panY += dy / ppu;
                    }
                    lastX = event.getX();
                    lastY = event.getY();
                    invalidate();
                }
            } else if (action == MotionEvent.ACTION_UP && !dragging) {
                if (recenterButton.contains(event.getX(), event.getY())) {
                    zoom = Math.max(1f, zoom);
                    resetViewToPlayer();
                    return true;
                }
            }
        }
        return true;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        if (!mapImageLoaded || (mapImage != null && mapImage.isRecycled())) {
            mapImageLoaded = true;
            mapImage = null;
            // Same default texture as CPlayerMap::CreateOrUpdateMapTexture on desktop.
            try (InputStream image = getContext().getAssets().open("MTA/cgui/images/map_1024.png")) {
                mapImage = BitmapFactory.decodeStream(image);
            } catch (IOException error) {
                Log.e("PlayerMapView", "Could not read the default map image", error);
            }
        }

        float playerX = lastPlayerX;
        float playerY = lastPlayerY;
        float heading = 0f;
        float nextMinX = -STOCK_WORLD_HALF;
        float nextMaxX = STOCK_WORLD_HALF;
        float nextMinY = -STOCK_WORLD_HALF;
        float nextMaxY = STOCK_WORLD_HALF;
        String[] lines = snapshot.split("\n");
        for (String line : lines) {
            if (line.startsWith("P ")) {
                String[] p = line.substring(2).split(" ");
                if (p.length >= 3) {
                    playerX = f(p[0]);
                    playerY = f(p[1]);
                    heading = f(p[2]);
                }
            } else if (line.startsWith("W ")) {
                String[] w = line.substring(2).split(" ");
                if (w.length >= 4) {
                    float wMinX = f(w[0]);
                    float wMaxX = f(w[1]);
                    float wMinY = f(w[2]);
                    float wMaxY = f(w[3]);
                    if (wMaxX > wMinX && wMaxY > wMinY) {
                        nextMinX = wMinX;
                        nextMaxX = wMaxX;
                        nextMinY = wMinY;
                        nextMaxY = wMaxY;
                    }
                }
            }
        }
        worldMinX = nextMinX;
        worldMaxX = nextMaxX;
        worldMinY = nextMinY;
        worldMaxY = nextMaxY;

        float pixelsPerWorldUnit = pixelsPerWorldUnit(zoom);
        if (pixelsPerWorldUnit <= 0f) return;
        float worldSpanX = Math.max(1f, worldMaxX - worldMinX);
        float worldSpanY = Math.max(1f, worldMaxY - worldMinY);
        panX = Math.max(worldMinX, Math.min(worldMaxX, panX));
        panY = Math.max(worldMinY, Math.min(worldMaxY, panY));
        float left = getWidth() * 0.5f - (panX - worldMinX) * pixelsPerWorldUnit;
        float top = getHeight() * 0.5f - (worldMaxY - panY) * pixelsPerWorldUnit;
        mapBounds.set(left, top, left + worldSpanX * pixelsPerWorldUnit, top + worldSpanY * pixelsPerWorldUnit);
        if (mapImage != null && !mapImage.isRecycled()) {
            float[] stockTL = project(-STOCK_WORLD_HALF, STOCK_WORLD_HALF);
            float[] stockBR = project(STOCK_WORLD_HALF, -STOCK_WORLD_HALF);
            stockBounds.set(stockTL[0], stockTL[1], stockBR[0], stockBR[1]);
            canvas.drawBitmap(mapImage, null, stockBounds, mapPaint);
        }

        for (String line : lines) {
            if (line.startsWith("T ")) {
                drawRadarTile(canvas, line.substring(2));
            }
        }
        for (String line : lines) {
            if (line.startsWith("A ")) {
                drawArea(canvas, line.substring(2));
            } else if (line.startsWith("B ") || line.startsWith("M ")) {
                drawDot(canvas, line.substring(2), dp(line.charAt(0) == 'B' ? 4.5f : 6.5f));
            }
        }
        drawPlayerArrow(canvas, playerX, playerY, heading);
        drawHudOverlays(canvas, playerX, playerY);
    }

    private void drawPlayerArrow(Canvas canvas, float playerX, float playerY, float heading) {
        float[] player = project(playerX, playerY);
        float tip = dp(11f);
        float wingX = dp(7.5f);
        float wingY = dp(8f);
        float notchY = dp(4f);
        arrowPath.reset();
        arrowPath.moveTo(0f, -tip);
        arrowPath.lineTo(wingX, wingY);
        arrowPath.lineTo(0f, notchY);
        arrowPath.lineTo(-wingX, wingY);
        arrowPath.close();

        canvas.save();
        canvas.translate(player[0], player[1]);
        // GTA heading is radians CCW from North (+Y); Canvas.rotate is clockwise in degrees.
        canvas.rotate((float) -Math.toDegrees(heading));
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.WHITE);
        canvas.drawPath(arrowPath, paint);
        strokePaint.setColor(Color.argb(230, 12, 16, 22));
        strokePaint.setStrokeWidth(dp(2f));
        canvas.drawPath(arrowPath, strokePaint);
        canvas.restore();
    }

    private void drawHudOverlays(Canvas canvas, float playerX, float playerY) {
        float padX = dp(12f);
        float padY = dp(8f);
        float margin = dp(14f);
        float radius = dp(8f);
        textPaint.setTextSize(dp(15f));
        String title = String.format(Locale.US, "Map   X %.0f  Y %.0f", playerX, playerY);
        float titleW = textPaint.measureText(title);
        Paint.FontMetrics fm = textPaint.getFontMetrics();
        float textH = fm.descent - fm.ascent;
        float bx = margin + cutoutLeft;
        float by = margin + cutoutTop;
        badgeRect.set(bx, by, bx + titleW + padX * 2f, by + textH + padY * 2f);
        canvas.drawRoundRect(badgeRect, radius, radius, badgePaint);
        canvas.drawText(title, bx + padX, by + padY - fm.ascent, textPaint);

        String centerLabel = "Center";
        textPaint.setTextSize(dp(13.5f));
        float btnW = Math.max(dp(82f), textPaint.measureText(centerLabel) + dp(24f));
        float btnH = dp(40f);
        float rx = getWidth() - margin - cutoutRight - btnW;
        float ry = getHeight() - margin - cutoutBottom - btnH;
        recenterButton.set(rx, ry, rx + btnW, ry + btnH);
        canvas.drawRoundRect(recenterButton, radius, radius, badgePaint);
        strokePaint.setColor(Color.argb(140, 255, 255, 255));
        strokePaint.setStrokeWidth(dp(1.2f));
        canvas.drawRoundRect(recenterButton, radius, radius, strokePaint);
        Paint.FontMetrics bfm = textPaint.getFontMetrics();
        float cx = recenterButton.centerX() - textPaint.measureText(centerLabel) / 2f;
        float cy = recenterButton.centerY() - (bfm.ascent + bfm.descent) / 2f;
        canvas.drawText(centerLabel, cx, cy, textPaint);
    }

    private void parsePlayerPose(String data) {
        if (data == null || data.isEmpty()) return;
        for (String line : data.split("\n")) {
            if (line.startsWith("P ")) {
                String[] p = line.substring(2).split(" ");
                if (p.length >= 2) {
                    lastPlayerX = f(p[0]);
                    lastPlayerY = f(p[1]);
                    hasPlayerPose = true;
                    return;
                }
            }
        }
    }

    private void drawRadarTile(Canvas canvas, String body) {
        String[] p = body.split(" ");
        if (p.length < 2) return;
        int col = i(p[0]);
        int row = i(p[1]);
        if (col < 0 || col >= 40 || row < 0 || row >= 40) return;
        float tileMinX = -EXTENDED_WORLD_HALF + col * RADAR_TILE_SIZE;
        float tileMaxX = tileMinX + RADAR_TILE_SIZE;
        float tileMaxY = EXTENDED_WORLD_HALF - row * RADAR_TILE_SIZE;
        float tileMinY = tileMaxY - RADAR_TILE_SIZE;
        float[] tl = project(tileMinX, tileMaxY);
        float[] br = project(tileMaxX, tileMinY);
        if (br[0] < 0f || br[1] < 0f || tl[0] > getWidth() || tl[1] > getHeight()) return;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.argb(120, 78, 114, 104));
        canvas.drawRect(tl[0], tl[1], br[0], br[1], paint);
        strokePaint.setColor(Color.argb(135, 186, 218, 210));
        strokePaint.setStrokeWidth(dp(1f));
        canvas.drawRect(tl[0], tl[1], br[0], br[1], strokePaint);
    }

    private void drawArea(Canvas canvas, String body) {
        String[] p = body.split(" ");
        if (p.length < 8) return;
        float[] a = project(f(p[0]), f(p[1]));
        float[] b = project(f(p[0]) + f(p[2]), f(p[1]) + f(p[3]));
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.argb(clampByte(i(p[7])), clampByte(i(p[4])), clampByte(i(p[5])), clampByte(i(p[6]))));
        canvas.drawRect(Math.min(a[0], b[0]), Math.min(a[1], b[1]), Math.max(a[0], b[0]), Math.max(a[1], b[1]), paint);
    }

    private void drawDot(Canvas canvas, String body, float radius) {
        String[] p = body.split(" ");
        if (p.length < 5) return;
        float[] at = project(f(p[0]), f(p[1]));
        if (at[0] < -radius || at[1] < -radius || at[0] > getWidth() + radius || at[1] > getHeight() + radius) return;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(Color.rgb(clampByte(i(p[2])), clampByte(i(p[3])), clampByte(i(p[4]))));
        canvas.drawCircle(at[0], at[1], radius, paint);
        strokePaint.setColor(Color.argb(210, 10, 14, 20));
        strokePaint.setStrokeWidth(dp(1.4f));
        canvas.drawCircle(at[0], at[1], radius, strokePaint);
    }

    private float dp(float value) {
        return value * density;
    }

    private float pixelsPerWorldUnit(float zoomValue) {
        float minDim = Math.min(getWidth(), getHeight());
        if (minDim <= 0f) return 0f;
        float worldSpan = Math.max(1f, Math.max(worldMaxX - worldMinX, worldMaxY - worldMinY));
        return (minDim * zoomValue) / worldSpan;
    }

    private float[] project(float x, float y) {
        float worldSpanX = Math.max(1f, worldMaxX - worldMinX);
        float worldSpanY = Math.max(1f, worldMaxY - worldMinY);
        float sx = mapBounds.left + (x - worldMinX) / worldSpanX * mapBounds.width();
        float sy = mapBounds.top + (worldMaxY - y) / worldSpanY * mapBounds.height();
        return new float[]{sx, sy};
    }

    private static float f(String value) {
        try {
            float parsed = Float.parseFloat(value);
            return Float.isFinite(parsed) ? parsed : 0f;
        } catch (NumberFormatException error) {
            return 0f;
        }
    }

    private static int i(String value) {
        try { return Integer.parseInt(value); } catch (NumberFormatException error) { return 255; }
    }

    private static int clampByte(int value) {
        return Math.max(0, Math.min(255, value));
    }
}

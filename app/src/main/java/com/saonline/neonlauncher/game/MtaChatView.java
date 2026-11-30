package com.saonline.neonlauncher.game;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.os.Looper;
import android.os.SystemClock;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.style.ForegroundColorSpan;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import java.util.ArrayList;
import java.util.List;

/**
 * Native chat matching Multi Theft Auto desktop (Client/core/CChat.cpp):
 * - Circular buffer of up to 100 lines (CHAT_MAX_LINES).
 * - Up to 10 visible lines at a time (CHAT_NUM_LINES).
 * - #RRGGBB color-coded spans.
 * - 14-second life with 2-second fade-out when anchored to bottom.
 * - Touch-drag scrolling into history (ScrollUp / ScrollDown) with no fade-out while reading history.
 * - Auto-reset to bottom after 8 seconds idle.
 */
public final class MtaChatView extends View {
    private static final int LIFE_MS = 14000;
    private static final int FADE_MS = 2000;
    private static final int VISIBLE_MAX_LINES = 10;
    private static final int BUFFER_MAX_LINES = 100;
    private static final int SCROLL_RESET_DELAY_MS = 8000;

    private static final class Line {
        final CharSequence text;
        final long born = SystemClock.uptimeMillis();
        Line(CharSequence text) { this.text = text; }
    }

    private final List<Line> lines = new ArrayList<>();
    private final TextPaint paint = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bar = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int touchSlop;

    private int scrollOffset = 0; // 0 = anchored to bottom/latest lines; >0 = scrolled up in history
    private float touchStartY = 0f;
    private float accumulatedDrag = 0f;
    private boolean isDragging = false;
    private boolean chatVisible = true;
    private boolean chatTouchEnabled = true;
    private boolean bottomAnchor;
    private float configuredLineHeight;
    private boolean hasDrawnContent;

    public MtaChatView(Context context) {
        super(context);
        paint.setTypeface(Typeface.DEFAULT_BOLD);
        paint.setShadowLayer(2f, 1f, 1f, 0xCC000000);
        bar.setColor(Color.argb(160, 12, 12, 16));
        touchSlop = ViewConfiguration.get(context).getScaledTouchSlop();
        setClickable(true);
        setFocusable(false);
    }

    public void setChatVisible(boolean visible) {
        this.chatVisible = visible;
        setVisibility(visible ? VISIBLE : GONE);
        removeCallbacks(tick);
        if (visible) {
            boolean hasLines;
            synchronized (lines) {
                hasLines = !lines.isEmpty();
            }
            if (hasLines) {
                postDelayed(tick, 400);
            }
        }
        invalidate();
    }

    public boolean isChatVisible() {
        return chatVisible;
    }

    void setLayoutOptions(float lineHeight, boolean touchEnabled, boolean bottom) {
        configuredLineHeight = lineHeight;
        bottomAnchor = bottom;
        if (chatTouchEnabled && !touchEnabled) {
            isDragging = false;
            synchronized (lines) {
                scrollOffset = 0;
            }
            removeCallbacks(scrollResetRunnable);
            if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(false);
        }
        chatTouchEnabled = touchEnabled;
        setClickable(touchEnabled);
        invalidate();
    }

    private float lineHeight() {
        return configuredLineHeight > 0f ? configuredLineHeight
                : Math.max(22f, getResources().getDisplayMetrics().heightPixels / 720f * 22f);
    }

    public void clearLines() {
        synchronized (lines) {
            lines.clear();
            scrollOffset = 0;
        }
        Runnable uiClear = () -> {
            synchronized (lines) {
                if (!lines.isEmpty()) return;
            }
            hasDrawnContent = false;
            removeCallbacks(tick);
            removeCallbacks(scrollResetRunnable);
            invalidate();
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            uiClear.run();
        } else {
            post(uiClear);
        }
    }

    public void push(String raw) {
        if (raw == null || raw.isEmpty()) return;
        synchronized (lines) {
            lines.add(new Line(colorize(raw)));
            while (lines.size() > BUFFER_MAX_LINES) {
                lines.remove(0);
            }
            if (scrollOffset > 0) {
                scrollOffset = Math.min(scrollOffset + 1, Math.max(0, lines.size() - VISIBLE_MAX_LINES));
            }
        }
        Runnable uiUpdate = () -> {
            if (chatVisible) {
                setVisibility(VISIBLE);
                invalidate();
                removeCallbacks(tick);
                postDelayed(tick, 400);
            }
        };
        if (Looper.myLooper() == Looper.getMainLooper()) {
            uiUpdate.run();
        } else {
            post(uiUpdate);
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(tick);
        removeCallbacks(scrollResetRunnable);
        super.onDetachedFromWindow();
    }

    private final Runnable tick = new Runnable() {
        @Override
        public void run() {
            if (!chatVisible) return;
            int state = visibilityState();
            int currentScroll;
            synchronized (lines) {
                currentScroll = scrollOffset;
            }
            if (state > 0 || currentScroll > 0) {
                invalidate();
                postDelayed(this, state == 2 && currentScroll == 0 ? 50 : 400);
            } else if (hasDrawnContent) {
                invalidate();
            }
        }
    };

    private final Runnable scrollResetRunnable = new Runnable() {
        @Override
        public void run() {
            boolean changed;
            synchronized (lines) {
                changed = scrollOffset > 0;
                scrollOffset = 0;
            }
            if (changed) {
                invalidate();
            }
        }
    };

    /** 0 = nothing visible, 1 = visible (steady), 2 = at least one line actively fading. */
    private int visibilityState() {
        long now = SystemClock.uptimeMillis();
        int state = 0;
        synchronized (lines) {
            for (Line line : lines) {
                long age = now - line.born;
                if (age < LIFE_MS + FADE_MS) {
                    if (age >= LIFE_MS) return 2;
                    state = 1;
                }
            }
        }
        return state;
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        if (!chatVisible || !chatTouchEnabled) return false;

        float lineHeight = lineHeight();
        int total;
        synchronized (lines) {
            total = lines.size();
        }
        int maxScroll = Math.max(0, total - VISIBLE_MAX_LINES);

        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                touchStartY = event.getY();
                accumulatedDrag = 0f;
                isDragging = false;
                removeCallbacks(scrollResetRunnable);
                if (getParent() != null) {
                    getParent().requestDisallowInterceptTouchEvent(true);
                }
                return true;

            case MotionEvent.ACTION_MOVE:
                float dy = event.getY() - touchStartY;
                touchStartY = event.getY();
                accumulatedDrag += dy;

                if (!isDragging && Math.abs(accumulatedDrag) > touchSlop) {
                    isDragging = true;
                }

                if (isDragging && maxScroll > 0) {
                    // Dragging down (positive dy) -> scroll UP into history (increase offset)
                    // Dragging up (negative dy) -> scroll DOWN toward newest (decrease offset)
                    float step = lineHeight * 0.75f;
                    int lineDelta = (int) (accumulatedDrag / step);
                    if (lineDelta != 0) {
                        accumulatedDrag -= lineDelta * step;
                        boolean changed = false;
                        synchronized (lines) {
                            int latestMaxScroll = Math.max(0, lines.size() - VISIBLE_MAX_LINES);
                            int nextOffset = Math.max(0, Math.min(latestMaxScroll, scrollOffset + lineDelta));
                            if (nextOffset != scrollOffset) {
                                scrollOffset = nextOffset;
                                changed = true;
                            }
                        }
                        if (changed) {
                            invalidate();
                        }
                    }
                }
                return true;

            case MotionEvent.ACTION_UP:
                if (getParent() != null) {
                    getParent().requestDisallowInterceptTouchEvent(false);
                }
                if (isDragging) {
                    isDragging = false;
                    int currentScroll;
                    synchronized (lines) {
                        currentScroll = scrollOffset;
                    }
                    if (currentScroll > 0) {
                        removeCallbacks(scrollResetRunnable);
                        postDelayed(scrollResetRunnable, SCROLL_RESET_DELAY_MS);
                    }
                } else {
                    performClick();
                }
                return true;

            case MotionEvent.ACTION_CANCEL:
                if (getParent() != null) {
                    getParent().requestDisallowInterceptTouchEvent(false);
                }
                isDragging = false;
                int cancelScroll;
                synchronized (lines) {
                    cancelScroll = scrollOffset;
                }
                if (cancelScroll > 0) {
                    removeCallbacks(scrollResetRunnable);
                    postDelayed(scrollResetRunnable, SCROLL_RESET_DELAY_MS);
                }
                return true;
        }
        return super.onTouchEvent(event);
    }

    @Override
    public boolean performClick() {
        if (!chatTouchEnabled) return false;
        super.performClick();
        return true;
    }

    static CharSequence colorize(String raw) {
        return colorize(raw, Color.rgb(172, 213, 254));
    }

    /**
     * Parses MTA #RRGGBB inline color codes into run-coalesced ForegroundColorSpans,
     * preserving the base color's alpha byte on every span (matching desktop CGraphics).
     */
    static CharSequence colorize(String raw, int defaultColor) {
        if (raw == null || raw.isEmpty()) return "";
        final int alphaMask = defaultColor & 0xFF000000;
        int color = defaultColor;
        SpannableStringBuilder out = new SpannableStringBuilder();
        int runStart = 0;
        int runColor = color;
        int i = 0;
        while (i < raw.length()) {
            if (raw.charAt(i) == '#' && i + 6 < raw.length() && isHex(raw, i + 1)) {
                try {
                    int rgb = Color.parseColor("#" + raw.substring(i + 1, i + 7)) & 0x00FFFFFF;
                    int nextColor = alphaMask | rgb;
                    if (out.length() > runStart) {
                        out.setSpan(new ForegroundColorSpan(runColor), runStart, out.length(),
                                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                    }
                    color = nextColor;
                    runColor = color;
                    runStart = out.length();
                    i += 7;
                    continue;
                } catch (Exception ignored) {}
            }
            out.append(raw.charAt(i));
            i++;
        }
        if (out.length() > runStart) {
            out.setSpan(new ForegroundColorSpan(runColor), runStart, out.length(),
                    Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
        return out;
    }

    private static boolean isHex(String raw, int at) {
        for (int i = 0; i < 6; i++) {
            char ch = raw.charAt(at + i);
            boolean ok = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
            if (!ok) return false;
        }
        return true;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        int width = getWidth();
        if (width <= 0) return;
        float lineHeight = lineHeight();
        paint.setTextSize(lineHeight * 0.72f);
        long now = SystemClock.uptimeMillis();

        List<Line> drawList = new ArrayList<>();
        int currentOffset;
        synchronized (lines) {
            if (lines.isEmpty()) {
                hasDrawnContent = false;
                return;
            }
            currentOffset = scrollOffset;
            int total = lines.size();
            int endIdx = total - 1 - currentOffset;
            int startIdx = Math.max(0, endIdx - VISIBLE_MAX_LINES + 1);
            for (int i = startIdx; i <= endIdx && i < total; i++) {
                drawList.add(lines.get(i));
            }
        }

        if (drawList.isEmpty()) {
            hasDrawnContent = false;
            return;
        }

        final int textWidth = Math.max(1, width - dp(16));
        paint.setColor(Color.WHITE);
        paint.setAlpha(255);

        final class RenderedEntry {
            final StaticLayout layout;
            final int alpha;
            final int rows;
            RenderedEntry(StaticLayout layout, int alpha, int rows) {
                this.layout = layout;
                this.alpha = alpha;
                this.rows = rows;
            }
        }

        List<RenderedEntry> rendered = new ArrayList<>(drawList.size());
        int totalRows = 0;
        for (Line line : drawList) {
            int alpha = currentOffset > 0 ? 255 : fadeAlpha(line, now);
            if (alpha < 8) continue;
            StaticLayout layout = StaticLayout.Builder.obtain(line.text, 0, line.text.length(), paint, textWidth)
                    .setMaxLines(3)
                    .build();
            int rows = Math.max(1, layout.getLineCount());
            rendered.add(new RenderedEntry(layout, alpha, rows));
            totalRows += rows;
        }
        while (rendered.size() > 1 && totalRows > VISIBLE_MAX_LINES) {
            totalRows -= rendered.remove(0).rows;
        }

        if (rendered.isEmpty()) {
            hasDrawnContent = false;
            return;
        }
        hasDrawnContent = true;

        float totalHeight = totalRows * lineHeight;
        float firstLineY = bottomAnchor ? Math.max(0f, getHeight() - totalHeight) : 0f;
        int maxEntryAlpha = 0;
        for (RenderedEntry entry : rendered) {
            if (entry.alpha > maxEntryAlpha) maxEntryAlpha = entry.alpha;
        }
        bar.setAlpha(Math.round(160f * maxEntryAlpha / 255f));
        canvas.drawRect(0, firstLineY, width, firstLineY + totalHeight, bar);

        float y = firstLineY;
        for (RenderedEntry entry : rendered) {
            float entryHeight = entry.rows * lineHeight;
            float offsetY = Math.max(0f, (entryHeight - entry.layout.getHeight()) * 0.5f);
            // ForegroundColorSpan overrides TextPaint alpha back to 0xFF, so fading rows use saveLayerAlpha.
            if (entry.alpha < 255) {
                int layer = canvas.saveLayerAlpha(0f, y, width, y + entryHeight, entry.alpha);
                canvas.translate(dp(8), y + offsetY);
                entry.layout.draw(canvas);
                canvas.restoreToCount(layer);
            } else {
                canvas.save();
                canvas.translate(dp(8), y + offsetY);
                entry.layout.draw(canvas);
                canvas.restore();
            }
            y += entryHeight;
        }

        if (currentOffset > 0) {
            paint.setColor(Color.argb(220, 255, 200, 80));
            String indicator = "▲ +" + currentOffset;
            float indicatorWidth = paint.measureText(indicator);
            canvas.drawText(indicator, width - indicatorWidth - dp(12), firstLineY + lineHeight * 0.8f, paint);
            paint.setColor(Color.WHITE);
        }
    }

    private int fadeAlpha(Line line, long now) {
        long age = now - line.born;
        if (age <= LIFE_MS) return 255;
        return (int) (255 * (1f - (age - LIFE_MS) / (float) FADE_MS));
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}

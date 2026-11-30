package com.saonline.neonlauncher.game;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewParent;
import android.webkit.ConsoleMessage;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

import java.io.File;
import java.io.FileInputStream;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * Offscreen Android WebView backend for MTA CLuaBrowserDefs (createBrowser, guiCreateBrowser).
 * Attaches WebViews to an offscreen host container inside the Activity window so Chromium's
 * compositor and requestAnimationFrame stay active, and double-buffers captured frames into
 * MtaDxView.MEMORY under key "tx:<browserId>" with zero per-frame bitmap allocations.
 */
final class BrowserEngine {
    private static final String TAG = "NeonBrowser";
    private static final long CAPTURE_INTERVAL_MS = 33L;
    private static final String MTA_BRIDGE_SHIM =
            "(function(){"
            + "if(!window.mta)window.mta={};"
            + "if(!window.mta.triggerEvent){"
            + "window.mta.triggerEvent=function(name){"
            + "var args=[];"
            + "for(var i=1;i<arguments.length;i++)args.push(arguments[i]);"
            + "if(window.__mtaNativeBridge&&window.__mtaNativeBridge.triggerEvent){"
            + "window.__mtaNativeBridge.triggerEvent(String(name),JSON.stringify(args));"
            + "}"
            + "};"
            + "}"
            + "})();";

    private static final String MTA_INPUT_FOCUS_SHIM =
            "(function(){"
            + "if(window.__mtaFocusHooked)return;window.__mtaFocusHooked=true;"
            + "function isEd(el){if(!el)return false;var t=(el.tagName||'').toLowerCase();"
            + "if(t==='textarea')return true;"
            + "if(t==='input'){var ty=(el.type||'text').toLowerCase();"
            + "return ty!=='button'&&ty!=='submit'&&ty!=='reset'&&ty!=='checkbox'&&ty!=='radio'&&ty!=='range'&&ty!=='color'&&ty!=='file';}"
            + "return !!el.isContentEditable;}"
            + "document.addEventListener('focusin',function(e){if(window.__mtaNativeBridge&&window.__mtaNativeBridge.onInputFocusChanged)window.__mtaNativeBridge.onInputFocusChanged(isEd(e.target));},true);"
            + "document.addEventListener('focusout',function(){setTimeout(function(){if(window.__mtaNativeBridge&&window.__mtaNativeBridge.onInputFocusChanged)window.__mtaNativeBridge.onInputFocusChanged(isEd(document.activeElement));},0);},true);"
            + "})();";

    interface Callbacks {
        void onLoadingStart(int id, String url, boolean mainFrame);
        void onDocumentReady(int id, String url, String title, boolean canBack, boolean canForward);
        void onLoadingFailed(int id, String url, int errorCode, String description);
        void onSourceReady(int id, String html);
        void onConsoleMessage(int id, String message);
        void onJsEvent(int id, String eventName, String argsJson);
        void onInputFocusChanged(int id, boolean gainedFocus);
    }

    private final class MtaJsBridge {
        private final int browserId;
        private final boolean allowEvents;

        MtaJsBridge(int browserId, boolean allowEvents) {
            this.browserId = browserId;
            this.allowEvents = allowEvents;
        }

        @JavascriptInterface
        public void triggerEvent(String eventName, String argsJson) {
            if (released || !allowEvents || eventName == null || eventName.isEmpty()) return;
            callbacks.onJsEvent(browserId, eventName, argsJson != null ? argsJson : "[]");
        }

        @JavascriptInterface
        public void onInputFocusChanged(boolean gainedFocus) {
            if (released) return;
            callbacks.onInputFocusChanged(browserId, gainedFocus);
        }
    }

    private static final class Slot {
        final int id;
        final WebView webView;
        final boolean isLocal;
        final boolean transparent;
        int width;
        int height;
        boolean paused;
        int lastMouseX;
        int lastMouseY;
        boolean mouseDown;
        long downTimeMs;
        final Bitmap[] buffers = new Bitmap[2];
        final Canvas[] canvases = new Canvas[2];
        int bufferIndex = 0;

        Slot(int id, WebView webView, int width, int height, boolean isLocal, boolean transparent) {
            this.id = id;
            this.webView = webView;
            this.width = width;
            this.height = height;
            this.isLocal = isLocal;
            this.transparent = transparent;
        }
    }

    private final Activity activity;
    private final ViewGroup offscreenHost;
    private final File resourceCacheRoot;
    private final Callbacks callbacks;
    private final Handler uiHandler = new Handler(Looper.getMainLooper());
    private final Map<Integer, Slot> slots = new HashMap<>();
    private boolean tickerRunning = false;
    private volatile boolean released = false;

    private final Runnable captureTick = new Runnable() {
        @Override
        public void run() {
            if (released || slots.isEmpty()) {
                tickerRunning = false;
                return;
            }
            for (Slot slot : slots.values()) {
                if (!slot.paused) captureSlot(slot);
            }
            uiHandler.postDelayed(this, CAPTURE_INTERVAL_MS);
        }
    };

    BrowserEngine(Activity activity, ViewGroup offscreenHost, File resourceCacheRoot, Callbacks callbacks) {
        this.activity = activity;
        this.offscreenHost = offscreenHost;
        this.resourceCacheRoot = resourceCacheRoot;
        this.callbacks = callbacks;
    }

    void handleCommand(String raw) {
        if (raw == null || raw.isEmpty() || released) return;
        uiHandler.post(() -> dispatchOnUi(raw));
    }

    void release() {
        released = true;
        uiHandler.post(() -> {
            uiHandler.removeCallbacks(captureTick);
            tickerRunning = false;
            for (Slot slot : slots.values()) {
                destroyWebView(slot);
            }
            slots.clear();
        });
    }

    private void dispatchOnUi(String raw) {
        if (released) return;
        int p1 = raw.indexOf('|');
        if (p1 <= 0) return;
        String verb = raw.substring(0, p1);
        String rest = raw.substring(p1 + 1);
        try {
            if ("create".equals(verb)) {
                String[] parts = rest.split("\\|", 5);
                if (parts.length < 5) return;
                int id = Integer.parseInt(parts[0]);
                int w = Math.max(1, Math.min(4096, Integer.parseInt(parts[1])));
                int h = Math.max(1, Math.min(4096, Integer.parseInt(parts[2])));
                boolean isLocal = "1".equals(parts[3]);
                boolean transparent = "1".equals(parts[4]);
                createSlot(id, w, h, isLocal, transparent);
            } else if ("destroy".equals(verb)) {
                int id = Integer.parseInt(rest);
                Slot slot = slots.remove(id);
                if (slot != null) destroyWebView(slot);
            } else if ("load".equals(verb)) {
                int bar = rest.indexOf('|');
                if (bar <= 0) return;
                int id = Integer.parseInt(rest.substring(0, bar));
                String url = rest.substring(bar + 1);
                Slot slot = slots.get(id);
                if (slot != null) slot.webView.loadUrl(url);
            } else if ("resize".equals(verb)) {
                String[] parts = rest.split("\\|", 3);
                if (parts.length < 3) return;
                int id = Integer.parseInt(parts[0]);
                int w = Math.max(1, Math.min(4096, Integer.parseInt(parts[1])));
                int h = Math.max(1, Math.min(4096, Integer.parseInt(parts[2])));
                Slot slot = slots.get(id);
                if (slot != null) {
                    slot.width = w;
                    slot.height = h;
                    layoutWebView(slot.webView, w, h);
                    captureSlot(slot);
                }
            } else if ("js".equals(verb)) {
                int bar = rest.indexOf('|');
                if (bar <= 0) return;
                int id = Integer.parseInt(rest.substring(0, bar));
                String code = rest.substring(bar + 1);
                Slot slot = slots.get(id);
                if (slot != null) slot.webView.evaluateJavascript(code, null);
            } else if ("pause".equals(verb)) {
                String[] parts = rest.split("\\|", 2);
                if (parts.length < 2) return;
                int id = Integer.parseInt(parts[0]);
                boolean paused = "1".equals(parts[1]);
                Slot slot = slots.get(id);
                if (slot != null) {
                    slot.paused = paused;
                    if (paused) slot.webView.onPause();
                    else slot.webView.onResume();
                }
            } else if ("mouse_move".equals(verb)) {
                String[] parts = rest.split("\\|", 3);
                if (parts.length < 3) return;
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) {
                    slot.lastMouseX = Integer.parseInt(parts[1]);
                    slot.lastMouseY = Integer.parseInt(parts[2]);
                    long now = SystemClock.uptimeMillis();
                    if (slot.mouseDown) {
                        MotionEvent ev = MotionEvent.obtain(slot.downTimeMs, now, MotionEvent.ACTION_MOVE,
                                slot.lastMouseX, slot.lastMouseY, 0);
                        slot.webView.dispatchTouchEvent(ev);
                        ev.recycle();
                    } else {
                        MotionEvent ev = MotionEvent.obtain(now, now, MotionEvent.ACTION_HOVER_MOVE,
                                slot.lastMouseX, slot.lastMouseY, 0);
                        ev.setSource(InputDevice.SOURCE_MOUSE);
                        slot.webView.dispatchGenericMotionEvent(ev);
                        ev.recycle();
                    }
                }
            } else if ("mouse_down".equals(verb)) {
                String[] parts = rest.split("\\|", 2);
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) {
                    slot.mouseDown = true;
                    slot.downTimeMs = SystemClock.uptimeMillis();
                    MotionEvent ev = MotionEvent.obtain(slot.downTimeMs, slot.downTimeMs, MotionEvent.ACTION_DOWN,
                            slot.lastMouseX, slot.lastMouseY, 0);
                    slot.webView.dispatchTouchEvent(ev);
                    ev.recycle();
                }
            } else if ("mouse_up".equals(verb)) {
                String[] parts = rest.split("\\|", 2);
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) {
                    long now = SystemClock.uptimeMillis();
                    MotionEvent ev = MotionEvent.obtain(slot.downTimeMs, now, MotionEvent.ACTION_UP,
                            slot.lastMouseX, slot.lastMouseY, 0);
                    slot.webView.dispatchTouchEvent(ev);
                    ev.recycle();
                    slot.mouseDown = false;
                }
            } else if ("wheel".equals(verb)) {
                String[] parts = rest.split("\\|", 3);
                if (parts.length < 3) return;
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) {
                    int dy = Integer.parseInt(parts[1]);
                    int dx = Integer.parseInt(parts[2]);
                    slot.webView.scrollBy(-dx, -dy);
                }
            } else if ("key".equals(verb)) {
                // "key|id|backspaces|specialKey|text"
                String[] parts = rest.split("\\|", 4);
                if (parts.length < 4) return;
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) {
                    int backspaces = Integer.parseInt(parts[1]);
                    String special = parts[2];
                    String text = parts[3];
                    injectKeyInput(slot, backspaces, special, text);
                }
            } else if ("back".equals(verb)) {
                Slot slot = slots.get(Integer.parseInt(rest));
                if (slot != null && slot.webView.canGoBack()) slot.webView.goBack();
            } else if ("forward".equals(verb)) {
                Slot slot = slots.get(Integer.parseInt(rest));
                if (slot != null && slot.webView.canGoForward()) slot.webView.goForward();
            } else if ("reload".equals(verb)) {
                String[] parts = rest.split("\\|", 2);
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null) slot.webView.reload();
            } else if ("source".equals(verb)) {
                int id = Integer.parseInt(rest);
                Slot slot = slots.get(id);
                if (slot != null) {
                    slot.webView.evaluateJavascript(
                            "(function(){return document.documentElement?document.documentElement.outerHTML:'';})()",
                            value -> {
                                if (released || slots.get(id) == null) return;
                                callbacks.onSourceReady(id, unquoteJsString(value));
                            });
                }
            } else if ("prop".equals(verb)) {
                String[] parts = rest.split("\\|", 3);
                if (parts.length < 3) return;
                Slot slot = slots.get(Integer.parseInt(parts[0]));
                if (slot != null && "mobile".equals(parts[1])) {
                    boolean mobile = "1".equals(parts[2]) || "true".equalsIgnoreCase(parts[2]);
                    WebSettings ws = slot.webView.getSettings();
                    ws.setUseWideViewPort(!mobile);
                    ws.setLoadWithOverviewMode(false);
                    slot.webView.setInitialScale(mobile ? 0 : 100);
                }
            }
        } catch (Exception error) {
            Log.w(TAG, "Browser command failed: " + verb + " -> " + error.getMessage());
        }
    }

    private static void injectKeyInput(Slot slot, int backspaces, String specialKey, String text) {
        for (int i = 0; i < backspaces; i++) {
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DEL));
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DEL));
        }
        if (text != null && !text.isEmpty()) {
            String escaped = escapeJsString(text);
            String js = "(function(){"
                    + "var el=document.activeElement;"
                    + "if(!el)return;"
                    + "var tag=(el.tagName||'').toLowerCase();"
                    + "if(tag==='input'||tag==='textarea'){"
                    + "var s=typeof el.selectionStart==='number'?el.selectionStart:el.value.length;"
                    + "var e=typeof el.selectionEnd==='number'?el.selectionEnd:el.value.length;"
                    + "el.value=el.value.slice(0,s)+" + escaped + "+el.value.slice(e);"
                    + "var pos=s+" + text.length() + ";"
                    + "if(el.setSelectionRange){try{el.setSelectionRange(pos,pos);}catch(_){}}"
                    + "el.dispatchEvent(new Event('input',{bubbles:true}));"
                    + "}else if(el.isContentEditable){"
                    + "document.execCommand('insertText',false," + escaped + ");"
                    + "}"
                    + "})();";
            slot.webView.evaluateJavascript(js, null);
        }
        if ("enter".equals(specialKey)) {
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ENTER));
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_ENTER));
        } else if ("tab".equals(specialKey)) {
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_TAB));
            slot.webView.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_TAB));
        }
    }

    private static String escapeJsString(String raw) {
        StringBuilder sb = new StringBuilder(raw.length() + 4);
        sb.append('"');
        for (int i = 0; i < raw.length(); i++) {
            char c = raw.charAt(i);
            if (c == '\\') sb.append("\\\\");
            else if (c == '"') sb.append("\\\"");
            else if (c == '\n') sb.append("\\n");
            else if (c == '\r') sb.append("\\r");
            else if (c == '\t') sb.append("\\t");
            else if (c == '\u2028') sb.append("\\u2028");
            else if (c == '\u2029') sb.append("\\u2029");
            else if (c < 0x20) sb.append(String.format(Locale.US, "\\u%04x", (int) c));
            else sb.append(c);
        }
        sb.append('"');
        return sb.toString();
    }

    private void createSlot(int id, int width, int height, boolean isLocal, boolean transparent) {
        Slot prev = slots.remove(id);
        if (prev != null) destroyWebView(prev);

        WebView webView = new WebView(activity);
        webView.setBackgroundColor(transparent ? Color.TRANSPARENT : Color.WHITE);
        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        // Desktop CEF parity: 1 CSS pixel == 1 browser texture pixel regardless of Android screen density.
        settings.setUseWideViewPort(true);
        settings.setLoadWithOverviewMode(false);
        webView.setInitialScale(100);

        webView.addJavascriptInterface(new MtaJsBridge(id, isLocal), "__mtaNativeBridge");

        if (offscreenHost != null) {
            offscreenHost.addView(webView, new FrameLayout.LayoutParams(width, height));
        }

        webView.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onConsoleMessage(ConsoleMessage cm) {
                if (!released && slots.get(id) != null && cm != null && cm.message() != null) {
                    callbacks.onConsoleMessage(id, cm.message());
                }
                return super.onConsoleMessage(cm);
            }
        });
        webView.setWebViewClient(new WebViewClient() {
            @Override
            public void onPageStarted(WebView view, String url, Bitmap favicon) {
                if (released || slots.get(id) == null) return;
                if (isLocal) view.evaluateJavascript(MTA_BRIDGE_SHIM, null);
                view.evaluateJavascript(MTA_INPUT_FOCUS_SHIM, null);
                callbacks.onLoadingStart(id, url != null ? url : "", true);
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                if (released || slots.get(id) == null) return;
                if (isLocal) view.evaluateJavascript(MTA_BRIDGE_SHIM, null);
                view.evaluateJavascript(MTA_INPUT_FOCUS_SHIM, null);
                Slot s = slots.get(id);
                if (s != null && !s.paused) captureSlot(s);
                callbacks.onDocumentReady(id, url != null ? url : "",
                        view.getTitle() != null ? view.getTitle() : "",
                        view.canGoBack(), view.canGoForward());
            }

            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (released || slots.get(id) == null) return;
                if (request != null && request.isForMainFrame()) {
                    callbacks.onLoadingFailed(id,
                            request.getUrl() != null ? request.getUrl().toString() : "",
                            error != null ? error.getErrorCode() : -1,
                            error != null && error.getDescription() != null ? error.getDescription().toString() : "error");
                }
            }

            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest request) {
                if (!isLocal || released || request == null || request.getUrl() == null) return null;
                return tryServeLocalResource(request.getUrl());
            }
        });

        layoutWebView(webView, width, height);
        Slot slot = new Slot(id, webView, width, height, isLocal, transparent);
        slots.put(id, slot);
        captureSlot(slot);
        if (!tickerRunning) {
            tickerRunning = true;
            uiHandler.postDelayed(captureTick, CAPTURE_INTERVAL_MS);
        }
    }

    private WebResourceResponse tryServeLocalResource(Uri uri) {
        if (resourceCacheRoot == null) return null;
        String scheme = uri.getScheme() != null ? uri.getScheme().toLowerCase(Locale.US) : "";
        String host = uri.getHost() != null ? uri.getHost().toLowerCase(Locale.US) : "";
        String relPath = null;
        if ("mta".equals(scheme)) {
            String p = uri.getPath();
            relPath = (host.isEmpty() ? "" : host) + (p != null ? p : "");
        } else if (("http".equals(scheme) || "https".equals(scheme)) && "mta".equals(host)) {
            String p = uri.getPath();
            if (p != null && p.startsWith("/")) p = p.substring(1);
            relPath = p;
        }
        if (relPath == null || relPath.isEmpty() || relPath.contains("..")) return null;
        File candidate = new File(resourceCacheRoot, relPath);
        if (!candidate.isFile() && relPath.startsWith("local/")) {
            candidate = new File(resourceCacheRoot, relPath.substring(6));
        }
        if (!candidate.isFile()) return null;
        try {
            String canonRoot = resourceCacheRoot.getCanonicalPath();
            String canonPrefix = canonRoot.endsWith(File.separator) ? canonRoot : (canonRoot + File.separator);
            String canonFile = candidate.getCanonicalPath();
            if (!canonFile.startsWith(canonPrefix)) return null;
            String mime = mimeForPath(canonFile);
            String encoding = isTextualMime(mime) ? "UTF-8" : null;
            return new WebResourceResponse(mime, encoding, new FileInputStream(candidate));
        } catch (Exception ignored) {
            return null;
        }
    }

    private static boolean isTextualMime(String mime) {
        return mime.startsWith("text/")
                || "application/javascript".equals(mime)
                || "application/json".equals(mime)
                || "image/svg+xml".equals(mime);
    }

    private static String mimeForPath(String path) {
        String lower = path.toLowerCase(Locale.US);
        if (lower.endsWith(".html") || lower.endsWith(".htm")) return "text/html";
        if (lower.endsWith(".css")) return "text/css";
        if (lower.endsWith(".js") || lower.endsWith(".mjs")) return "application/javascript";
        if (lower.endsWith(".json")) return "application/json";
        if (lower.endsWith(".png")) return "image/png";
        if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) return "image/jpeg";
        if (lower.endsWith(".webp")) return "image/webp";
        if (lower.endsWith(".svg")) return "image/svg+xml";
        if (lower.endsWith(".woff2")) return "font/woff2";
        if (lower.endsWith(".ttf")) return "font/ttf";
        return "application/octet-stream";
    }

    private static void layoutWebView(WebView webView, int width, int height) {
        ViewGroup.LayoutParams lp = webView.getLayoutParams();
        if (lp != null && (lp.width != width || lp.height != height)) {
            lp.width = width;
            lp.height = height;
            webView.setLayoutParams(lp);
        }
        int mw = View.MeasureSpec.makeMeasureSpec(width, View.MeasureSpec.EXACTLY);
        int mh = View.MeasureSpec.makeMeasureSpec(height, View.MeasureSpec.EXACTLY);
        webView.measure(mw, mh);
        webView.layout(0, 0, width, height);
    }

    private static void captureSlot(Slot slot) {
        try {
            int idx = slot.bufferIndex;
            Bitmap bmp = slot.buffers[idx];
            if (bmp == null || bmp.isRecycled() || bmp.getWidth() != slot.width || bmp.getHeight() != slot.height) {
                bmp = Bitmap.createBitmap(slot.width, slot.height, Bitmap.Config.ARGB_8888);
                slot.buffers[idx] = bmp;
                slot.canvases[idx] = new Canvas(bmp);
            }
            if (slot.transparent) bmp.eraseColor(Color.TRANSPARENT);
            slot.webView.draw(slot.canvases[idx]);
            MtaDxView.putMemoryBitmap("tx:" + slot.id, bmp);
            slot.bufferIndex = idx ^ 1;
        } catch (RuntimeException | OutOfMemoryError ignored) {
        }
    }

    private static void destroyWebView(Slot slot) {
        MtaDxView.removeMemoryBitmap("tx:" + slot.id);
        slot.buffers[0] = null;
        slot.buffers[1] = null;
        slot.canvases[0] = null;
        slot.canvases[1] = null;
        try {
            ViewParent parent = slot.webView.getParent();
            if (parent instanceof ViewGroup) ((ViewGroup) parent).removeView(slot.webView);
            slot.webView.stopLoading();
            slot.webView.loadUrl("about:blank");
            slot.webView.destroy();
        } catch (Exception ignored) {
        }
    }

    static String unquoteJsString(String raw) {
        if (raw == null || "null".equals(raw)) return "";
        if (raw.length() < 2 || raw.charAt(0) != '"' || raw.charAt(raw.length() - 1) != '"') return raw;
        StringBuilder out = new StringBuilder(raw.length() - 2);
        int end = raw.length() - 1;
        for (int i = 1; i < end; i++) {
            char ch = raw.charAt(i);
            if (ch == '\\' && i + 1 < end) {
                char next = raw.charAt(++i);
                switch (next) {
                    case '"': out.append('"'); break;
                    case '\\': out.append('\\'); break;
                    case '/': out.append('/'); break;
                    case 'b': out.append('\b'); break;
                    case 'f': out.append('\f'); break;
                    case 'n': out.append('\n'); break;
                    case 'r': out.append('\r'); break;
                    case 't': out.append('\t'); break;
                    case 'u':
                        if (i + 4 < end) {
                            try {
                                out.append((char) Integer.parseInt(raw.substring(i + 1, i + 5), 16));
                                i += 4;
                                break;
                            } catch (NumberFormatException ignored) {
                            }
                        }
                        out.append('\\').append('u');
                        break;
                    default:
                        out.append('\\').append(next);
                        break;
                }
            } else {
                out.append(ch);
            }
        }
        return out.toString();
    }
}

package com.saonline.neonlauncher.game;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Color;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.view.Gravity;
import android.view.ViewGroup.LayoutParams;
import android.view.Window;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.core.view.WindowInsetsControllerCompat;

import com.saonline.neonlauncher.BuildConfig;
import com.saonline.neonlauncher.R;
import com.saonline.neonlauncher.ui.FullscreenWindows;
import org.json.JSONObject;

/**
 * The error popup for every refusal, timeout and drop, with Reconnect and Close (P3.1).
 * Title and text are the desktop error box (net/DisconnectMessages, CCore::ShowErrorMessageBox);
 * the bundled assets/ui/disconnect.html draws it as the Neon desktop web menu's system modal
 * (Tools/server-browser-prototype NativeMessageModal + index.css .modal--system.modal--error).
 * A server page (UI_DISCONNECT_URL) replaces it when set; it receives the same setDialog call.
 */
final class DisconnectDialog {
    interface Actions {
        void onRetry();
        void onQuit();
    }

    private static final String BUNDLED = "file:///android_asset/ui/disconnect.html";

    private final Activity activity;
    private final String title;
    private final String message;
    private final String gameDirectory;
    private final Actions actions;
    private final Handler mainHandler = new Handler(Looper.getMainLooper());
    private Dialog dialog;
    private FrameLayout content;
    private WebView web;
    private LinearLayout nativePanel;
    private Insets cutoutInsets = Insets.NONE;
    private boolean pageReady = false;
    private boolean fellBack = false;

    DisconnectDialog(Activity activity, String title, String message, String gameDirectory, Actions actions) {
        this.activity = activity;
        this.title = title;
        this.message = message;
        this.gameDirectory = gameDirectory;
        this.actions = actions;
    }

    void show() {
        if (activity.isFinishing() || activity.isDestroyed()) return;
        content = new FrameLayout(activity);
        content.setBackgroundColor(Color.TRANSPARENT);
        ViewCompat.setOnApplyWindowInsetsListener(content, (view, insets) -> {
            // Keep the root edge-to-edge so the WebView backdrop fills behind the display cutout
            // without a solid black bar; forward cutout insets to CSS or the native fallback panel.
            cutoutInsets = insets.getInsets(WindowInsetsCompat.Type.displayCutout());
            applyCutoutInsets();
            return WindowInsetsCompat.CONSUMED;
        });
        dialog = new Dialog(activity, R.style.Theme_WorldRPGNeon_Disconnect);
        dialog.setCancelable(false);
        dialog.setContentView(content, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        Window window = dialog.getWindow();
        if (window != null) {
            FullscreenWindows.apply(window, content);
            window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN
                    | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING);
        }
        try {
            loadPage();
        } catch (RuntimeException error) {
            Log.w("DisconnectDialog", "Could not initialize the error page", error);
            showNativeActions();
        }
        dialog.show();
        if (window != null) {
            window.setLayout(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
            FullscreenWindows.apply(window, content);
            WindowInsetsControllerCompat controller = WindowCompat.getInsetsController(window, content);
            controller.hide(WindowInsetsCompat.Type.systemBars() | WindowInsetsCompat.Type.ime());
        }
        ViewCompat.requestApplyInsets(content);
    }

    private void loadPage() {
        web = new WebView(activity);
        web.setBackgroundColor(Color.TRANSPARENT);
        web.getSettings().setJavaScriptEnabled(true);
        // The desktop modal font (SA Bank Gothic, MTA/cgui/sabankgothic.ttf) is read from the game folder.
        web.getSettings().setAllowFileAccess(true);
        web.addJavascriptInterface(new Bridge(), "Neon");
        web.setWebViewClient(new WebViewClient() {
            @Override
            public void onReceivedError(WebView view, WebResourceRequest request, WebResourceError error) {
                if (request.isForMainFrame()) handlePageFailure(view);
            }

            @Override
            public void onReceivedHttpError(WebView view, WebResourceRequest request, WebResourceResponse response) {
                if (request.isForMainFrame()) handlePageFailure(view);
            }

            @Override
            public boolean onRenderProcessGone(WebView view, RenderProcessGoneDetail detail) {
                if (view == web) showNativeActions();
                return true;
            }

            @Override
            public void onPageFinished(WebView view, String url) {
                if (dialog == null || view != web) return;
                java.io.File font = gameDirectory == null ? null
                        : new java.io.File(gameDirectory, "MTA/cgui/sabankgothic.ttf");
                String fontUrl = font != null && font.isFile() ? android.net.Uri.fromFile(font).toString() : "";
                String args = quote(title) + "," + quote(message) + "," + quote(fontUrl);
                if (BUNDLED.equals(url)) {
                    android.os.LocaleList locales = activity.getResources().getConfiguration().getLocales();
                    String locale = (locales.isEmpty() ? java.util.Locale.getDefault() : locales.get(0)).toLanguageTag();
                    args += "," + quote(activity.getString(R.string.disconnect_close))
                            + "," + quote(activity.getString(R.string.disconnect_retry)) + "," + quote(locale);
                }
                view.evaluateJavascript("if (window.setDialog) window.setDialog(" + args
                        + "); else if (window.setMessage) window.setMessage(" + quote(message) + ");", null);
                pageReady = true;
                applyCutoutInsets();
            }
        });

        String url = BuildConfig.UI_DISCONNECT_URL;
        fellBack = url == null || url.isBlank() || BUNDLED.equals(url);
        content.addView(web, new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        web.loadUrl(fellBack ? BUNDLED : url);
    }

    private void applyCutoutInsets() {
        if (web != null && pageReady) {
            float density = Math.max(1f, activity.getResources().getDisplayMetrics().density);
            int l = Math.round(cutoutInsets.left / density);
            int t = Math.round(cutoutInsets.top / density);
            int r = Math.round(cutoutInsets.right / density);
            int b = Math.round(cutoutInsets.bottom / density);
            web.evaluateJavascript(
                    "var s=document.documentElement&&document.documentElement.style;"
                            + "if(s){s.setProperty('--safe-left','" + l + "px');"
                            + "s.setProperty('--safe-top','" + t + "px');"
                            + "s.setProperty('--safe-right','" + r + "px');"
                            + "s.setProperty('--safe-bottom','" + b + "px');}",
                    null);
        }
        if (nativePanel != null) {
            int pad = Math.round(24 * activity.getResources().getDisplayMetrics().density);
            nativePanel.setPadding(
                    pad + cutoutInsets.left,
                    pad + cutoutInsets.top,
                    pad + cutoutInsets.right,
                    pad + cutoutInsets.bottom);
        }
    }

    private void handlePageFailure(WebView view) {
        if (view != web) return;
        if (fellBack) {
            showNativeActions();
        } else {
            fellBack = true;
            pageReady = false;
            view.loadUrl(BUNDLED);
        }
    }

    private void releaseWebView() {
        if (web == null) return;
        WebView old = web;
        web = null;
        if (content != null) content.removeView(old);
        old.destroy();
    }

    private void showNativeActions() {
        releaseWebView();
        if (dialog == null || content == null) return;
        content.setBackgroundColor(0xE60B0F12);
        LinearLayout panel = new LinearLayout(activity);
        panel.setOrientation(LinearLayout.VERTICAL);
        nativePanel = panel;
        applyCutoutInsets();
        TextView heading = new TextView(activity);
        heading.setText(title);
        heading.setTextSize(24);
        heading.setTextColor(Color.WHITE);
        panel.addView(heading);
        ScrollView scroll = new ScrollView(activity);
        scroll.setFillViewport(true);
        TextView text = new TextView(activity);
        text.setText(message);
        text.setTextColor(0xFFDCE4EC);
        text.setGravity(Gravity.CENTER_VERTICAL);
        scroll.addView(text);
        panel.addView(scroll, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout row = new LinearLayout(activity);
        row.setGravity(Gravity.END);
        Button close = new Button(activity);
        close.setText(R.string.disconnect_close);
        close.setOnClickListener(v -> finish(false));
        row.addView(close);
        Button retry = new Button(activity);
        retry.setText(R.string.disconnect_retry);
        retry.setOnClickListener(v -> finish(true));
        row.addView(retry);
        panel.addView(row);
        content.addView(panel, new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
    }

    void dismiss() {
        mainHandler.removeCallbacksAndMessages(null);
        if (dialog == null) return;
        Dialog old = dialog;
        dialog = null;
        releaseWebView();
        try {
            if (old.isShowing()) old.dismiss();
        } catch (IllegalArgumentException ignored) {
            // Activity window was already torn down before dismiss ran.
        }
        nativePanel = null;
        pageReady = false;
        content = null;
    }

    private void finish(boolean retry) {
        if (dialog == null || activity.isFinishing() || activity.isDestroyed()) return;
        dismiss();
        if (retry) actions.onRetry();
        else actions.onQuit();
    }

    private static String quote(String text) {
        return JSONObject.quote(text == null ? "" : text);
    }

    private final class Bridge {
        @JavascriptInterface
        public void retry() {
            mainHandler.post(() -> finish(true));
        }

        @JavascriptInterface
        public void quit() {
            mainHandler.post(() -> finish(false));
        }
    }
}

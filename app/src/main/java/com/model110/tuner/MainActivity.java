package com.model110.tuner;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Insets;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.WebChromeClient;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.io.FileDescriptor;
import java.io.PrintWriter;

public class MainActivity extends Activity {

    static {
        System.loadLibrary("tuner110");
    }

    private static final int REQ_RECORD_AUDIO = 1101;

    private FrameLayout rootContainer;
    private WebView webView;
    private AudioManager audioManager;
    private AudioDeviceCallback deviceCallback;
    private final Object streamLock = new Object();
    private boolean interceptBack = false;
    // Capture requests can arrive from the WebView thread during an activity transition.
    // These three flags are protected by streamLock.
    private boolean resumed = false;
    private boolean deferredStart = false;
    private boolean tunerWantedByUi = false;
    private volatile boolean preferBuiltInMic = true;
    private volatile int activeDeviceId = -1;
    private boolean lastExternalPresent = false;
    private String lastExternalKey = "";
    private OnBackInvokedCallback backInvokedCallback;

    // JNI bindings implemented in android_jni_bridge.cpp
    private static native boolean nativeStart(int preferredDeviceId, int selectedChannel);
    private static native void nativeStop();
    private static native void nativeUpdateConfig(String configJson);
    private static native void nativeSetMuted(boolean muted);
    private static native String nativePollFrame();
    private static native void nativeSetOutputVolume(float volume01, boolean muted);
    private static native void nativeSetGuideTone(boolean active, double freqHz);
    private static native void nativeTriggerUiSound(int kind);
    private static native String nativeTraceCommand(int command);
    private static native void nativeTraceWeb(int session, long sequence, int stage, double jsMs,
            boolean visible, double hz, double targetHz, double cents, double display, double readout,
            long acceptedSequence, int bandSource, double bandSpeed);

    // Only the local dumpsys command can start or export an in-memory trace.
    @Override
    public void dump(String prefix, FileDescriptor fd, PrintWriter writer, String[] args) {
        if (BuildConfig.DEBUG && args != null) {
            for (String arg : args) {
                switch (arg) {
                    case "model110-start": writer.print(nativeTraceCommand(1)); return;
                    case "model110-dump": writer.print(nativeTraceCommand(2)); return;
                    case "model110-clear": writer.print(nativeTraceCommand(0)); return;
                }
            }
        }
        super.dump(prefix, fd, writer, args);
    }

    public static final class TraceBridge {
        @JavascriptInterface
        public void observe(int session, double sequence, int stage, double jsMs, boolean visible,
                            double hz, double targetHz, double cents, double display, double readout,
                            double acceptedSequence, int bandSource, double bandSpeed) {
            if (BuildConfig.DEBUG) {
                nativeTraceWeb(session, (long) sequence, stage, jsMs, visible, hz, targetHz, cents,
                        display, readout, (long) acceptedSequence, bandSource, bandSpeed);
            }
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        rootContainer = new FrameLayout(this);
        rootContainer.setBackgroundColor(Color.parseColor("#090A0D"));

        webView = new WebView(this);
        webView.setBackgroundColor(Color.parseColor("#090A0D"));
        rootContainer.addView(webView, new FrameLayout.LayoutParams(
            ViewGroup.LayoutParams.MATCH_PARENT,
            ViewGroup.LayoutParams.MATCH_PARENT
        ));
        setContentView(rootContainer);

        // The native container owns the safe area. Forward keyboard changes to WebView
        // without applying system bar and cutout padding again through CSS env().
        rootContainer.setOnApplyWindowInsetsListener((v, insets) -> {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
                int handled = WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout();
                Insets bars = insets.getInsets(handled);
                v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
                return new WindowInsets.Builder(insets)
                    .setInsets(handled, Insets.NONE)
                    .setDisplayCutout(null)
                    .build();
            }
            v.setPadding(
                insets.getSystemWindowInsetLeft(),
                insets.getSystemWindowInsetTop(),
                insets.getSystemWindowInsetRight(),
                insets.getSystemWindowInsetBottom()
            );
            return insets;
        });

        WebSettings settings = webView.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setMediaPlaybackRequiresUserGesture(false);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setBuiltInZoomControls(false);
        settings.setDisplayZoomControls(false);
        settings.setTextZoom(100);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);

        webView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        webView.setWebViewClient(new WebViewClient() {
            @Override
            public void onPageFinished(WebView view, String url) {
                super.onPageFinished(view, url);
                notifyExternalInputState(true);
            }
        });
        webView.setWebChromeClient(new WebChromeClient());
        webView.addJavascriptInterface(new AndroidBridge(), "AndroidBridge");
        if (BuildConfig.DEBUG) webView.addJavascriptInterface(new TraceBridge(), "Model110Trace");

        audioManager = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        if (audioManager != null) {
            deviceCallback = new AudioDeviceCallback() {
                @Override
                public void onAudioDevicesAdded(AudioDeviceInfo[] addedDevices) {
                    rebindInputDeviceIfChanged();
                }

                @Override
                public void onAudioDevicesRemoved(AudioDeviceInfo[] removedDevices) {
                    rebindInputDeviceIfChanged();
                }
            };
            audioManager.registerAudioDeviceCallback(deviceCallback, new Handler(Looper.getMainLooper()));
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            backInvokedCallback = this::dispatchBackToWebView;
        }

        webView.clearCache(false);
        webView.loadUrl("file:///android_asset/index.html");
    }

    private AudioDeviceInfo findExternalInputDevice() {
        if (audioManager == null) return null;
        AudioDeviceInfo[] inputs = audioManager.getDevices(AudioManager.GET_DEVICES_INPUTS);
        // Priority 1: Dedicated USB audio interface / ADC (TYPE_USB_DEVICE)
        for (AudioDeviceInfo dev : inputs) {
            if (dev.getType() == AudioDeviceInfo.TYPE_USB_DEVICE) {
                return dev;
            }
        }
        // Priority 2: Compact USB-C ADC dongle / TRRS line adapter (TYPE_USB_HEADSET / LINE)
        for (AudioDeviceInfo dev : inputs) {
            int type = dev.getType();
            if (type == AudioDeviceInfo.TYPE_USB_HEADSET ||
                type == AudioDeviceInfo.TYPE_LINE_ANALOG ||
                type == AudioDeviceInfo.TYPE_AUX_LINE) {
                return dev;
            }
        }
        return null;
    }

    private int resolvePreferredInputDeviceId() {
        if (preferBuiltInMic) return 0;
        AudioDeviceInfo ext = findExternalInputDevice();
        return (ext != null) ? ext.getId() : 0;
    }

    private void notifyExternalInputState(boolean forceEmit) {
        AudioDeviceInfo ext = findExternalInputDevice();
        boolean present = (ext != null);
        String prod = (ext != null && ext.getProductName() != null)
            ? ext.getProductName().toString().replace("\"", "").replace("'", "").replace("\\", "").trim()
            : "";
        String devKey = (ext != null) ? (ext.getType() + ":" + prod) : "";
        if (!forceEmit && present == lastExternalPresent && devKey.equals(lastExternalKey)) return;
        lastExternalPresent = present;
        lastExternalKey = devKey;
        if (!present) {
            preferBuiltInMic = true;
        }
        final String safeName = prod;
        final String safeKey = devKey;
        if (webView != null) {
            webView.post(() -> {
                if (webView != null) {
                    webView.evaluateJavascript(
                        "window.__tuner110OnExternalAudioInput && window.__tuner110OnExternalAudioInput("
                        + present + ", '" + safeName + "', '" + safeKey + "');",
                        null
                    );
                }
            });
        }
    }

    private void rebindInputDeviceIfChanged() {
        notifyExternalInputState(false);
        synchronized (streamLock) {
            if (!resumed || !tunerWantedByUi || !hasRecordPermission()) return;
            int preferred = resolvePreferredInputDeviceId();
            if (preferred != activeDeviceId) {
                activeDeviceId = preferred;
                nativeStart(activeDeviceId, 0);
            }
        }
    }

    private boolean hasRecordPermission() {
        return checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED;
    }

    private void requestRecordPermission() {
        synchronized (streamLock) {
            // The WebView may have queued this request just before onPause.
            if (!resumed) {
                deferredStart = true;
                return;
            }
        }
        requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQ_RECORD_AUDIO);
    }

    private void notifyRecordPermission(boolean granted) {
        if (webView == null) return;
        webView.post(() -> {
            if (webView != null) {
                webView.evaluateJavascript(
                    "window.__tuner110OnAudioPermission && window.__tuner110OnAudioPermission(" + granted + ");",
                    null
                );
            }
        });
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode == REQ_RECORD_AUDIO) {
            boolean granted = grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED;
            notifyRecordPermission(granted);
        }
    }

    private void dispatchBackToWebView() {
        if (webView == null) {
            finish();
            return;
        }
        webView.evaluateJavascript(
            "(function(){ return Boolean(window.__tuner110HandleBack && window.__tuner110HandleBack()); })();",
            result -> {
                if (!"true".equals(result)) {
                    finish();
                }
            }
        );
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        if (interceptBack && webView != null) {
            dispatchBackToWebView();
        } else {
            super.onBackPressed();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (webView != null) {
            webView.onResume();
        }
        synchronized (streamLock) {
            resumed = true;
            if (deferredStart) {
                deferredStart = false;
                // Let the existing WebView permission callback retry startTuner and
                // publish the actual stream result, including an open failure.
                if (hasRecordPermission()) notifyRecordPermission(true);
                else requestRecordPermission();
            } else if (tunerWantedByUi && hasRecordPermission()) {
                activeDeviceId = resolvePreferredInputDeviceId();
                nativeStart(activeDeviceId, 0);
            }
        }
    }

    @Override
    protected void onPause() {
        if (webView != null) {
            webView.evaluateJavascript(
                "window.__tuner110OnAppPaused && window.__tuner110OnAppPaused();",
                null
            );
        }
        synchronized (streamLock) {
            resumed = false;
            activeDeviceId = -1;
            nativeSetGuideTone(false, 440.0);
            nativeStop();
        }
        if (webView != null) {
            webView.onPause();
        }
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        syncBackDispatcherRegistration(false);
        if (audioManager != null && deviceCallback != null) {
            audioManager.unregisterAudioDeviceCallback(deviceCallback);
        }
        nativeSetGuideTone(false, 440.0);
        nativeStop();
        if (webView != null) {
            if (BuildConfig.DEBUG) {
                webView.removeJavascriptInterface("Model110Trace");
                nativeTraceCommand(0);
            }
            webView.removeJavascriptInterface("AndroidBridge");
            webView.destroy();
            webView = null;
        }
        super.onDestroy();
    }

    private void syncBackDispatcherRegistration(boolean shouldIntercept) {
        if (interceptBack == shouldIntercept) return;
        interceptBack = shouldIntercept;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU && backInvokedCallback != null) {
            OnBackInvokedDispatcher dispatcher = getOnBackInvokedDispatcher();
            if (shouldIntercept) {
                dispatcher.registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                    backInvokedCallback
                );
            } else {
                dispatcher.unregisterOnBackInvokedCallback(backInvokedCallback);
            }
        }
    }

    private void applySystemBarAppearance(boolean lightBars) {
        Window window = getWindow();
        int barColor = lightBars ? Color.parseColor("#EEF2F6") : Color.parseColor("#090A0D");
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.VANILLA_ICE_CREAM) {
            window.setStatusBarColor(barColor);
            window.setNavigationBarColor(barColor);
        } else {
            // Draw the same theme color behind gesture and three-button navigation.
            window.setNavigationBarContrastEnforced(false);
        }
        if (rootContainer != null) {
            rootContainer.setBackgroundColor(barColor);
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController ctrl = window.getInsetsController();
            if (ctrl != null) {
                int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                         | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                ctrl.setSystemBarsAppearance(lightBars ? mask : 0, mask);
            }
        }
    }

    public final class AndroidBridge {

        @JavascriptInterface
        public boolean startTuner() {
            synchronized (streamLock) {
                if (!resumed) {
                    deferredStart = true;
                    return false;
                }
                if (!hasRecordPermission()) {
                    runOnUiThread(MainActivity.this::requestRecordPermission);
                    return false;
                }
                activeDeviceId = resolvePreferredInputDeviceId();
                tunerWantedByUi = nativeStart(activeDeviceId, 0);
                return tunerWantedByUi;
            }
        }

        @JavascriptInterface
        public void stopTuner() {
            synchronized (streamLock) {
                deferredStart = false;
                tunerWantedByUi = false;
                activeDeviceId = -1;
                nativeStop();
            }
        }

        @JavascriptInterface
        public void updateTunerConfig(String configJson) {
            if (configJson != null) {
                nativeUpdateConfig(configJson);
            }
        }

        @JavascriptInterface
        public void setTunerMuted(boolean muted) {
            nativeSetMuted(muted);
        }

        @JavascriptInterface
        public String pollTunerFrame() {
            return nativePollFrame();
        }

        @JavascriptInterface
        public void setOutputVolume(double volume01, boolean muted) {
            float safeVol = (float) Math.max(0.0, Math.min(1.0, volume01));
            nativeSetOutputVolume(safeVol, muted);
        }

        @JavascriptInterface
        public void setGuideTone(boolean active, double freqHz) {
            // Match the native MONO guide range across the full A4 control.
            double safeHz = Math.max(13.5, Math.min(4900.0, freqHz));
            nativeSetGuideTone(active, safeHz);
        }

        @JavascriptInterface
        public void triggerUiSound(int kind) {
            nativeTriggerUiSound(kind);
        }

        @JavascriptInterface
        public boolean hasExternalInput() {
            return findExternalInputDevice() != null;
        }

        @JavascriptInterface
        public void setPreferBuiltInMic(boolean preferMic) {
            if (preferBuiltInMic == preferMic) return;
            preferBuiltInMic = preferMic;
            runOnUiThread(MainActivity.this::rebindInputDeviceIfChanged);
        }

        @JavascriptInterface
        public void setKeepScreenOn(boolean keepOn) {
            runOnUiThread(() -> {
                if (keepOn) {
                    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                } else {
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                }
            });
        }

        @JavascriptInterface
        public void setStageTheme(String theme) {
            final boolean isLight = "light".equalsIgnoreCase(theme);
            runOnUiThread(() -> applySystemBarAppearance(isLight));
        }

        @JavascriptInterface
        public void setBackIntercept(boolean intercept) {
            runOnUiThread(() -> syncBackDispatcherRegistration(intercept));
        }

        @JavascriptInterface
        public boolean isSystemDarkMode() {
            int mask = getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK;
            return mask == Configuration.UI_MODE_NIGHT_YES;
        }

        @JavascriptInterface
        public void copyToClipboard(String text) {
            if (text == null) return;
            runOnUiThread(() -> {
                ClipboardManager cm = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                if (cm != null) {
                    cm.setPrimaryClip(ClipData.newPlainText("Tuner 110", text));
                }
            });
        }
    }
}

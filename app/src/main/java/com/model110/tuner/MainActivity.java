package com.model110.tuner;

import android.Manifest;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Choreographer;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.io.FileDescriptor;
import java.io.PrintWriter;
import java.util.Locale;

/** The app: microphone and engine, the screen, and what lies over it. */
public class MainActivity extends Activity implements Tuner.Listener, Screen.Host {

    static { System.loadLibrary("tuner110"); }

    private static final int ASK_MIC = 1101;

    // Implemented in android_jni_bridge.cpp
    private static native boolean nativeStart(int deviceId, boolean external);
    private static native void nativeStop();
    private static native void nativeUpdateConfig(String configJson);
    private static native void nativeSetMuted(boolean muted);
    private static native String nativePollFrame();
    private static native void nativeSetOutputVolume(float volume01, boolean muted);
    private static native void nativeSetGuideTone(boolean active, double freqHz);
    private static native void nativeTriggerUiSound(int kind);
    private static native String nativeTraceCommand(int command);
    private static native void nativeTraceWeb(int session, long sequence, int stage, double jsMs, boolean visible, double hz, double targetHz, double cents, double display, double readout,
            long acceptedSequence, int bandSource, double bandSpeed);

    private Settings set;
    private Store store;
    private Tuner tuner, basicTuner;                                      // tuner: of the screen that is open
    private ProTuner proTuner;
    private Catalog catalog;
    private Names names;
    private final Frame frame = new Frame();
    private Context tr;                                                  // speaks the language of the app
    private Theme theme;

    private FrameLayout root;
    private Screen screen;
    private Sheets sheets;
    private Picker picker;
    private View opener;                                                 // the key a keyboard opened the page with
    private TextView toast;
    private final int[] bars = new int[4];
    private final Runnable hideToast = () -> toast.animate().alpha(0).setDuration(200).withEndAction(() -> toast.setVisibility(View.GONE)).start();

    private AudioManager audio;
    private AudioDeviceCallback devices;
    private boolean resumed, running, tried, asked, askedByHand;             // tried: to open the input, since the app came to the front
    private int deviceId = -1;
    private String deviceKey = "", deviceName = "";                       // the plugged-in input, "" for none

    private String sentConfig = "";
    private int sentVolume = -1;
    private boolean keepsAwake, takesBack;
    private OnBackInvokedCallback backCall;

    // ---- life ----

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        store = new Store(this);
        if (FromWeb.needed(this, store)) { startActivity(new Intent(this, FromWeb.class)); finish(); return; }
        set = store.load();
        Pen.loadFonts(this);
        try (java.io.Reader r = new java.io.InputStreamReader(getAssets().open("pro.txt"), java.nio.charset.StandardCharsets.UTF_8)) { catalog = new Catalog(r); }
        catch (java.io.IOException broken) { throw new IllegalStateException(broken); }
        store.loadOwn(catalog.own);
        basicTuner = new Tuner(set, this);
        proTuner = new ProTuner(set, this, catalog);
        tuner = set.inPro ? proTuner : basicTuner;
        root = new FrameLayout(this);
        root.setOnApplyWindowInsetsListener((v, in) -> { takeInsets(in); return in; });
        Window w = getWindow();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) w.setDecorFitsSystemWindows(false);
        else root.setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) w.getAttributes().layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        w.setSoftInputMode(Build.VERSION.SDK_INT >= Build.VERSION_CODES.R ? WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE : WindowManager.LayoutParams.SOFT_INPUT_ADJUST_PAN);      // from 11 on the page itself makes room, before that Android moves the window
        setContentView(root);
        build();

        audio = (AudioManager) getSystemService(Context.AUDIO_SERVICE);
        devices = new AudioDeviceCallback() {
            @Override public void onAudioDevicesAdded(AudioDeviceInfo[] d) { lookForDevice(); }
            @Override public void onAudioDevicesRemoved(AudioDeviceInfo[] d) { lookForDevice(); }
        };
        audio.registerAudioDeviceCallback(devices, new Handler(Looper.getMainLooper()));
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        trouble();
        changed();
        if (allowed()) listen();
        else if (!asked) { asked = true; requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, ASK_MIC); }
        Choreographer.getInstance().removeFrameCallback(beat);
        Choreographer.getInstance().postFrameCallback(beat);
    }

    @Override protected void onPause() {
        resumed = false;
        Choreographer.getInstance().removeFrameCallback(beat);
        proTuner.guide = false;
        nativeSetGuideTone(false, 440);
        nativeStop();
        running = tried = false;
        deviceId = -1;
        tuner.setListening(false);
        store.save(set);
        super.onPause();
    }

    @Override protected void onDestroy() {
        if (audio == null) { super.onDestroy(); return; }                // it only passed on to FromWeb
        audio.unregisterAudioDeviceCallback(devices);
        takeBack(false);                                                 // the engine was stopped in onPause; by now a new screen may be using it
        if (BuildConfig.DEBUG) nativeTraceCommand(0);
        super.onDestroy();
    }

    /** Turning the phone or going dark does not restart the app. */
    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        build();
    }

    // ---- the screen ----

    private Theme theme() {
        if (set.theme != Settings.SYSTEM) return set.theme == Settings.LIGHT ? Theme.LIGHT : Theme.DARK;
        return (getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES ? Theme.DARK : Theme.LIGHT;
    }

    private Context speaking() {
        Configuration c = new Configuration(getResources().getConfiguration());
        if (!set.lang.isEmpty()) c.setLocale(Locale.forLanguageTag(set.lang));
        Context x = createConfigurationContext(c);
        x.setTheme(R.style.Theme_InstrumentTuner110);
        return x;
    }

    /** Puts the screen together for the theme, look, language and instrument of the moment. An open page is opened again at the same place. */
    void build() {
        String page = sheets == null ? null : sheets.place();
        if (picker != null) picker.close();
        opener = null;
        root.removeAllViews();
        theme = theme();
        tr = speaking();
        root.setLayoutDirection(tr.getResources().getConfiguration().getLayoutDirection());
        names = new Names(tr);
        root.addView(screen = set.inPro ? new ProScreen(tr, proTuner, theme, this, names) : new BasicScreen(tr, basicTuner, theme, this));
        screen.setLayoutDirection(View.LAYOUT_DIRECTION_LTR);            // a tuner reads from low to high in every language
        screen.bars(bars[0], bars[1], bars[2], bars[3]);
        trouble();
        toast = new TextView(tr);
        toast.setVisibility(View.GONE);
        sheets = new Sheets(this, tr, theme, root, bars);
        systemBars();
        if (page != null) sheets.reopen(page);
        backNeeded();
    }

    @SuppressWarnings("deprecation")
    private void takeInsets(WindowInsets in) {
        int l, t, r, b;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            l = i.left; t = i.top; r = i.right; b = i.bottom;
            if (sheets != null) sheets.keyboard(in.getInsets(WindowInsets.Type.ime()).bottom);
        } else { l = in.getSystemWindowInsetLeft(); t = in.getSystemWindowInsetTop(); r = in.getSystemWindowInsetRight(); b = in.getSystemWindowInsetBottom(); }
        if (l == bars[0] && t == bars[1] && r == bars[2] && b == bars[3]) return;
        bars[0] = l; bars[1] = t; bars[2] = r; bars[3] = b;
        if (screen != null) screen.bars(l, t, r, b);
        if (sheets != null && sheets.open()) root.post(() -> { if (sheets.open()) sheets.reopen(sheets.place()); });
    }

    @SuppressWarnings("deprecation")
    private void systemBars() {
        Window w = getWindow();
        w.setStatusBarColor(0);
        w.setNavigationBarColor(0);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) { w.setNavigationBarContrastEnforced(false); w.setStatusBarContrastEnforced(false); }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            WindowInsetsController c = w.getInsetsController();
            int m = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
            if (c != null) c.setSystemBarsAppearance(theme.light ? m : 0, m);
        } else {
            int f = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
            root.setSystemUiVisibility(theme.light ? root.getSystemUiVisibility() | f : root.getSystemUiVisibility() & ~f);
        }
        root.setBackgroundColor(theme.scene[1]);
    }

    /** Once for every picture: ask the engine, move the needle, draw if something moved. */
    private final Choreographer.FrameCallback beat = new Choreographer.FrameCallback() {
        private double polled = -1e9;
        @Override public void doFrame(long nanos) {
            if (!resumed) return;
            Choreographer.getInstance().postFrameCallback(this);
            double now = nanos / 1e6;
            boolean traced = false;
            if (running && now - polled >= 10) {
                polled = now;
                String report = nativePollFrame();
                if (BuildConfig.DEBUG) { if (report != null) { real = report; reports++; } if (pretended != null) report = pretended.replace("#", String.valueOf(++pretendedCount)); }
                if (frame.read(report)) {
                    tuner.report(frame, now);
                    if (traced = BuildConfig.DEBUG && frame.trace > 0) trace(tuner.heard ? 0 : 1);
                }
            }
            if (tuner.tick(now)) screen.draw();
            if (traced) trace(4);
        }
    };

    // ---- Tuner.Listener ----

    @Override public void changed() {
        if (screen != null) screen.update();
        tell();
    }

    /** Passes on to the engine what it has to know, when it differs from the last time. */
    private void tell() {
        proTuner.outside = outside();
        String c = tuner.config(outside());
        if (!c.equals(sentConfig)) { sentConfig = c; nativeUpdateConfig(c); }
        nativeSetMuted(tuner.muted);
        volume();
        nativeSetGuideTone(set.inPro && proTuner.guide && !tuner.muted && set.volume > 0, proTuner.guideHz);
        boolean awake = running || proTuner.guide;
        if (keepsAwake != awake) {
            keepsAwake = awake;
            if (awake) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        }
    }

    // ---- microphone and devices ----

    private boolean allowed() { return checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED; }

    @Override public void onRequestPermissionsResult(int code, String[] what, int[] how) {
        super.onRequestPermissionsResult(code, what, how);
        if (code != ASK_MIC) return;
        boolean yes = how.length > 0 && how[0] == PackageManager.PERMISSION_GRANTED, mine = askedByHand;
        askedByHand = false;
        trouble();
        if (yes) { if (resumed) listen(); }
        else if (mine && !shouldShowRequestPermissionRationale(Manifest.permission.RECORD_AUDIO))       // Android no longer asks: only the phone's settings help
            startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", getPackageName(), null)));
        else say(R.string.say_mic);
    }

    @Override public void askMic() {
        if (allowed()) { listen(); return; }
        askedByHand = true;
        requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, ASK_MIC);
    }

    private void trouble() { screen.trouble(!allowed() ? Screen.NO_LEAVE : tried && resumed && !running ? Screen.NO_START : 0); }

    private boolean outside() { return set.external && !deviceKey.isEmpty(); }

    private void listen() {
        if (!resumed || !allowed()) return;
        AudioDeviceInfo d = !devicePresent() ? null : outside() ? device() : builtIn();      // left to choose, Android takes what is plugged in, not its own microphone
        int id = d == null ? 0 : d.getId();
        if (running && id == deviceId) return;
        deviceId = id;
        sentConfig = "";
        tell();
        running = nativeStart(id, outside());
        tried = true;
        tuner.setListening(running);
        changed();
        trouble();
    }

    /** The best plugged-in input: an audio interface before a headset, or an adapter on the headphone jack. */
    private AudioDeviceInfo device() {
        AudioDeviceInfo second = null;
        for (AudioDeviceInfo d : audio.getDevices(AudioManager.GET_DEVICES_INPUTS)) {
            int t = d.getType();
            if (t == AudioDeviceInfo.TYPE_USB_DEVICE) return d;
            if (second == null && (t == AudioDeviceInfo.TYPE_USB_HEADSET || t == AudioDeviceInfo.TYPE_WIRED_HEADSET || t == AudioDeviceInfo.TYPE_LINE_ANALOG || t == AudioDeviceInfo.TYPE_AUX_LINE)) second = d;
        }
        return second;
    }

    private AudioDeviceInfo builtIn() { for (AudioDeviceInfo d : audio.getDevices(AudioManager.GET_DEVICES_INPUTS)) if (d.getType() == AudioDeviceInfo.TYPE_BUILTIN_MIC) return d; return null; }

    private static final String JACK = AudioDeviceInfo.TYPE_WIRED_HEADSET + ":";      // what is plugged in there has no name

    boolean devicePresent() { return !deviceKey.isEmpty(); }
    String deviceName() { return deviceName.isEmpty() ? tr.getString(deviceKey.equals(JACK) ? R.string.ext_jack : R.string.ext_unknown) : deviceName; }

    private void lookForDevice() {
        AudioDeviceInfo d = device();
        String name = d == null || d.getProductName() == null || d.getType() == AudioDeviceInfo.TYPE_WIRED_HEADSET ? "" : d.getProductName().toString().trim(), key = d == null ? "" : d.getType() + ":" + name;
        if (key.equals(deviceKey)) { if (d != null && outside()) listen(); return; }
        boolean used = outside();
        deviceKey = key;
        deviceName = name;
        if (d == null) {
            set.external = false;
            if (used) say(R.string.say_unplugged);
        } else {
            Boolean known = set.remembered.get(key);
            set.external = known != null && known;
            if (known == null) sheets.askDevice();
            else if (known) say(tr.getString(R.string.say_remembered, deviceName()));
        }
        listen();
        changed();
        sheets.deviceChanged();
    }

    /** @param remember keep the choice for this device; a choice made before is always brought up to date */
    void useDevice(boolean external, boolean remember) {
        set.external = external && devicePresent();
        if (devicePresent() && (remember || set.remembered.containsKey(deviceKey))) set.remembered.put(deviceKey, set.external);
        say(set.external ? R.string.say_external : R.string.say_builtin);
        listen();
        changedSettings();
    }

    // ---- Screen.Host ----

    private void volume() { if (set.volume != sentVolume) { sentVolume = set.volume; nativeSetOutputVolume(set.volume / 100f, false); } }

    private void sound(int kind) {
        if (!set.click || set.volume <= 0) return;
        volume();
        nativeTriggerUiSound(kind);
    }

    @Override public void click(boolean high) { sound(high ? 2 : 1); }
    @Override public void clunk(boolean down) { sound(down ? 3 : 4); }
    @Override public void say(int text) { say(tr.getString(text)); }

    @Override public void say(CharSequence s) {
        root.removeView(toast);
        Kit kit = new Kit(tr, theme, () -> { });
        toast = kit.text(s, 14, Pen.MEDIUM, theme.onInk);
        android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable();
        g.setColor(theme.on);
        g.setCornerRadius(kit.px(14));
        toast.setBackground(g);
        toast.setPadding(kit.px(16), kit.px(10), kit.px(16), kit.px(10));
        toast.setElevation(kit.px(30));
        toast.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        toast.setGravity(Gravity.CENTER);
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        p.setMargins(kit.px(24), bars[1] + kit.px(screen.wide() ? 48 : 98), kit.px(24), 0);
        root.addView(toast, p);
        toast.setAlpha(0);
        toast.animate().alpha(1).setDuration(130).start();
        toast.removeCallbacks(hideToast);
        toast.postDelayed(hideToast, 2400);
    }

    @Override public void changedSettings() { store.save(set); changed(); }

    @Override public void openSettings(int tab) { sheets.settings(tab); backNeeded(); }
    @Override public void openLanguage() { sheets.language(); backNeeded(); }
    @Override public void openHelp() { sheets.help(); backNeeded(); }
    @Override public void openAbout() { sheets.about(); backNeeded(); }
    @Override public void openPresets(boolean save) { sheets.presets(save); backNeeded(); }

    /** From Basic to Pro and back. Each keeps its own instrument; neither begins muted or with the guide tone on. */
    @Override public void open(boolean pro) {
        if (set.inPro == pro) return;
        click(true);
        proTuner.done(true);
        proTuner.guide = false;
        set.inPro = pro;
        tuner = pro ? proTuner : basicTuner;
        tuner.muted = false;
        tuner.setListening(running);
        tuner.release();
        store.save(set);
        build();
        tell();
    }

    @Override public void pickInstrument(View from) {
        if (picker != null) { picker.close(); return; }
        Runnable closed = () -> { picker = null; backNeeded(); };
        if (set.inPro) {
            int low = proTuner.octave(), high = low;
            while (proTuner.canOctave(low - 1 - proTuner.octave())) low--;
            while (proTuner.canOctave(high + 1 - proTuner.octave())) high++;
            String[] w = new String[high - low + 1];
            for (int i = 0; i < w.length; i++) w[i] = String.valueOf(low + i).replace('-', '−');
            int from0 = low;
            picker = new Picker(tr, theme, from, screen.dp, bars, 3, 48, w, null, proTuner.octave() - low, i -> { click(from0 + i == 4); proTuner.octave(from0 + i - proTuner.octave()); changedSettings(); }, closed);
        } else {
            String[] w = new String[Preset.BASIC.length];
            int now = 0;
            for (int i = 0; i < w.length; i++) { w[i] = tr.getString(BasicScreen.INSTRUMENTS[i]); if (Preset.BASIC[i] == tuner.preset) now = i; }
            picker = new Picker(tr, theme, from, screen.dp, bars, 3, 106, w, BasicScreen.PICTURES, now, i -> { click(true); tuner.choose(Preset.BASIC[i]); store.save(set); build(); }, closed);
        }
        root.addView(picker);
        backNeeded();
    }

    Settings settings() { return set; }
    ProTuner proTuner() { return proTuner; }
    Names names() { return names; }
    /** What is being chosen or written on the pages for instruments; it outlives a new screen, as when the phone is turned. */
    ProPages.Work work = new ProPages.Work();
    void saveOwn() { store.saveOwn(catalog.own); store.save(set); }
    /** Sizes changed, nothing else. */
    void relayout() { screen.requestLayout(); }
    void hideKeyboard() { View f = root.findFocus(); if (f != null) { f.clearFocus(); ((android.view.inputmethod.InputMethodManager) getSystemService(INPUT_METHOD_SERVICE)).hideSoftInputFromWindow(root.getWindowToken(), 0); } }

    /** The look of things changed: put the screen together anew. */
    void rebuild() { store.save(set); tuner.refresh(); build(); }

    void resetSettings() {
        if (set.inPro) proTuner.defaults(); else set.resetBasic();
        tuner.clearMarks();
        sheets.page("settings0");                                        // the question is answered
        rebuild();
        listen();
        say(set.inPro ? R.string.say_defaults_pro : R.string.say_defaults);
    }

    // ---- Back ----

    private boolean covered() { return picker != null || sheets != null && sheets.open(); }        // the screen behind is out of reach

    private void goBack() {
        if (picker != null) picker.close();
        else if (sheets.open()) sheets.back();
        else if (screen.covered()) screen.uncover();
        else finish();
        backNeeded();
    }

    /** Back belongs to the app only while there is something to close. */
    @Override public void backNeeded() {
        boolean on = covered();
        takeBack(on || screen.covered());
        screen.setImportantForAccessibility(on ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);      // screen reader and keyboard stay on the page
        if (on && screen.getDescendantFocusability() != ViewGroup.FOCUS_BLOCK_DESCENDANTS) opener = screen.findFocus();
        screen.setDescendantFocusability(on ? ViewGroup.FOCUS_BLOCK_DESCENDANTS : ViewGroup.FOCUS_BEFORE_DESCENDANTS);
        if (on && opener != null) { opener.clearFocus(); root.getChildAt(root.getChildCount() - 1).requestFocus(); }
        if (!on && opener != null) { opener.requestFocus(); opener = null; }
    }

    private void takeBack(boolean on) {
        if (on == takesBack) return;
        takesBack = on;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return;
        if (backCall == null) backCall = this::goBack;
        OnBackInvokedDispatcher d = getOnBackInvokedDispatcher();
        if (on) d.registerOnBackInvokedCallback(OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCall); else d.unregisterOnBackInvokedCallback(backCall);
    }

    @Override @SuppressWarnings("deprecation") public void onBackPressed() { if (takesBack) goBack(); else super.onBackPressed(); }

    // ---- measuring, in debug builds only ----

    private String pretended;                                            // a report to show instead of the engine's, for pictures of the screen
    private long pretendedCount, reports;
    private String real = "";                                             // the engine's last report

    /** play <cents of string or note> ...: "play 45 -12" is note 45 twelve cents flat; "play poly 1 -20 x 5= ?" five strings, the third one silent, one of twins, one that sounds without a height; "play tones 45 -12 52 3?" two tones without strings, how high the second one is only about known; "play" ends it. */
    private void pretend(String[] a, int i) {
        StringBuilder s = new StringBuilder("{\"sequence\":#,\"activeMode\":\"");
        if (a.length <= i) { pretended = null; return; }
        if (a[i].equals("poly")) {
            s.append("POLY\",\"strings\":[");
            for (int k = i + 1; k < a.length; k++) s.append(k > i + 1 ? "," : "").append(a[k].equals("x") ? "{\"status\":\"missing\"}" : a[k].equals("?") ? "{\"status\":\"unmeasured\",\"cents\":null}" : a[k].endsWith("=") ? "{\"status\":\"ambiguous\",\"cents\":" + a[k].replace("=", "") + "}" : "{\"status\":\"tracked\",\"cents\":" + a[k] + "}");
            pretended = s.append("]}").toString();
            return;
        }
        if (a[i].equals("tones")) {
            s.append("POLY\",\"strings\":[");
            for (int k = i + 1; k + 1 < a.length; k += 2) s.append(k > i + 1 ? "," : "").append("{\"status\":\"").append(a[k + 1].endsWith("?") ? "unmeasured" : "tracked").append("\",\"targetHz\":").append(Notes.hz(Integer.parseInt(a[k]), tuner.a4(), 0)).append(",\"cents\":").append(a[k + 1].replace("?", "")).append(",\"place\":").append((k - i) / 2).append('}');
            pretended = s.append("]}").toString();
            return;
        }
        double target = Notes.hz(Integer.parseInt(a[i]), tuner.a4(), 0), cents = Double.parseDouble(a[i + 1]);
        int match = -1;
        for (int k = 0; k < tuner.preset.strings.length; k++) if (Math.abs(Notes.cents(tuner.hz(k), target)) < 1) match = k;
        s.append("MONO\",\"clarity\":0.9,\"matchedString\":").append(match).append(",\"mono\":{\"status\":\"tracked\",\"targetHz\":").append(target).append(",\"hz\":").append(target * Math.pow(2, cents / 1200)).append(",\"cents\":").append(cents).append("},\"harmonics\":[");
        for (int k = 1; k < 5; k++) s.append(k > 1 ? "," : "").append("{\"status\":\"tracked\",\"cents\":").append(cents).append(",\"confidence\":0.9}");
        pretended = s.append("]}").toString();
    }

    /** set <name>=<value> ...: any setting by its name in the code, "pro." before those of Pro; for pictures of many states. */
    private void adjust(String[] a, int i) {
        for (; i < a.length; i++) try {
            int eq = a[i].indexOf('=');
            String k = a[i].substring(0, eq), v = a[i].substring(eq + 1);
            Object o = k.startsWith("pro.") ? set.pro : set;
            java.lang.reflect.Field f = o.getClass().getDeclaredField(k.startsWith("pro.") ? k.substring(4) : k);
            f.setAccessible(true);
            if (f.getType() == int.class) f.setInt(o, Integer.parseInt(v)); else if (f.getType() == boolean.class) f.setBoolean(o, v.equals("true")); else if (f.getType() == double.class) f.setDouble(o, Double.parseDouble(v)); else f.set(o, v);
            if (k.equals("pro.tuning")) { boolean cf = set.pro.cf; int g = set.pro.signs, w = set.pro.white; proTuner.open(catalog.find(v)); if (v.equals("chromatic")) { set.pro.cf = cf; set.pro.signs = g; set.pro.white = w; } }
            if (k.equals("preset")) basicTuner.choose(Preset.basic(v));
            if (k.equals("poly")) basicTuner.setPoly(set.poly);
            if (k.equals("pro.poly")) proTuner.setPoly(set.pro.poly);
        } catch (ReflectiveOperationException unknown) { throw new IllegalArgumentException(a[i], unknown); }
        tuner = set.inPro ? proTuner : basicTuner;
        tuner.setListening(running);
        rebuild();
    }

    /** Only the local dumpsys command can start or export an in-memory trace. */
    @Override public void dump(String prefix, FileDescriptor fd, PrintWriter out, String[] args) {
        if (BuildConfig.DEBUG && args != null) for (int i = 0; i < args.length; i++) {
            switch (args[i]) {
                case "model110-play": pretend(args, i + 1); return;
                case "model110-pick": {                                 // <string> <semitones>: picks it and moves it
                    int n = Integer.parseInt(args[i + 1]), by = Integer.parseInt(args[i + 2]);
                    if (tuner.auto || tuner.sel != n) tuner.pick(n);
                    for (int k = 0; k < Math.abs(by); k++) tuner.step(by < 0 ? -1 : 1);
                    return;
                }
                case "model110-set": adjust(args, i + 1); return;
                case "model110-edit": proTuner.edit(); backNeeded(); return;
                case "model110-bars": for (int k = 0; k < 4; k++) bars[k] = Integer.parseInt(args[i + 1 + k]); build(); return;      // as if the system's bars were so thick, in pixels
                case "model110-page": if (args[i + 1].equals("none")) { while (covered()) goBack(); } else { sheets.reopen(args[i + 1]); backNeeded(); } return;
                case "model110-device": deviceName = args[i + 1].equals("none") ? "" : args[i + 1]; deviceKey = deviceName; set.external = !deviceKey.isEmpty(); listen(); changed(); sheets.deviceChanged(); return;      // as if it were plugged in
                case "model110-report": out.println(reports + " reports, the last: " + real); return;
                case "model110-start": out.print(nativeTraceCommand(1)); return;
                case "model110-dump": out.print(nativeTraceCommand(2)); return;
                case "model110-clear": out.print(nativeTraceCommand(0)); return;
                default:
            }
        }
        super.dump(prefix, fd, out, args);
    }

    private void trace(int stage) {
        boolean v = tuner.heard && !frame.muted;
        nativeTraceWeb(frame.trace, frame.sequence, stage, System.nanoTime() / 1e6, v, v ? Notes.hz(69, tuner.targetHz, tuner.cents) : 0, tuner.targetHz, tuner.cents, tuner.shown, set.inPro ? proTuner.read : tuner.shown, v ? frame.sequence : 0, 0, 0);
    }
}

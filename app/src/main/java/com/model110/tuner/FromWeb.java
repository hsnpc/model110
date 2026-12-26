package com.model110.tuner;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;

/** Comes first once, after an update from 0.1.2 or older: their screen was a web page, and only a page at the same address can read what it kept. Takes over the settings and the user's own instruments. */
public final class FromWeb extends Activity {
    private static final int PATIENCE = 10000;                    // ms; then the app starts with its usual settings

    private WebView page;
    private boolean over;
    private final Handler later = new Handler(Looper.getMainLooper());

    static boolean needed(Context c, Store store) { return store.fresh() && new File(c.getDataDir(), "app_webview").isDirectory(); }

    @SuppressLint("SetJavaScriptEnabled")
    @Override protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        later.postDelayed(() -> take(null), PATIENCE);
        try {
            page = new WebView(this);
            page.getSettings().setJavaScriptEnabled(true);
            page.getSettings().setDomStorageEnabled(true);
            page.setWebViewClient(new WebViewClient() {
                @Override public void onPageFinished(WebView v, String url) { v.evaluateJavascript("['tuner110.state.v3','tuner110.customs.v3'].map(k=>localStorage.getItem(k))", FromWeb.this::take); }
            });
            page.loadUrl("file:///android_asset/index.html");
        } catch (RuntimeException none) { take(null); }          // no web view on this phone
    }

    private void take(String found) {
        if (over) return;
        over = true;
        Store store = new Store(this);
        Settings s = new Settings();
        try {
            JSONArray a = new JSONArray(found == null ? "[]" : found);
            if (!a.isNull(0)) s = settings(new JSONObject(a.getString(0)));
            if (!a.isNull(1)) store.saveOwn(own(new JSONArray(a.getString(1))));
        } catch (JSONException broken) { /* what could be read is kept */ }
        store.save(s);
        startActivity(new Intent(this, MainActivity.class));
        finish();
    }

    @Override protected void onDestroy() {
        over = true;
        later.removeCallbacksAndMessages(null);
        if (page != null) page.destroy();
        super.onDestroy();
    }

    // ---- what the page called it, and what it is called here ----

    static Settings settings(JSONObject o) {
        Settings s = new Settings();
        if (o.optBoolean("langUserSet")) s.lang = o.optString("lang", s.lang);
        if (o.optBoolean("backgroundUserSet")) s.theme = o.optString("background").endsWith("light") ? Settings.LIGHT : Settings.DARK;
        s.inPro = o.optString("appMode").equals("pro");
        s.look = among(o, "basicModel", "smart", "clip-oled", "clip-lcd");
        s.strobe = o.optBoolean("basicStrobe", s.strobe);
        s.idleNeedle = o.optBoolean("basicIdleNeedle", s.idleNeedle);
        s.strict = o.optString("basicLockPrecision").equals("strict");
        s.snap = o.optBoolean("basicNeedleSnap", s.snap);
        s.green = o.optBoolean("basicGreenString", s.green);
        s.naming = among(o, "basicNaming", "english", "solfege");
        s.signs = among(o, "basicAccMode", "auto", "sharp", "flat");
        s.numbers = o.optBoolean("basicShowStrNum", s.numbers);
        s.octaves = o.optBoolean("basicShowOctave", s.octaves);
        s.preset = o.optString("basicPresetId", s.preset);
        s.click = o.optBoolean("clickSound", s.click);
        s.volume = o.optBoolean("muted") ? 0 : within(o.optInt("volume", s.volume), 0, 100);
        JSONObject d = o.optJSONObject("rememberedExtDevices");
        if (d != null) for (Iterator<String> i = d.keys(); i.hasNext(); ) { String k = i.next(); s.remembered.put(k, d.optString(k).equals("external")); }

        Settings.Pro p = s.pro;
        p.angle = within(o.optInt("maxStrobeDegV3", p.angle), 0, 360) / 15 * 15;
        p.threeBands = o.optString("proStrobeBands").equals("3oct");
        p.digits = o.has("proCentPrecision") ? among(o, "proCentPrecision", "1", "0.1", "0.01") : p.digits;
        p.scale = among(o, "proAuxScaleMode", "off", "linear", "zoom");
        p.thirds = o.optBoolean("justThirdMarksV3", p.thirds);
        p.foot = o.optBoolean("showStompBay", p.foot);
        p.a4 = Math.round(Math.max(390, Math.min(490, o.optDouble("proA4", p.a4))) * 10) / 10.;
        p.window = within(o.optInt("proLockRangeV5", p.window), 0, Settings.Pro.GREEN.length - 1);
        p.green = o.optBoolean("proGreenString", p.green);
        p.naming = among(o, "naming", "english", "solfege", "german");
        p.signs = among(o, "accMode", "auto", "sharp", "flat");
        p.white = among(o, "whiteMode", "off", "sharp_es_bs", "flat_cb_fb");
        p.key = among(o, "proTranspose", "C", "Bb", "Eb", "F");
        p.oneFirst = o.optString("stringOrder").equals("numFirst");
        p.addAtOne = o.optString("addDirection").equals("high");
        p.cf = o.optBoolean("showCFMarkersV2", p.cf);
        p.line = o.optString("inputProfile").equals("pickup");
        p.strong = o.optString("noiseSuppression").equals("strong");
        p.gate = within(o.optInt("noiseGateDbV5", p.gate), -75, -25);
        p.lowNote = o.optBoolean("showLowHzWarn", p.lowNote);
        p.twelve = o.optBoolean("showChromaticBar", p.twelve);
        p.tuning = tuning(o, p.tuning);
        p.last = tuning(o.optJSONObject("lastProPreset"), p.last);
        s.poly = p.poly = o.optString("tuneMode").equals("POLY");
        return s;
    }

    /** An own instrument has the same name as its only tuning now. */
    private static String tuning(JSONObject o, String usual) {
        if (o == null) return usual;
        String instrument = o.optString(o.has("proInstId") ? "proInstId" : "instId"), t = o.optString(o.has("proTuningId") ? "proTuningId" : "tuningId", usual);
        return t.equals("pro_chr_all") ? Catalog.CHROMATIC.id : t.equals(instrument + "_t") ? instrument : t;
    }

    static List<Preset> own(JSONArray a) {
        List<Preset> l = new ArrayList<>();
        for (int i = 0; i < a.length(); i++) try {
            JSONObject o = a.getJSONObject(i), n = o.optJSONObject("notation");
            if (n != null) o.put("notation", n.optString("white", "off").equals("off") ? n.optString("acc", "auto") : n.optString("white"));
            if (o.has("nameEn")) o.put("name", "");                // an example that was never changed: named in the language of the app
            l.add(Store.read(o, o.getString("id")));
        } catch (JSONException broken) { /* the others are kept */ }
        return l;
    }

    private static int within(int v, int least, int most) { return Math.max(least, Math.min(most, v)); }

    /** Which of these it is; the first one if none. */
    private static int among(JSONObject o, String key, String... values) {
        String v = o.optString(key);
        for (int i = 1; i < values.length; i++) if (values[i].equals(v)) return i;
        return 0;
    }
}

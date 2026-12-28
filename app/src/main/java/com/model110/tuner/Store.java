package com.model110.tuner;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** Keeps the settings and the user's own instruments on the phone. */
final class Store {
    private final SharedPreferences p;

    Store(Context c) { p = c.getSharedPreferences("settings", Context.MODE_PRIVATE); }

    /** Nothing was ever kept here. */
    boolean fresh() { return p.getAll().isEmpty(); }

    Settings load() {
        Settings s = new Settings();
        s.lang = p.getString("lang", s.lang);
        s.theme = p.getInt("theme", s.theme);
        s.inPro = p.getBoolean("inPro", s.inPro);
        s.look = p.getInt("look", s.look);
        s.strobe = p.getBoolean("strobe", s.strobe);
        s.idleNeedle = p.getBoolean("idleNeedle", s.idleNeedle);
        s.strict = p.getBoolean("strict", s.strict);
        s.snap = p.getBoolean("snap", s.snap);
        s.green = p.getBoolean("green", s.green);
        s.naming = p.getInt("naming", s.naming);
        s.signs = p.getInt("signs", s.signs);
        s.numbers = p.getBoolean("numbers", s.numbers);
        s.octaves = p.getBoolean("octaves", s.octaves);
        s.preset = p.getString("preset", s.preset);
        s.poly = p.getBoolean("poly", s.poly);
        s.click = p.getBoolean("click", s.click);
        s.volume = p.getInt("volume", s.volume);
        if (p.contains("drawnOut")) s.drawnOut.put("settings", p.getBoolean("drawnOut", false));                         // 0.2.1 kept it for two pages only
        if (p.contains("pro.drawnOut")) s.drawnOut.put("pro.settings", p.getBoolean("pro.drawnOut", true));
        for (String k : p.getAll().keySet()) if (k.startsWith("device ")) s.remembered.put(k.substring(7), p.getBoolean(k, false)); else if (k.startsWith("page ")) s.drawnOut.put(k.substring(5), p.getBoolean(k, false));
        Settings.Pro o = s.pro;
        o.look = p.getInt("pro.look", o.look);
        o.size = p.getInt("pro.size", o.size);
        o.angle = p.getInt("pro.angle", o.angle);
        o.threeBands = p.getBoolean("pro.threeBands", o.threeBands);
        o.digits = p.getInt("pro.digits", o.digits);
        o.scale = p.getInt("pro.scale", o.scale);
        o.thirds = p.getBoolean("pro.thirds", o.thirds);
        o.foot = p.getBoolean("pro.foot", o.foot);
        o.a4 = p.getInt("pro.a4", 4400) / 10.;
        o.window = p.getInt("pro.window", o.window);
        o.green = p.getBoolean("pro.green", o.green);
        o.naming = p.getInt("pro.naming", o.naming);
        o.signs = p.getInt("pro.signs", o.signs);
        o.white = p.getInt("pro.white", o.white);
        o.key = p.getInt("pro.key", o.key);
        o.oneFirst = p.getBoolean("pro.oneFirst", o.oneFirst);
        o.addAtOne = p.getBoolean("pro.addAtOne", o.addAtOne);
        o.cf = p.getBoolean("pro.cf", o.cf);
        o.line = p.getBoolean("pro.deviceLine", o.line);
        o.strong = p.getBoolean("pro.strong", o.strong);
        o.gate = p.getInt("pro.gate", o.gate);
        o.lowNote = p.getBoolean("pro.lowNote", o.lowNote);
        o.tuning = p.getString("pro.tuning", o.tuning);
        o.last = p.getString("pro.last", o.last);
        o.poly = p.getBoolean("pro.poly", o.poly);
        o.twelve = p.getBoolean("pro.twelve", o.twelve);
        o.note = p.getInt("pro.note", o.note);
        return s;
    }

    void save(Settings s) {
        SharedPreferences.Editor e = p.edit().clear();
        e.putString("lang", s.lang).putInt("theme", s.theme).putBoolean("inPro", s.inPro).putInt("look", s.look).putBoolean("strobe", s.strobe).putBoolean("idleNeedle", s.idleNeedle);
        e.putBoolean("strict", s.strict).putBoolean("snap", s.snap).putBoolean("green", s.green).putInt("naming", s.naming).putInt("signs", s.signs).putBoolean("numbers", s.numbers).putBoolean("octaves", s.octaves);
        e.putString("preset", s.preset).putBoolean("poly", s.poly).putBoolean("click", s.click).putInt("volume", s.volume);
        for (String k : s.remembered.keySet()) e.putBoolean("device " + k, s.remembered.get(k));
        for (String k : s.drawnOut.keySet()) e.putBoolean("page " + k, s.drawnOut.get(k));
        Settings.Pro o = s.pro;
        e.putInt("pro.look", o.look).putInt("pro.size", o.size).putInt("pro.angle", o.angle).putBoolean("pro.threeBands", o.threeBands).putInt("pro.digits", o.digits).putInt("pro.scale", o.scale);
        e.putBoolean("pro.thirds", o.thirds).putBoolean("pro.foot", o.foot).putInt("pro.a4", (int) Math.round(o.a4 * 10)).putInt("pro.window", o.window).putBoolean("pro.green", o.green);
        e.putInt("pro.naming", o.naming).putInt("pro.signs", o.signs).putInt("pro.white", o.white).putInt("pro.key", o.key).putBoolean("pro.oneFirst", o.oneFirst).putBoolean("pro.addAtOne", o.addAtOne).putBoolean("pro.cf", o.cf);
        e.putBoolean("pro.deviceLine", o.line).putBoolean("pro.strong", o.strong).putInt("pro.gate", o.gate).putBoolean("pro.lowNote", o.lowNote);
        e.putString("pro.tuning", o.tuning).putString("pro.last", o.last).putBoolean("pro.poly", o.poly).putBoolean("pro.twelve", o.twelve).putInt("pro.note", o.note);
        if (own != null) e.putString("own", own);
        e.apply();
    }

    // ---- the user's own instruments ----

    private String own;                                            // as text; null: never changed

    void loadOwn(List<Preset> to) {
        own = p.getString("own", null);
        if (own == null) return;
        List<Preset> l = new ArrayList<>();
        try { JSONArray a = new JSONArray(own); for (int i = 0; i < a.length(); i++) l.add(read(a.getJSONObject(i), a.getJSONObject(i).getString("id"))); }
        catch (JSONException broken) { return; }
        to.clear();
        to.addAll(l);
    }

    void saveOwn(List<Preset> l) {
        JSONArray a = new JSONArray();
        for (Preset q : l) { JSONObject o = write(q); try { o.put("id", q.id); } catch (JSONException never) { continue; } a.put(o); }
        own = a.toString();
    }

    private static final String[] NOTATION = {"auto", "sharp", "flat", "sharp_es_bs", "flat_cb_fb"};

    /** One instrument as text to copy; the web version of the app wrote and read the same. */
    static JSONObject write(Preset q) {
        JSONObject o = new JSONObject();
        try {
            o.put("name", q.name).put("notation", NOTATION[q.white == Notes.WHITE_SHARP ? 3 : q.white == Notes.WHITE_FLAT ? 4 : q.signs]);
            if (q.cf) o.put("cfMarkers", true);
            JSONArray a = new JSONArray();
            for (Preset.Str s : q.strings) a.put(new JSONObject().put("num", s.num).put("midi", s.midi).put("centsOffset", s.cents).put("alias", s.alias));
            o.put("strings", a);
        } catch (JSONException never) { /* only odd numbers could cause it */ }
        return o;
    }

    static Preset read(JSONObject o, String id) throws JSONException {
        JSONArray a = o.getJSONArray("strings");
        int n = Math.min(Catalog.MOST, a.length());
        if (n == 0) throw new JSONException("no strings");
        Preset.Str[] s = new Preset.Str[n];
        for (int i = 0; i < n; i++) {
            JSONObject t = a.getJSONObject(i);
            String alias = t.optString("alias", "").trim();
            double cents = t.optDouble("centsOffset", 0);
            s[i] = new Preset.Str(n - i, Math.max(Tuner.LOW, Math.min(Tuner.HIGH, t.optInt("midi", 60))), Double.isNaN(cents) ? 0 : Math.max(-50, Math.min(50, cents)), alias.length() > 6 ? alias.substring(0, 6) : alias);
        }
        Preset like = new Preset("", false, 0);
        like.instrument = "own";
        String name = o.optString("name", "");
        like.name = name.length() > 36 ? name.substring(0, 36) : name;
        like.cf = o.optBoolean("cfMarkers", false);
        String w = o.optString("notation", "auto");
        like.white = w.equals(NOTATION[3]) ? Notes.WHITE_SHARP : w.equals(NOTATION[4]) ? Notes.WHITE_FLAT : Notes.USUAL;
        like.signs = w.startsWith("sharp") ? Notes.SHARPS : w.startsWith("flat") ? Notes.FLATS : Notes.USUAL;
        return like.with(id, s);
    }
}

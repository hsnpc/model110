package com.model110.tuner;

import android.content.Context;

import java.util.HashMap;
import java.util.Map;

/** Names of instruments and tunings in the language of the app; the user's own keep the name they were given. */
final class Names {
    private final Map<String, String> of = new HashMap<>();
    private final String free, chromatic;

    Names(Context tr) {
        for (String s : tr.getResources().getStringArray(R.array.preset_names)) { int i = s.indexOf('|'); of.put(s.substring(0, i), s.substring(i + 1)); }
        free = tr.getString(R.string.free_strings);
        chromatic = tr.getString(R.string.chromatic);
    }

    String instrument(String id) { String s = of.get(id); return s == null ? "" : s; }

    /** Without what is explained in brackets behind it. */
    String instrument(Preset p) {
        if (p.instrument.equals("own")) return "";
        return p == Catalog.FREE ? free : p == Catalog.CHROMATIC ? chromatic : instrument(p.instrument).replaceAll("\\s*\\([^()]*\\)$", "");
    }

    String tuning(Preset p) { if (!p.name.isEmpty()) return p.name; String s = of.get(p.id); return s == null ? "" : s; }

    /** From the lowest to the highest note, written the way this tuning is. */
    static String range(Preset p, Settings.Pro o) {
        if (p.strings.length == 0) return "";
        int low = 200, high = 0;
        for (Preset.Str s : p.strings) { low = Math.min(low, s.midi); high = Math.max(high, s.midi); }
        return Notes.name(low, o.naming, p.signs, p.white).full() + (low == high ? "" : "–" + Notes.name(high, o.naming, p.signs, p.white).full());
    }
}

package com.model110.tuner;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.graphics.Canvas;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** The pages of Pro: its four tabs of settings, the list of instruments, and the page to make one's own. */
final class ProPages {
    private static final double[] REFERENCES = {392, 415, 432, 440, 442, 466};
    private static final int[] GROUPS = {R.string.group_guitar, R.string.group_bass, R.string.group_bowed, R.string.group_plucked, R.string.group_idiophone};

    private final MainActivity app;
    private final Context tr;
    private final Theme theme;
    private final Kit kit;
    private final Sheets sheets;
    private final ProTuner tuner;
    private final Names names;

    ProPages(MainActivity app, Context tr, Theme theme, Kit kit, Sheets sheets) {
        this.app = app; this.tr = tr; this.theme = theme; this.kit = kit; this.sheets = sheets;
        tuner = app.proTuner();
        names = app.names();
    }

    private String t(int id) { return tr.getString(id); }
    private Settings.Pro my() { return app.settings().pro; }
    private void changed() { app.changedSettings(); }

    // ---- settings ----

    /** @param again puts the same tab together anew, after a change that shows elsewhere on it */
    LinearLayout rows(int tab, Runnable again) {
        LinearLayout l = kit.column();
        Settings.Pro o = my();
        if (tab == 0) display(l, o, again); else if (tab == 1) tuning(l, o); else if (tab == 2) notes(l, o, again); else sound(l, o, again);
        return l;
    }

    private void display(LinearLayout l, Settings.Pro o, Runnable again) {
        Settings s = app.settings();
        l.addView(kit.row(t(R.string.angle), null, kit.slider(o.angle, 0, 360, 15, -1, v -> v + "°", v -> { o.angle = v; app.relayout(); changed(); }, t(R.string.angle))));      // first, so that the strobe can be seen above the small page while they are set
        l.addView(kit.row(t(R.string.bands), null, kit.choice(o.threeBands ? 1 : 0, i -> { o.threeBands = i == 1; changed(); }, "1f–4f", "1f·2f·4f")));
        l.addView(kit.row(t(R.string.theme), null, kit.choice(s.theme, i -> { s.theme = i; sheets.later(); }, t(R.string.theme_system), t(R.string.theme_light), t(R.string.theme_dark))));
        l.addView(kit.row(t(R.string.look), null, kit.choice(o.look, i -> { o.look = i; sheets.later(); }, t(R.string.look_smart), t(R.string.look_handy))));
        l.addView(kit.row(t(R.string.size), null, kit.choice(o.size, i -> { o.size = i; app.relayout(); changed(); }, t(R.string.size_view), t(R.string.size_even), t(R.string.size_keys))));
        boolean line = tuner.line();
        ViewGroup d = kit.choice(tuner.digits(), i -> { tuner.setDigits(i); changed(); }, "1", "0.1", "0.01");
        d.getChildAt(2).setEnabled(line);
        l.addView(kit.row(t(R.string.digits), line ? null : t(R.string.digits_hint), d));
        l.addView(kit.row(t(R.string.scale), null, kit.choice(o.scale, i -> { o.scale = i; app.relayout(); changed(); again.run(); }, t(R.string.off), "±50¢", t(R.string.scale_zoom))));
        View thirds = kit.toggle(o.thirds, v -> { o.thirds = v; app.relayout(); changed(); }, t(R.string.thirds));
        thirds.setEnabled(o.scale != Settings.Pro.NO_SCALE);
        l.addView(kit.row(t(R.string.thirds), o.scale == Settings.Pro.NO_SCALE ? t(R.string.thirds_hint) : "M3 −13.7¢ · m3 +15.6¢", thirds));
        if (o.look == Settings.Pro.HANDY) l.addView(kit.row(t(R.string.foot), null, kit.toggle(o.foot, v -> { o.foot = v; app.relayout(); changed(); }, t(R.string.foot))));
    }

    private void tuning(LinearLayout l, Settings.Pro o) {
        LinearLayout ref = kit.column();
        EditText value = kit.field("", "440.0", 5, 20);                       // to be written in, too
        value.setInputType(android.text.InputType.TYPE_CLASS_NUMBER | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL);
        value.setTypeface(Pen.jost(Pen.MEDIUM));
        value.setGravity(Gravity.CENTER);
        value.setPadding(0, 0, 0, 0);
        value.setSelectAllOnFocus(true);
        value.setContentDescription(t(R.string.a4) + ", Hz");
        LinearLayout quick = new LinearLayout(tr);
        Ruler ruler = new Ruler(tr);
        Runnable show = () -> {
            value.setText(String.format(Locale.ROOT, "%.1f", o.a4));
            for (int i = 0; i < quick.getChildCount(); i++) ((Key) quick.getChildAt(i)).on(o.a4 == REFERENCES[i]);
            ruler.invalidate();
        };
        java.util.function.DoubleConsumer to = v -> { tuner.setA4(v); changed(); show.run(); };
        ruler.moved = to;
        Runnable written = () -> { try { to.accept(Double.parseDouble(value.getText().toString().replace(',', '.'))); } catch (NumberFormatException nothing) { show.run(); } };
        value.setOnFocusChangeListener((v, has) -> { if (!has) written.run(); });
        value.setOnEditorActionListener((v, action, e) -> { app.hideKeyboard(); return true; });      // that takes the focus away
        LinearLayout top = new LinearLayout(tr);
        top.setGravity(Gravity.CENTER_VERTICAL | Gravity.END);
        Key less = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 12, 5, 5, 12).icon(Shapes.MINUS, 19).pad(0, 4), more = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 5, 12, 12, 5).icon(Shapes.PLUS, 19).pad(0, 4);
        less.does("−0.1 Hz", () -> { app.click(false); to.accept(o.a4 - .1); }).repeats(() -> to.accept(o.a4 - .1));
        more.does("+0.1 Hz", () -> { app.click(false); to.accept(o.a4 + .1); }).repeats(() -> to.accept(o.a4 + .1));
        top.addView(less, new LinearLayout.LayoutParams(kit.px(48), kit.px(48)));
        LinearLayout.LayoutParams box = new LinearLayout.LayoutParams(kit.px(80 * kit.grow), kit.px(40));
        box.setMargins(kit.px(5), 0, kit.px(5), 0);
        top.addView(value, box);
        TextView hertz = kit.text("Hz", 14, Pen.MEDIUM, theme.faint);
        hertz.setPadding(0, 0, kit.px(6), 0);
        top.addView(hertz);
        top.addView(more, new LinearLayout.LayoutParams(kit.px(48), kit.px(48)));
        ref.addView(new Named(kit.text(t(R.string.a4), 15, Pen.MEDIUM, theme.ink), top));
        ref.addView(ruler, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(52)));
        for (int i = 0; i < REFERENCES.length; i++) {
            double v = REFERENCES[i];
            boolean a = i == 0, z = i == REFERENCES.length - 1;
            Key k = new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, a ? 11 : 4, z ? 11 : 4, z ? 11 : 4, a ? 11 : 4).words(String.valueOf((int) v), 14 * kit.grow, Pen.MEDIUM).pad(0, 6).radio().does((int) v + " Hz", () -> { app.click(true); to.accept(v); });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, kit.px(46), 1);
            if (i > 0) p.setMarginStart(kit.px(3));
            quick.addView(k, p);
        }
        ref.addView(quick);
        ref.setPadding(0, 0, 0, kit.px(8));
        show.run();
        l.addView(ref);
        l.addView(kit.rule());
        String[] w = {t(R.string.off), "0.1", "0.2", "0.5", "1", "1.5", "2"};
        l.addView(kit.row(t(R.string.green_range), t(R.string.green_range_hint), kit.choice(o.window, i -> { o.window = i; changed(); }, w)));
        l.addView(kit.row(t(R.string.green), null, kit.toggle(o.green, v -> { o.green = v; changed(); }, t(R.string.green))));
    }

    /** Words with keys behind them; the keys stand below where the longest word would have to be broken. */
    private final class Named extends LinearLayout {
        private final TextView words;
        private final View keys;
        Named(TextView words, View keys) { super(tr); this.words = words; this.keys = keys; addView(words); addView(keys); }

        @Override protected void onMeasure(int ws, int hs) {
            keys.measure(0, 0);
            float longest = 0;
            for (String s : words.getText().toString().split(" ")) longest = Math.max(longest, words.getPaint().measureText(s));
            boolean below = longest > MeasureSpec.getSize(ws) - keys.getMeasuredWidth();
            setOrientation(below ? VERTICAL : HORIZONTAL);
            LayoutParams a = new LayoutParams(below ? LayoutParams.MATCH_PARENT : 0, LayoutParams.WRAP_CONTENT, below ? 0 : 1), b = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            a.gravity = Gravity.CENTER_VERTICAL;
            b.gravity = below ? Gravity.END : Gravity.CENTER_VERTICAL;
            words.setLayoutParams(a);
            keys.setLayoutParams(b);
            super.onMeasure(ws, hs);
        }
    }

    private void notes(LinearLayout l, Settings.Pro o, Runnable again) {
        Preview p = new Preview(tr);
        l.addView(kit.row(t(R.string.names), null, kit.choice(o.naming, i -> { o.naming = i; changed(); p.invalidate(); }, t(R.string.english), t(R.string.solfege), t(R.string.german))));
        l.addView(kit.row(t(R.string.signs), null, kit.choice(o.signs, i -> { o.signs = i; if (o.white != Notes.USUAL && o.white != i) { o.white = Notes.USUAL; again.run(); } changed(); p.invalidate(); }, t(R.string.signs_usual), "♯", "♭")));
        l.addView(kit.row(t(R.string.white), null, kit.choice(o.white, i -> { o.white = i; if (i != Notes.USUAL && o.signs != i) { o.signs = i; again.run(); } changed(); p.invalidate(); }, t(R.string.signs_usual), "E♯ B♯", "C♭ F♭")));
        l.addView(p, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46)));
        l.addView(kit.rule());
        l.addView(kit.row(t(R.string.key), t(R.string.key_hint), kit.choice(o.key, i -> { tuner.setKey(i); changed(); }, ProScreen.KEYS)));
        l.addView(kit.row(t(R.string.order), null, kit.choice(o.oneFirst ? 1 : 0, i -> { tuner.order(i == 1); changed(); }, t(R.string.order_last), t(R.string.order_one))));
        l.addView(kit.row(t(R.string.add_at), null, kit.choice(o.addAtOne ? 1 : 0, i -> { o.addAtOne = i == 1; changed(); }, t(R.string.at_last), t(R.string.at_one))));
        l.addView(kit.row(t(R.string.cf), null, kit.toggle(o.cf, v -> { o.cf = v; changed(); }, t(R.string.cf))));
    }

    private void sound(LinearLayout l, Settings.Pro o, Runnable again) {
        Settings s = app.settings();
        l.addView(sheets.input());
        if (tuner.outside) l.addView(kit.row(t(R.string.kind), null, kit.choice(o.line ? 1 : 0, i -> { o.line = i == 1; changed(); again.run(); }, t(R.string.kind_mic), t(R.string.kind_line))));
        ViewGroup noise = kit.choice(o.strong && !tuner.line() ? 1 : 0, i -> { o.strong = i == 1; changed(); }, t(R.string.noise_normal), t(R.string.noise_strong));
        if (tuner.line()) noise.getChildAt(1).setEnabled(false);
        l.addView(kit.row(t(R.string.noise), tuner.line() ? t(R.string.noise_line) : null, noise));
        l.addView(kit.row(t(R.string.gate), null, kit.slider(o.gate, -75, -25, 1, new Settings.Pro().gate, v -> "−" + -v + " dB", v -> { o.gate = v; changed(); }, t(R.string.gate))));
        l.addView(kit.row(t(R.string.low_advice), t(R.string.low_note), kit.toggle(o.lowNote, v -> { o.lowNote = v; changed(); }, t(R.string.low_advice))));
        l.addView(kit.row(t(R.string.clicks), null, kit.toggle(s.click, v -> { s.click = v; changed(); }, t(R.string.clicks))));
        l.addView(kit.row(t(R.string.volume_all), null, kit.slider(s.volume, v -> { s.volume = v; changed(); }, t(R.string.volume_all))));
    }

    /** The reference pitch to drag, a tenth of a Hertz for each mark. */
    private final class Ruler extends View {
        private static final float STEP = 8;
        private final Pen pen = new Pen();
        private float from, high;
        private boolean mine;                                              // it goes sideways; up and down scrolls the page
        private double start;
        java.util.function.DoubleConsumer moved;
        Ruler(Context c) { super(c); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }

        @Override public boolean onTouchEvent(MotionEvent e) {
            float dx = Math.abs(e.getX() - from);
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) { from = e.getX(); high = e.getY(); mine = false; }
            else if (!mine && dx > kit.px(6) && dx > Math.abs(e.getY() - high)) { mine = true; from = e.getX(); start = my().a4; getParent().requestDisallowInterceptTouchEvent(true); }
            else if (mine && e.getActionMasked() == MotionEvent.ACTION_MOVE) { double v = Math.max(390, Math.min(490, Math.round((start - (e.getX() - from) / kit.dp / STEP * .1) * 10) / 10.)); if (v != my().a4) moved.accept(v); }
            return true;
        }

        @Override protected void onDraw(Canvas c) {
            c.scale(kit.dp, kit.dp);
            float w = getWidth() / kit.dp, mid = w / 2, half = w / 2;
            int now = (int) Math.round(my().a4 * 10), n = (int) (half / STEP);
            for (int i = -n; i <= n; i++) {
                int v = now + i;
                if (v < 3900 || v > 4900) continue;
                float x = mid + i * STEP;
                double f = 1 - Math.abs(i) / (n + 1.);
                boolean ten = v % 10 == 0, five = v % 5 == 0;
                c.drawLine(x, ten ? 8 : five ? 13 : 16, x, 26, pen.line(Theme.fade(theme.ink, f * (ten ? .9 : .45)), ten ? 1.6f : 1));
                if (ten) pen.text(c, String.valueOf(v / 10), x, 42, .5f, Pen.MEDIUM, 12, Theme.fade(theme.faint, f));
            }
            c.drawLine(mid, 4, mid, 28, pen.line(theme.sharp, 2.2f));
        }
    }

    /** The twelve notes the way they are written now. */
    private final class Preview extends View {
        private final Pen pen = new Pen();
        Preview(Context c) { super(c); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas c) {
            c.scale(kit.dp, kit.dp);
            float w = getWidth() / kit.dp, cell = (w - 33) / 12;
            for (int i = 0; i < 12; i++) {
                float x = i * (cell + 3);
                Notes.Name n = tuner.name(60 + i);
                boolean black = Notes.black(i);
                c.drawRoundRect(pen.box(x, 7, x + cell, 39), 6, 6, pen.fill(black ? theme.sheetMain : theme.sheetWeak));
                float size = 13;
                size *= Math.min(1, (cell - 3) / pen.width(n.toString(), Pen.MEDIUM, size));
                pen.text(c, n.toString(), x + cell / 2, 23 + size * .355f, .5f, Pen.MEDIUM, size, black ? theme.sharp : theme.ink);
            }
        }
    }

    // ---- the list of instruments ----

    /** What the user is choosing or writing on these pages. */
    static final class Work {
        Preset draft;                                                      // chosen here, not yet applied
        String group = "", open = "";                                      // shown at the right; the instrument whose tunings are unfolded
        // one's own instrument
        Preset old;                                                        // the one being changed, or null
        boolean saves, cf;                                                 // saves: the strings made up on the spot
        String name = "";
        int way;                                                           // of writing its notes
        List<Preset.Str> strings = new ArrayList<>();
    }

    private Work w() { return app.work; }

    void presets(Sheet s) {
        Work w = app.work = new Work();
        w.draft = tuner.free() ? null : tuner.base;
        Catalog.Instrument i = w.draft == null ? null : tuner.catalog.instrument(w.draft.instrument);
        w.group = w.draft == Catalog.CHROMATIC || w.draft == null ? "chromatic" : i == null ? "own" : i.group;
        w.open = i == null ? "" : i.id;
        list(s);
    }

    /** The page that was open before the screen was put together anew, with everything on it. */
    void again(Sheet s, boolean making) { if (w().group.isEmpty()) presets(s); else if (making) write(s); else list(s); }

    private void list(Sheet s) {
        s.back = null;
        s.ownKeys = true;
        sheets.page("presets");
        s.wraps = false;                                                  // the groups are not equally long
        sheets.grows(s, "presets", () -> list(s));
        LinearLayout path = new LinearLayout(tr);
        path.setGravity(Gravity.CENTER_VERTICAL);
        android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable();
        g.setColor(theme.sheetWeak);
        g.setCornerRadius(kit.px(12));
        path.setBackground(g);
        path.setPadding(kit.px(13), 0, kit.px(13), 0);
        TextView what = kit.text("", 15, Pen.MEDIUM, theme.ink), state = kit.text("", 13, Pen.MEDIUM, theme.faint);
        what.setTextAlignment(View.TEXT_ALIGNMENT_VIEW_START);
        what.setSingleLine();
        what.setEllipsize(android.text.TextUtils.TruncateAt.END);
        path.addView(what, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        path.addView(state);
        LinearLayout fixed = kit.column();
        fixed.addView(path, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(42)));
        fixed.setPadding(0, kit.px(6), 0, kit.px(10));
        Runnable show = () -> {
            Preset draft = w().draft;
            String in = draft == null ? t(R.string.free_strings) : draft == Catalog.CHROMATIC ? t(R.string.chromatic) : names.instrument(draft), tu = draft == null || draft == Catalog.CHROMATIC ? "" : names.tuning(draft);
            what.setText(kit.text(in + (in.isEmpty() || tu.isEmpty() ? "" : " › ") + tu, 15, Pen.MEDIUM, theme.ink).getText());
            boolean dirty = draft != null && draft != tuner.base;
            state.setText(dirty ? R.string.not_applied : R.string.applied);
            state.setTextColor(dirty ? theme.sharp : theme.faint);
        };
        s.show(t(R.string.presets), null, fixed, right(s, show), kit.button(t(R.string.cancel), null, true, s::close), done(s));
        s.rail(rail(s, show));
        show.run();
    }

    private Key done(Sheet s) { Key k = kit.button(t(R.string.done), null, true, () -> { Preset d = w().draft; if (d != null && d != tuner.base) { tuner.open(d); changed(); } s.close(); }); k.on(true); return k; }

    private View rail(Sheet s, Runnable show) {
        LinearLayout l = kit.column();
        List<String> ids = new ArrayList<>(), words = new ArrayList<>();
        ids.add("chromatic"); words.add(t(R.string.chromatic));
        for (int i = 0; i < tuner.catalog.groups.size(); i++) { ids.add(tuner.catalog.groups.get(i)); words.add(t(GROUPS[Math.min(i, GROUPS.length - 1)])); }
        ids.add("own"); words.add(t(R.string.group_own) + " " + tuner.catalog.own.size());
        float wide = 0;
        for (String w : words) wide = Math.max(wide, new Pen().width(w, Pen.MEDIUM, 14 * kit.grow));
        wide = Math.min(wide + 22, 116 * kit.grow);
        for (int i = 0; i < ids.size(); i++) {
            String id = ids.get(i);
            Key k = new Key(tr).look(theme, Key.ON_SHEET, id.equals(w().group) ? Key.MAIN : Key.WEAK, 12).words(words.get(i), 14 * kit.grow, Pen.MEDIUM).pad(0, 1.5f).radio();
            k.checked(id.equals(w().group));
            if (!id.equals(w().group)) k.quiet();
            k.setOnClickListener(v -> { app.click(false); w().group = id; w().open = w().draft == null ? "" : w().draft.instrument; s.rail(rail(s, show)); s.body(right(s, show)); });
            l.addView(k, new LinearLayout.LayoutParams(kit.px(wide), kit.px(48)));
        }
        android.widget.ScrollView v = new android.widget.ScrollView(tr);
        v.setVerticalScrollBarEnabled(false);
        v.addView(l);
        return v;
    }

    private View right(Sheet s, Runnable show) {
        LinearLayout l = kit.column();
        Work w = w();
        if (w.group.equals("chromatic")) {
            l.addView(choice(t(R.string.chromatic), t(R.string.chromatic_hint), w.draft == Catalog.CHROMATIC, () -> { w.draft = Catalog.CHROMATIC; show.run(); s.body(right(s, show)); }));
            TextView h = kit.text(t(R.string.free_hint), 13.5f, Pen.MEDIUM, theme.faint);
            h.setPadding(kit.px(4), kit.px(12), 0, 0);
            l.addView(h);
            return l;
        }
        if (w.group.equals("own")) { own(l, s, show); return l; }
        for (Catalog.Instrument i : tuner.catalog.instruments) {
            if (!i.group.equals(w.group)) continue;
            boolean unfolded = i.id.equals(w.open);
            LinearLayout to = unfolded ? frame() : l;
            to.addView(head(names.instrument(i.id), unfolded, () -> { w.open = unfolded ? "" : i.id; if (!unfolded && (w.draft == null || !w.draft.instrument.equals(i.id))) { w.draft = i.tunings.get(0); show.run(); } int y = s.at(); s.body(right(s, show)); s.to(y); }));
            if (unfolded) for (Preset p : i.tunings) to.addView(choice(names.tuning(p), Names.range(p, my()), w.draft == p, () -> { w.draft = p; show.run(); int y = s.at(); s.body(right(s, show)); s.to(y); }));
            if (unfolded) l.addView(to);
        }
        return s.broad(l, (l.getChildCount() + 1) / 2);                    // each stays in its column, whichever is unfolded
    }

    /** Around an instrument and its tunings, so that it is plain where the next instrument begins. */
    private LinearLayout frame() {
        LinearLayout f = kit.column();
        android.graphics.drawable.GradientDrawable g = new android.graphics.drawable.GradientDrawable();
        g.setColor(theme.sheetWeak);
        g.setStroke(kit.px(1.4f), Theme.fade(theme.ink, .5));
        g.setCornerRadius(kit.px(17));
        f.setBackground(g);
        f.setPadding(kit.px(5), kit.px(4), kit.px(5), kit.px(5));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p.topMargin = kit.px(4);
        p.bottomMargin = kit.px(8);
        f.setLayoutParams(p);
        return f;
    }

    /** An instrument: opens and closes the list of its tunings. */
    private View head(String name, boolean unfolded, Runnable does) {
        Key k = new Key(tr).look(theme, Key.ON_SHEET, unfolded ? Key.MAIN : Key.WEAK, 12);
        k.face((c, p, r, ink, quiet) -> {
            p.text(c, ProScreen.fit(p, name, 15 * kit.grow, r.width() - 48), r.left + 14, r.centerY() + 5.3f, 0, Pen.MEDIUM, 15 * kit.grow, theme.ink);
            p.icon(c, Shapes.path(unfolded ? Shapes.UP : Shapes.DOWN), r.right - 29, r.centerY() - 9, 18, 1.4f, Theme.fade(theme.ink, .7));
        }).pad(0, 1.5f).does(name, () -> { app.click(false); does.run(); });
        k.checked(unfolded);
        k.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(49)));
        return k;
    }

    private Key choice(String name, String more, boolean on, Runnable does) {
        Key k = new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 8);
        k.face((c, p, r, ink, quiet) -> {
            float small = 13 * kit.grow, w = more == null ? 0 : p.width(more, Pen.MEDIUM, small), size = 14.5f * kit.grow, room = r.width() - 38 - w;
            boolean two = more != null && p.width(name, Pen.MEDIUM, size) > room;             // a long name takes the line, what follows stands below it
            if (!two) {
                p.text(c, name, r.left + 24, r.centerY() + size * .355f, 0, Pen.MEDIUM, size, on ? theme.onInk : theme.ink);
                if (more != null) p.text(c, more, r.right - 13, r.centerY() + small * .355f, 1, Pen.MEDIUM, small, on ? theme.onInk : theme.faint);
            } else {
                p.text(c, ProScreen.fit(p, name, size * .93f, r.width() - 34), r.left + 24, r.centerY() - 2, 0, Pen.MEDIUM, size * .93f, on ? theme.onInk : theme.ink);
                p.text(c, ProScreen.fit(p, more, small * .92f, r.width() - 34), r.left + 24, r.centerY() + small * 1.05f, 0, Pen.MEDIUM, small * .92f, on ? theme.onInk : theme.faint);
            }
        }).pad(0, 1.5f).radio().does(name + (more == null ? "" : ", " + more), () -> { app.click(false); does.run(); });
        k.on(on);
        k.setLayoutParams(new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46 * kit.grow)));
        return k;
    }

    // ---- the user's own ----

    private void own(LinearLayout l, Sheet s, Runnable show) {
        l.addView(kit.button(t(R.string.make_new), Shapes.PLUS, true, () -> make(s, null, null, false)), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(48)));
        for (Preset p : tuner.catalog.own) {
            String name = names.tuning(p).isEmpty() ? t(R.string.group_own) : names.tuning(p);
            LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46 * kit.grow));
            at.topMargin = kit.px(5);
            l.addView(choice(name, tr.getString(R.string.strings_n, p.strings.length), w().draft == p, () -> { w().draft = p; show.run(); int y = s.at(); s.body(right(s, show)); s.to(y); }), at);
            LinearLayout keys = new LinearLayout(tr);
            Key a = small(Shapes.PEN, R.string.change, () -> make(s, p, null, false)), b = small(Shapes.COPY, R.string.copy_text, () -> copy(p, name)), c = small(Shapes.BIN, R.string.delete, () -> ask(s, tr.getString(R.string.delete_ask, name), t(R.string.delete), () -> { remove(p); list(s); }));
            for (Key k : new Key[] {a, b, c}) { LinearLayout.LayoutParams q = new LinearLayout.LayoutParams(0, kit.px(44), 1); if (k != a) q.setMarginStart(kit.px(4)); keys.addView(k, q); }
            l.addView(keys);
        }
        View rule = kit.rule();
        ((LinearLayout.LayoutParams) rule.getLayoutParams()).topMargin = kit.px(8);
        l.addView(rule);
        Key in = kit.button(t(R.string.paste_text), Shapes.COPY, false, () -> paste(s)), reset = kit.button(t(R.string.own_reset), Shapes.RESET, false, () -> ask(s, t(R.string.own_reset_ask), t(R.string.restore), () -> { examples(); list(s); }));
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46));
        at.topMargin = kit.px(8);
        l.addView(in, at);
        l.addView(reset, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46)));
    }

    private Key small(String icon, int name, Runnable does) { return new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 8).icon(icon, 17).words(t(name), 13 * kit.grow, Pen.MEDIUM).pad(0, 2).does(t(name), () -> { app.click(false); does.run(); }); }

    private void ask(Sheet s, String question, String yes, Runnable does) {
        s.fixed();
        s.ownKeys = false;
        s.back = () -> list(s);
        LinearLayout l = kit.column();
        TextView q = kit.text(question, 15, Pen.MEDIUM, theme.ink);
        q.setPadding(0, kit.px(14), 0, kit.px(18));
        l.addView(q);
        l.addView(sheets.two(t(R.string.cancel), () -> list(s), yes, does));
        s.show(yes, null, null, l);
    }

    private void remove(Preset p) {
        boolean used = tuner.base == p;
        tuner.catalog.own.remove(p);
        app.saveOwn();
        if (used) { tuner.open(tuner.catalog.find("gtr6_std")); changed(); }
        if (w().draft == p) w().draft = tuner.base;
    }

    private void examples() {
        boolean used = tuner.base.instrument.equals("own"), was = w().draft != null && w().draft.instrument.equals("own");
        String id = tuner.base.id;
        tuner.catalog.own.clear();
        tuner.catalog.own.addAll(Catalog.examples());
        app.saveOwn();
        if (used) { Preset p = tuner.catalog.find(id); tuner.open(p == Catalog.CHROMATIC ? tuner.catalog.own.get(0) : p); changed(); }
        if (was) w().draft = tuner.base;
        app.say(t(R.string.say_own_reset));
    }

    private void copy(Preset p, String name) {
        ClipboardManager m = (ClipboardManager) app.getSystemService(Context.CLIPBOARD_SERVICE);
        JSONObject o = Store.write(p);
        try { o.put("name", name); } catch (JSONException never) { return; }
        m.setPrimaryClip(ClipData.newPlainText(name, o.toString()));
        app.say(t(R.string.say_copied));
    }

    private void paste(Sheet s) {
        ClipboardManager m = (ClipboardManager) app.getSystemService(Context.CLIPBOARD_SERVICE);
        ClipData d = m.getPrimaryClip();
        try {
            if (d == null || d.getItemCount() == 0) throw new JSONException("empty");
            make(s, null, Store.read(new JSONObject(String.valueOf(d.getItemAt(0).coerceToText(app))), ""), false);
        } catch (JSONException wrong) { app.say(t(R.string.say_no_text)); }
    }

    // ---- making one ----

    private static final int[] SIGNS = {Notes.USUAL, Notes.SHARPS, Notes.FLATS, Notes.SHARPS, Notes.FLATS}, WHITES = {Notes.USUAL, Notes.USUAL, Notes.USUAL, Notes.WHITE_SHARP, Notes.WHITE_FLAT};

    /** @param old the one to change, or null; @param from its first contents, when it is new; @param saves the strings made up on the spot, to be kept and used at once */
    private void make(Sheet s, Preset old, Preset from, boolean saves) {
        Preset begin = old != null ? old : from != null ? from : Preset.row("", 40, 45, 50, 55, 59, 64);
        Work w = w();
        w.old = old; w.saves = saves; w.cf = begin.cf;
        w.strings = new ArrayList<>(Arrays.asList(begin.strings));
        w.way = begin.white == Notes.WHITE_SHARP ? 3 : begin.white == Notes.WHITE_FLAT ? 4 : begin.signs;
        w.name = old != null ? names.tuning(old) : from != null && !from.name.isEmpty() ? from.name : saves ? tr.getString(R.string.free_name, begin.strings.length) : t(R.string.own_name);
        write(s);
    }

    private void write(Sheet s) {
        Work w = w();
        List<Preset.Str> strings = w.strings;
        sheets.page("make");
        s.wraps = false;
        sheets.grows(s, "make", () -> { app.hideKeyboard(); write(s); });
        LinearLayout l = kit.column();
        l.setPadding(0, kit.px(6), 0, 0);
        EditText name = kit.field(w.name, t(R.string.own_name), 36, 16);
        name.setContentDescription(t(R.string.name));
        name.addTextChangedListener(new After(v -> w.name = v));
        l.addView(name, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(46)));
        LinearLayout rows = kit.column();
        Runnable[] fill = {null};
        l.addView(kit.row(t(R.string.signs), null, kit.choice(w.way, i -> { w.way = i; fill[0].run(); }, t(R.string.signs_usual), "♯", "♭", "E♯ B♯", "C♭ F♭")));
        l.addView(rows);
        fill[0] = () -> {
            rows.removeAllViews();
            for (int i = 0; i < strings.size(); i++) { rows.addView(line(strings, i, fill[0])); rows.addView(kit.rule()); }
        };
        fill[0].run();
        Key more = kit.button(t(R.string.add_string_short), Shapes.PLUS, true, () -> {
            if (strings.size() >= Catalog.MOST) return;
            Preset.Str last = strings.get(strings.size() - 1);
            strings.add(new Preset.Str(1, Math.min(Tuner.HIGH, last.midi + 5)));
            fill[0].run();
            s.to(1 << 20);
        });
        LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(48));
        at.topMargin = kit.px(8);
        l.addView(more, at);
        Runnable away = w.saves ? s::close : () -> list(s);
        Key save = kit.button(t(R.string.save), null, true, () -> {
            app.hideKeyboard();
            Preset old = w.old;
            String id = old != null ? old.id : "own_" + System.currentTimeMillis();
            Preset like = new Preset("", false, 0);
            like.instrument = "own";
            like.name = w.name.trim().isEmpty() ? t(R.string.own_name) : w.name.trim();
            like.signs = SIGNS[w.way]; like.white = WHITES[w.way];
            like.cf = w.cf;
            int n = strings.size();
            Preset.Str[] a = new Preset.Str[n];
            for (int i = 0; i < n; i++) { Preset.Str q = strings.get(i); a[i] = new Preset.Str(n - i, q.midi, q.cents, q.alias); }
            Preset p = like.with(id, a);
            List<Preset> own = tuner.catalog.own;
            int was = old == null ? -1 : own.indexOf(old);
            boolean used = old != null && tuner.base == old;
            if (was >= 0) own.set(was, p); else own.add(p);
            app.saveOwn();
            app.say(tr.getString(R.string.say_saved, p.name));
            w.draft = p;
            w.group = "own";
            if (used || w.saves) { tuner.open(p); changed(); }
            if (w.saves) s.close(); else list(s);
        });
        save.on(true);
        s.back = null;
        s.ownKeys = true;
        s.show(t(w.old != null ? R.string.change : w.saves ? R.string.save_strings : R.string.make_new), null, null, s.broad(l, 0), kit.button(t(R.string.cancel), null, true, () -> { app.hideKeyboard(); away.run(); }), save);
        s.back = away;
    }

    /** One string: number, note with a key at each side, cents, a name of its own, and away with it. */
    private View line(List<Preset.Str> strings, int i, Runnable fill) {
        LinearLayout l = new LinearLayout(tr);
        l.setGravity(Gravity.CENTER_VERTICAL);
        l.setPadding(0, kit.px(3), 0, kit.px(3));
        TextView num = kit.text(String.valueOf(strings.size() - i), 14, Pen.MEDIUM, theme.faint);
        l.addView(num, new LinearLayout.LayoutParams(kit.px(24 * kit.grow), ViewGroup.LayoutParams.WRAP_CONTENT));
        Key note = new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 4).pad(0, 3);
        note.setClickable(false);
        note.setFocusable(false);
        note.face((c, p, r, ink, quiet) -> { Notes.Name n = Notes.name(strings.get(i).midi, my().naming, SIGNS[w().way], WHITES[w().way]); float size = 17 * kit.grow; size *= Math.min(1, (r.width() - 6) / p.width(n, Pen.MEDIUM, size, size * .62f)); p.name(c, n, r.centerX(), r.centerY() + size * .33f, Pen.MEDIUM, size, theme.ink, size * .62f, theme.faint); });
        java.util.function.IntConsumer move = by -> { Preset.Str q = strings.get(i); int m = q.midi + by; if (m >= Tuner.LOW && m <= Tuner.HIGH) { strings.set(i, new Preset.Str(q.num, m, q.cents, q.alias)); note.invalidate(); } };
        Key down = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 11, 4, 4, 11).sign(-1).pad(0, 3).does(t(R.string.semitone_down), () -> { app.click(false); move.accept(-1); }).repeats(() -> move.accept(-1));
        Key up = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 4, 11, 11, 4).sign(1).pad(0, 3).does(t(R.string.semitone_up), () -> { app.click(false); move.accept(1); }).repeats(() -> move.accept(1));
        l.addView(down, new LinearLayout.LayoutParams(kit.px(46), kit.px(46)));
        LinearLayout.LayoutParams mid = new LinearLayout.LayoutParams(0, kit.px(46), 1);
        mid.setMargins(kit.px(3), 0, kit.px(3), 0);
        l.addView(note, mid);
        l.addView(up, new LinearLayout.LayoutParams(kit.px(46), kit.px(46)));
        Preset.Str q = strings.get(i);
        EditText cents = kit.field(q.cents == 0 ? "" : number(q.cents), "0¢", 5, 13.5f), alias = kit.field(q.alias, t(R.string.alias), 6, 13.5f);
        cents.setContentDescription(t(R.string.cents_off));
        cents.setInputType(android.text.InputType.TYPE_CLASS_NUMBER | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL);
        cents.setTypeface(Pen.jost(Pen.MEDIUM));
        for (EditText e : new EditText[] {cents, alias}) { e.setPadding(kit.px(6), 0, kit.px(4), 0); LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(kit.px(e == cents ? 46 : 56), kit.px(40)); p.setMarginStart(kit.px(5)); l.addView(e, p); }
        cents.addTextChangedListener(new After(v -> { double d; try { d = Double.parseDouble(v.replace(',', '.').replace('−', '-')); } catch (NumberFormatException empty) { d = 0; } Preset.Str o = strings.get(i); strings.set(i, new Preset.Str(o.num, o.midi, Math.max(-50, Math.min(50, d)), o.alias)); }));
        alias.addTextChangedListener(new After(v -> { Preset.Str o = strings.get(i); strings.set(i, new Preset.Str(o.num, o.midi, o.cents, v.trim())); }));
        Key bin = new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, 10).icon(Shapes.CLOSE, 16).pad(2, 6).does(t(R.string.remove_string), () -> { if (strings.size() < 2) return; app.click(false); strings.remove(i); fill.run(); });
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(kit.px(36), kit.px(46));
        p.setMarginStart(kit.px(4));
        l.addView(bin, p);
        return l;
    }

    private static String number(double v) { return v == Math.rint(v) ? String.valueOf((int) v) : String.valueOf(v); }

    private static final class After implements android.text.TextWatcher {
        private final java.util.function.Consumer<String> then;
        After(java.util.function.Consumer<String> then) { this.then = then; }
        @Override public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
        @Override public void onTextChanged(CharSequence s, int a, int b, int c) {}
        @Override public void afterTextChanged(android.text.Editable s) { then.accept(s.toString()); }
    }

    /** The strings made up on the spot, to be kept. */
    void saveFree(Sheet s) {
        Preset p = tuner.preset;
        Preset.Str[] a = p.strings.clone();
        Arrays.sort(a, (x, y) -> y.num - x.num);
        Preset from = new Preset("", false, 0, a);
        from.signs = my().signs; from.white = my().white; from.cf = my().cf;
        app.work = new Work();
        w().draft = null;
        w().group = "own";
        make(s, null, from, true);
    }
}

package com.model110.tuner;

import android.content.Context;
import android.content.res.AssetManager;
import android.graphics.drawable.Drawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;

/** The pages over the screen: settings, language, help, about, and the two questions. */
final class Sheets {
    /** Languages the app speaks. A new one needs its texts in res/values-xx and a line here. */
    private static final String[][] LANGUAGES = {{"en", "English", "English"}, {"ko", "한국어", "Korean"}};

    private final MainActivity app;
    private final Context tr;
    private final Theme theme;
    private final FrameLayout root;
    private final int[] bars;
    private final Kit kit;
    private final ProPages pro;
    private Sheet sheet;
    private String page;                                                  // what is open, so that it can be opened again
    private boolean still;                                                // do not slide in

    Sheets(MainActivity app, Context tr, Theme theme, FrameLayout root, int[] bars) {
        this.app = app; this.tr = tr; this.theme = theme; this.root = root; this.bars = bars;
        kit = new Kit(tr, theme, () -> app.click(false));
        pro = new ProPages(app, tr, theme, kit, this);
    }

    boolean open() { return sheet != null; }
    String place() { return page; }
    void back() { app.click(false); sheet.goBack(); }

    /** Shows a page that was open before the screen was put together anew; it stands there at once. */
    void reopen(String p) {
        still = true;
        if (sheet != null) root.removeView(sheet);                        // the bars of the system may have changed their places
        sheet = null;
        if (p.startsWith("settings")) settings(p.charAt(8) - '0');
        else if (p.equals("presets") || p.equals("make")) { Sheet s = fresh(p, LIST); pro.again(s, p.equals("make")); }
        else switch (p) {
            case "defaults": settings(0); askDefaults(); break;
            case "language": language(); break;
            case "help": help(); break;
            case "device": askDevice(); break;
            default:
                about();
                switch (p) {
                    case "history": history(); break;
                    case "privacy": privacy(); break;
                    case "licenses": licenses(); break;
                    case "jost": case "oboe-libcxx": license(p); break;
                    default:
                }
        }
        still = false;
    }

    private static final float READ = 317, LIST = 440, FREE = 2000;        // so tall in dp are pages that are not drawn out: to read, with instruments, a question

    private Sheet fresh(String name, float tall) {
        if (sheet != null) root.removeView(sheet);
        page = name;
        Sheet s = new Sheet(kit, wide(), tall, bars, () -> { sheet = null; page = null; app.backNeeded(); if (askLater) { askLater = false; root.post(this::askDevice); } });
        sheet = s;
        root.addView(s, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        return s;
    }

    /** Asked of the configuration: when the phone is turned, the views still have their old size. */
    boolean wide() { android.content.res.Configuration c = tr.getResources().getConfiguration(); return c.screenWidthDp >= 520 && c.screenWidthDp > c.screenHeightDp * 1.15f; }

    /** A page as large as the user left it; if they never drew it out or back, as it comes. @param fill puts it together in its new size */
    void grows(Sheet s, String page, boolean usual, Runnable fill) { s.grows(app.settings().drawnOut.getOrDefault(page, usual), v -> { app.settings().drawnOut.put(page, v); app.changedSettings(); app.click(false); fill.run(); }); }

    /** Turns to a page to read or to choose from, each with a size of its own. @param text there is much on it: unless the user wants it otherwise it takes all of a tall window */
    private void turn(String name, String title, boolean text, Runnable back, java.util.function.Supplier<LinearLayout> content) {
        boolean again = sheet != null;
        Sheet s = again ? sheet : fresh(name, READ);
        page = name;
        s.back = back;
        s.ownKeys = false;
        Runnable fill = () -> s.show(title, null, null, s.broad(content.get(), 0));
        grows(s, name, text && !wide(), fill);
        fill.run();
        if (!again && !still) s.open();
    }

    // ---- settings ----

    private int tab;

    void settings(int which) {
        boolean again = sheet != null;
        tab = which;
        boolean inPro = app.settings().inPro;
        Sheet s = fresh("settings" + which, inPro ? 290 : 317);           // as it is, Basic needs all of it; Pro is scrolled, and shows above it what the setting does
        s.wraps = s.fills = false;
        grows(s, inPro ? "pro.settings" : "settings", inPro, () -> {
            if (root.findFocus() instanceof android.widget.EditText) app.hideKeyboard();      // a reference pitch just written counts first, else the new rows show the old one
            fill(s);
        });
        fill(s);
        if (!again && !still) s.open();
    }

    /** Basic has little to set: drawn out, all of it stands there at once. */
    private boolean whole() { return sheet != null && sheet.big && !app.settings().inPro; }

    private void fill(Sheet s) {
        s.least = 0;
        if (s.big && !whole() && !wide()) for (int i = 0, w = View.MeasureSpec.makeMeasureSpec(kit.px(Math.min(tr.getResources().getConfiguration().screenWidthDp, 1000) - 48), View.MeasureSpec.EXACTLY); i < 4; i++) {
            View v = content(i);                                          // as tall as the tallest tab, so that the tabs stay where they are
            v.measure(w, 0);
            s.least = Math.max(s.least, v.getMeasuredHeight());
        }
        s.show(tr.getString(R.string.settings), app.settings().inPro ? "Pro" : "Basic", whole() ? null : tabs(s), content(tab), s.square(Shapes.RESET, R.string.defaults, () -> { app.click(false); askDefaults(); }));
    }

    private View content(int which) {
        LinearLayout l = whole() ? kit.column() : null;
        if (l != null) for (int i = 0; i < 4; i++) {
            LinearLayout g = kit.column();
            TextView h = kit.text(tr.getString(TABS[i]), 13, Pen.BOLD, theme.faint);
            h.setPadding(0, kit.px(3), 0, 0);
            g.setPadding(0, 0, 0, kit.px(7));
            if (android.os.Build.VERSION.SDK_INT >= 28) h.setAccessibilityHeading(true);
            g.addView(h);
            g.addView(rows(i));
            l.addView(g);
        }
        return sheet.broad(l == null ? rows(which) : l, 0);
    }

    private static final int[] TABS = {R.string.tab_display, R.string.tab_tuning, R.string.tab_notes, R.string.tab_sound};

    private View tabs(Sheet s) {
        LinearLayout tabs = new LinearLayout(tr);
        Key[] keys = new Key[4];
        for (int i = 0; i < 4; i++) {
            int n = i;
            keys[i] = new Key(tr).look(theme, Key.ON_SHEET, Key.WEAK, i == 0 ? 14 : 5, i == 3 ? 14 : 5, i == 3 ? 14 : 5, i == 0 ? 14 : 5).words(tr.getString(TABS[i]), 15 * kit.grow, Pen.MEDIUM).pad(0, 4).radio();
            keys[i].on(i == tab);
            keys[i].setOnClickListener(v -> { if (sheet != s) return; app.click(false); tab = n; page = "settings" + n; for (int j = 0; j < 4; j++) keys[j].on(j == n); s.body(content(n)); });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, kit.px(48), 1);
            if (i > 0) p.setMarginStart(kit.px(4));
            tabs.addView(keys[i], p);
        }
        LinearLayout box = kit.column();
        box.setPadding(0, kit.px(4), 0, kit.px(2));
        box.addView(tabs);
        return box;
    }

    private String t(int id) { return tr.getString(id); }

    /** The same tab again, after a change that shows elsewhere on it. */
    private void again() { Sheet s = sheet; if (s == null || page == null || !page.startsWith("settings")) return; int y = s.at(); s.body(content(tab)); s.to(y); }

    private LinearLayout rows(int which) {
        Settings o = app.settings();
        if (o.inPro) return pro.rows(which, () -> root.post(this::again));
        LinearLayout l = kit.column();
        switch (which) {
            case 0:
                l.addView(kit.row(t(R.string.theme), null, kit.choice(o.theme, i -> { o.theme = i; later(); }, t(R.string.theme_system), t(R.string.theme_light), t(R.string.theme_dark))));
                l.addView(kit.row(t(R.string.look), null, kit.choice(o.look, i -> { o.look = i; later(); }, t(R.string.look_smart), t(R.string.look_oled), t(R.string.look_lcd))));
                boolean lcd = o.look == Settings.LCD;
                View strobe = kit.toggle(o.showsStrobe(), v -> { o.strobe = v; app.changedSettings(); }, t(R.string.strobe));
                strobe.setEnabled(!lcd);
                l.addView(kit.row(t(R.string.strobe), lcd ? t(R.string.strobe_not_lcd) : null, strobe));
                l.addView(kit.row(t(R.string.idle_needle), null, kit.toggle(o.idleNeedle, v -> { o.idleNeedle = v; app.changedSettings(); }, t(R.string.idle_needle))));
                break;
            case 1:
                l.addView(kit.row(t(R.string.window), null, kit.choice(o.strict ? 1 : 0, i -> { o.strict = i == 1; app.changedSettings(); }, "±3¢", "±1.5¢")));
                l.addView(kit.row(t(R.string.snap), null, kit.toggle(o.snap, v -> { o.snap = v; app.changedSettings(); }, t(R.string.snap))));
                l.addView(kit.row(t(R.string.green), null, kit.toggle(o.green, v -> { o.green = v; app.changedSettings(); }, t(R.string.green))));
                break;
            case 2:
                l.addView(kit.row(t(R.string.names), o.look == Settings.LCD ? t(R.string.lcd_so) : null, kit.choice(o.naming, i -> { o.naming = i; app.changedSettings(); }, "C D E", "Do Re Mi")));
                l.addView(kit.row(t(R.string.signs), null, kit.choice(o.signs, i -> { o.signs = i; app.changedSettings(); }, t(R.string.signs_usual), "♯", "♭")));
                l.addView(kit.row(t(R.string.numbers), null, kit.toggle(o.numbers, v -> { o.numbers = v; app.changedSettings(); }, t(R.string.numbers))));
                l.addView(kit.row(t(R.string.octaves), null, kit.toggle(o.octaves, v -> { o.octaves = v; app.changedSettings(); }, t(R.string.octaves))));
                break;
            default:
                l.addView(input());
                l.addView(kit.row(t(R.string.clicks), null, kit.toggle(o.click, v -> { o.click = v; app.changedSettings(); }, t(R.string.clicks))));
                l.addView(kit.row(t(R.string.volume), null, kit.slider(o.volume, v -> { o.volume = v; app.changedSettings(); }, t(R.string.volume))));
        }
        return l;
    }

    View input() {
        ViewGroup in = kit.choice(app.settings().external && app.devicePresent() ? 1 : 0, i -> { app.useDevice(i == 1, false); root.post(this::again); }, t(R.string.input_mic), t(R.string.input_external));
        in.getChildAt(1).setEnabled(app.devicePresent());
        return kit.row(t(R.string.input), app.devicePresent() ? app.deviceName() : null, in);
    }

    /** Theme and look rebuild the whole screen; first let the pressed key be seen. */
    void later() { root.postDelayed(app::rebuild, 60); }

    private void askDefaults() {
        Sheet s = sheet;
        if (s == null) return;                                            // closed with another finger at the same moment
        page = "defaults";
        s.least = 0;
        s.fixed();
        LinearLayout l = kit.column();
        TextView q = kit.text(t(app.settings().inPro ? R.string.defaults_ask_pro : R.string.defaults_ask), 15, Pen.MEDIUM, theme.ink);
        q.setPadding(0, kit.px(14), 0, kit.px(18));
        l.addView(q);
        l.addView(two(t(R.string.cancel), () -> settings(tab), t(R.string.restore), app::resetSettings));
        s.back = () -> settings(tab);
        s.show(t(R.string.defaults), null, null, l);
    }

    View two(String no, Runnable onNo, String yes, Runnable onYes) {
        LinearLayout l = new LinearLayout(tr);
        LinearLayout.LayoutParams a = new LinearLayout.LayoutParams(0, kit.px(50), 1), b = new LinearLayout.LayoutParams(0, kit.px(50), 1);
        b.setMarginStart(kit.px(4));
        Key n = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 14, 5, 5, 14).words(no, 15 * kit.grow, Pen.MEDIUM).does(no, () -> { app.click(false); onNo.run(); });
        Key y = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 5, 14, 14, 5).words(yes, 15 * kit.grow, Pen.MEDIUM).does(yes, () -> { app.click(true); onYes.run(); });
        y.on(true);
        l.addView(n, a);
        l.addView(y, b);
        return l;
    }

    // ---- the instruments of Pro ----

    void page(String name) { if (sheet != null) page = name; }

    /** The list of instruments; or at once the page to keep the strings made up on the spot. */
    void presets(boolean save) {
        Sheet s = fresh("presets", LIST);
        if (save) pro.saveFree(s); else pro.presets(s);
        if (!still) s.open();
    }

    void keyboard(int px) { if (sheet != null) sheet.keyboard(px); }

    // ---- language ----

    void language() { turn("language", "Language", false, null, this::languages); }

    private LinearLayout languages() {
        LinearLayout l = kit.column();
        String now = tr.getResources().getConfiguration().getLocales().get(0).getLanguage();
        for (String[] g : LANGUAGES) {
            boolean on = new Locale(g[0]).getLanguage().equals(now);
            Key k = new Key(tr).look(theme, Key.ON_SHEET, Key.MAIN, 13).words(g[1].equals(g[2]) ? g[1] : g[1] + "  ·  " + g[2], 15.5f * kit.grow, Pen.MEDIUM).pad(0, 2).radio();
            k.on(on);
            k.does(g[1], () -> { app.click(true); app.settings().lang = g[0]; app.rebuild(); });
            l.addView(k, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, kit.px(54)));
        }
        return l;
    }

    // ---- help and about ----

    void help() { turn("help", t(R.string.help), true, null, this::topics); }

    private LinearLayout topics() {
        LinearLayout l = kit.column();
        String[] topics = tr.getResources().getStringArray(app.settings().inPro ? R.array.help_topics_pro : R.array.help_topics);
        for (int i = 0; i < topics.length; i++) {
            String[] h = topics[i].split("\\|", 2);
            if (i > 0) l.addView(kit.rule());
            TextView a = kit.reading(h[0], 15, Pen.BOLD, theme.ink), b = kit.reading(h[1], 14, Pen.MEDIUM, theme.faint);
            a.setPadding(0, kit.px(10), 0, kit.px(2));
            b.setPadding(0, 0, 0, kit.px(11));
            LinearLayout topic = kit.column();                             // stays together in two columns
            topic.addView(a);
            topic.addView(b);
            l.addView(topic);
        }
        return l;
    }

    void about() { turn("about", t(R.string.about), false, null, this::card); }

    private LinearLayout card() {
        LinearLayout l = kit.column(), top = new LinearLayout(tr), words = kit.column();
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(0, kit.px(12), 0, kit.px(12));
        ImageView icon = new ImageView(tr);
        Drawable d = app.getApplicationInfo().loadIcon(app.getPackageManager());
        icon.setImageDrawable(d);
        top.addView(icon, new LinearLayout.LayoutParams(kit.px(62), kit.px(62)));
        words.addView(kit.text(t(R.string.app_name), 18, Pen.BOLD, theme.ink));
        words.addView(kit.text(tr.getString(R.string.version, BuildConfig.VERSION_NAME), 14, Pen.MEDIUM, theme.faint));
        words.setPaddingRelative(kit.px(15), 0, 0, 0);
        top.addView(words);
        l.addView(top);
        l.addView(kit.link(t(R.string.history), null, this::history));
        l.addView(kit.rule());
        l.addView(kit.link(t(R.string.privacy), null, this::privacy));
        l.addView(kit.rule());
        l.addView(kit.link(t(R.string.licenses), null, this::licenses));
        return l;
    }

    /** A page behind another one; nothing if that has just been closed. */
    private void inner(String name, String title, boolean text, Runnable back, java.util.function.Supplier<LinearLayout> content) { if (sheet != null) turn(name, title, text, back, content); }

    private void privacy() { inner("privacy", t(R.string.privacy), true, this::about, () -> text(t(R.string.privacy_text), 14)); }

    /** One long text, no broader than is good to read. */
    private LinearLayout text(CharSequence c, float size) {
        TextView v = kit.reading(c, size, Pen.MEDIUM, theme.faint);
        v.setPadding(0, kit.px(8), 0, kit.px(8));
        v.setMaxWidth(kit.px(660));
        v.setTextIsSelectable(true);
        LinearLayout l = kit.column();
        l.addView(v, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return l;
    }

    private void history() { inner("history", t(R.string.history), true, this::about, this::versions); }

    private LinearLayout versions() {
        LinearLayout l = kit.column();
        for (String item : tr.getResources().getStringArray(R.array.history_items)) {
            String[] h = item.split("\\|", 2);
            TextView a = kit.reading(h[0], 15, Pen.BOLD, theme.ink);
            a.setPadding(0, kit.px(12), 0, kit.px(3));
            LinearLayout version = kit.column();
            version.addView(a);
            for (String line : h[1].split("\n")) { TextView b = kit.reading("·  " + line, 14, Pen.MEDIUM, theme.faint); b.setPadding(0, kit.px(1), 0, kit.px(1)); version.addView(b); }
            l.addView(version);
        }
        return l;
    }

    private void licenses() { inner("licenses", t(R.string.licenses), false, this::about, this::parts); }

    private LinearLayout parts() {
        LinearLayout l = kit.column();
        l.addView(kit.link("Jost", t(R.string.license_font) + " · SIL Open Font License 1.1", () -> license("jost")));
        l.addView(kit.rule());
        l.addView(kit.link("Oboe, libc++", t(R.string.license_audio) + " · Apache License 2.0", () -> license("oboe-libcxx")));
        return l;
    }

    private void license(String file) {
        String s;
        try (InputStream in = tr.getAssets().open("licenses/" + file + ".txt", AssetManager.ACCESS_BUFFER)) {
            byte[] b = new byte[in.available()];
            int n = 0;
            for (int r; n < b.length && (r = in.read(b, n, b.length - n)) > 0; ) n += r;
            s = new String(b, 0, n, StandardCharsets.UTF_8);
        } catch (java.io.IOException gone) { s = ""; }
        String words = s;
        inner(file, file.equals("jost") ? "Jost" : "Oboe, libc++", true, this::licenses, () -> text(words, 12));
    }

    // ---- a device was plugged in ----

    private boolean askLater;                                             // when the page open now is closed: it holds what the user is just writing

    void askDevice() {
        if ("make".equals(page)) { askLater = true; return; }
        if (!app.devicePresent()) return;
        Sheet s = fresh("device", FREE);
        LinearLayout l = kit.column();
        TextView name = kit.text(app.deviceName(), 15, Pen.BOLD, theme.ink), q = kit.text(t(R.string.ext_ask), 14.5f, Pen.MEDIUM, theme.faint);
        name.setPadding(0, kit.px(8), 0, kit.px(2));
        q.setPadding(0, 0, 0, kit.px(10));
        l.addView(name);
        l.addView(q);
        boolean[] keep = {false};
        l.addView(kit.link(t(R.string.ext_use), t(R.string.ext_use_sub), () -> { app.useDevice(true, keep[0]); s.close(); }));
        l.addView(kit.rule());
        l.addView(kit.link(t(R.string.ext_keep), t(R.string.ext_keep_sub), () -> { app.useDevice(false, keep[0]); s.close(); }));
        l.addView(kit.rule());
        l.addView(kit.row(t(R.string.ext_remember), null, kit.toggle(false, v -> keep[0] = v, t(R.string.ext_remember))));
        s.show(t(R.string.ext_title), null, null, l);
        if (!still) s.open();
        app.backNeeded();
    }

    /** A device came or went: the question about it closes, the list of inputs shows what is true now. */
    void deviceChanged() { if ("device".equals(page) && !app.devicePresent()) sheet.close(); else if (tab != 1 || whole()) again(); }      // on the page with a field to write in nothing depends on it
}

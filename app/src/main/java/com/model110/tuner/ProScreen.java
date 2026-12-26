package com.model110.tuner;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;
import android.view.accessibility.AccessibilityNodeInfo;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** Pro: strobe, strings and four rows of keys. Built anew when theme, look or language change; other strings only rearrange it. */
final class ProScreen extends Screen {
    private static final int DEVICE_INK = 0xFF263049;

    private final ProTuner tuner;
    private final Names names;
    private final Ground ground;
    private final Meter meter;
    private final Strings strings;
    private final Nut nut;
    private final Foot foot;
    private final Editor editor;
    private final boolean handy;
    private final Key minus, count, plus, down, up, edit, reset, add, octDown, oct, octUp, twelve, preset, chroma, gear, mono, poly, only, a4, first, second, guide, tile;
    private final Fader volume;
    private final List<StringKey> taps = new ArrayList<>();
    private Preset shown;                                      // whose strings are on the screen
    private boolean notes;                                     // the twelve notes are
    private ProPlace place;

    ProScreen(Context tr, ProTuner tuner, Theme theme, Host host, Names names) {
        super(tr, tuner, theme, host, true, tuner.set.pro.look == Settings.Pro.HANDY);
        this.tuner = tuner;
        this.names = names;
        handy = set.pro.look == Settings.Pro.HANDY;
        addView(ground = new Ground(tr, set));
        addView(strings = new Strings(tr, tuner));
        addView(nut = new Nut(tr));
        addView(meter = new Meter(tr, tuner));
        meter.flat = t(R.string.flat); meter.sharp = t(R.string.sharp); meter.good = t(R.string.in_tune); meter.ready = t(R.string.ready); meter.hint = t(R.string.poly_hint);
        meter.paused = t(R.string.muted); meter.pausedHint = t(R.string.muted_hint); meter.target = t(R.string.target); meter.measured = t(R.string.measured); meter.sounds = t(R.string.sounds); meter.low = t(R.string.low_note); meter.lowHint = t(R.string.low_note_hint);
        meter.setOnTouchListener((v, e) -> tapped(e));
        addTop();

        int g = handy ? Key.PLASTIC : Key.ON_SHEET, w = Key.WEAK, m = Key.MAIN;
        minus = add(new Key(tr).look(theme, g, w, 13, 5, 5, 13).bright().icon(Shapes.MINUS, 19).does(t(R.string.remove_string), this::remove));
        count = add(new Key(tr).look(theme, g, w, 5).bright().face(this::countFace).does(null, this::otherEnd));
        plus = add(new Key(tr).look(theme, g, w, 5).bright().icon(Shapes.PLUS, 19).does(t(R.string.add_string), this::addString));
        down = add(new Key(tr).look(theme, g, w, 5).sign(-1).does(t(R.string.semitone_down), () -> step(-1)));
        up = add(new Key(tr).look(theme, g, w, 5).sign(1).does(t(R.string.semitone_up), () -> step(1)));
        edit = add(new Key(tr).look(theme, g, w, 5, 13, 13, 5).bright().words(t(R.string.edit_notes), 13.5f, Pen.MEDIUM).toggles().does(null, this::edit));
        reset = add(new Key(tr).look(theme, g, w, 5, 13, 13, 5).bright().icon(Shapes.RESET, 18).does(t(R.string.put_back_long), this::putBack));
        add = add(new Key(tr).look(theme, g, m, 13, 5, 5, 13).words(t(R.string.add_string_short), 14, Pen.MEDIUM).icon(Shapes.PLUS, 18).does(null, this::addString));
        octDown = add(new Key(tr).look(theme, g, w, 5).bright().icon(Shapes.MINUS, 19).does(t(R.string.octave_down), () -> octave(-1)));
        oct = add(new Key(tr).look(theme, g, w, 5).bright().words("", 14, Pen.MEDIUM));
        oct.does(null, () -> { host.click(false); host.pickInstrument(oct); });
        octUp = add(new Key(tr).look(theme, g, w, 5).bright().icon(Shapes.PLUS, 19).does(t(R.string.octave_up), () -> octave(1)));
        twelve = add(new Key(tr).look(theme, g, w, 5, 13, 13, 5).bright().words(t(R.string.twelve_notes), 14, Pen.MEDIUM).toggles().does(null, () -> { host.click(false); tuner.twelve(!set.pro.twelve); host.changedSettings(); }));

        preset = add(new Key(tr).look(theme, g, m, 13, 5, 5, 13).face(this::presetFace).does(t(R.string.presets), () -> { host.click(false); tuner.done(true); host.openPresets(false); }));
        chroma = add(new Key(tr).look(theme, g, m, 5).face(this::chromaFace).toggles().does(t(R.string.chromatic), this::chromatic));
        gear = add(new Key(tr).look(theme, g, m, 5, 13, 13, 5).icon(Shapes.GEAR, 21.5f).does(t(R.string.settings), () -> settings(0)));

        mono = add(new Key(tr).look(theme, g, w, 13, 5, 5, 13).words(t(R.string.mono), 14, Pen.MEDIUM).radio().does(null, () -> mode(false)));
        poly = add(new Key(tr).look(theme, g, w, 5).words(t(R.string.poly), 14, Pen.MEDIUM).radio().does(null, () -> mode(true)));
        only = add(new Key(tr).look(theme, g, w, 13, 5, 5, 13).face(this::onlyFace));
        only.setClickable(false);
        only.setFocusable(false);
        a4 = add(new Key(tr).look(theme, g, m, 5).face(this::a4Face).does(t(R.string.a4), () -> settings(1)));
        first = add(new Key(tr).look(theme, g, w, 5).words("440", 15, Pen.MEDIUM).radio().does("A4 440 Hz", () -> reference(440)));
        second = add(new Key(tr).look(theme, g, w, 5, 13, 13, 5).words("442", 15, Pen.MEDIUM).radio().does("A4 442 Hz", () -> reference(442)));
        guide = add(new Key(tr).look(theme, g, m, 13, 5, 5, 13).words(t(R.string.guide), 14, Pen.MEDIUM).icon(Shapes.SPEAKER, 18).toggles().does(null, () -> { host.click(true); tuner.setGuide(!tuner.guide); host.changedSettings(); update(); }));
        volume = new Fader(tr, theme, handy, set.volume, v -> { set.volume = v; host.changedSettings(); }, () -> host.click(false));
        volume.look(theme, g, w, 5).bright();
        volume.setContentDescription(t(R.string.volume_all));
        addView(volume);
        tile = add(new Key(tr).look(theme, g, m, 5, 13, 13, 5).stacked().toggles().does(t(R.string.mute), this::mute));
        addView(foot = new Foot(tr));
        editor = new Editor(tr, tuner, theme, host, host::backNeeded);
        addView(editor);
        if (handy) {                                           // one block of keys: only its outer corners are round
            minus.round(13, 5, 5, 5); add.round(13, 5, 5, 5); edit.round(5, 13, 5, 5); reset.round(5, 13, 5, 5); twelve.round(5, 13, 5, 5);
            mono.round(13, 5, 5, 5); only.round(13, 5, 5, 5); second.round(5, 13, 5, 5); guide.round(5, 5, 5, 13); tile.round(5, 5, 13, 5);
        }
        arrange();
        update();
    }

    private String t(int id) { return tr.getString(id); }

    // ---- what the keys do ----

    private void step(int by) {
        int r = tuner.step(by);
        host.click(r == Tuner.STEPPED && (tuner.chromatic() ? tuner.midi == 69 : tuner.shift(tuner.sel) == 0));
        if (r == Tuner.PICK_FIRST) host.say(R.string.say_pick_first);
        else if (r == Tuner.AT_LIMIT) host.say(R.string.say_far);
        else host.changedSettings();
    }

    private void addString() {
        if (!tuner.canAdd()) return;
        host.click(true);
        int num = tuner.add();
        for (int i = 0; i < tuner.preset.strings.length; i++) if (tuner.preset.strings[i].num == num) host.say(tr.getString(R.string.say_added, tr.getString(tuner.base.up ? R.string.key_n : R.string.string_n, num, tuner.nameOf(i).full())));
        host.changedSettings();
    }

    private void remove() {
        if (!tuner.canRemove()) return;
        host.click(true);
        tuner.remove();
        host.changedSettings();
    }

    /** Strings come and go at the other end from now on. */
    private void otherEnd() {
        set.pro.addAtOne = !set.pro.addAtOne;
        host.click(set.pro.addAtOne);
        host.say(set.pro.addAtOne ? R.string.say_at_one : R.string.say_at_last);
        host.changedSettings();
        update();
    }

    private void edit() {
        if (tuner.editing) { host.click(false); tuner.done(true); } else { host.click(true); tuner.edit(); }
        host.backNeeded();
    }

    private void putBack() {
        host.click(true);
        if (tuner.free()) { tuner.done(true); host.openPresets(true); return; }
        host.say(tuner.reset() ? R.string.say_marks_cleared : R.string.say_original);
        host.changedSettings();
    }

    private void octave(int by) { host.click(tuner.octave() + by == 4); tuner.octave(by); host.changedSettings(); }

    private void chromatic() {
        host.click(true);
        tuner.done(true);
        tuner.setChromatic(!tuner.chromatic());
        host.changedSettings();
        host.backNeeded();
    }

    private void settings(int tab) { host.click(false); tuner.done(true); host.openSettings(tab); }

    private void mode(boolean on) { if (tuner.poly == on) return; host.click(false); tuner.done(true); tuner.setPoly(on); host.changedSettings(); host.backNeeded(); }

    private void reference(double hz) { host.click(true); tuner.setA4(hz); host.changedSettings(); }

    private void mute() { if (trouble != 0) { host.click(false); host.askMic(); return; } boolean m = !tuner.muted; host.clunk(m); tuner.setMuted(m); host.changedSettings(); }

    /** On the meter: a lane of the graph picks its string; the advice for low notes leads to the setting. */
    private boolean tapped(MotionEvent e) {
        if (tuner.muted) { if (e.getActionMasked() == MotionEvent.ACTION_UP) mute(); return true; }      // the big pause sign: go on
        int lane = meter.laneAt(e.getX());
        boolean advice = lane < 0 && !tuner.poly && !tuner.heard && !tuner.muted && set.pro.lowNote && !tuner.line() && tuner.targetHz < ProTuner.LOW_NOTE && place != null && e.getY() > meter.getHeight() * .72f;
        if (lane < 0 && !advice) return false;
        if (e.getActionMasked() == MotionEvent.ACTION_UP) { if (advice) settings(3); else { host.click(true); tuner.pick(lane); host.changedSettings(); } }
        return true;
    }

    // ---- what stands on them ----

    private void countFace(Canvas c, Pen p, RectF r, int ink, int quiet) {
        String s = tr.getString(tuner.base.up ? R.string.keys_key : R.string.strings_key, tuner.preset.strings.length);
        float size = 14.5f, w = p.width(s, Pen.MEDIUM, size), room = r.width() - 20, out = tuner.addsLeft() ? -1 : 1;
        if (w > room) { size *= room / w; w = room; }
        float x = r.centerX() - out * 6;                                // one arrow only, to the side where strings come and go
        p.text(c, s, x, r.centerY() + size * .355f, .5f, Pen.MEDIUM, size, ink);
        Path a = new Path();
        a.moveTo(x + out * (w / 2 + 4.5f), r.centerY() - 5.8f);
        a.lineTo(x + out * (w / 2 + 4.5f), r.centerY() + 5.8f);
        a.lineTo(x + out * (w / 2 + 12), r.centerY());
        a.close();
        c.drawPath(a, p.fill(ink));
    }

    private static final Path DOWN = Shapes.path(Shapes.DOWN);

    private void presetFace(Canvas c, Pen p, RectF r, int ink, int quiet) {
        boolean chr = tuner.chromatic(), altered = tuner.altered();
        String a = chr ? t(R.string.presets) : tuner.free() ? t(R.string.free_strings) : names.instrument(tuner.base), b = chr ? t(R.string.choose) : tuner.free() ? tr.getString(R.string.strings_n, tuner.preset.strings.length) : names.tuning(tuner.base);
        if (!chr && a.isEmpty()) a = t(R.string.group_own);
        float x = r.left + 15, end = r.right - 32, small = Math.min(12, r.height() * .27f), big = Math.min(16, r.height() * .36f), y = r.centerY() - (small + big * 1.18f) / 2;
        String more = altered ? "  • " + t(R.string.altered) : "";
        float wm = altered ? p.width(more, Pen.MEDIUM, small) : 0;
        if (altered && p.width(a, Pen.MEDIUM, small) + wm > end - x) { more = "  •"; wm = p.width(more, Pen.MEDIUM, small); }
        a = fit(p, a, small, end - x - wm);
        p.text(c, a, x, y + small * .82f, 0, Pen.MEDIUM, small, quiet);
        if (altered) p.text(c, more, x + p.width(a, Pen.MEDIUM, small), y + small * .82f, 0, Pen.MEDIUM, small, theme.movedText);
        big = shrink(p, b, big, end - x);
        p.text(c, fit(p, b, big, end - x), x, y + small + big * 1.02f, 0, Pen.MEDIUM, big, ink);
        p.icon(c, DOWN, r.right - 28, r.centerY() - 9, 18, 1.4f, Theme.fade(ink, .85));
    }

    /** A little smaller where it does not fit; only then it is cut off. */
    static float shrink(Pen p, String s, float size, float room) { return size * Math.max(.84f, Math.min(1, room / p.width(s, Pen.MEDIUM, size))); }

    static String fit(Pen p, String s, float size, float room) {
        if (p.width(s, Pen.MEDIUM, size) <= room) return s;
        int n = s.length();
        while (n > 1 && p.width(s.substring(0, n) + "…", Pen.MEDIUM, size) > room) n--;
        return s.substring(0, n).trim() + "…";
    }

    private void chromaFace(Canvas c, Pen p, RectF r, int ink, int quiet) {
        boolean on = tuner.chromatic();
        String s = t(R.string.chromatic);
        float size = 14, sw = 26, gap = 7, room = r.width() - 14 - sw - gap, w = p.width(s, Pen.MEDIUM, size);
        if (w > room) { size *= room / w; w = room; }
        float x = r.centerX() - (w + gap + sw) / 2, y = r.centerY();
        p.text(c, s, x, y + size * .355f, 0, Pen.MEDIUM, size, ink);
        x += w + gap;
        c.drawRoundRect(p.box(x, y - 7.8f, x + sw, y + 7.8f), 7.8f, 7.8f, p.fill(on ? theme.on : handy && !theme.light ? 0xFF070B14 : theme.track));
        c.drawCircle(on ? x + sw - 7.8f : x + 7.8f, y, 5.6f, p.fill(on ? theme.onInk : handy ? theme.light ? 0xFFFFFFFF : 0xFF9AA6BD : ink));
    }

    /** Mono only, and why: too many strings to be told apart, or none. */
    private void onlyFace(Canvas c, Pen p, RectF r, int ink, int quiet) {
        String a = t(R.string.mono_only), b = tuner.chromatic() ? t(R.string.chromatic) : count(tuner.preset.strings.length);
        float big = 14 * Math.min(1, (r.width() - 8) / p.width(a, Pen.MEDIUM, 14)), small = Math.min(11.5f, r.height() * .28f), y = r.centerY();
        if (r.height() < 34) { p.text(c, a, r.centerX(), y + big * .355f, .5f, Pen.MEDIUM, big, ink); return; }
        p.text(c, a, r.centerX(), y - 1, .5f, Pen.MEDIUM, big, ink);
        p.text(c, b, r.centerX(), y + small * 1.2f, .5f, Pen.MEDIUM, small, ink);
    }

    private String count(int n) { return tr.getString(tuner.base.up ? R.string.keys_n : R.string.strings_n, n); }

    private void a4Face(Canvas c, Pen p, RectF r, int ink, int quiet) {
        String v = String.format(Locale.ROOT, "%.1f Hz", set.pro.a4);
        float size = 15, a = p.width("A4", Pen.MEDIUM, size), w = p.width(v, Pen.MEDIUM, size), z = Math.min(1, (r.width() - 10) / (a + 6 + w));
        size *= z;
        float x = r.centerX() - (a + 6 + w) * z / 2, y = r.centerY() + size * .355f;
        p.text(c, "A4", x, y, 0, Pen.MEDIUM, size, quiet);
        p.text(c, v, x + (a + 6) * z, y, 0, Pen.MEDIUM, size, ink);
    }

    /** Other strings than before: new places to tap on. */
    private void arrange() {
        shown = tuner.preset;
        notes = tuner.chromatic() && set.pro.twelve;
        for (StringKey k : taps) removeView(k);
        taps.clear();
        int n = notes ? 12 : shown.strings.length, at = indexOfChild(foot);
        for (int i = 0; i < n; i++) { StringKey k = notes ? noteKey(i) : stringKey(i); taps.add(k); addView(k, at + i); }
        requestLayout();
    }

    private StringKey stringKey(int i) {
        return new StringKey(tr, i, () -> tuner.pick(i)) {
            @Override boolean picked() { return tuner.fixed() && !tuner.poly && tuner.sel == i; }
            @Override String name() { int by = tuner.shift(i); return tr.getString(shown.up ? R.string.key_n : R.string.string_n, shown.strings[i].num, tuner.nameOf(i).full()) + (by != 0 ? ", " + Board.signed(by) : "") + (tuner.marked(i) ? ", " + meter.good : ""); }
        };
    }

    private StringKey noteKey(int i) {
        return new StringKey(tr, i, () -> { int m = tuner.note(i); if (m >= 0) tuner.pickNote(m); }) {
            @Override boolean picked() { return tuner.picked() && tuner.midi == tuner.note(i); }
            @Override String name() { return tuner.name((tuner.octave() + 1) * 12 + i).full(); }
        };
    }

    // ---- what they show ----

    @Override void update() {
        if (shown != tuner.preset || notes != (tuner.chromatic() && set.pro.twelve)) arrange();
        boolean chr = tuner.chromatic(), can = tuner.preset.poly;
        minus.dim(!tuner.canRemove()); plus.dim(!tuner.canAdd());
        count.setContentDescription(count(shown.strings.length) + ", " + t(set.pro.addAtOne ? R.string.say_at_one : R.string.say_at_last));
        count.invalidate();
        down.dim(!tuner.canStep()); up.dim(!tuner.canStep());
        edit.on(tuner.editing);
        reset.icon(tuner.free() ? Shapes.SAVE : Shapes.RESET, 18).setContentDescription(t(tuner.free() ? R.string.save_strings : R.string.put_back_long));
        oct.words(tr.getString(R.string.octave_n, tuner.octave()), 14, Pen.MEDIUM).setContentDescription(tr.getString(R.string.octave_n, tuner.octave()));
        octDown.dim(!tuner.canOctave(-1)); octUp.dim(!tuner.canOctave(1));
        twelve.on(set.pro.twelve);
        preset.setContentDescription(t(R.string.presets) + (chr ? "" : ": " + names.instrument(tuner.base) + ", " + names.tuning(tuner.base) + (tuner.altered() ? ", " + t(R.string.altered) : "")));
        preset.invalidate();
        chroma.on(false);
        chroma.checked(chr);
        chroma.invalidate();
        mono.on(!tuner.poly); poly.on(tuner.poly);
        mono.setVisibility(can ? VISIBLE : GONE); poly.setVisibility(can ? VISIBLE : GONE); only.setVisibility(can ? GONE : VISIBLE);
        only.setContentDescription(t(R.string.mono_only) + ", " + (chr ? t(R.string.chromatic) : count(shown.strings.length)));
        only.invalidate();
        a4.setContentDescription(tr.getString(R.string.a4) + " " + String.format(Locale.ROOT, "%.1f Hz", set.pro.a4));
        a4.invalidate();
        first.on(set.pro.a4 == 440); second.on(set.pro.a4 == 442);
        guide.on(tuner.guide);
        volume.set(set.volume);
        String word = t(trouble == NO_LEAVE ? R.string.allow_mic : trouble == NO_START ? R.string.try_again : tuner.muted ? R.string.muted : R.string.tuning);
        tile.on(tuner.muted);
        tile.words(word, 12, Pen.MEDIUM).icon(tuner.muted ? Shapes.FORK_OFF : Shapes.FORK, 19);
        tile.setContentDescription(t(trouble == NO_LEAVE ? R.string.allow_mic : trouble == NO_START ? R.string.try_again : R.string.mute));
        foot.setContentDescription(tile.getContentDescription());
        foot.word = word;
        meter.notice = trouble == 0 ? "" : t(trouble == NO_LEAVE ? R.string.need_mic : R.string.no_input);
        meter.keys = set.pro.key == 0 ? "" : KEYS[set.pro.key];
        for (StringKey k : taps) k.describe();
        if (place != null) slots();
        editor.setVisibility(tuner.editing ? VISIBLE : GONE);
        if (tuner.editing) editor.update();
        lamp();
        strings.invalidate();
        meter.invalidate();
        foot.invalidate();
    }

    static final String[] KEYS = {"C", "B♭", "E♭", "F"};

    @Override void draw() { lamp(); meter.invalidate(); strings.refresh(); tellSoon(); }
    @Override String words() { return meter.words(); }
    @Override View picture() { return meter; }
    @Override boolean covered() { return tuner.editing; }
    @Override void uncover() { tuner.done(true); }

    private int light;
    private boolean lightOut;
    private void lamp() {
        boolean live = tuner.listening && tuner.heard && !tuner.poly && !tuner.muted;
        int side = tuner.inTune ? 0 : tuner.shown < 0 ? -1 : 1, col = !live ? theme.ink : Theme.mix(theme.ink, theme.light ? theme.toneKey(side)[0] : theme.tone(side), side == 0 ? 1 : Math.round(8 * Meter.away(tuner, tuner.shown)) / 8.);
        boolean out = !tuner.listening || tuner.muted;
        tile.lamp(tuner.muted ? theme.onInk : col, out);
        if (col != light || out != lightOut) { light = col; lightOut = out; foot.invalidate(); }
    }

    // ---- where they stand ----

    @Override protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int fw = r - l, fh = b - t;
        if (fw == 0 || fh == 0) return;
        float w = (fw - bars[0] - bars[2]) / dp, h = (fh - bars[1] - bars[3]) / dp, ox = bars[0] / dp, oy = bars[1] / dp;
        ProPlace p = place = ProPlace.of(w, h, oy, set.pro, shown.strings.length, tuner.chromatic(), shown.tines);
        float u = p.u;
        if (handy) icons(p.tier.l, p.barTop, u); else row(p.barLeft, p.barRight, p.barTop, u, p.wide);
        halves(p.tier, basic, pro, 8, u);
        for (int i = 0; i < getChildCount(); i++) if (getChildAt(i) instanceof Key) ((Key) getChildAt(i)).zoom(u);
        ground.layout(0, 0, fw, fh);
        ground.show(theme, p, ox, oy);
        // the meter covers its own part of the window only: that is all that has to be drawn sixty times a second
        float ml = p.wide || handy ? p.view.l - (handy ? 0 : p.wide ? 20 : 0) : -ox, mt = handy ? p.view.t + 3 : p.barTop + 36 * u, mr = handy ? p.view.r : p.wide ? p.panel.l - 2 : w + ox, mb = p.kind == ProPlace.HANG && !p.wide && !handy ? p.strings.t : handy ? p.view.b - 3 : p.wide ? h : p.strings != null ? p.strings.t : p.panel.t;
        at(meter, ml, mt, mr, mb);
        meter.show(theme, p, ox - meter.getLeft() / dp, oy - meter.getTop() / dp);
        if (p.strings == null && !tuner.chromatic() && tuner.picked() && !tuner.editing) post(tuner::letGo);      // no strings on the screen: nothing there to let go of one by hand
        if (p.strings != null) {
            float more = 26 * u;
            at(strings, Math.max(-ox, p.strings.l - more), p.strings.t - (handy ? 4 : 12) * u, Math.min(w + ox, p.strings.r + more), p.strings.b + (p.kind == ProPlace.HANG && !handy ? 0 : 10 * u));
            strings.show(theme, p, ox - strings.getLeft() / dp, oy - strings.getTop() / dp);
            if (p.kind == ProPlace.HANG && !handy) at(nut, p.strings.l, p.strings.t - 8 * u, p.strings.r, p.strings.t + 4 * u); else at(nut, null);
            nut.invalidate();
        } else { at(strings, null); at(nut, null); }
        for (int i = 0; i < taps.size(); i++) at(taps.get(i), p.string(i, taps.size()));
        slots();
        Place.Box e = editorBox();
        editor.shape(u, e.h() - (handy ? 0 : bars[3] / dp) < 172 * u, !handy, handy ? 0 : bars[2] / dp, handy ? 0 : bars[3] / dp);
        at(editor, e);
        if (tuner.editing) editor.update();
        foot.invalidate();
    }

    /** A key may be hit a little above and below its plate, as far as the next row leaves room. */
    private void key(Key k, Place.Box b, float more) {
        if (b == null) { at(k, null); return; }
        k.pad(0, more);
        more *= place.u;
        at(k, b.l, b.t - more, b.r, b.b + more);
    }

    /** The keys that belong to what is on the screen; the others get no place. */
    private void slots() {
        ProPlace p = place;
        boolean chr = tuner.chromatic(), third = tuner.free() || tuner.canReset(), over = tuner.editing;      // over: the pitch editor lies on them
        if (over && !handy) {
            for (Key k : new Key[] {minus, count, plus, down, up, edit, reset, add, octDown, oct, octUp, twelve, preset, chroma, gear, mono, poly, only, a4, first, second, guide, volume, tile}) at(k, null);
            return;
        }
        float a = handy || p.wide ? 2 : 4.5f, b = p.wide ? 2 : 4.5f, c = 2;
        key(minus, chr ? null : p.minus, a); key(count, chr ? null : p.count, a); key(plus, chr ? null : p.plus, a); key(down, chr ? null : p.down, a); key(up, chr ? null : p.up, a);
        key(edit, chr ? null : third ? p.editShort : p.edit, a); key(reset, chr || !third ? null : p.reset, a);
        if (handy) edit.round(5, third ? 5 : 13, 5, 5); else edit.round(5, third ? 5 : 13, third ? 5 : 13, 5);
        key(add, chr ? p.add : null, a); key(octDown, chr ? p.octDown : null, a); key(oct, chr ? p.oct : null, a); key(octUp, chr ? p.octUp : null, a); key(twelve, chr ? p.twelve : null, a);
        key(preset, p.preset, b); key(chroma, p.chroma, b); key(gear, p.gear, b);
        key(mono, over ? null : p.mono, c); key(poly, over ? null : p.poly, c); key(only, over ? null : p.both, c); key(a4, over ? null : p.a4, c); key(first, over ? null : p.first, c); key(second, over ? null : p.second, c);
        key(guide, over ? null : p.guide, c); key(volume, over ? null : p.volume, c); key(tile, over ? null : p.tile, c);
        if (!p.foot || over && !p.wide) at(foot, null);
        else if (p.wide) at(foot, p.footX - p.footR - 4 * p.u, p.footY - p.footR - 4 * p.u, p.grilleR, p.footY + p.footR + 4 * p.u);
        else at(foot, p.footX - 70 * p.u, p.footY - p.footR - 5 * p.u, p.footX + 70 * p.u, p.footY + p.footR + 34 * p.u);
        if (handy) volume.round(5, 5, p.tile == null ? 13 : 5, 5);
        guide.stacked(p.three && !p.foot);
        if (p.three) { if (p.foot) guide.round(5, 13, 13, 5); else guide.round(5); }
        else if (handy) guide.round(5, 5, 5, 13); else guide.round(13, 5, 5, 13);
    }

    /** Over the keys, so that the strings stay in view and can be tapped. */
    private Place.Box editorBox() {
        ProPlace p = place;
        if (!handy) return p.panel.b > getHeight() / dp ? new Place.Box(p.panel.l, p.panel.t, getWidth() / dp - bars[0] / dp - p.panel.l, getHeight() / dp - bars[1] / dp - p.panel.t) : p.panel;
        float l = p.left - 6 * p.u, w = p.right - p.left + 12 * p.u, end = p.bodyB - 6 * p.u, t = p.row[2] - 8 * p.u;
        if (end - t < 104 * p.u) t = end - 104 * p.u;
        return new Place.Box(l, t, w, end - t);
    }

    @Override boolean wide() { return place != null && place.wide; }

    /** The nut lies on the strings. */
    private final class Nut extends View {
        private final Pen pen = new Pen();
        Nut(Context c) { super(c); setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas c) {
            if (place == null) return;
            c.scale(dp, dp);
            c.translate((bars[0] - getLeft()) / dp, (bars[1] - getTop()) / dp);
            Ground.nut(c, pen, place);
        }
    }

    /** The foot switch of the device, with its lamp. */
    private final class Foot extends View {
        private final Pen pen = new Pen();
        private final Path fork = Shapes.path(Shapes.FORK), off = Shapes.path(Shapes.FORK_OFF);
        String word = "";

        Foot(Context c) {
            super(c);
            setFocusable(true);
            setDefaultFocusHighlightEnabled(false);
            setOnClickListener(v -> mute());
        }

        @Override protected void drawableStateChanged() { super.drawableStateChanged(); invalidate(); }

        @Override protected void onDraw(Canvas c) {
            if (place == null || !place.foot) return;
            c.scale(dp, dp);
            c.translate((bars[0] - getLeft()) / dp, (bars[1] - getTop()) / dp);
            float x = place.footX, y = place.footY, r = place.footR, z = r / 33.5f, u = place.u;
            boolean l = theme.light;
            c.drawCircle(x, y + 1, r + .5f, pen.fill(l ? 0x8CFFFFFF : 0x1AC9D6F2));
            disc(c, x, y, r, l ? new int[] {0xFF66625B, 0xFF8F8A80} : new int[] {0xFF060A13, 0xFF111A2C});
            float in = isPressed() ? .96f : 1;
            disc(c, x, y, 29 * z * in, l ? new int[] {0xFFFFFFFF, 0xFFC7C4BD, 0xFF7B776F} : new int[] {0xFFFFFFFF, 0xFFA9AFBC, 0xFF5C6478});
            disc(c, x, y, 27 * z * in, l ? new int[] {0xFFBBB8B1, 0xFFF6F5F1} : new int[] {0xFFA3A8B3, 0xFFEFECE4});
            if (isFocused()) c.drawCircle(x, y, r + 1.5f, pen.line(theme.ink, 1.6f));
            float s = 26 * z;
            pen.icon(c, tuner.muted ? off : fork, x - s / 2, y - s / 2, s, 1.75f * z, l ? 0xD9363430 : Theme.fade(DEVICE_INK, .9));
            float size = 13.5f * u, w = pen.width(word, Pen.MEDIUM, size), lx, ly;
            if (place.wide) { ly = y; float room = 84 * u - 16 * u; if (w > room) { size *= room / w; w = room; } lx = place.grilleR - w - 12 * u; }
            else { ly = y + r + 17 * u; lx = x - w / 2 - 5 * u; }
            boolean out = lightOut && !tuner.muted;
            int col = tuner.muted ? theme.faint : light;
            if (out || tuner.muted) pen.ring(c, lx, ly, 3.2f * u, Theme.fade(theme.ink, .55), 1.3f);
            else { c.drawCircle(lx, ly, 6.5f * u, pen.fill(Theme.fade(col, .18))); c.drawCircle(lx, ly, 3.2f * u, pen.fill(col)); }
            pen.text(c, word, lx + 11 * u, ly + size * .355f, 0, Pen.MEDIUM, size, theme.ink);
        }

        private void disc(Canvas c, float x, float y, float r, int[] col) {
            Paint p = pen.fill(0xFF000000);
            p.setShader(Pen.down(y - r, y + r, col));
            c.drawCircle(x, y, r, p);
            p.setShader(null);
        }

        @Override public void onInitializeAccessibilityNodeInfo(AccessibilityNodeInfo n) { super.onInitializeAccessibilityNodeInfo(n); n.setClassName("android.widget.ToggleButton"); n.setCheckable(true); n.setChecked(tuner.muted); }
    }
}

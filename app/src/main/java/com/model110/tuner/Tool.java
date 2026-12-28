package com.model110.tuner;

/** Which drawing shows an instrument, and how it is scaled around the middle of its floor so that all heads are equally tall. */
final class Tool {
    final String art;
    final float scale, clampX, low, middle;                                     // clampX: where the clip sits on the head; low: where its lowest key ends, once scaled; middle: of what one sees
    final boolean kalimba, board;                                               // board: the keyboard, with a coordinate system of its own

    private Tool(String art, float scale, float clampX, float low, float middle) { this.art = art; this.scale = scale; this.clampX = clampX; this.low = low; this.middle = middle; kalimba = art.startsWith("kalimba"); board = art.startsWith("keyboard"); }

    static Tool of(Preset p, int look, boolean light) {
        boolean clip = look != Settings.SMART;
        switch (p.id) {
            case Preset.GUITAR: return new Tool(clip ? "guitar_clip" : "guitar", 1, 206, clip ? 702 : 688, 206);
            case Preset.ELECTRIC: return new Tool("electric", clip ? .885f : 1, 258, clip ? 708 : 689, 202);
            case Preset.BASS: return new Tool("bass", clip ? 1 : 1.09f, 224.27f, clip ? 697 : 682, 188);
            case Preset.UKULELE: return new Tool("uke", clip ? 1 : 1.093f, 206, clip ? 678 : 661, 206);
            case Preset.KALIMBA: return new Tool(light ? "kalimba_light" : "kalimba_dark", 1, 206, 699, 206);      // one shape, two woods
            default: return new Tool(light ? "keyboard_light" : "keyboard_dark", 0, 0, 0, 206);
        }
    }
}

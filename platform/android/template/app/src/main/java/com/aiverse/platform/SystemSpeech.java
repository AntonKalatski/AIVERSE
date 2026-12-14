// The screen reader's system voice on Android (engine/platform/SystemSpeech.h, VOCE S5c): android.speech.tts with the
// engine and rate the player chose in the system settings. Initialisation is asynchronous: lines spoken before the
// engine is ready wait in a short queue. All methods are safe from the native game thread.
package com.aiverse.platform;

import android.content.Context;
import android.speech.tts.TextToSpeech;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

final class SystemSpeech {
    private static TextToSpeech tts;
    private static int state;   // 0 not started, 1 starting, 2 ready, 3 failed
    private static final List<String[]> pending = new ArrayList<>();
    private static int ids;

    private SystemSpeech() {}

    private static void start(Context context) {
        if (state != 0) return;
        state = 1;
        tts = new TextToSpeech(context.getApplicationContext(), status -> {
            synchronized (SystemSpeech.class) {
                state = status == TextToSpeech.SUCCESS ? 2 : 3;
                if (state == 2) for (String[] p : pending) say(p[0], p[1], "1".equals(p[2]));
                pending.clear();
            }
        });
    }

    private static void say(String text, String lang, boolean interrupt) {
        if (lang != null && !lang.isEmpty()) {
            Locale l = Locale.forLanguageTag(lang);
            if (tts.isLanguageAvailable(l) >= TextToSpeech.LANG_AVAILABLE) tts.setLanguage(l);
        }
        tts.speak(text, interrupt ? TextToSpeech.QUEUE_FLUSH : TextToSpeech.QUEUE_ADD, null, "aiverse-" + (++ids));
    }

    static synchronized boolean available(Context context) {
        start(context);
        return state != 3;
    }

    static synchronized boolean speak(Context context, String text, String lang, boolean interrupt) {
        start(context);
        if (state == 3 || text == null || text.isEmpty()) return false;
        if (state == 2) { say(text, lang, interrupt); return true; }
        if (interrupt) pending.clear();
        if (pending.size() < 16) pending.add(new String[] {text, lang, interrupt ? "1" : "0"});
        return true;
    }

    static synchronized void stop() {
        pending.clear();
        if (state == 2) tts.stop();
    }

    static synchronized void shutdown() {
        if (tts != null) tts.shutdown();
        tts = null;
        state = 0;
        pending.clear();
    }
}

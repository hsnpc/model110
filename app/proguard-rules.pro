# Preserve WebView @JavascriptInterface methods on MainActivity$AndroidBridge
-keepattributes JavascriptInterface
-keepattributes *Annotation*
-keepclassmembers class com.model110.tuner.MainActivity$AndroidBridge {
    @android.webkit.JavascriptInterface <methods>;
}
-keepclasseswithmembernames class * {
    native <methods>;
}

-keepclasseswithmembernames,includedescriptorclasses class cat.lux.** {
    native <methods>;
}
-keep class cat.lux.core.Lux {
    public static int apiVersion();
}
-keep class cat.lux.core.LuxNative {
    native <methods>;
}
-keep class cat.lux.core.LuxUiNative {
    native <methods>;
}
-keep class cat.lux.core.LuxThemeNative {
    native <methods>;
}
-keep class cat.lux.core.LuxDiagnosticsAdapter {
    void log(int, int, byte[], byte[][]);
    void trace(int, int, byte[], long);
}
-keep class cat.lux.core.LuxAdTimeMappingAdapter {
    boolean hasMapping();
    double contentTime(double);
    double streamTime(double);
    byte[] previousBreak(double, double[]);
}
-keep class cat.lux.core.LuxHttpTransportAdapter {
    void start(long, int, int, int, byte[], byte[][], byte[], long, long, int, int, long);
    void cancel(long);
    void pause(long);
    void resume(long);
}
-keep class cat.lux.core.LuxException {
    <init>(int);
}
-keep class cat.lux.port.LuxCapabilityProbe { *; }
-keep class cat.lux.port.LuxCaptionProbe { *; }
-keep class cat.lux.port.LuxAudioCodec { *; }
-keep class cat.lux.port.LuxAudioTrack { *; }
-keep class cat.lux.port.LuxVideoCodec { *; }
-keep class cat.lux.port.LuxPlaceholderSurface { *; }
-keep class cat.lux.port.LuxVsync { *; }
-keep class cat.lux.port.LuxFrameRate { *; }
-keep class cat.lux.port.LuxRuntime { *; }
-keep class cat.lux.penumbra.net.** { *; }

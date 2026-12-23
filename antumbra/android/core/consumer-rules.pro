-keepclasseswithmembernames,includedescriptorclasses class cat.lux.** {
    native <methods>;
}
-keep class cat.lux.core.Lux {
    public static int apiVersion();
}
-keep class cat.lux.port.LuxCapabilityProbe { *; }
-keep class cat.lux.port.LuxCaptionProbe { *; }

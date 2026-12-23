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
-keep class cat.lux.core.LuxException {
    <init>(int);
}

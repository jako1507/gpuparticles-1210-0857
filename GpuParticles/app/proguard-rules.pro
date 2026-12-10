# JNI metod nomlari o'zgarmasligi shart.
-keepclasseswithmembernames class * {
    native <methods>;
}
-keep class uz.dev.gpuparticles.NativeEngine { *; }
-keep class uz.dev.gpuparticles.EngineSurfaceView { *; }

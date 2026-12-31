package io.github.libxposed.api;
// Compile-only stub matching libxposed API 102 signatures; NOT packaged in APK.
public interface XposedModuleInterface {
    interface ModuleLoadedParam {
        boolean isSystemServer();
        String getProcessName();
    }
    default void onModuleLoaded(ModuleLoadedParam param) {}
}

package com.miemie.iosanim;

import android.util.Log;
import io.github.libxposed.api.XposedModule;

// Java entry (META-INF/xposed/java_init.list). Native tilt runs via
// native_init.list; this entry only proves module loading in-process.
public class ModuleEntry extends XposedModule {
    public ModuleEntry() {}

    @Override
    public void onModuleLoaded(ModuleLoadedParam param) {
        Log.i("MiemieTilt", "java entry loaded process=" + param.getProcessName()
                + " systemServer=" + param.isSystemServer());
    }
}

// SPDX-License-Identifier: AGPL-3.0-or-later
// HyperMiemie v1.0（咩咩倾斜动画） 设置页（主题浅色/深色/跟随系统 + 液态玻璃效果；精简二改自 ColdP/HyperChanger，仅开合倾斜）
// 原项目: HyperChanger https://github.com/ColdP/HyperChanger (AGPL-3.0-or-later)
// 液态玻璃仅参考 GitHub 项目思路 (backdrop blur / rim highlight / 内描边)，未复制其代码
package com.miemie.iosanim;

import android.app.Activity;
import android.content.SharedPreferences;
import android.content.res.Configuration;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.util.DisplayMetrics;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

public class MainActivity extends Activity {
    private SharedPreferences prefs;
    private TextView angleLabel;
    private TextView statusLabel;
    private int selectedStyle;
    private final java.util.List<TextView> styleRows = new java.util.ArrayList<>();
    private static final String[] STYLE_NAMES = {
        "Depth 倾斜", "iOS27 柔和", "HyperOS 系统弹簧", "经典精灵（近似）", "iOS26 胶囊（近似）"};
    private static final String[] STYLE_DESCS = {
        "倾斜片效果，当前默认参数",
        "更柔和、包络更长、透视更平",
        "接近系统原生，仅微倾斜",
        "早期强方向倾斜近似精灵，非真形变",
        "晚起平滑扁平近似胶囊，非真形变"};
    // v1.0 theme: 0=follow system, 1=light, 2=dark (persisted).
    private int themeMode;
    private boolean dark;
    private int INK, BODY, MUTED, BLUE, VIOLET, CARD, SOFT, LINE;
    private int BG1, BG2, BG3, SECONDARY_BG, SECONDARY_FG, TRACK_OFF, SELECTED_BG;

    private void resolvePalette() {
        themeMode = prefs.getInt("theme_mode", 0);
        boolean systemDark = (getResources().getConfiguration().uiMode
                & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        dark = themeMode == 2 || (themeMode == 0 && systemDark);
        if (dark) {
            // 大肥鱼 dark scheme: bg #121212, card #1E1E1E, primary text
            // #E8EAED, secondary #9AA0A6, accent #4DD0E1 (cyan).
            INK = Color.rgb(232, 234, 237);
            BODY = Color.rgb(232, 234, 237);
            MUTED = Color.rgb(154, 160, 166);
            BLUE = Color.rgb(77, 208, 225);
            VIOLET = Color.rgb(41, 182, 246);
            CARD = Color.rgb(30, 30, 30);
            SOFT = Color.rgb(42, 42, 42);
            LINE = Color.rgb(51, 51, 51);
            BG1 = Color.rgb(10, 22, 34);
            BG2 = Color.rgb(24, 18, 44);
            BG3 = Color.rgb(18, 18, 18);
            SECONDARY_BG = Color.rgb(23, 58, 64);
            SECONDARY_FG = Color.rgb(77, 208, 225);
            TRACK_OFF = Color.rgb(95, 99, 104);
            SELECTED_BG = Color.rgb(23, 58, 64);
        } else {
            INK = Color.rgb(10, 25, 49);
            BODY = Color.rgb(28, 43, 51);
            MUTED = Color.rgb(101, 103, 107);
            BLUE = Color.rgb(0, 100, 224);
            VIOLET = Color.rgb(124, 77, 255);
            CARD = Color.WHITE;
            SOFT = Color.rgb(240, 242, 245);
            LINE = Color.rgb(228, 230, 235);
            BG1 = Color.rgb(205, 226, 255);
            BG2 = Color.rgb(232, 220, 255);
            BG3 = Color.rgb(255, 214, 230);
            SECONDARY_BG = Color.rgb(231, 240, 254);
            SECONDARY_FG = BLUE;
            TRACK_OFF = Color.rgb(204, 208, 213);
            SELECTED_BG = Color.rgb(231, 240, 254);
        }
    }

    private int dp(int v) { return Math.round(v * getResources().getDisplayMetrics().density); }

    private GradientDrawable rounded(int color, float radiusDp) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp((int) radiusDp));
        return d;
    }

    private GradientDrawable gradient(float radiusDp, int... colors) {
        GradientDrawable d = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR, colors);
        d.setCornerRadius(dp((int) radiusDp));
        return d;
    }

    // Liquid-glass material (lightweight, no dependency): translucent tint
    // over the colorful gradient backdrop + top specular highlight band +
    // bright inner rim stroke, after GitHub liquid-glass projects' backdrop
    // blur / rim-lighting approach. Honest limit: no real backdrop sampling
    // or refraction; translucency over gradient approximates frosted glass.
    private LayerDrawable glass(float radiusDp, int tintAlpha) {
        int tint = Color.argb(tintAlpha, Color.red(CARD), Color.green(CARD), Color.blue(CARD));
        GradientDrawable base = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[]{tint, Color.argb(Math.max(0, tintAlpha - 55),
                        Color.red(CARD), Color.green(CARD), Color.blue(CARD))});
        base.setCornerRadius(dp((int) radiusDp));
        base.setStroke(Math.max(1, dp(1)),
                dark ? Color.argb(90, 255, 255, 255) : Color.argb(170, 255, 255, 255));
        GradientDrawable sheen = new GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                new int[]{dark ? Color.argb(46, 255, 255, 255) : Color.argb(120, 255, 255, 255),
                          Color.argb(0, 255, 255, 255)});
        sheen.setCornerRadius(dp((int) radiusDp));
        LayerDrawable layers = new LayerDrawable(new android.graphics.drawable.Drawable[]{base, sheen});
        layers.setLayerInset(1, dp(1), dp(1), dp(1), dp(28));
        return layers;
    }

    private LinearLayout card() {
        LinearLayout c = new LinearLayout(this);
        c.setOrientation(LinearLayout.VERTICAL);
        c.setPadding(dp(22), dp(20), dp(22), dp(20));
        c.setBackground(glass(28, dark ? 205 : 185));
        c.setElevation(dp(3));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dp(7), 0, dp(7));
        c.setLayoutParams(lp);
        return c;
    }

    private TextView text(String s, int sp, int color) {
        TextView t = new TextView(this);
        t.setText(s); t.setTextSize(sp); t.setTextColor(color);
        t.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
        t.setLineSpacing(dp(2), 1.18f);
        t.setIncludeFontPadding(false);
        return t;
    }

    private TextView sectionLabel(String s) {
        TextView t = text(s, 12, BLUE);
        t.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        t.setLetterSpacing(0.08f);
        t.setPadding(0, 0, 0, dp(14));
        return t;
    }

    private View divider() {
        View v = new View(this);
        v.setBackgroundColor(LINE);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, Math.max(1, dp(1) / 2));
        lp.setMargins(0, dp(18), 0, dp(18));
        v.setLayoutParams(lp);
        return v;
    }

    private Button actionButton(String label, int kind) {
        Button b = new Button(this);
        b.setText(label);
        b.setTextSize(16);
        b.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        b.setAllCaps(false);
        b.setStateListAnimator(null);
        b.setElevation(0);
        b.setPadding(dp(18), dp(13), dp(18), dp(13));
        if (kind == 0) {          // primary: Meta blue -> violet gradient
            b.setTextColor(dark ? Color.rgb(18, 18, 18) : Color.WHITE);
            b.setBackground(gradient(16, BLUE, VIOLET));
        } else if (kind == 1) {   // secondary: soft blue tint
            b.setTextColor(SECONDARY_FG);
            b.setBackground(rounded(SECONDARY_BG, 16));
        } else {                  // tertiary: white with hairline
            GradientDrawable d = rounded(CARD, 16);
            d.setStroke(Math.max(1, dp(1)), LINE);
            b.setTextColor(BODY);
            b.setBackground(d);
        }
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, dp(5), 0, dp(5));
        b.setLayoutParams(lp);
        return b;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = getSharedPreferences("tilt", MODE_PRIVATE);
        resolvePalette();
        getWindow().setStatusBarColor(BG1);
        getWindow().setNavigationBarColor(BG3);
        getWindow().getDecorView().setSystemUiVisibility(dark ? 0
                : View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR
                        | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackground(gradient(0, BG1, BG2, BG3));
        scroll.setFillViewport(true);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(20), dp(30), dp(20), dp(30));
        scroll.addView(root);

        // Header: gradient mark + clear type hierarchy, generous whitespace.
        TextView mark = text("🐑", 26, Color.WHITE);
        mark.setGravity(Gravity.CENTER);
        mark.setBackground(gradient(18, BLUE, VIOLET, Color.rgb(240, 80, 160)));
        LinearLayout.LayoutParams markLp = new LinearLayout.LayoutParams(dp(56), dp(56));
        markLp.setMargins(0, 0, 0, dp(18));
        mark.setLayoutParams(markLp);
        root.addView(mark);

        TextView title = text("HyperMiemie", 30, INK);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        title.setLetterSpacing(-0.01f);
        root.addView(title);
        TextView sub = text("开合倾斜 · v1.0\n仅倾斜层，保留系统原生弹簧与圆角；风格为参数近似。", 14, MUTED);
        sub.setPadding(0, dp(8), 0, dp(14));
        root.addView(sub);

        LinearLayout mainCard = card();
        root.addView(mainCard);
        mainCard.addView(sectionLabel("动画"));

        LinearLayout switchRow = new LinearLayout(this);
        switchRow.setOrientation(LinearLayout.HORIZONTAL);
        switchRow.setGravity(Gravity.CENTER_VERTICAL);
        LinearLayout switchTexts = new LinearLayout(this);
        switchTexts.setOrientation(LinearLayout.VERTICAL);
        TextView switchTitle = text("开合倾斜动画", 17, BODY);
        switchTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        switchTexts.addView(switchTitle);
        TextView switchDesc = text("打开和关闭应用时叠加透视倾斜", 13, MUTED);
        switchDesc.setPadding(0, dp(4), dp(12), 0);
        switchTexts.addView(switchDesc);
        switchRow.addView(switchTexts, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        Switch enable = new Switch(this);
        enable.setChecked(prefs.getBoolean("enabled", true));
        enable.setThumbTintList(ColorStateList.valueOf(Color.WHITE));
        enable.setTrackTintList(new ColorStateList(
                new int[][]{{android.R.attr.state_checked}, {}},
                new int[]{BLUE, TRACK_OFF}));
        switchRow.addView(enable);
        mainCard.addView(switchRow);

        mainCard.addView(divider());
        TextView styleTitle = text("动画风格", 17, BODY);
        styleTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        mainCard.addView(styleTitle);
        TextView styleNote = text("本模块只有 Surface 倾斜层，精灵/胶囊为参数近似，非真形变。", 12, MUTED);
        styleNote.setPadding(0, dp(4), 0, dp(10));
        mainCard.addView(styleNote);
        selectedStyle = prefs.getInt("style", 0);
        for (int i = 0; i < STYLE_NAMES.length; i++) {
            final int idx = i;
            TextView row = text("", 15, BODY);
            row.setPadding(dp(16), dp(12), dp(16), dp(12));
            row.setOnClickListener(v -> { selectedStyle = idx; refreshStyleRows(); });
            LinearLayout.LayoutParams rlp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            rlp.setMargins(0, dp(4), 0, dp(4));
            row.setLayoutParams(rlp);
            styleRows.add(row);
            mainCard.addView(row);
        }
        refreshStyleRows();

        mainCard.addView(divider());

        LinearLayout angleRow = new LinearLayout(this);
        angleRow.setOrientation(LinearLayout.HORIZONTAL);
        angleRow.setGravity(Gravity.CENTER_VERTICAL);
        TextView angleTitle = text("倾斜角度", 17, BODY);
        angleTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        angleRow.addView(angleTitle, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        angleLabel = text("", 17, BLUE);
        angleLabel.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        angleRow.addView(angleLabel);
        mainCard.addView(angleRow);

        SeekBar angle = new SeekBar(this);
        angle.setMax(150);
        angle.setProgress(prefs.getInt("angle_x10", 80));
        angle.setProgressTintList(ColorStateList.valueOf(BLUE));
        angle.setThumbTintList(ColorStateList.valueOf(BLUE));
        angle.setProgressBackgroundTintList(ColorStateList.valueOf(LINE));
        angle.setPadding(dp(2), dp(14), dp(2), dp(6));
        mainCard.addView(angle, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        LinearLayout scaleRow = new LinearLayout(this);
        scaleRow.setOrientation(LinearLayout.HORIZONTAL);
        TextView scaleMin = text("0°", 12, MUTED);
        scaleRow.addView(scaleMin, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        scaleRow.addView(text("推荐 6.5°–8°", 12, MUTED));
        TextView scaleMax = text("15°", 12, MUTED);
        scaleMax.setGravity(Gravity.END);
        scaleRow.addView(scaleMax, new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        mainCard.addView(scaleRow);
        updateAngleLabel(angle.getProgress());
        angle.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar s, int p, boolean u) { updateAngleLabel(p); }
            public void onStartTrackingTouch(SeekBar s) {}
            public void onStopTrackingTouch(SeekBar s) {}
        });

        mainCard.addView(divider());

        Button restart = actionButton("应用并重启桌面", 0);
        restart.setOnClickListener(v -> {
            prefs.edit().putBoolean("enabled", enable.isChecked())
                    .putInt("angle_x10", angle.getProgress()).putInt("style", selectedStyle).apply();
            applyConfig(enable.isChecked(), angle.getProgress(), selectedStyle, true);
        });
        mainCard.addView(restart);

        Button apply = actionButton("仅应用配置", 1);
        apply.setOnClickListener(v -> {
            prefs.edit().putBoolean("enabled", enable.isChecked())
                    .putInt("angle_x10", angle.getProgress()).putInt("style", selectedStyle).apply();
            applyConfig(enable.isChecked(), angle.getProgress(), selectedStyle, false);
        });
        mainCard.addView(apply);

        Button check = actionButton("检查状态", 2);
        check.setOnClickListener(v -> checkStatus());
        mainCard.addView(check);

        LinearLayout statusCard = card();
        root.addView(statusCard);
        statusCard.addView(sectionLabel("状态与诊断"));
        statusLabel = text("首次使用：LSPosed 启用本模块，作用域勾「系统框架 system」+「系统桌面」，重启手机一次，再点「应用并重启桌面」。之后改角度只需重启桌面。", 13, BODY);
        statusLabel.setTypeface(Typeface.MONOSPACE);
        statusLabel.setTextIsSelectable(true);
        statusLabel.setBackground(rounded(SOFT, 16));
        statusLabel.setPadding(dp(16), dp(14), dp(16), dp(14));
        statusCard.addView(statusLabel);

        LinearLayout themeCard = card();
        root.addView(themeCard);
        themeCard.addView(sectionLabel("外观"));
        TextView themeTitle = text("主题", 17, BODY);
        themeTitle.setTypeface(Typeface.create("sans-serif-medium", Typeface.BOLD));
        themeCard.addView(themeTitle);
        String[] themeNames = {"跟随系统", "浅色", "深色"};
        LinearLayout themeRow = new LinearLayout(this);
        themeRow.setOrientation(LinearLayout.HORIZONTAL);
        themeRow.setPadding(0, dp(12), 0, 0);
        for (int i = 0; i < themeNames.length; i++) {
            final int mode = i;
            TextView opt = text(themeNames[i], 15, mode == themeMode ? BLUE : BODY);
            opt.setGravity(Gravity.CENTER);
            opt.setPadding(dp(8), dp(11), dp(8), dp(11));
            GradientDrawable d = rounded(mode == themeMode ? SELECTED_BG : SOFT, 999);
            if (mode == themeMode) d.setStroke(Math.max(1, dp(1)), BLUE);
            opt.setBackground(d);
            LinearLayout.LayoutParams olp = new LinearLayout.LayoutParams(
                    0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            olp.setMargins(dp(4), 0, dp(4), 0);
            opt.setLayoutParams(olp);
            opt.setOnClickListener(v -> {
                if (mode != themeMode) {
                    prefs.edit().putInt("theme_mode", mode).apply();
                    recreate();
                }
            });
            themeRow.addView(opt);
        }
        themeCard.addView(themeRow);
        TextView glassNote = text("液态玻璃：半透明毛玻璃卡片 + 高光渐变 + 内描边（参考 GitHub 液态玻璃项目思路，轻量自绘，无真实折射采样）。", 12, MUTED);
        glassNote.setPadding(0, dp(12), 0, 0);
        themeCard.addView(glassNote);

        LinearLayout aboutCard = card();
        root.addView(aboutCard);
        aboutCard.addView(sectionLabel("关于"));
        TextView about = text("原项目：HyperChanger（ColdP）\n本应用为其精简二改，仅保留开合倾斜功能，遵循 AGPL-3.0-or-later 并附完整源码。", 14, BODY);
        aboutCard.addView(about);
        TextView link = text("https://github.com/ColdP/HyperChanger", 14, BLUE);
        link.setPadding(0, dp(10), 0, 0);
        link.setOnClickListener(v -> {
            try { startActivity(new Intent(Intent.ACTION_VIEW,
                    Uri.parse("https://github.com/ColdP/HyperChanger"))); }
            catch (Exception ignored) {}
        });
        aboutCard.addView(link);

        TextView footer = text("咩咩牌 · 精简二改自 ColdP/HyperChanger（AGPL-3.0）\nhttps://github.com/ColdP/HyperChanger", 12, MUTED);
        footer.setGravity(Gravity.CENTER);
        footer.setPadding(0, dp(16), 0, 0);
        root.addView(footer);

        setContentView(scroll);
    }

    private void refreshStyleRows() {
        for (int i = 0; i < styleRows.size(); i++) {
            TextView row = styleRows.get(i);
            boolean sel = i == selectedStyle;
            row.setText((sel ? "● " : "○ ") + STYLE_NAMES[i] + "\n    " + STYLE_DESCS[i]);
            row.setTextColor(sel ? BLUE : BODY);
            GradientDrawable d = rounded(sel ? SELECTED_BG : SOFT, 16);
            if (sel) d.setStroke(Math.max(1, dp(1)), BLUE);
            row.setBackground(d);
        }
    }

    private void updateAngleLabel(int x10) {
        angleLabel.setText("" + (x10 / 10.0) + "°");
    }

    // v0.5.0 fix vs v0.4.0 (diagnosed against upstream HomeLauncherNativeTransport):
    // 1) su -M: global mount namespace. Plain su stays in this app's isolated
    //    namespace where /data/user/0/com.miui.home is hidden/invisible to launcher.
    // 2) chcon with launcher's own SELinux context (incl. app categories);
    //    restorecon strips categories -> launcher cannot read the config.
    // 3) set -e + read-back verify; v0.4.0 masked every failure behind exit 0.
    // 4) Also publish hyperchanger-safety=0 so a stale safety flag cannot
    //    silently disable native features.
    private String runSuM(String script) throws Exception {
        Process p = new ProcessBuilder("su", "-M", "-c", script)
                .redirectErrorStream(true).start();
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        try (java.io.InputStream in = p.getInputStream()) {
            byte[] buf = new byte[4096]; int n;
            while ((n = in.read(buf)) > 0) out.write(buf, 0, n);
        }
        int code = p.waitFor();
        String text = out.toString("UTF-8").trim();
        if (code != 0) throw new Exception("exit=" + code + " " + text);
        return text;
    }

    private void applyConfig(boolean enabled, int angleX10, int style, boolean restartLauncher) {
        DisplayMetrics dm = getResources().getDisplayMetrics();
        int dispW = Math.min(dm.widthPixels, dm.heightPixels);
        int dispH = Math.max(dm.widthPixels, dm.heightPixels);
        // v0.5.5: native corner spring, sys_flag=1, corner=100, velocity=100: sys_flag=1 (useSystemSpring), corner=100, velocity=100
        // v0.6.0: trailing style field (native defaults Depth if absent)
        String payload = "v2 1 1 820 260 " + angleX10 + " 78 100 460 100 "
                + dispW + " " + dispH + " " + style;
        String script =
            "set -e\n"
            + "test \"$(id -u)\" = 0\n"
            + "launcher_data=/data/user/0/com.miui.home\n"
            + "test -d \"$launcher_data\"\n"
            + "launcher_owner=$(stat -c '%u:%g' \"$launcher_data\")\n"
            + "launcher_context=$(ls -Zd \"$launcher_data\"); launcher_context=${launcher_context%% *}\n"
            + "case \"$launcher_context\" in *:*:*:*) ;; *) echo 'missing SELinux context' >&2; exit 1;; esac\n"
            + "launcher_files=\"$launcher_data/files\"\n"
            + "mkdir -p \"$launcher_files\"\n"
            + "publish() { staged=$(mktemp \"$launcher_files/$1.XXXXXX\"); "
            + "printf '%s' \"$2\" > \"$staged\"; chown \"$launcher_owner\" \"$staged\"; "
            + "chmod 600 \"$staged\"; chcon \"$launcher_context\" \"$staged\"; "
            + "mv -f \"$staged\" \"$launcher_files/$1\"; }\n"
            + "publish hyperchanger-safety '0'\n"
            // v0.5.0: clear stale status (e.g. old upstream file) so check
            // can only show a status written by the new launcher process.
            + "rm -f \"$launcher_files/hyperchanger-launch-status\"\n"
            + "echo 'stale status cleared'\n"
            + (enabled
                ? "publish hyperchanger-launch-tilt '" + payload + "'\n"
                  + "echo \"config=$(cat $launcher_files/hyperchanger-launch-tilt)\"\n"
                  + "ls -lZ \"$launcher_files/hyperchanger-launch-tilt\"\n"
                : "rm -f \"$launcher_files/hyperchanger-launch-tilt\"\n"
                  + "echo 'config removed'\n")
            + (restartLauncher
                ? "echo \"launcher pid before=$(pidof com.miui.home || true)\"\n"
                  + "am force-stop --user current com.miui.home\n"
                  + "sleep 1\n"
                  + "echo \"launcher pid after=$(pidof com.miui.home || echo 'not running yet, press Home')\"\n"
                : "");
        new Thread(() -> {
            String result;
            try {
                result = "已应用并读回验证：\n" + runSuM(script);
            } catch (Exception e) {
                result = "失败：" + e.getMessage()
                        + "（需在 KernelSU 给本应用 root；su -M 需 KernelSU/Magisk 支持）";
            }
            String msg = result;
            runOnUiThread(() -> {
                statusLabel.setText(msg);
                Toast.makeText(this, msg.length() > 80 ? msg.substring(0, 80) : msg,
                        Toast.LENGTH_LONG).show();
            });
        }).start();
    }

    private void checkStatus() {
        String script =
            "echo \"now=$(date '+%Y-%m-%d %H:%M:%S')\"\n"
            + "echo \"launcher pid=$(pidof com.miui.home || echo none)\"\n"
            + "ls -lZ /data/user/0/com.miui.home/files/hyperchanger-launch-tilt "
            + "/data/user/0/com.miui.home/files/hyperchanger-launch-status "
            + "/data/user/0/com.miui.home/files/hyperchanger-safety 2>&1 || true\n"
            + "echo \"config=$(cat /data/user/0/com.miui.home/files/hyperchanger-launch-tilt 2>/dev/null || echo MISSING)\"\n"
            + "echo \"status=$(cat /data/user/0/com.miui.home/files/hyperchanger-launch-status 2>/dev/null || echo MISSING)\"\n"
            + "echo \"safety=$(cat /data/user/0/com.miui.home/files/hyperchanger-safety 2>/dev/null || echo MISSING)\"\n";
        new Thread(() -> {
            String result;
            try { result = runSuM(script); }
            catch (Exception e) { result = "检查失败：" + e.getMessage(); }
            String msg = result;
            runOnUiThread(() -> statusLabel.setText(msg));
        }).start();
    }
}

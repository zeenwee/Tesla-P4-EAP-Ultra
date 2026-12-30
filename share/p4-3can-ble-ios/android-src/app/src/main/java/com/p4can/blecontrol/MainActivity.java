package com.p4can.blecontrol;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Insets;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.Window;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

/**
 * 2026-12-27：P4-3CAN 蓝牙控制 Android App。
 * 离线 WebView 加载 assets/ble_control.html（与蓝牙控制页同一 UI），
 * 页面 /api/ 请求由注入的 ble_control_bridge_android.js 经 P4Native → BleManager 走原生 BLE。
 * 折叠屏适配：resizeableActivity + configChanges（内外屏切换不重建 Activity，BLE 连接不断），
 * 刘海/状态栏/导航栏（含手势条）按系统 Insets 给根容器留边。
 */
public class MainActivity extends Activity {
    private static final int REQ_PERM = 1001;
    private static final int REQ_ENABLE_BT = 1002;

    private WebView webView;
    private BleManager ble;
    private NativeBridge bridge;
    private boolean waitingPerm = false;
    private boolean waitingEnable = false;

    @SuppressLint("SetJavaScriptEnabled")
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Window win = getWindow();
        if (Build.VERSION.SDK_INT >= 30) {
            win.setDecorFitsSystemWindows(false);
        }
        if (Build.VERSION.SDK_INT >= 28) {
            try {
                WindowManager.LayoutParams lp = win.getAttributes();
                lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
                win.setAttributes(lp);
            } catch (Throwable ignore) {}
        }
        // 浅色状态栏/导航栏图标（页面是白底）
        if (Build.VERSION.SDK_INT >= 30) {
            try {
                WindowInsetsController ic = win.getInsetsController();
                if (ic != null) {
                    int mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                            | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
                    ic.setSystemBarsAppearance(mask, mask);
                }
            } catch (Throwable ignore) {}
        } else {
            try {
                View dv = win.getDecorView();
                int flags = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR;
                if (Build.VERSION.SDK_INT >= 26) flags |= View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
                dv.setSystemUiVisibility(dv.getSystemUiVisibility() | flags);
            } catch (Throwable ignore) {}
        }

        int bg = Color.parseColor("#F4F6FB");
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(bg);
        root.setFitsSystemWindows(false);

        webView = new WebView(this);
        webView.setBackgroundColor(bg);
        WebSettings s = webView.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(true);
        s.setAllowContentAccess(false);
        s.setSupportZoom(false);
        s.setBuiltInZoomControls(false);
        s.setDisplayZoomControls(false);
        s.setMediaPlaybackRequiresUserGesture(false);
        s.setCacheMode(WebSettings.LOAD_DEFAULT);
        webView.setWebViewClient(new WebViewClient());
        webView.setOverScrollMode(View.OVER_SCROLL_NEVER);
        webView.setVerticalScrollBarEnabled(true);
        webView.setHorizontalScrollBarEnabled(false);

        root.addView(webView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT));

        root.setOnApplyWindowInsetsListener((v, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                Insets in = insets.getInsets(WindowInsets.Type.systemBars()
                        | WindowInsets.Type.displayCutout()
                        | WindowInsets.Type.ime());
                v.setPadding(in.left, in.top, in.right, in.bottom);
            } else {
                v.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                        insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            }
            return WindowInsets.CONSUMED;
        });
        setContentView(root);

        ble = new BleManager(this, webView);
        bridge = new NativeBridge(this, ble);
        webView.addJavascriptInterface(bridge, "P4Native");
        webView.loadUrl("file:///android_asset/ble_control.html");
    }

    // ── 权限 / 蓝牙开关 → 开始连接 ─────────────────────────────────
    private String[] neededPerms() {
        if (Build.VERSION.SDK_INT >= 31) {
            return new String[]{ Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT };
        }
        return new String[]{ Manifest.permission.ACCESS_FINE_LOCATION };
    }

    private boolean hasPerms() {
        for (String p : neededPerms()) {
            if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) return false;
        }
        return true;
    }

    public void startConnectFlow() {
        if (waitingPerm || waitingEnable) return;
        if (!hasPerms()) {
            waitingPerm = true;
            requestPermissions(neededPerms(), REQ_PERM);
            return;
        }
        BluetoothManager bm = (BluetoothManager) getSystemService(Context.BLUETOOTH_SERVICE);
        BluetoothAdapter ad = bm != null ? bm.getAdapter() : null;
        if (ad == null) {
            ble.emitErrorFromUi("此设备不支持蓝牙");
            return;
        }
        if (!ad.isEnabled()) {
            waitingEnable = true;
            try {
                startActivityForResult(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE), REQ_ENABLE_BT);
            } catch (Throwable t) {
                waitingEnable = false;
                ble.emitErrorFromUi("请先打开系统蓝牙");
            }
            return;
        }
        ble.startConnect();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQ_PERM) return;
        waitingPerm = false;
        if (!hasPerms()) {
            ble.emitErrorFromUi("需要蓝牙权限（附近设备）才能连接板子，请在系统设置里允许");
            return;
        }
        startConnectFlow();
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_ENABLE_BT) return;
        waitingEnable = false;
        if (resultCode == RESULT_OK) startConnectFlow();
        else ble.emitErrorFromUi("蓝牙未开启，无法连接板子");
    }

    public void setKeepScreenOn(final boolean on) {
        runOnUiThread(() -> {
            try {
                if (on) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            } catch (Throwable ignore) {}
        });
    }

    @Override
    public void onBackPressed() {
        if (webView != null && webView.canGoBack()) {
            webView.goBack();
            return;
        }
        super.onBackPressed();
    }

    @Override
    protected void onDestroy() {
        try { if (ble != null) ble.destroy(); } catch (Throwable ignore) {}
        super.onDestroy();
    }
}

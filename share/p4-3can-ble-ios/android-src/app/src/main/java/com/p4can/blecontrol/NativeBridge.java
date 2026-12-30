package com.p4can.blecontrol;

import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.util.Base64;
import android.webkit.JavascriptInterface;

/**
 * 2026-12-27：页面 JS 桥（window.P4Native）。
 * JS 线程调用本类方法；需要操作 UI / 蓝牙状态机的一律 post 回主线程。
 */
public class NativeBridge {
    private final MainActivity activity;
    private final BleManager ble;

    NativeBridge(MainActivity activity, BleManager ble) {
        this.activity = activity;
        this.ble = ble;
    }

    @JavascriptInterface
    public boolean hasBluetooth() {
        try {
            BluetoothManager bm = (BluetoothManager) activity.getSystemService(Context.BLUETOOTH_SERVICE);
            BluetoothAdapter ad = bm != null ? bm.getAdapter() : null;
            return ad != null;
        } catch (Throwable t) {
            return false;
        }
    }

    @JavascriptInterface
    public void connect() {
        activity.runOnUiThread(activity::startConnectFlow);
    }

    /** 页面刷新后回读当前连接状态：{"state":"ready|connecting|disconnected","name":...,"mtu":...} */
    @JavascriptInterface
    public String getState() {
        return ble.getStateJson();
    }

    @JavascriptInterface
    public void disconnect() {
        activity.runOnUiThread(ble::disconnect);
    }

    @JavascriptInterface
    public void writeChunk(int seq, String base64, boolean withResponse) {
        final byte[] data;
        try {
            data = Base64.decode(base64, Base64.NO_WRAP);
        } catch (Throwable t) {
            activity.runOnUiThread(() -> ble.failWrite(seq, "写入数据编码错误"));
            return;
        }
        activity.runOnUiThread(() -> ble.writeChunk(seq, data));
    }

    @JavascriptInterface
    public void setScreenOn(boolean on) {
        activity.setKeepScreenOn(on);
    }
}

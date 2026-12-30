package com.p4can.blecontrol;

import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanFilter;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelUuid;
import android.util.Base64;
import android.webkit.WebView;

import org.json.JSONObject;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

/**
 * 2026-12-27：原生 BLE 管理（替代 Web Bluetooth）。
 * 协议与固件 ble_api.h 一致：NUS 服务 6E400001-…，RX 6E400002-…（写），TX 6E400003-…（Notify）。
 * 连接流程：扫描（服务 UUID / 名称 JIANG-P4-3can）→ 连接 → 未绑定先 createBond（Just Works + LE SC）
 *          → 发现服务 → 开通知（CCCD）→ requestMtu → ready。
 * 所有 GATT 回调统一切回主线程处理，保证状态机单线程。
 */
@SuppressLint("MissingPermission")
public class BleManager {
    private static final UUID SVC = UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
    private static final UUID RX_UUID = UUID.fromString("6e400002-b5a3-f393-e0a9-e50e24dcca9e");
    private static final UUID TX_UUID = UUID.fromString("6e400003-b5a3-f393-e0a9-e50e24dcca9e");
    private static final UUID CCCD_UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final String DEVICE_NAME_PREFIX = "JIANG-P4";
    private static final String TARGET_NAME = "JIANG-P4-3can";

    private static final int SCAN_TIMEOUT_MS = 5000;
    private static final int CONNECT_TIMEOUT_MS = 20000;
    private static final int BOND_TIMEOUT_MS = 12000;
    private static final int WRITE_TIMEOUT_MS = 8000;

    private final Context ctx;
    private final WebView webView;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final BroadcastReceiver bondReceiver;

    private BluetoothAdapter adapter;
    private BluetoothLeScanner scanner;
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic rxCh;
    private BluetoothGattCharacteristic txCh;

    private boolean scanning = false;
    private boolean connecting = false;
    private boolean ready = false;
    private boolean discoveryStarted = false;
    private int mtu = 23;

    private BluetoothDevice bestDevice = null;
    private int bestRssi = -999;

    // 供 NativeBridge.getState() 跨线程读取的状态快照（JS 线程调用，不碰 GATT 对象）
    private volatile String publicState = "disconnected";
    private volatile String publicName = TARGET_NAME;
    private volatile int publicMtu = 23;

    private static class WriteOp {
        final int seq;
        final byte[] data;
        WriteOp(int seq, byte[] data) { this.seq = seq; this.data = data; }
    }
    private final ArrayDeque<WriteOp> writeQueue = new ArrayDeque<>();
    private WriteOp currentWrite = null;

    public BleManager(Context context, WebView webView) {
        this.ctx = context.getApplicationContext();
        this.webView = webView;
        this.bondReceiver = new BroadcastReceiver() {
            @Override public void onReceive(Context c, Intent intent) {
                if (!BluetoothDevice.ACTION_BOND_STATE_CHANGED.equals(intent.getAction())) return;
                final BluetoothDevice dev = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE);
                final int st = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.ERROR);
                main.post(() -> handleBondState(dev, st));
            }
        };
        IntentFilter f = new IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED);
        try {
            if (Build.VERSION.SDK_INT >= 33) ctx.registerReceiver(bondReceiver, f, Context.RECEIVER_NOT_EXPORTED);
            else ctx.registerReceiver(bondReceiver, f);
        } catch (Throwable ignore) {}
    }

    public void destroy() {
        main.post(() -> {
            try { ctx.unregisterReceiver(bondReceiver); } catch (Throwable ignore) {}
            connecting = false;
            cleanupGatt();
            flushWrites("页面已关闭");
        });
    }

    // ── 超时兜底 ───────────────────────────────────────────────────
    private final Runnable scanTimeout = new Runnable() {
        @Override public void run() {
            stopScan();
            if (!connecting) return;
            if (bestDevice == null) {
                connecting = false;
                emitError("未发现 " + TARGET_NAME + "（确认板子已上电、蓝牙未被其他手机占用）");
                return;
            }
            connectTo(bestDevice);
        }
    };

    private final Runnable connectTimeout = new Runnable() {
        @Override public void run() {
            if (ready || !connecting) return;
            connecting = false;
            cleanupGatt();
            emitError("连接超时（请靠近板子后重试）");
        }
    };

    private final Runnable bondTimeout = new Runnable() {
        @Override public void run() {
            if (discoveryStarted || gatt == null || !connecting) return;
            // 某些机型不回调绑定广播 / 无需绑定：兜底继续发现服务
            startDiscovery();
        }
    };

    private final Runnable writeTimeoutRunnable = new Runnable() {
        @Override public void run() {
            WriteOp op = currentWrite;
            if (op == null) return;
            currentWrite = null;
            emitWrite(op.seq, false, "写入超时");
            pumpWrites();
        }
    };

    // ── 连接入口（由 MainActivity 在权限/蓝牙开关检查通过后调用）──
    public void startConnect() {
        main.post(() -> {
            if (connecting || ready) return;
            BluetoothManager bm = (BluetoothManager) ctx.getSystemService(Context.BLUETOOTH_SERVICE);
            adapter = bm != null ? bm.getAdapter() : null;
            if (adapter == null) { emitError("此设备不支持蓝牙"); return; }
            if (!adapter.isEnabled()) { emitError("蓝牙未开启"); return; }
            cleanupGatt();
            connecting = true;
            bestDevice = null;
            bestRssi = -999;
            emitState("scanning", "正在扫描 " + TARGET_NAME + "…", null);
            scanner = adapter.getBluetoothLeScanner();
            if (scanner == null) { connecting = false; emitError("蓝牙扫描不可用"); return; }
            List<ScanFilter> filters = new ArrayList<>();
            filters.add(new ScanFilter.Builder().setServiceUuid(new ParcelUuid(SVC)).build());
            filters.add(new ScanFilter.Builder().setDeviceName(TARGET_NAME).build());
            ScanSettings settings = new ScanSettings.Builder()
                    .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
                    .build();
            try {
                scanner.startScan(filters, settings, scanCallback);
                scanning = true;
            } catch (Throwable t) {
                connecting = false;
                emitError("启动扫描失败：" + t.getMessage());
                return;
            }
            main.removeCallbacks(scanTimeout);
            main.postDelayed(scanTimeout, SCAN_TIMEOUT_MS);
        });
    }

    private final ScanCallback scanCallback = new ScanCallback() {
        @Override public void onScanResult(int callbackType, final ScanResult result) {
            if (result == null) return;
            final BluetoothDevice d = result.getDevice();
            final int rssi = result.getRssi();
            main.post(() -> {
                if (!scanning || d == null) return;
                if (!matchesDevice(result)) return;
                if (rssi > bestRssi) { bestRssi = rssi; bestDevice = d; }
            });
        }

        @Override public void onScanFailed(final int errorCode) {
            main.post(() -> {
                stopScan();
                connecting = false;
                emitError("扫描失败（错误码 " + errorCode + "）");
            });
        }
    };

    private boolean matchesDevice(ScanResult r) {
        BluetoothDevice d = r.getDevice();
        String name = null;
        try { if (d != null) name = d.getName(); } catch (Throwable ignore) {}
        if (name == null && r.getScanRecord() != null) name = r.getScanRecord().getDeviceName();
        if (name != null && name.startsWith(DEVICE_NAME_PREFIX)) return true;
        if (r.getScanRecord() != null) {
            try {
                List<ParcelUuid> uuids = r.getScanRecord().getServiceUuids();
                if (uuids != null) {
                    for (ParcelUuid u : uuids) {
                        if (SVC.equals(u.getUuid())) return true;
                    }
                }
            } catch (Throwable ignore) {}
        }
        return false;
    }

    private void stopScan() {
        main.removeCallbacks(scanTimeout);
        if (scanning && scanner != null) {
            try { scanner.stopScan(scanCallback); } catch (Throwable ignore) {}
        }
        scanning = false;
    }

    private void connectTo(BluetoothDevice dev) {
        String nm = null;
        try { nm = dev.getName(); } catch (Throwable ignore) {}
        emitState("connecting", "连接中…（首次请在系统弹窗点「配对」）", nm);
        main.removeCallbacks(connectTimeout);
        main.postDelayed(connectTimeout, CONNECT_TIMEOUT_MS);
        try {
            gatt = dev.connectGatt(ctx, false, gattCallback, BluetoothDevice.TRANSPORT_LE);
        } catch (Throwable t) {
            gatt = null;
        }
        if (gatt == null) {
            main.removeCallbacks(connectTimeout);
            connecting = false;
            emitError("连接失败（无法创建 GATT 会话）");
        }
    }

    // ── GATT 回调（全部 post 到主线程）────────────────────────────
    private final BluetoothGattCallback gattCallback = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(final BluetoothGatt g, final int status, final int newState) {
            main.post(() -> {
                if (gatt != g) return;
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    main.removeCallbacks(connectTimeout);
                    emitState("connecting", "发现服务…", null);
                    BluetoothDevice dev = g.getDevice();
                    int bond = dev != null ? dev.getBondState() : BluetoothDevice.BOND_NONE;
                    if (bond == BluetoothDevice.BOND_BONDED) {
                        startDiscovery();
                    } else {
                        boolean started = false;
                        try { started = dev != null && dev.createBond(); } catch (Throwable ignore) {}
                        if (!started && bond == BluetoothDevice.BOND_NONE) {
                            startDiscovery();
                        }
                        main.removeCallbacks(bondTimeout);
                        main.postDelayed(bondTimeout, BOND_TIMEOUT_MS);
                    }
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                    boolean wasReady = ready;
                    boolean wasConnecting = connecting;
                    connecting = false;
                    cleanupGatt();
                    flushWrites("蓝牙已断开");
                    if (wasReady) {
                        emitState("disconnected", "蓝牙已断开", null);
                    } else if (wasConnecting) {
                        emitState("error", "连接失败（GATT " + status + "）", null);
                    } else {
                        emitState("disconnected", "蓝牙未连接", null);
                    }
                }
            });
        }

        @Override public void onServicesDiscovered(final BluetoothGatt g, final int status) {
            main.post(() -> { if (gatt == g) handleServicesDiscovered(g, status); });
        }

        @Override public void onDescriptorWrite(final BluetoothGatt g, final BluetoothGattDescriptor d, final int status) {
            main.post(() -> { if (gatt == g) handleDescriptorWrite(d, status); });
        }

        @Override public void onMtuChanged(final BluetoothGatt g, final int newMtu, final int status) {
            main.post(() -> {
                if (gatt != g) return;
                if (status == BluetoothGatt.GATT_SUCCESS) mtu = newMtu;
                finishReady();
            });
        }

        @Override public void onCharacteristicWrite(final BluetoothGatt g, final BluetoothGattCharacteristic c, final int status) {
            main.post(() -> { if (gatt == g) handleCharacteristicWrite(status); });
        }

        @Override public void onCharacteristicChanged(final BluetoothGatt g, final BluetoothGattCharacteristic c) {
            handleNotify(c, c != null ? c.getValue() : null);
        }

        @Override public void onCharacteristicChanged(final BluetoothGatt g, final BluetoothGattCharacteristic c, final byte[] value) {
            handleNotify(c, value);
        }
    };

    private void handleBondState(BluetoothDevice dev, int st) {
        if (gatt == null || !connecting) return;
        BluetoothDevice cur = gatt.getDevice();
        if (dev != null && cur != null && !dev.getAddress().equals(cur.getAddress())) return;
        if (st == BluetoothDevice.BOND_BONDED) {
            main.removeCallbacks(bondTimeout);
            emitState("connecting", "已配对，发现服务…", null);
            startDiscovery();
        } else if (st == BluetoothDevice.BOND_BONDING) {
            emitState("connecting", "请在系统弹窗点「配对」…", null);
        }
    }

    private void startDiscovery() {
        if (gatt == null || discoveryStarted || !connecting) return;
        discoveryStarted = true;
        boolean ok;
        try { ok = gatt.discoverServices(); } catch (Throwable t) { ok = false; }
        if (!ok) {
            discoveryStarted = false;
            connecting = false;
            cleanupGatt();
            emitError("无法发现 GATT 服务");
        }
    }

    private void handleServicesDiscovered(BluetoothGatt g, int status) {
        if (status != BluetoothGatt.GATT_SUCCESS) {
            connecting = false;
            cleanupGatt();
            emitError("发现服务失败（GATT " + status + "，请退出重试）");
            return;
        }
        BluetoothGattService svc = g.getService(SVC);
        if (svc == null) {
            connecting = false;
            cleanupGatt();
            emitError("板子缺少蓝牙控制服务（NUS）");
            return;
        }
        rxCh = svc.getCharacteristic(RX_UUID);
        txCh = svc.getCharacteristic(TX_UUID);
        if (rxCh == null || txCh == null) {
            connecting = false;
            cleanupGatt();
            emitError("板子蓝牙特征不完整");
            return;
        }
        boolean ok = false;
        try { ok = g.setCharacteristicNotification(txCh, true); } catch (Throwable ignore) {}
        if (!ok) {
            connecting = false;
            cleanupGatt();
            emitError("启用通知失败");
            return;
        }
        BluetoothGattDescriptor cccd = txCh.getDescriptor(CCCD_UUID);
        if (cccd == null) {
            requestMtuThenReady(g);
            return;
        }
        boolean wr;
        try {
            if (Build.VERSION.SDK_INT >= 33) {
                wr = g.writeDescriptor(cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == 0;
            } else {
                cccd.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
                wr = g.writeDescriptor(cccd);
            }
        } catch (Throwable t) {
            wr = false;
        }
        if (!wr) {
            connecting = false;
            cleanupGatt();
            emitError("订阅通知失败");
        }
    }

    private void handleDescriptorWrite(BluetoothGattDescriptor d, int status) {
        if (d == null || !CCCD_UUID.equals(d.getUuid())) return;
        if (status != BluetoothGatt.GATT_SUCCESS) {
            connecting = false;
            cleanupGatt();
            emitError("订阅通知失败（GATT " + status + "，请确认已点系统配对弹窗后重试）");
            return;
        }
        requestMtuThenReady(gatt);
    }

    private void requestMtuThenReady(BluetoothGatt g) {
        boolean ok = false;
        try { ok = g != null && g.requestMtu(247); } catch (Throwable ignore) {}
        if (!ok) {
            finishReady();
        } else {
            main.removeCallbacks(mtuFallback);
            main.postDelayed(mtuFallback, 2500);
        }
    }

    private final Runnable mtuFallback = new Runnable() {
        @Override public void run() { finishReady(); }
    };

    private void finishReady() {
        if (ready || gatt == null || !connecting) return;
        main.removeCallbacks(connectTimeout);
        main.removeCallbacks(bondTimeout);
        main.removeCallbacks(mtuFallback);
        ready = true;
        connecting = false;
        String name = TARGET_NAME;
        try {
            BluetoothDevice dev = gatt.getDevice();
            if (dev != null && dev.getName() != null) name = dev.getName();
        } catch (Throwable ignore) {}
        emitState("ready", "蓝牙已连接", name);
    }

    // ── 写入（统一 WRITE_TYPE_DEFAULT 带响应，逐片排队）──────────
    public void writeChunk(int seq, byte[] data) {
        main.post(() -> {
            if (!ready || gatt == null || rxCh == null) {
                emitWrite(seq, false, "蓝牙未连接");
                return;
            }
            writeQueue.add(new WriteOp(seq, data));
            pumpWrites();
        });
    }

    public void failWrite(int seq, String err) {
        main.post(() -> emitWrite(seq, false, err));
    }

    private void pumpWrites() {
        if (currentWrite != null) return;
        if (!ready || gatt == null || rxCh == null) {
            WriteOp op;
            while ((op = writeQueue.poll()) != null) emitWrite(op.seq, false, "蓝牙未连接");
            return;
        }
        final WriteOp op = writeQueue.poll();
        if (op == null) return;
        currentWrite = op;
        boolean ok;
        try {
            if (Build.VERSION.SDK_INT >= 33) {
                ok = gatt.writeCharacteristic(rxCh, op.data, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == 0;
            } else {
                rxCh.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT);
                rxCh.setValue(op.data);
                ok = gatt.writeCharacteristic(rxCh);
            }
        } catch (Throwable t) {
            ok = false;
        }
        if (!ok) {
            currentWrite = null;
            emitWrite(op.seq, false, "写入失败（GATT 忙）");
            pumpWrites();
            return;
        }
        main.removeCallbacks(writeTimeoutRunnable);
        main.postDelayed(writeTimeoutRunnable, WRITE_TIMEOUT_MS);
    }

    private void handleCharacteristicWrite(int status) {
        WriteOp op = currentWrite;
        if (op == null) return;
        currentWrite = null;
        main.removeCallbacks(writeTimeoutRunnable);
        if (status == BluetoothGatt.GATT_SUCCESS) emitWrite(op.seq, true, "");
        else emitWrite(op.seq, false, "写入失败（GATT " + status + "）");
        pumpWrites();
    }

    private void flushWrites(String reason) {
        main.removeCallbacks(writeTimeoutRunnable);
        if (currentWrite != null) {
            emitWrite(currentWrite.seq, false, reason);
            currentWrite = null;
        }
        WriteOp op;
        while ((op = writeQueue.poll()) != null) emitWrite(op.seq, false, reason);
    }

    private void handleNotify(BluetoothGattCharacteristic c, byte[] value) {
        if (c == null || value == null) return;
        if (!TX_UUID.equals(c.getUuid())) return;
        final byte[] copy = value.clone();
        main.post(() -> {
            try {
                JSONObject o = new JSONObject();
                o.put("b64", Base64.encodeToString(copy, Base64.NO_WRAP));
                emitEvent("data", o);
            } catch (Throwable ignore) {}
        });
    }

    // ── 断开 / 清理 ────────────────────────────────────────────────
    public void disconnect() {
        main.post(() -> {
            boolean had = ready || connecting || gatt != null;
            connecting = false;
            cleanupGatt();
            flushWrites("蓝牙已断开");
            emitState("disconnected", had ? "蓝牙已断开" : "蓝牙未连接", null);
        });
    }

    private void cleanupGatt() {
        main.removeCallbacks(scanTimeout);
        main.removeCallbacks(connectTimeout);
        main.removeCallbacks(bondTimeout);
        main.removeCallbacks(mtuFallback);
        stopScan();
        ready = false;
        discoveryStarted = false;
        mtu = 23;
        rxCh = null;
        txCh = null;
        if (gatt != null) {
            try { gatt.disconnect(); } catch (Throwable ignore) {}
            try { gatt.close(); } catch (Throwable ignore) {}
            gatt = null;
        }
    }

    // ── 原生 → JS 事件 ─────────────────────────────────────────────
    private void emitEvent(String type, JSONObject payload) {
        final String code = "window.__p4bleNativeOnEvent&&window.__p4bleNativeOnEvent(" +
                JSONObject.quote(type) + "," + JSONObject.quote(payload.toString()) + ");";
        main.post(() -> {
            try { webView.evaluateJavascript(code, null); } catch (Throwable ignore) {}
        });
    }

    private void emitState(String state, String message, String name) {
        // 先更新跨线程快照（页面刷新后 JS 通过 getState() 回读）
        if ("ready".equals(state)) {
            publicState = "ready";
            if (name != null) publicName = name;
            publicMtu = mtu;
        } else if ("scanning".equals(state) || "connecting".equals(state)) {
            publicState = "connecting";
        } else {
            publicState = "disconnected";
        }
        try {
            JSONObject o = new JSONObject();
            o.put("state", state);
            if (message != null) o.put("message", message);
            if (name != null) o.put("name", name);
            o.put("mtu", mtu);
            emitEvent("state", o);
        } catch (Throwable ignore) {}
    }

    public String getStateJson() {
        try {
            JSONObject o = new JSONObject();
            o.put("state", publicState);
            o.put("name", publicName);
            o.put("mtu", publicMtu);
            return o.toString();
        } catch (Throwable t) {
            return "{\"state\":\"disconnected\"}";
        }
    }

    private void emitError(String message) {
        emitState("error", message, null);
    }

    public void emitErrorFromUi(String message) {
        emitError(message);
    }

    private void emitWrite(int seq, boolean ok, String err) {
        final String code = "window.__p4bleNativeOnWrite&&window.__p4bleNativeOnWrite(" + seq + "," +
                (ok ? "true" : "false") + "," + JSONObject.quote(err == null ? "" : err) + ");";
        main.post(() -> {
            try { webView.evaluateJavascript(code, null); } catch (Throwable ignore) {}
        });
    }
}

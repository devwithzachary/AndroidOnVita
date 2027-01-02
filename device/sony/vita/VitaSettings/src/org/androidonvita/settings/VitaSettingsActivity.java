package org.androidonvita.settings;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemProperties;
import android.view.View;
import android.widget.Button;
import android.widget.CompoundButton;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.util.Enumeration;

public class VitaSettingsActivity extends Activity {
    private static final int MODEL_VITA1000 = 0;
    private static final int MODEL_VITA2000 = 1;
    private static final int MODEL_PSTV = 2;

    private static final String PATH_MODEL = "/proc/device-tree/model";
    private static final String PATH_CPU_CUR = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq";
    private static final String PATH_CPU_GOV = "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor";
    private static final String PATH_BAT_CAP = "/sys/class/power_supply/vita-battery/capacity";
    private static final String PATH_BAT_STAT = "/sys/class/power_supply/vita-battery/status";
    private static final String PATH_PS_LED = "/sys/class/leds/gpio-led-ps-button-blue/brightness";

    private final Handler mHandler = new Handler(Looper.getMainLooper());
    private int mModel = MODEL_VITA1000;
    private boolean mUpdatingSwitches = false;

    private TextView mTvStatus;
    private TextView mTvDisplayNote;
    private TextView mTvUsbState;
    private TextView mTvDiagStatus;
    private Switch mSwCpuBoost;
    private Switch mSwPsLed;
    private LinearLayout mCardUsb;
    private Button mBtnExportDiag;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        setContentView(R.layout.activity_vita_settings);

        mTvStatus = (TextView) findViewById(R.id.tv_status);
        mTvDisplayNote = (TextView) findViewById(R.id.tv_display_note);
        mTvUsbState = (TextView) findViewById(R.id.tv_usb_state);
        mTvDiagStatus = (TextView) findViewById(R.id.tv_diag_status);
        mSwCpuBoost = (Switch) findViewById(R.id.sw_cpu_boost);
        mSwPsLed = (Switch) findViewById(R.id.sw_ps_led);
        mCardUsb = (LinearLayout) findViewById(R.id.card_usb);
        mBtnExportDiag = (Button) findViewById(R.id.btn_export_diag);

        mModel = detectModel();
        if (mModel == MODEL_VITA2000) {
            mTvDisplayNote.setText(R.string.display_note_lcd);
        } else if (mModel == MODEL_PSTV) {
            mTvDisplayNote.setText(R.string.display_note_pstv);
        } else {
            mTvDisplayNote.setText(R.string.display_note_oled);
        }

        Button btnRefresh = (Button) findViewById(R.id.btn_refresh);
        btnRefresh.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                refreshStatus();
            }
        });

        mSwCpuBoost.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
                if (mUpdatingSwitches) {
                    return;
                }
                SystemProperties.set("persist.vita.cpu_boost", isChecked ? "1" : "0");
                scheduleRefresh();
            }
        });

        mSwPsLed.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            @Override
            public void onCheckedChanged(CompoundButton buttonView, boolean isChecked) {
                if (mUpdatingSwitches) {
                    return;
                }
                String val = isChecked ? "1" : "0";
                SystemProperties.set("persist.vita.ps_led", val);
                writeFileQuiet(PATH_PS_LED, val);
            }
        });

        Button btnUsbAdb = (Button) findViewById(R.id.btn_usb_adb);
        Button btnUsbMtpAdb = (Button) findViewById(R.id.btn_usb_mtp_adb);
        Button btnUsbNone = (Button) findViewById(R.id.btn_usb_none);

        btnUsbAdb.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                setUsbMode("adb");
            }
        });
        btnUsbMtpAdb.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                setUsbMode("mtp,adb");
            }
        });
        btnUsbNone.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                setUsbMode("none");
            }
        });

        mBtnExportDiag.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                exportDiagnostics();
            }
        });

        Button btnReboot = (Button) findViewById(R.id.btn_reboot_vitaos);
        btnReboot.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                confirmRebootToVitaOs();
            }
        });

        refreshStatus();
    }

    @Override
    protected void onResume() {
        super.onResume();
        refreshStatus();
    }

    private void scheduleRefresh() {
        mHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                refreshStatus();
            }
        }, 400);
    }

    private void setUsbMode(String mode) {
        SystemProperties.set("sys.usb.config", mode);
        scheduleRefresh();
    }

    private void refreshStatus() {
        String modelLabel;
        if (mModel == MODEL_VITA2000) {
            modelLabel = "PS Vita 2000 (Slim LCD)";
        } else if (mModel == MODEL_PSTV) {
            modelLabel = "PlayStation TV (HDMI)";
        } else {
            modelLabel = "PS Vita 1000 (OLED)";
        }

        String curFreqRaw = readFirstLine(PATH_CPU_CUR, "0");
        String curFreqLabel = formatFreqMhz(curFreqRaw);
        String gov = readFirstLine(PATH_CPU_GOV, "unknown");

        String batteryLine;
        if (mModel == MODEL_PSTV) {
            batteryLine = "AC Powered (PSTV)";
        } else {
            String cap = readFirstLine(PATH_BAT_CAP, "?");
            String stat = readFirstLine(PATH_BAT_STAT, "Unknown");
            batteryLine = cap + "% (" + stat + ")";
        }

        String ip = getWifiIpAddress();
        String adbLine = (ip != null) ? (ip + ":5555") : "Not connected";

        String status = "Model: " + modelLabel
                + "\nCPU: " + curFreqLabel + " (" + gov + ")"
                + "\nBattery: " + batteryLine
                + "\nWi-Fi ADB: " + adbLine;
        mTvStatus.setText(status);

        mUpdatingSwitches = true;
        mSwCpuBoost.setChecked("1".equals(SystemProperties.get("persist.vita.cpu_boost", "0")));
        String ledProp = SystemProperties.get("persist.vita.ps_led", "");
        if ("0".equals(ledProp) || "1".equals(ledProp)) {
            mSwPsLed.setChecked("1".equals(ledProp));
        } else {
            String ledSys = readFirstLine(PATH_PS_LED, "1");
            mSwPsLed.setChecked(!"0".equals(ledSys));
        }
        mUpdatingSwitches = false;

        boolean hasConfigfs = "1".equals(SystemProperties.get("sys.usb.configfs", "0"));
        if (hasConfigfs && mModel != MODEL_PSTV) {
            mCardUsb.setVisibility(View.VISIBLE);
            String state = SystemProperties.get("sys.usb.state", "none");
            String ctrl = SystemProperties.get("sys.usb.controller", "none");
            mTvUsbState.setText("Active Mode: " + state + " (" + ctrl + ")");
        } else {
            mCardUsb.setVisibility(View.GONE);
        }
    }

    private void exportDiagnostics() {
        mBtnExportDiag.setEnabled(false);
        mTvDiagStatus.setText(R.string.diag_running);
        SystemProperties.set("vendor.vita.export_diag", "1");

        new Thread(new Runnable() {
            @Override
            public void run() {
                boolean done = false;
                for (int i = 0; i < 40; i++) {
                    try {
                        Thread.sleep(500);
                    } catch (InterruptedException ignored) {
                        break;
                    }
                    if (!"1".equals(SystemProperties.get("vendor.vita.export_diag", "0"))) {
                        done = true;
                        break;
                    }
                }
                final boolean finished = done;
                final String archiveName = SystemProperties.get("vendor.vita.export_diag.last", "vita-diag.tar.gz");
                mHandler.post(new Runnable() {
                    @Override
                    public void run() {
                        mBtnExportDiag.setEnabled(true);
                        if (finished) {
                            String msg = getString(R.string.diag_done, archiveName);
                            mTvDiagStatus.setText(msg);
                            Toast.makeText(VitaSettingsActivity.this, msg, Toast.LENGTH_LONG).show();
                        } else {
                            mTvDiagStatus.setText(R.string.diag_timeout);
                        }
                    }
                });
            }
        }).start();
    }

    private void confirmRebootToVitaOs() {
        new AlertDialog.Builder(this)
                .setTitle(R.string.reboot_dialog_title)
                .setMessage(R.string.reboot_dialog_message)
                .setNegativeButton(R.string.dialog_cancel, null)
                .setPositiveButton(R.string.dialog_reboot, new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        SystemProperties.set("vendor.vita.reboot_vitaos", "1");
                    }
                })
                .show();
    }

    private static int detectModel() {
        String model = readFirstLine(PATH_MODEL, "").toLowerCase();
        if (model.contains("2000") || model.contains("lcd") || model.contains("slim")) {
            return MODEL_VITA2000;
        }
        if (model.contains("tv") || model.contains("dolce")) {
            return MODEL_PSTV;
        }
        return MODEL_VITA1000;
    }

    private static String formatFreqMhz(String khzStr) {
        try {
            long khz = Long.parseLong(khzStr.trim());
            if (khz > 0) {
                return (khz / 1000L) + " MHz";
            }
        } catch (NumberFormatException ignored) {
        }
        return "Unknown";
    }

    private static String readFirstLine(String path, String fallback) {
        BufferedReader reader = null;
        try {
            reader = new BufferedReader(new FileReader(path));
            String line = reader.readLine();
            if (line != null) {
                return line.replace("\0", "").trim();
            }
        } catch (Exception ignored) {
        } finally {
            if (reader != null) {
                try {
                    reader.close();
                } catch (Exception ignored) {
                }
            }
        }
        return fallback;
    }

    private static void writeFileQuiet(String path, String value) {
        FileOutputStream fos = null;
        try {
            fos = new FileOutputStream(path);
            fos.write(value.getBytes("UTF-8"));
        } catch (Exception ignored) {
        } finally {
            if (fos != null) {
                try {
                    fos.close();
                } catch (Exception ignored) {
                }
            }
        }
    }

    private static String getWifiIpAddress() {
        try {
            NetworkInterface iface = NetworkInterface.getByName("mlan0");
            if (iface == null) {
                return null;
            }
            Enumeration<InetAddress> addrs = iface.getInetAddresses();
            while (addrs.hasMoreElements()) {
                InetAddress addr = addrs.nextElement();
                if (!addr.isLoopbackAddress() && addr instanceof Inet4Address) {
                    return addr.getHostAddress();
                }
            }
        } catch (Exception ignored) {
        }
        return null;
    }
}

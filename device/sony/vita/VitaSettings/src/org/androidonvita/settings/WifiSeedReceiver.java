package org.androidonvita.settings;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.net.wifi.WifiConfiguration;
import android.net.wifi.WifiManager;
import android.util.Log;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.util.ArrayList;
import java.util.List;

/**
 * One-time seeder that imports non-template Wi-Fi networks from
 * ux0:android/wpa_supplicant.conf into Android's WifiManager on first boot.
 * Never logs Wi-Fi passwords (PSK).
 */
public class WifiSeedReceiver extends BroadcastReceiver {
    private static final String TAG = "VitaWifiSeed";
    private static final String SUPPLICANT_CONF = "/vita_storage/android/wpa_supplicant.conf";
    private static final String TEMPLATE_SSID = "YourWiFiNetworkName";
    private static final String TEMPLATE_PSK = "YourWiFiPassword";
    private static final String MARKER_NAME = "vita_wifi_seeded";

    private static class ParsedNetwork {
        String ssid = "";
        String psk = "";
        boolean isOpen = false;
    }

    @Override
    public void onReceive(Context context, Intent intent) {
        if (intent == null || intent.getAction() == null) {
            return;
        }
        if (WifiManager.WIFI_STATE_CHANGED_ACTION.equals(intent.getAction())) {
            int state = intent.getIntExtra(WifiManager.EXTRA_WIFI_STATE,
                    WifiManager.WIFI_STATE_UNKNOWN);
            if (state != WifiManager.WIFI_STATE_ENABLED) {
                return;
            }
        }

        File marker = new File(context.getFilesDir(), MARKER_NAME);
        File vendorMarker = new File("/data/vendor/" + MARKER_NAME);
        if (marker.exists() || vendorMarker.exists()) {
            return;
        }

        File conf = new File(SUPPLICANT_CONF);
        if (!conf.exists() || !conf.canRead()) {
            return;
        }

        WifiManager wm = (WifiManager) context.getApplicationContext()
                .getSystemService(Context.WIFI_SERVICE);
        if (wm == null || !wm.isWifiEnabled()) {
            return;
        }

        List<ParsedNetwork> parsed = parseSupplicantConf(conf);
        if (parsed.isEmpty()) {
            writeMarker(marker, vendorMarker);
            return;
        }

        List<WifiConfiguration> existing = wm.getConfiguredNetworks();
        int added = 0;
        for (ParsedNetwork net : parsed) {
            String quotedSsid = "\"" + net.ssid + "\"";
            if (alreadyConfigured(existing, quotedSsid)) {
                continue;
            }

            WifiConfiguration cfg = new WifiConfiguration();
            cfg.SSID = quotedSsid;
            if (net.isOpen || net.psk.isEmpty()) {
                cfg.allowedKeyManagement.set(WifiConfiguration.KeyMgmt.NONE);
            } else {
                cfg.preSharedKey = "\"" + net.psk + "\"";
                cfg.allowedKeyManagement.set(WifiConfiguration.KeyMgmt.WPA_PSK);
            }

            int netId = wm.addNetwork(cfg);
            if (netId >= 0) {
                wm.enableNetwork(netId, added == 0);
                Log.i(TAG, "Seeded Wi-Fi network: " + net.ssid);
                added++;
            } else {
                Log.w(TAG, "Failed to add Wi-Fi network: " + net.ssid);
            }
        }

        if (added > 0) {
            wm.saveConfiguration();
        }
        writeMarker(marker, vendorMarker);
    }

    private static boolean alreadyConfigured(List<WifiConfiguration> existing, String quotedSsid) {
        if (existing == null) {
            return false;
        }
        for (WifiConfiguration cfg : existing) {
            if (cfg != null && quotedSsid.equals(cfg.SSID)) {
                return true;
            }
        }
        return false;
    }

    private static List<ParsedNetwork> parseSupplicantConf(File conf) {
        List<ParsedNetwork> result = new ArrayList<ParsedNetwork>();
        BufferedReader reader = null;
        try {
            reader = new BufferedReader(new FileReader(conf));
            String line;
            ParsedNetwork current = null;
            while ((line = reader.readLine()) != null) {
                String trimmed = line.trim();
                if (trimmed.isEmpty() || trimmed.startsWith("#")) {
                    continue;
                }
                if (trimmed.startsWith("network=") && trimmed.contains("{")) {
                    current = new ParsedNetwork();
                    continue;
                }
                if (current != null && trimmed.equals("}")) {
                    if (!current.ssid.isEmpty()
                            && !TEMPLATE_SSID.equals(current.ssid)
                            && !TEMPLATE_PSK.equals(current.psk)) {
                        result.add(current);
                    }
                    current = null;
                    continue;
                }
                if (current == null) {
                    continue;
                }
                if (trimmed.startsWith("ssid=")) {
                    current.ssid = stripQuotes(trimmed.substring(5).trim());
                } else if (trimmed.startsWith("psk=")) {
                    current.psk = stripQuotes(trimmed.substring(4).trim());
                } else if (trimmed.startsWith("key_mgmt=")) {
                    String km = trimmed.substring(9).trim();
                    if ("NONE".equalsIgnoreCase(km)) {
                        current.isOpen = true;
                    }
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Error reading wpa_supplicant.conf: " + e.getMessage());
        } finally {
            if (reader != null) {
                try {
                    reader.close();
                } catch (Exception ignored) {
                }
            }
        }
        return result;
    }

    private static String stripQuotes(String value) {
        if (value.length() >= 2 && value.startsWith("\"") && value.endsWith("\"")) {
            return value.substring(1, value.length() - 1);
        }
        return value;
    }

    private static void writeMarker(File primary, File fallback) {
        try {
            FileOutputStream fos = new FileOutputStream(primary);
            fos.write('1');
            fos.close();
        } catch (Exception ignored) {
        }
        try {
            FileOutputStream fos = new FileOutputStream(fallback);
            fos.write('1');
            fos.close();
        } catch (Exception ignored) {
        }
    }
}

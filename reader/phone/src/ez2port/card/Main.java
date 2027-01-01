/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.nfc.NfcAdapter;
import android.nfc.cardemulation.CardEmulation;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.view.WindowInsets;
import android.webkit.JavascriptInterface;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Collections;

import org.json.JSONException;
import org.json.JSONObject;

/** The window: the pages of assets/ui, which are the app's own, and what they ask of the phone.
 *
 *  They live at an address that is nobody's (.invalid) and nothing is loaded from anywhere but here:
 *  shouldInterceptRequest answers everything, out of the app or out of the game (Cabinet). The card
 *  itself is Tap, which needs none of this. */
public final class Main extends Activity {
    private static final String HOME = "https://ez2port.invalid";
    private static final int EXPORT = 1, IMPORT = 2;
    private WebView web;
    private Kept scores;
    private volatile String place;
    private volatile boolean finding;
    private boolean read;
    private final Runnable idle = () -> {
        read = false;
        tell();
    };
    private final BroadcastReceiver nfc = new BroadcastReceiver() {
        @Override
        public void onReceive(Context c, Intent i) { tell(); }
    };

    @SuppressLint({"SetJavaScriptEnabled", "AddJavascriptInterface"})
    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        place = Cabinet.place(saved().getString("game", null));
        scores = new Kept(new File(getNoBackupFilesDir(), "kept"));
        web = new WebView(this);
        web.setBackgroundColor(0xFF02060D);
        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(false);
        s.setTextZoom(100);
        web.setWebViewClient(new Pages());
        web.addJavascriptInterface(new Phone(), "Phone");
        /* a phone that draws behind its bars would put the headings under the clock */
        if (Build.VERSION.SDK_INT >= 30)
            web.setOnApplyWindowInsetsListener((v, i) -> {
                android.graphics.Insets e = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout()
                        | WindowInsets.Type.ime());
                ((android.view.View) v.getParent()).setPadding(e.left, e.top, e.right, e.bottom);
                return WindowInsets.CONSUMED;
            });
        setContentView(web);
        ((android.view.View) web.getParent()).setBackgroundColor(0xFF02060D);
        if (Build.VERSION.SDK_INT >= 33)
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    android.window.OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::back);
        web.loadUrl(HOME + "/ui/index.html");
    }

    @Override
    protected void onDestroy() {
        web.destroy();
        super.onDestroy();
    }

    private void back() {
        if (web.canGoBack()) web.goBack();
        else finish();
    }

    @SuppressWarnings("deprecation")    /* phones before Android 13 */
    @Override
    public void onBackPressed() { back(); }

    private SharedPreferences saved() { return getSharedPreferences("game", MODE_PRIVATE); }

    /* ---- the pages ---- */

    private final class Pages extends WebViewClient {
        @Override
        public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) { return !at(r.getUrl()); }

        private boolean at(Uri u) { return (u.getScheme() + "://" + u.getAuthority()).equals(HOME); }

        @Override
        public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest r) {
            Uri u = r.getUrl();
            String path = u.getPath(), q = u.getEncodedQuery(), game = place;
            if (!at(u) || path == null || !"GET".equals(r.getMethod())) return page(404, "text/plain", new byte[0]);
            if (Cabinet.passes(path)) {
                Cabinet.Answer a = game == null ? Cabinet.none() : Cabinet.get(game, u.getEncodedPath() + (q == null ? "" : "?" + q));
                return page(a.status, a.type, a.body);
            }
            if (!path.matches("/ui/[a-z0-9]+\\.(html|css|js|webp|png)")) return page(404, "text/plain", new byte[0]);
            try {
                InputStream i = getAssets().open(path.substring(1));
                String type = path.endsWith("html") ? "text/html" : path.endsWith("css") ? "text/css"
                        : path.endsWith("js") ? "text/javascript" : path.endsWith("png") ? "image/png" : "image/webp";
                return new WebResourceResponse(type, type.startsWith("image") ? null : "utf-8", i);
            } catch (IOException e) {
                return page(404, "text/plain", new byte[0]);
            }
        }

        private WebResourceResponse page(int status, String type, byte[] body) {
            String say = status == 200 ? "OK" : status == 404 ? "Not Found" : "No Game";
            return new WebResourceResponse(type, type.startsWith("image") ? null : "utf-8", status, say,
                    Collections.singletonMap("Cache-Control", type.startsWith("image") ? "max-age=86400" : "no-store"),
                    new ByteArrayInputStream(body));
        }
    }

    /** What the pages may ask, on a thread of theirs. */
    @SuppressWarnings("unused")
    public final class Phone {
        @JavascriptInterface
        public String state() { return now().toString(); }

        @JavascriptInterface
        public void save() {
            runOnUiThread(() -> startActivityForResult(
                    new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("text/plain")
                            .putExtra(Intent.EXTRA_TITLE, "ez2port-card.txt"), EXPORT));
        }

        @JavascriptInterface
        public void bring() {
            runOnUiThread(() -> startActivityForResult(
                    new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), IMPORT));
        }

        @JavascriptInterface
        public void settings() { runOnUiThread(() -> startActivity(new Intent(Settings.ACTION_NFC_SETTINGS))); }

        /** Whether this app's own traffic goes through a VPN: one that leaves the app out does not count. */
        @JavascriptInterface
        public boolean vpn() {
            ConnectivityManager c = getSystemService(ConnectivityManager.class);
            NetworkCapabilities n = c == null ? null : c.getNetworkCapabilities(c.getActiveNetwork());
            return n != null && n.hasTransport(NetworkCapabilities.TRANSPORT_VPN);
        }

        /* the scores kept for where there is no game (Kept) */
        @JavascriptInterface
        public String kept() { return scores.all(); }

        @JavascriptInterface
        public String copy(String game) { return scores.read(game); }

        @JavascriptInterface
        public boolean keep(String game, String text) { return scores.write(game, text); }

        @JavascriptInterface
        public void drop(String game) { scores.drop(game); }

        /** The game's address as typed; nothing = forget it. */
        @JavascriptInterface
        public void host(String typed) { Main.this.keep(Cabinet.place(typed)); }

        @JavascriptInterface
        public void find() {
            synchronized (Main.this) {
                if (finding) return;
                finding = true;
            }
            new Thread(() -> {
                String at = Cabinet.find();
                finding = false;
                if (at != null && !at.equals(place)) {
                    Main.this.keep(at);
                    runOnUiThread(Main.this::tell);
                }
            }).start();
        }
    }

    private void keep(String at) {
        place = at;
        saved().edit().putString("game", at).apply();
    }

    private JSONObject now() {
        NfcAdapter n = NfcAdapter.getDefaultAdapter(this);
        String id = Card.text(Store.id(this));
        try {
            return new JSONObject().put("id", id).put("who", Cabinet.who(id)).put("host", place == null ? "" : place)
                    .put("nfc", n == null || !can() ? "none" : n.isEnabled() ? "ready" : "off").put("read", read);
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private void tell() { web.evaluateJavascript("window.onPhone && onPhone(" + now() + ")", null); }

    /* ---- the card's file ---- */

    @Override
    protected void onActivityResult(int what, int result, Intent data) {
        super.onActivityResult(what, result, data);
        Uri file = result == RESULT_OK && data != null ? data.getData() : null;
        if (file == null) return;
        if (what == EXPORT) write(file);
        else if (what == IMPORT) read(file);
    }

    private void write(Uri file) {
        try (OutputStream o = getContentResolver().openOutputStream(file, "wt")) {
            if (o == null) throw new IOException();
            o.write(Card.file(Store.id(this)).getBytes(StandardCharsets.UTF_8));
            toast(R.string.saved);
        } catch (IOException | RuntimeException e) {
            toast(R.string.not_saved);
        }
    }

    private void read(Uri file) {
        byte[] id = null, b = new byte[4096];      /* a card's file is one line or two */
        try (InputStream i = getContentResolver().openInputStream(file)) {
            int n = 0, k;
            while (i != null && n < b.length && (k = i.read(b, n, b.length - n)) > 0) n += k;
            id = Card.fromFile(new String(b, 0, n, StandardCharsets.UTF_8));
        } catch (IOException | RuntimeException e) {
            /* said below */
        }
        if (id == null) {
            toast(R.string.no_card);
            return;
        }
        final byte[] now = id;
        String shown = Card.text(now).replaceAll("(.{4})(?!$)", "$1 ");
        new AlertDialog.Builder(this).setMessage(getString(R.string.sure, shown)).setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    toast(Store.put(this, now) ? R.string.brought : R.string.not_saved);
                    tell();
                }).show();
    }

    private void toast(int what) { Toast.makeText(this, what, Toast.LENGTH_LONG).show(); }

    /* ---- the reader ---- */

    @Override
    protected void onResume() {
        super.onResume();
        web.onResume();
        registerReceiver(nfc, new IntentFilter(NfcAdapter.ACTION_ADAPTER_STATE_CHANGED));
        tell();
        Tap.seen = () -> runOnUiThread(() -> {
            read = true;
            tell();
            web.removeCallbacks(idle);
            web.postDelayed(idle, 3000);
        });
        CardEmulation e = emulation();
        if (e != null) e.setPreferredService(this, new ComponentName(this, Tap.class));
    }

    @Override
    protected void onPause() {
        Tap.seen = null;
        web.removeCallbacks(idle);
        read = false;
        unregisterReceiver(nfc);
        CardEmulation e = emulation();
        if (e != null) e.unsetPreferredService(this);
        web.onPause();
        super.onPause();
    }

    private CardEmulation emulation() {
        NfcAdapter n = NfcAdapter.getDefaultAdapter(this);
        return n != null && can() ? CardEmulation.getInstance(n) : null;
    }

    private boolean can() {
        return getPackageManager().hasSystemFeature(PackageManager.FEATURE_NFC_HOST_CARD_EMULATION);
    }
}

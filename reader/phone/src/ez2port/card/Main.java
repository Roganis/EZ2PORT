/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.nfc.NfcAdapter;
import android.nfc.cardemulation.CardEmulation;
import android.os.Bundle;
import android.provider.Settings;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;

/** One screen: the card, and whether the phone is ready to be one. */
public final class Main extends Activity {
    private static final int BACK = 0xFF0B1622, CYAN = 0xFF27C7F5, WHITE = 0xFFFFFFFF, DIM = 0xFF8FA9BC, RED = 0xFFFF6B6B;
    private static final int EXPORT = 1, IMPORT = 2;
    private TextView state, number;
    private final Runnable idle = this::show;

    @Override
    protected void onCreate(Bundle b) {
        super.onCreate(b);
        LinearLayout all = column(BACK, 0);
        all.setPadding(dp(24), dp(24), dp(24), dp(24));

        LinearLayout card = column(CYAN, 18);
        card.addView(text(getString(R.string.title), 14, BACK, true));
        number = text("", 22, BACK, true);
        card.addView(number);
        showNumber();
        all.addView(card, new LinearLayout.LayoutParams(-1, dp(190)));

        state = text("", 18, WHITE, false);
        state.setOnClickListener(v -> {
            NfcAdapter n = NfcAdapter.getDefaultAdapter(this);
            if (n != null && !n.isEnabled()) startActivity(new Intent(Settings.ACTION_NFC_SETTINGS));
        });
        all.addView(state);
        all.addView(text(getString(R.string.note), 14, DIM, false));

        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.CENTER);
        row.addView(button(R.string.save, () -> startActivityForResult(
                new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("text/plain")
                        .putExtra(Intent.EXTRA_TITLE, "ez2port-card.txt"), EXPORT)));
        row.addView(button(R.string.bring, () -> startActivityForResult(
                new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), IMPORT)));
        all.addView(row);
        setContentView(all);
    }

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
        new AlertDialog.Builder(this).setMessage(getString(R.string.sure, spaced(now))).setNegativeButton(android.R.string.cancel, null)
                .setPositiveButton(android.R.string.ok, (d, w) -> {
                    toast(Store.put(this, now) ? R.string.brought : R.string.not_saved);
                    showNumber();
                }).show();
    }

    private void showNumber() { number.setText(spaced(Store.id(this))); }

    private static String spaced(byte[] id) { return Card.text(id).replaceAll("(.{4})(?!$)", "$1 "); }

    private void toast(int what) { Toast.makeText(this, what, Toast.LENGTH_LONG).show(); }

    private Button button(int label, Runnable then) {
        Button b = new Button(this);
        b.setText(label);
        b.setOnClickListener(v -> then.run());
        return b;
    }

    @Override
    protected void onResume() {
        super.onResume();
        show();
        Tap.seen = () -> runOnUiThread(() -> {
            say(R.string.read, CYAN);
            state.removeCallbacks(idle);
            state.postDelayed(idle, 3000);
        });
        CardEmulation e = emulation();
        if (e != null) e.setPreferredService(this, new ComponentName(this, Tap.class));
    }

    @Override
    protected void onPause() {
        Tap.seen = null;
        state.removeCallbacks(idle);
        CardEmulation e = emulation();
        if (e != null) e.unsetPreferredService(this);
        super.onPause();
    }

    private CardEmulation emulation() {
        NfcAdapter n = NfcAdapter.getDefaultAdapter(this);
        return n != null && can() ? CardEmulation.getInstance(n) : null;
    }

    private boolean can() {
        return getPackageManager().hasSystemFeature(PackageManager.FEATURE_NFC_HOST_CARD_EMULATION);
    }

    private void show() {
        NfcAdapter n = NfcAdapter.getDefaultAdapter(this);
        if (n == null || !can()) say(R.string.none, RED);
        else if (!n.isEnabled()) say(R.string.off, RED);
        else say(R.string.ready, WHITE);
    }

    private void say(int what, int colour) {
        state.setText(what);
        state.setTextColor(colour);
    }

    private LinearLayout column(int colour, int round) {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER);
        GradientDrawable g = new GradientDrawable();
        g.setColor(colour);
        g.setCornerRadius(dp(round));
        l.setBackground(g);
        return l;
    }

    private TextView text(String s, int size, int colour, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(colour);
        t.setGravity(Gravity.CENTER);
        t.setPadding(dp(8), dp(16), dp(8), dp(16));
        if (bold) t.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        return t;
    }

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
}

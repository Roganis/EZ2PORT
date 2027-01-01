/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.HttpURLConnection;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Collections;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The game on the network, with nothing of Android in it: where it is, and what it answers.
 *  tools/ez2phones.c is the other end. */
final class Cabinet {
    static final int PORT = 5739;
    private static final int MOST = 16 << 20;
    private static final Pattern PLACE = Pattern.compile("(\\d{1,3}(?:\\.\\d{1,3}){3})(?::(\\d{1,5}))?");
    private static final Pattern FOUND = Pattern.compile("EZ2PORT 1 (\\d{1,5})");

    static final class Answer {
        final int status;
        final String type;
        final byte[] body;

        Answer(int status, String type, byte[] body) {
            this.status = status;
            this.type = type;
            this.body = body;
        }
    }

    private Cabinet() {}

    /** What was typed, as address:port - or null. Addresses only: the game answers to no name. */
    static String place(String typed) {
        Matcher m = PLACE.matcher(typed == null ? "" : typed.trim());
        if (!m.matches()) return null;
        for (String n : m.group(1).split("\\.")) if (Integer.parseInt(n) > 255) return null;
        int port = m.group(2) == null ? PORT : Integer.parseInt(m.group(2));
        return port < 1 || port > 65535 ? null : m.group(1) + ":" + port;
    }

    /** One of the pages' requests, and no other, passed on to the game. */
    static boolean passes(String path) {
        return path != null && (path.startsWith("/api/") || path.equals("/disc"));
    }

    static Answer get(String place, String target) {
        HttpURLConnection c = null;
        try {
            c = (HttpURLConnection) new URL("http://" + place + target).openConnection(java.net.Proxy.NO_PROXY);
            c.setConnectTimeout(3000);
            c.setReadTimeout(12000);
            c.setInstanceFollowRedirects(false);
            c.setUseCaches(false);
            int status = c.getResponseCode();
            if (status != 200 && status != 404) return none();
            String type = c.getContentType();
            try (InputStream i = status == 200 ? c.getInputStream() : c.getErrorStream()) {
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                byte[] b = new byte[16384];
                for (int n; i != null && (n = i.read(b)) > 0; ) {
                    if (o.size() + n > MOST) return none();
                    o.write(b, 0, n);
                }
                /* never a page or a script, whatever it says it is */
                return new Answer(status, "image/bmp".equals(type) ? type : "application/json", o.toByteArray());
            }
        } catch (IOException | RuntimeException e) {
            return none();
        } finally {
            if (c != null) c.disconnect();
        }
    }

    static Answer none() { return new Answer(503, "application/json", new byte[0]); }

    /** Asks everybody on the phone's networks; the first game to answer, or null. Takes up to three seconds. */
    static String find() {
        byte[] ask = "EZ2PORT?".getBytes(StandardCharsets.US_ASCII);
        try (DatagramSocket s = new DatagramSocket()) {
            s.setBroadcast(true);
            s.setSoTimeout(700);
            for (int round = 0; round < 4; round++) {
                send(s, ask, InetAddress.getByName("255.255.255.255"));
                for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                    if (!n.isUp() || n.isLoopback()) continue;
                    for (InterfaceAddress a : n.getInterfaceAddresses()) if (a.getBroadcast() != null) send(s, ask, a.getBroadcast());
                }
                DatagramPacket p = new DatagramPacket(new byte[64], 64);
                try {
                    for (;;) {
                        s.receive(p);
                        Matcher m = FOUND.matcher(new String(p.getData(), 0, p.getLength(), StandardCharsets.US_ASCII));
                        String place = m.matches() ? place(p.getAddress().getHostAddress() + ":" + m.group(1)) : null;
                        if (place != null) return place;
                        p.setLength(64);
                    }
                } catch (SocketTimeoutException e) {
                    /* again */
                }
            }
        } catch (IOException | RuntimeException e) {
            /* on no network */
        }
        return null;
    }

    private static void send(DatagramSocket s, byte[] what, InetAddress to) {
        try {
            s.send(new DatagramPacket(what, what.length, new InetSocketAddress(to, PORT)));
        } catch (IOException e) {
            /* that network does not take it */
        }
    }

    /** What the app asks with in place of the card's number: see ez2/phoneapi.h. */
    static String who(String number) { return sha("EZ2PORT phone/" + sha(number).substring(0, 16)); }

    /** A request that changes this player's settings, signed as ez2/phoneapi.h says. */
    static String signed(String number, String query) {
        try {
            javax.crypto.Mac m = javax.crypto.Mac.getInstance("HmacSHA256");
            m.init(new javax.crypto.spec.SecretKeySpec(sha(number).substring(0, 16).getBytes(StandardCharsets.US_ASCII), "HmacSHA256"));
            return query + "&sig=" + hex(m.doFinal(query.getBytes(StandardCharsets.US_ASCII)));
        } catch (java.security.GeneralSecurityException e) {
            throw new IllegalStateException(e);
        }
    }

    private static String hex(byte[] all) {
        StringBuilder o = new StringBuilder();
        for (byte b : all) o.append(String.format("%02x", b & 0xFF));
        return o.toString();
    }

    private static String sha(String s) {
        try {
            return hex(MessageDigest.getInstance("SHA-256").digest(s.getBytes(StandardCharsets.US_ASCII)));
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}

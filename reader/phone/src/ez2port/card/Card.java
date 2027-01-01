/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import java.security.SecureRandom;
import java.util.Arrays;

/** The card itself, with nothing of Android in it: what it is and what it answers. */
final class Card {
    /** F0, then EZ2PORT, as in res/xml/card.xml and the reader's main/pn532.c. */
    private static final byte[] AID = { (byte) 0xF0, 'E', 'Z', '2', 'P', 'O', 'R', 'T' };
    private static final byte[] NOT_FOUND = { 0x6A, (byte) 0x82 };
    static final int SIZE = 8;

    private Card() {}

    /** A new card's number: E2, then 56 bits of chance. */
    static byte[] make() {
        byte[] id = new byte[SIZE];
        new SecureRandom().nextBytes(id);
        id[0] = (byte) 0xE2;
        return id;
    }

    static String text(byte[] id) {
        StringBuilder s = new StringBuilder();
        for (byte b : id) s.append(String.format("%02X", b & 0xFF));
        return s.toString();
    }

    /** What text() wrote, or null if it is no card's number. */
    static byte[] parse(String s) {
        if (s == null || !s.matches("E2[0-9A-F]{14}")) return null;
        byte[] id = new byte[SIZE];
        for (int i = 0; i < SIZE; i++) id[i] = (byte) Integer.parseInt(s.substring(2 * i, 2 * i + 2), 16);
        return id;
    }

    /** A backup file: a line that says what it is, and the number. */
    static String file(byte[] id) { return "EZ2PORT player card\n" + text(id) + "\n"; }

    /** The number in a backup file, or null: one that stands alone on a line, and only one. */
    static byte[] fromFile(String s) {
        byte[] id = null;
        for (String line : s.split("\\R")) {
            byte[] one = parse(line.trim().toUpperCase(java.util.Locale.ROOT));
            if (one == null) continue;
            if (id != null && !Arrays.equals(id, one)) return null;
            id = one;
        }
        return id;
    }

    /** Is this the reader asking for us? 00 A4 04 00, the length, the AID. */
    static boolean asked(byte[] apdu) {
        return apdu != null && apdu.length >= 5 + AID.length && apdu[0] == 0 && apdu[1] == (byte) 0xA4 && apdu[2] == 4
                && apdu[4] == AID.length && Arrays.equals(Arrays.copyOfRange(apdu, 5, 5 + AID.length), AID);
    }

    /** 'E' 'Z', 1, the number, 90 00. */
    static byte[] answer(byte[] apdu, byte[] id) {
        if (!asked(apdu)) return NOT_FOUND;
        byte[] r = new byte[3 + SIZE + 2];
        r[0] = 'E';
        r[1] = 'Z';
        r[2] = 1;
        System.arraycopy(id, 0, r, 3, SIZE);
        r[3 + SIZE] = (byte) 0x90;
        return r;
    }
}

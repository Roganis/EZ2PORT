/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/** The scores as each game last told them (ez2/phoneapi.h, /api/keep), for where there is none: a file a
 *  game, by the name it gives itself. What is in them is the pages' affair. */
final class Kept {
    private static final int MOST = 16 << 20;
    private final File dir;

    Kept(File dir) { this.dir = dir; }

    private File of(String game) {
        return game != null && game.matches("[0-9a-f]{16}") ? new File(dir, game + ".json") : null;
    }

    /** The games' names, with a space between them. */
    synchronized String all() {
        StringBuilder s = new StringBuilder();
        String[] n = dir.list();
        for (String f : n == null ? new String[0] : n)
            if (f.matches("[0-9a-f]{16}\\.json")) s.append(s.length() > 0 ? " " : "").append(f, 0, 16);
        return s.toString();
    }

    /** What one said; "" = nothing. */
    synchronized String read(String game) {
        File f = of(game);
        try {
            return f == null || !f.isFile() || f.length() > MOST ? "" : new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8);
        } catch (IOException e) {
            return "";
        }
    }

    /** All of it or what was there before. */
    synchronized boolean write(String game, String text) {
        File f = of(game), t = new File(dir, "new");
        byte[] b = text == null ? null : text.getBytes(StandardCharsets.UTF_8);
        if (f == null || b == null || b.length > MOST || (!dir.isDirectory() && !dir.mkdirs())) return false;
        try {
            Files.write(t.toPath(), b);
            Files.move(t.toPath(), f.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            return true;
        } catch (IOException e) {
            return false;
        }
    }

    synchronized void drop(String game) {
        File f = of(game);
        if (f != null) f.delete();
    }
}

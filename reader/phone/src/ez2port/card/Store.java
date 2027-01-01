/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import android.content.Context;
import android.content.SharedPreferences;

/** The number is made once and stays, unless another is brought from a backup. */
final class Store {
    private Store() {}

    static synchronized byte[] id(Context c) {
        SharedPreferences p = c.getSharedPreferences("card", Context.MODE_PRIVATE);
        byte[] id = Card.parse(p.getString("id", null));
        if (id == null) {
            id = Card.make();
            put(c, id);
        }
        return id;
    }

    static synchronized boolean put(Context c, byte[] id) {
        return c.getSharedPreferences("card", Context.MODE_PRIVATE).edit().putString("id", Card.text(id)).commit();
    }
}

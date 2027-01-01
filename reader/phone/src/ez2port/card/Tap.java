/* SPDX-License-Identifier: GPL-3.0-or-later
 * Part of EZ2PORT. See ../../LICENSE. */
package ez2port.card;

import android.nfc.cardemulation.HostApduService;
import android.os.Bundle;

/** Android calls this when a reader asks for our AID, whether the app is open or not. */
public final class Tap extends HostApduService {
    static volatile Runnable seen;          /* the open screen, if there is one */

    @Override
    public byte[] processCommandApdu(byte[] apdu, Bundle extras) {
        byte[] r = Card.answer(apdu, Store.id(this));
        Runnable s = seen;
        if (Card.asked(apdu) && s != null) s.run();
        return r;
    }

    @Override
    public void onDeactivated(int reason) {}
}

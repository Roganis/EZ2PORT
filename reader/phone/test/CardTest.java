package ez2port.card;

/** build.sh runs this first: the card against what the reader sends (main/pn532.c). */
final class CardTest {
    static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    public static void main(String[] a) {
        byte[] id = Card.make(), ask = { 0, (byte) 0xA4, 4, 0, 8, (byte) 0xF0, 'E', 'Z', '2', 'P', 'O', 'R', 'T', 0 };
        check(id.length == 8 && id[0] == (byte) 0xE2, "a card's number");
        check(java.util.Arrays.equals(id, Card.parse(Card.text(id))), "written and read back");
        check(!Card.text(id).equals(Card.text(Card.make())), "two phones, two numbers");
        check(Card.parse(null) == null && Card.parse("E2") == null && Card.parse("042233445566AABB") == null, "what is no number");
        check(Card.text(Card.answer(ask, id)).equals("455A01" + Card.text(id) + "9000"), "the answer");
        ask[6] = 'X';
        check(Card.text(Card.answer(ask, id)).equals("6A82"), "another app's name");
        check(Card.text(Card.answer(new byte[] { 0 }, id)).equals("6A82") && Card.text(Card.answer(null, id)).equals("6A82"), "nonsense");
        check(java.util.Arrays.equals(id, Card.fromFile(Card.file(id))), "a backup and back");
        check(java.util.Arrays.equals(id, Card.fromFile("\uFEFFEZ2PORT\r\n  " + Card.text(id).toLowerCase() + " \r\n")), "...edited on Windows");
        check(Card.fromFile("") == null && Card.fromFile("E2010203040506FFAA") == null && Card.fromFile("x E2010203040506FF") == null, "files that are none");
        check(Card.fromFile("E2010203040506FF\nE2010203040506FE") == null, "two cards in one file");
        check("192.168.1.20:5739".equals(Cabinet.place(" 192.168.1.20 ")) && "10.0.0.2:80".equals(Cabinet.place("10.0.0.2:80")), "an address");
        for (String no : new String[] { null, "", "game.example", "1.2.3", "1.2.3.256", "1.2.3.4:0", "1.2.3.4:70000", "1.2.3.4/x", "1.2.3.4:80@b" })
            check(Cabinet.place(no) == null, "no address: " + no);
        check(Cabinet.passes("/api/live") && Cabinet.passes("/disc") && !Cabinet.passes("/ui/app.js") && !Cabinet.passes("//x/api/"), "what is passed on");
        check(Cabinet.who("E2010203040506FF").equals("6e115f071a623fd0fad2ef6beb8465580b4a96205c5406bcc63d4c13f40d4f49"), "who the phone is, as ez2/phoneapi.c has it");
        check(Cabinet.signed("E2010203040506FF", "who=x&nonce=1&NoteSpeed=400").equals("who=x&nonce=1&NoteSpeed=400&sig=5a626f3d7f42bbaf00ff914756b0cfcd61008c4f83251fcdea857dbcb47e353e"), "a signed request");
        System.out.println("card ok");
    }
}

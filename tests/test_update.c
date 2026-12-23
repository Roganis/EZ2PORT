/* The updater's readable half. See ../ez2/update.h.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Part of the EZ2DECOMP port. See ../LICENSE.
 *
 * GitHub's answer, the checksum against FIPS 180's examples, and the names an
 * archive may and may not write. The download, the swap and the restart are
 * test_updater.py's, with the program itself.
 */
#include "../ez2/update.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void check(int cond, const char *what)
{
    printf("%s %s\n", cond ? "ok:  " : "FAIL:", what);
    if (!cond)
        failures++;
}

#define SUM "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789"
#define FROM "https://github.com/Roganis/EZ2PORT/releases/download/"
#define ANSWER(tag, url, sum) \
    "{\"tag_name\":\"" tag "\",\"draft\":false,\"assets\":[" \
    "{\"name\":\"SHA256.txt\",\"size\":9,\"browser_download_url\":\"" FROM "x\"}," \
    "{\"name\":\"EZ2PORT-b2700-windows-x64.zip\",\"size\":7340027,\"digest\":" sum \
    ",\"browser_download_url\":\"" url "\"}]}"

static int parse(const char *j, ez2_update *u, char *err)
{
    return ez2_update_parse(j, strlen(j), "-windows-x64.zip", FROM, u, err, 160);
}

int main(void)
{
    static const char *const kGood[] = { "ez2play", "ez2play.exe", "SDL3.dll",
        "text/strings.fr.ini", "fonts/LICENSE-OFL-FiraSans.txt", "systems.txt" };
    static const char *const kBad[] = { "", "/etc/passwd", "../x", "text/../../x",
        "text//x", "text/", "./x", "C:/x", "text\\x", "system/ranking/a.bin",
        "Sound/x", "ez2port/settings.ini", "EZ2AC.exe", "video", ".hidden",
        "text/a\nb" };
    char err[160], hex[65];
    ez2_update u;
    int i;

    check(parse(ANSWER("b2700", FROM "b2700/EZ2PORT-b2700-windows-x64.zip",
                       "\"sha256:" SUM "\""), &u, err) &&
          u.build == 2700 && u.size == 7340027.0 && strlen(u.sha256) == 64 &&
          strncmp(u.sha256, "0123456789abcdefabcdef", 22) == 0 &&
          strcmp(u.url, FROM "b2700/EZ2PORT-b2700-windows-x64.zip") == 0,
          "a release, its download and its checksum");
    check(!parse(ANSWER("b2701", FROM "x", "\"sha256:" SUM "\""), &u, err) && err[0],
          "a release without this system's download");
    check(!parse(ANSWER("b2700", "https://example.com/x", "\"sha256:" SUM "\""), &u, err),
          "a download from somewhere else");
    check(!parse(ANSWER("b2700", FROM "x", "null"), &u, err),
          "a download without a checksum");
    check(!parse(ANSWER("v1.0", FROM "x", "null"), &u, err) &&
          !parse("{\"message\":\"Not Found\"}", &u, err) && !parse("<html>", &u, err) &&
          !parse("", &u, err), "answers that are no release");

    ez2_sha256_hex("", 0, hex);
    check(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
          "SHA-256 of nothing");
    ez2_sha256_hex("abc", 3, hex);
    check(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
          "SHA-256 of abc");
    ez2_sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, hex);
    check(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0,
          "SHA-256 over two blocks");
    for (i = 0; i < (int)(sizeof kGood / sizeof kGood[0]); i++)
        if (!ez2_update_name_ok(kGood[i])) {
            printf("FAIL: refused %s\n", kGood[i]);
            failures++;
        }
    for (i = 0; i < (int)(sizeof kBad / sizeof kBad[0]); i++)
        if (ez2_update_name_ok(kBad[i])) {
            printf("FAIL: took \"%s\"\n", kBad[i]);
            failures++;
        }
    if (failures == 0)
        puts("test_update: all checks passed");
    return failures ? 1 : 0;
}

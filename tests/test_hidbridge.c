/* test_hidbridge.c - the cabinet's Arduino I/O bridge (EZ2USB/
 * ez2_hid_bridge.ino), by its report descriptor: 24 one-bit LED outputs on
 * report 2, usages 1..24, flat index n-1 - which is what the lights module
 * binds on sight. The report for LED 1 and LED 24 set is {2, 0x01, 0, 0x80}. */
#include "../ez2/hidout.h"
#include <stdio.h>
#include <string.h>

static const unsigned char kDesc[] = {
  0x05, 0x01, 0x09, 0x05, 0xA1, 0x01,
  0x85, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29, 0x20, 0x15, 0x00, 0x25, 0x01,
  0x75, 0x01, 0x95, 0x20, 0x81, 0x02,
  0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x00, 0x26, 0xFF, 0x00,
  0x75, 0x08, 0x95, 0x02, 0x81, 0x02,
  0x85, 0x02, 0x05, 0x08, 0x19, 0x01, 0x29, 0x18, 0x15, 0x00, 0x25, 0x01,
  0x75, 0x01, 0x95, 0x18, 0x91, 0x02,
  0xC0
};

int main(void)
{
    ez2_hid_outputs o;
    unsigned char buf[EZ2_HID_MAX_REPORT_BYTES];
    int n, i, fails = 0, len;

    n = ez2_hid_parse(kDesc, sizeof kDesc, &o);
    printf("outputs: %d (buttons %d, reports %d, ids %d)\n", n, o.button_count, o.report_count, o.uses_ids);
    if (n != 24 || o.button_count != 24 || o.report_count != 1) { puts("FAIL: not 24 one-bit outputs in one report"); fails++; }
    for (i = 0; i < n && i < 24; i++)
        if (o.out[i].usage_page != 0x08 || o.out[i].usage != (unsigned)(i + 1) || o.out[i].report_id != 2 || !o.out[i].is_button) {
            printf("FAIL: output %d is page %x usage %d report %d\n", i, o.out[i].usage_page, o.out[i].usage, o.out[i].report_id);
            fails++; break;
        }
    ez2_hid_out_clear(&o);
    ez2_hid_out_set(&o, 0, 1.0f);
    ez2_hid_out_set(&o, 23, 1.0f);
    len = ez2_hid_out_report(&o, 0, buf, sizeof buf);
    printf("report: len %d bytes %02x %02x %02x %02x\n", len, buf[0], buf[1], buf[2], len > 3 ? buf[3] : 0);
    if (len != 4 || buf[0] != 2 || buf[1] != 0x01 || buf[2] != 0x00 || buf[3] != 0x80) { puts("FAIL: LED 1 and LED 24 do not land in byte 0 bit 0 and byte 2 bit 7"); fails++; }
    puts(fails ? "test_hidbridge: FAIL" : "test_hidbridge: ok");
    return fails ? 1 : 0;
}

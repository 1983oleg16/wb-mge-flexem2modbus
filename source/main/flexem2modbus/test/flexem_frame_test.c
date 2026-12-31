#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../flexem_frame.h"

static int g_failures;

#define CHECK(cond, name)                                                  \
    do {                                                                   \
        if (cond) {                                                        \
            printf("ok: %s\n", (name));                                    \
        } else {                                                           \
            printf("FAIL: %s\n", (name));                                  \
            g_failures++;                                                  \
        }                                                                  \
    } while (0)

static void test_checksum(void)
{
    CHECK(flexem_frame_checksum((const uint8_t *)"E0040301C", sizeof("E0040301C") - 1) == 0xE3,
          "checksum E0040301C -> 0xE3");
    CHECK(flexem_frame_checksum((const uint8_t *)"E0000191A", sizeof("E0000191A") - 1) == 0xE4,
          "checksum E0000191A -> 0xE4");
    CHECK(flexem_frame_checksum((const uint8_t *)"E0041A414", sizeof("E0041A414") - 1) == 0xE7,
          "checksum E0041A414 -> 0xE7");
    CHECK(flexem_frame_checksum((const uint8_t *)"00002040", sizeof("00002040") - 1) == 0x89,
          "checksum 00002040 -> 0x89");
}

static void test_build_read(void)
{
    static const uint8_t expected_4030[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '4', '0', '3', '0', '1', 'C', 0x03, 'E', '3',
    };
    static const uint8_t expected_0019[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '0', '0', '1', '9', '1', 'A', 0x03, 'E', '4',
    };
    static const uint8_t expected_41a4[FLEXEM_READ_FRAME_LEN] = {
        0x02, 'E', '0', '0', '4', '1', 'A', '4', '1', '4', 0x03, 'E', '7',
    };
    uint8_t buf[32];
    int ret;

    ret = flexem_frame_build_read(0x4030, 0x1C, buf, sizeof(buf));
    CHECK(ret == FLEXEM_READ_FRAME_LEN, "build_read 0x4030 x28 returns 13");
    CHECK((ret == FLEXEM_READ_FRAME_LEN) && (memcmp(buf, expected_4030, FLEXEM_READ_FRAME_LEN) == 0),
          "build_read 0x4030 x28 exact bytes");

    ret = flexem_frame_build_read(0x0019, 0x1A, buf, sizeof(buf));
    CHECK((ret == FLEXEM_READ_FRAME_LEN) && (memcmp(buf, expected_0019, FLEXEM_READ_FRAME_LEN) == 0),
          "build_read 0x0019 x26 exact bytes");

    ret = flexem_frame_build_read(0x41A4, 0x14, buf, sizeof(buf));
    CHECK((ret == FLEXEM_READ_FRAME_LEN) && (memcmp(buf, expected_41a4, FLEXEM_READ_FRAME_LEN) == 0),
          "build_read 0x41A4 x20 exact bytes");

    CHECK(flexem_frame_build_read(0x4030, 0x1D, buf, sizeof(buf)) == FLEXEM_FRAME_ERR_BAD_COUNT,
          "build_read count 0x1D -> BAD_COUNT");
    CHECK(flexem_frame_build_read(0x4030, 0x1C, buf, FLEXEM_READ_FRAME_LEN - 1) == FLEXEM_FRAME_ERR_OVERFLOW,
          "build_read out_cap 12 -> OVERFLOW");
    CHECK(flexem_frame_build_read(0x4030, 0x1C, NULL, sizeof(buf)) == FLEXEM_FRAME_ERR_OVERFLOW,
          "build_read out NULL -> OVERFLOW");
}

static void test_parse_response(void)
{
    // Response to E00403004: STX + "00002040" + ETX + "89" -> bytes 00 00 20 40.
    static const uint8_t good[] = {
        0x02, '0', '0', '0', '0', '2', '0', '4', '0', 0x03, '8', '9',
    };
    uint8_t data[16];
    uint8_t frame[sizeof(good)];
    int ret;

    memset(data, 0xAA, sizeof(data));
    ret = flexem_frame_parse_response(good, sizeof(good), data, sizeof(data));
    CHECK(ret == 4, "parse valid response returns 4 bytes");
    CHECK((ret == 4) && (data[0] == 0x00) && (data[1] == 0x00) && (data[2] == 0x20) && (data[3] == 0x40),
          "parse valid response data 00 00 20 40");

    memcpy(frame, good, sizeof(good));
    frame[sizeof(good) - 2] = '0';
    frame[sizeof(good) - 1] = '0';
    CHECK(flexem_frame_parse_response(frame, sizeof(frame), data, sizeof(data)) == FLEXEM_FRAME_ERR_BAD_CHECKSUM,
          "parse bad checksum -> BAD_CHECKSUM");

    memcpy(frame, good, sizeof(good));
    frame[0] = 0x03;
    CHECK(flexem_frame_parse_response(frame, sizeof(frame), data, sizeof(data)) == FLEXEM_FRAME_ERR_BAD_STX,
          "parse bad STX -> BAD_STX");

    memcpy(frame, good, sizeof(good));
    frame[sizeof(good) - 3] = 0x04;
    CHECK(flexem_frame_parse_response(frame, sizeof(frame), data, sizeof(data)) == FLEXEM_FRAME_ERR_BAD_ETX,
          "parse bad ETX -> BAD_ETX");

    {
        uint8_t short_frame[] = { 0x02, '0', '0', 0x03, '8' };

        CHECK(flexem_frame_parse_response(short_frame, sizeof(short_frame), data, sizeof(data))
                  == FLEXEM_FRAME_ERR_SHORT,
              "parse short frame -> SHORT");
    }

    CHECK(flexem_frame_parse_response(good, sizeof(good), data, 3) == FLEXEM_FRAME_ERR_OVERFLOW,
          "parse data_cap 3 -> OVERFLOW");

    CHECK(flexem_frame_parse_response(NULL, sizeof(good), data, sizeof(data)) == FLEXEM_FRAME_ERR_SHORT,
          "parse NULL buf -> SHORT");

    {
        // Body "000" has an odd number of hex chars -> BAD_BODY.
        uint8_t odd_frame[] = { 0x02, '0', '0', '0', 0x03, '0', '0' };

        CHECK(flexem_frame_parse_response(odd_frame, sizeof(odd_frame), data, sizeof(data))
                  == FLEXEM_FRAME_ERR_BAD_BODY,
              "parse odd body -> BAD_BODY");
    }

    {
        // Body "G0" has a non-hex char; checksum("G0") = 0x7A is valid.
        uint8_t nonhex[] = { 0x02, 'G', '0', 0x03, '7', 'A' };

        CHECK(flexem_frame_parse_response(nonhex, sizeof(nonhex), data, sizeof(data))
                  == FLEXEM_FRAME_ERR_BAD_BODY,
              "parse non-hex body -> BAD_BODY");
    }
}

int main(void)
{
    test_checksum();
    test_build_read();
    test_parse_response();

    if (g_failures != 0) {
        printf("\nRESULT: FAIL (%d check(s) failed)\n", g_failures);
        return 1;
    }
    printf("\nRESULT: PASS - all checks passed.\n");
    return 0;
}

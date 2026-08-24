#include "modbus_tcp.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                        \
    do {                                                                        \
        if (!(condition)) {                                                      \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__,   \
                    #condition);                                                 \
            return false;                                                        \
        }                                                                       \
    } while (0)

typedef bool (*test_fn)(void);

typedef struct {
    const uint8_t *data;
    size_t length;
    size_t offset;
    size_t max_chunk;
} memory_reader_t;

typedef struct {
    uint8_t data[MODBUS_TCP_MAX_ADU_SIZE];
    size_t length;
    size_t max_chunk;
} memory_writer_t;

static const uint8_t normal_adu[] = {
    0x12, 0x34, 0xab, 0xcd, 0x00, 0x06, 0x11, 0x03, 0x00, 0x6b, 0x00, 0x03,
};

static ssize_t memory_receive(void *context, void *buffer, size_t length)
{
    memory_reader_t *reader = context;
    if (reader->offset == reader->length) {
        return 0;
    }
    size_t amount = reader->length - reader->offset;
    if (amount > length) {
        amount = length;
    }
    if (amount > reader->max_chunk) {
        amount = reader->max_chunk;
    }
    memcpy(buffer, reader->data + reader->offset, amount);
    reader->offset += amount;
    return (ssize_t)amount;
}

static ssize_t memory_send(void *context, const void *buffer, size_t length)
{
    memory_writer_t *writer = context;
    size_t amount = length;
    if (amount > writer->max_chunk) {
        amount = writer->max_chunk;
    }
    memcpy(writer->data + writer->length, buffer, amount);
    writer->length += amount;
    return (ssize_t)amount;
}

static bool test_normal_parse_and_preservation(void)
{
    modbus_tcp_adu_info_t info;
    CHECK(modbus_tcp_parse_adu(normal_adu, sizeof(normal_adu), &info) ==
          MODBUS_TCP_IO_OK);
    CHECK(info.transaction_id == 0x1234);
    CHECK(info.protocol_id == 0xabcd);
    CHECK(info.length_field == 6);
    CHECK(info.unit_id == 0x11);
    CHECK(info.function_code == 0x03);
    CHECK(info.adu_length == sizeof(normal_adu));

    uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
    size_t received_length = 0;
    memory_reader_t reader = {normal_adu, sizeof(normal_adu), 0, sizeof(normal_adu)};
    CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                      sizeof(received), &received_length) ==
          MODBUS_TCP_IO_OK);
    CHECK(received_length == sizeof(normal_adu));
    CHECK(memcmp(received, normal_adu, sizeof(normal_adu)) == 0);
    return true;
}

static bool test_length_includes_unit_identifier(void)
{
    const uint8_t minimum_adu[] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x02, 0x7f, 0x04};
    modbus_tcp_adu_info_t info;
    CHECK(modbus_tcp_parse_adu(minimum_adu, sizeof(minimum_adu), &info) ==
          MODBUS_TCP_IO_OK);
    CHECK(info.length_field == 2);
    CHECK(info.adu_length == 6U + info.length_field);
    CHECK(info.unit_id == 0x7f);
    CHECK(info.function_code == 0x04);
    return true;
}

static bool test_arbitrary_receive_boundaries(void)
{
    for (size_t chunk = 1; chunk <= sizeof(normal_adu); ++chunk) {
        uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
        size_t received_length = 0;
        memory_reader_t reader = {normal_adu, sizeof(normal_adu), 0, chunk};
        CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                          sizeof(received), &received_length) ==
              MODBUS_TCP_IO_OK);
        CHECK(received_length == sizeof(normal_adu));
        CHECK(memcmp(received, normal_adu, sizeof(normal_adu)) == 0);
    }
    return true;
}

static bool test_multiple_adus_in_one_stream(void)
{
    uint8_t stream[sizeof(normal_adu) * 2];
    memcpy(stream, normal_adu, sizeof(normal_adu));
    memcpy(stream + sizeof(normal_adu), normal_adu, sizeof(normal_adu));
    stream[sizeof(normal_adu)] = 0x56;
    stream[sizeof(normal_adu) + 1] = 0x78;

    memory_reader_t reader = {stream, sizeof(stream), 0, sizeof(stream)};
    for (int index = 0; index < 2; ++index) {
        uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
        size_t received_length = 0;
        CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                          sizeof(received), &received_length) ==
              MODBUS_TCP_IO_OK);
        CHECK(received_length == sizeof(normal_adu));
        CHECK(received[0] == (index == 0 ? 0x12 : 0x56));
    }
    CHECK(reader.offset == sizeof(stream));
    return true;
}

static bool test_partial_sends(void)
{
    memory_writer_t writer = {.max_chunk = 2};
    size_t sent = 0;
    CHECK(modbus_tcp_send_all_with(memory_send, &writer, normal_adu,
                                   sizeof(normal_adu), &sent) == MODBUS_TCP_IO_OK);
    CHECK(sent == sizeof(normal_adu));
    CHECK(writer.length == sizeof(normal_adu));
    CHECK(memcmp(writer.data, normal_adu, sizeof(normal_adu)) == 0);
    return true;
}

static bool test_eof_halfway_through_header(void)
{
    uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
    memory_reader_t reader = {normal_adu, 3, 0, 3};
    CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                      sizeof(received), NULL) ==
          MODBUS_TCP_IO_TRUNCATED);
    return true;
}

static bool test_eof_halfway_through_payload(void)
{
    uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
    memory_reader_t reader = {normal_adu, 9, 0, 9};
    CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                      sizeof(received), NULL) ==
          MODBUS_TCP_IO_TRUNCATED);
    return true;
}

static bool test_invalid_lengths(void)
{
    const uint16_t invalid[] = {0, 1, 255, 0xffff};
    for (size_t index = 0; index < sizeof(invalid) / sizeof(invalid[0]); ++index) {
        uint8_t adu[MODBUS_TCP_MBAP_HEADER_SIZE] = {0};
        adu[4] = (uint8_t)(invalid[index] >> 8);
        adu[5] = (uint8_t)invalid[index];
        CHECK(modbus_tcp_parse_adu(adu, sizeof(adu), NULL) ==
              MODBUS_TCP_IO_INVALID_LENGTH);

        memory_reader_t reader = {adu, sizeof(adu), 0, sizeof(adu)};
        uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
        CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                          sizeof(received), NULL) ==
              MODBUS_TCP_IO_INVALID_LENGTH);
    }
    return true;
}

static bool test_maximum_adu_and_oversize_rejection(void)
{
    uint8_t maximum[MODBUS_TCP_MAX_ADU_SIZE];
    for (size_t index = 0; index < sizeof(maximum); ++index) {
        maximum[index] = (uint8_t)index;
    }
    maximum[4] = 0x00;
    maximum[5] = MODBUS_TCP_MAX_LENGTH_FIELD;

    modbus_tcp_adu_info_t info;
    CHECK(modbus_tcp_parse_adu(maximum, sizeof(maximum), &info) ==
          MODBUS_TCP_IO_OK);
    CHECK(info.adu_length == MODBUS_TCP_MAX_ADU_SIZE);

    memory_reader_t reader = {maximum, sizeof(maximum), 0, 1};
    uint8_t received[MODBUS_TCP_MAX_ADU_SIZE] = {0};
    size_t received_length = 0;
    CHECK(modbus_tcp_receive_adu_with(memory_receive, &reader, received,
                                      sizeof(received), &received_length) ==
          MODBUS_TCP_IO_OK);
    CHECK(received_length == MODBUS_TCP_MAX_ADU_SIZE);
    CHECK(memcmp(maximum, received, sizeof(maximum)) == 0);

    uint8_t oversized_header[MODBUS_TCP_MBAP_HEADER_SIZE] = {0};
    oversized_header[4] = 0x00;
    oversized_header[5] = MODBUS_TCP_MAX_LENGTH_FIELD + 1U;
    CHECK(modbus_tcp_parse_adu(oversized_header, sizeof(oversized_header), NULL) ==
          MODBUS_TCP_IO_INVALID_LENGTH);
    return true;
}

int main(void)
{
    const struct {
        const char *name;
        test_fn function;
    } tests[] = {
        {"normal parse and preservation", test_normal_parse_and_preservation},
        {"MBAP length includes unit identifier", test_length_includes_unit_identifier},
        {"arbitrary receive boundaries", test_arbitrary_receive_boundaries},
        {"multiple ADUs in one stream", test_multiple_adus_in_one_stream},
        {"partial sends", test_partial_sends},
        {"EOF halfway through header", test_eof_halfway_through_header},
        {"EOF halfway through payload", test_eof_halfway_through_payload},
        {"invalid lengths", test_invalid_lengths},
        {"maximum and oversized ADUs", test_maximum_adu_and_oversize_rejection},
    };

    for (size_t index = 0; index < sizeof(tests) / sizeof(tests[0]); ++index) {
        if (!tests[index].function()) {
            fprintf(stderr, "FAILED: %s\n", tests[index].name);
            return EXIT_FAILURE;
        }
        printf("PASS: %s\n", tests[index].name);
    }
    return EXIT_SUCCESS;
}

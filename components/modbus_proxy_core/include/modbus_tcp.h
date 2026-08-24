#pragma once

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MODBUS_TCP_MBAP_HEADER_SIZE 7U
#define MODBUS_TCP_MIN_ADU_SIZE 8U
#define MODBUS_TCP_MAX_ADU_SIZE 260U
#define MODBUS_TCP_MAX_LENGTH_FIELD 254U

typedef ssize_t (*modbus_tcp_recv_fn)(void *context, void *buffer, size_t length);
typedef ssize_t (*modbus_tcp_send_fn)(void *context, const void *buffer, size_t length);

typedef enum {
    MODBUS_TCP_IO_OK = 0,
    MODBUS_TCP_IO_EOF,
    MODBUS_TCP_IO_TRUNCATED,
    MODBUS_TCP_IO_ERROR,
    MODBUS_TCP_IO_INVALID_LENGTH,
} modbus_tcp_io_result_t;

typedef struct {
    uint16_t transaction_id;
    uint16_t protocol_id;
    uint16_t length_field;
    uint8_t unit_id;
    uint8_t function_code;
    size_t adu_length;
} modbus_tcp_adu_info_t;

modbus_tcp_io_result_t modbus_tcp_parse_adu(const uint8_t *adu, size_t available,
                                             modbus_tcp_adu_info_t *info);

modbus_tcp_io_result_t modbus_tcp_recv_exact_with(modbus_tcp_recv_fn receive,
                                                   void *context, void *buffer,
                                                   size_t length, size_t *received);
modbus_tcp_io_result_t modbus_tcp_send_all_with(modbus_tcp_send_fn send_data,
                                                void *context, const void *buffer,
                                                size_t length, size_t *sent);
modbus_tcp_io_result_t modbus_tcp_receive_adu_with(modbus_tcp_recv_fn receive,
                                                   void *context, uint8_t *adu,
                                                   size_t capacity, size_t *adu_length);

modbus_tcp_io_result_t modbus_tcp_recv_exact(int socket_fd, void *buffer,
                                             size_t length, size_t *received);
modbus_tcp_io_result_t modbus_tcp_send_all(int socket_fd, const void *buffer,
                                           size_t length, size_t *sent);
modbus_tcp_io_result_t modbus_tcp_receive_adu(int socket_fd, uint8_t *adu,
                                              size_t capacity, size_t *adu_length);

#ifdef __cplusplus
}
#endif

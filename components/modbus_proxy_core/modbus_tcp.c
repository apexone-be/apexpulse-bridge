#include "modbus_tcp.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/socket.h>

static uint16_t read_be16(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

modbus_tcp_io_result_t modbus_tcp_parse_adu(const uint8_t *adu, size_t available,
                                             modbus_tcp_adu_info_t *info)
{
    if (adu == NULL || available < MODBUS_TCP_MBAP_HEADER_SIZE) {
        return MODBUS_TCP_IO_TRUNCATED;
    }

    const uint16_t length_field = read_be16(&adu[4]);
    if (length_field < 2 || length_field > MODBUS_TCP_MAX_LENGTH_FIELD) {
        return MODBUS_TCP_IO_INVALID_LENGTH;
    }

    const size_t adu_length = 6U + length_field;
    if (adu_length > MODBUS_TCP_MAX_ADU_SIZE) {
        return MODBUS_TCP_IO_INVALID_LENGTH;
    }
    if (available < adu_length) {
        return MODBUS_TCP_IO_TRUNCATED;
    }

    if (info != NULL) {
        info->transaction_id = read_be16(&adu[0]);
        info->protocol_id = read_be16(&adu[2]);
        info->length_field = length_field;
        info->unit_id = adu[6];
        info->function_code = adu[7];
        info->adu_length = adu_length;
    }
    return MODBUS_TCP_IO_OK;
}

modbus_tcp_io_result_t modbus_tcp_recv_exact_with(modbus_tcp_recv_fn receive,
                                                   void *context, void *buffer,
                                                   size_t length, size_t *received)
{
    size_t offset = 0;
    uint8_t *bytes = buffer;

    while (offset < length) {
        const ssize_t result = receive(context, bytes + offset, length - offset);
        if (result > 0) {
            offset += (size_t)result;
            continue;
        }
        if (result == 0) {
            if (received != NULL) {
                *received = offset;
            }
            return offset == 0 ? MODBUS_TCP_IO_EOF : MODBUS_TCP_IO_TRUNCATED;
        }
        if (errno == EINTR) {
            continue;
        }
        if (received != NULL) {
            *received = offset;
        }
        return MODBUS_TCP_IO_ERROR;
    }

    if (received != NULL) {
        *received = offset;
    }
    return MODBUS_TCP_IO_OK;
}

modbus_tcp_io_result_t modbus_tcp_send_all_with(modbus_tcp_send_fn send_data,
                                                void *context, const void *buffer,
                                                size_t length, size_t *sent)
{
    size_t offset = 0;
    const uint8_t *bytes = buffer;

    while (offset < length) {
        const ssize_t result = send_data(context, bytes + offset, length - offset);
        if (result > 0) {
            offset += (size_t)result;
            continue;
        }
        if (result < 0 && errno == EINTR) {
            continue;
        }
        if (sent != NULL) {
            *sent = offset;
        }
        return MODBUS_TCP_IO_ERROR;
    }

    if (sent != NULL) {
        *sent = offset;
    }
    return MODBUS_TCP_IO_OK;
}

modbus_tcp_io_result_t modbus_tcp_receive_adu_with(modbus_tcp_recv_fn receive,
                                                   void *context, uint8_t *adu,
                                                   size_t capacity, size_t *adu_length)
{
    if (adu == NULL || capacity < MODBUS_TCP_MAX_ADU_SIZE) {
        return MODBUS_TCP_IO_ERROR;
    }

    size_t received = 0;
    modbus_tcp_io_result_t result = modbus_tcp_recv_exact_with(
        receive, context, adu, MODBUS_TCP_MBAP_HEADER_SIZE, &received);
    if (result != MODBUS_TCP_IO_OK) {
        return result;
    }

    const uint16_t length_field = read_be16(&adu[4]);
    if (length_field < 2 || length_field > MODBUS_TCP_MAX_LENGTH_FIELD) {
        return MODBUS_TCP_IO_INVALID_LENGTH;
    }

    const size_t total_length = 6U + length_field;
    if (total_length > capacity || total_length > MODBUS_TCP_MAX_ADU_SIZE) {
        return MODBUS_TCP_IO_INVALID_LENGTH;
    }

    const size_t payload_after_header = total_length - MODBUS_TCP_MBAP_HEADER_SIZE;
    result = modbus_tcp_recv_exact_with(receive, context,
                                        adu + MODBUS_TCP_MBAP_HEADER_SIZE,
                                        payload_after_header, &received);
    if (result == MODBUS_TCP_IO_EOF) {
        result = MODBUS_TCP_IO_TRUNCATED;
    }
    if (result == MODBUS_TCP_IO_OK && adu_length != NULL) {
        *adu_length = total_length;
    }
    return result;
}

static ssize_t socket_receive(void *context, void *buffer, size_t length)
{
    const int socket_fd = (int)(intptr_t)context;
    return recv(socket_fd, buffer, length, 0);
}

static ssize_t socket_send(void *context, const void *buffer, size_t length)
{
    const int socket_fd = (int)(intptr_t)context;
    return send(socket_fd, buffer, length, 0);
}

modbus_tcp_io_result_t modbus_tcp_recv_exact(int socket_fd, void *buffer,
                                             size_t length, size_t *received)
{
    return modbus_tcp_recv_exact_with(socket_receive, (void *)(intptr_t)socket_fd,
                                      buffer, length, received);
}

modbus_tcp_io_result_t modbus_tcp_send_all(int socket_fd, const void *buffer,
                                           size_t length, size_t *sent)
{
    return modbus_tcp_send_all_with(socket_send, (void *)(intptr_t)socket_fd,
                                    buffer, length, sent);
}

modbus_tcp_io_result_t modbus_tcp_receive_adu(int socket_fd, uint8_t *adu,
                                              size_t capacity, size_t *adu_length)
{
    return modbus_tcp_receive_adu_with(socket_receive, (void *)(intptr_t)socket_fd,
                                       adu, capacity, adu_length);
}

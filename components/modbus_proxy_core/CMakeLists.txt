idf_component_register(
    SRCS "modbus_tcp.c" "proxy_upstream.c" "proxy_session.c"
         "proxy_client_admission.c"
    INCLUDE_DIRS "include"
    REQUIRES lwip
)

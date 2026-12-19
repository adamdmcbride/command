// libplum and libjuice have functions of the same names (one author, two versions of
// them): in one library those of libplum are called otherwise. Included before
// everything else of it.
#pragma once
#ifndef addr_get_host
#define addr_get_host plum_addr_get_host
#endif
#ifndef addr_get_len
#define addr_get_len plum_addr_get_len
#endif
#ifndef addr_get_port
#define addr_get_port plum_addr_get_port
#endif
#ifndef addr_is_any
#define addr_is_any plum_addr_is_any
#endif
#ifndef addr_is_equal
#define addr_is_equal plum_addr_is_equal
#endif
#ifndef addr_is_local
#define addr_is_local plum_addr_is_local
#endif
#ifndef addr_is_private
#define addr_is_private plum_addr_is_private
#endif
#ifndef addr_is_public
#define addr_is_public plum_addr_is_public
#endif
#ifndef addr_is_temp_inet6
#define addr_is_temp_inet6 plum_addr_is_temp_inet6
#endif
#ifndef addr_map_inet6_v4mapped
#define addr_map_inet6_v4mapped plum_addr_map_inet6_v4mapped
#endif
#ifndef addr_record_is_equal
#define addr_record_is_equal plum_addr_record_is_equal
#endif
#ifndef addr_record_to_string
#define addr_record_to_string plum_addr_record_to_string
#endif
#ifndef addr_resolve
#define addr_resolve plum_addr_resolve
#endif
#ifndef addr_set
#define addr_set plum_addr_set
#endif
#ifndef addr_set_binary
#define addr_set_binary plum_addr_set_binary
#endif
#ifndef addr_set_port
#define addr_set_port plum_addr_set_port
#endif
#ifndef addr_to_string
#define addr_to_string plum_addr_to_string
#endif
#ifndef addr_unmap_inet6_v4mapped
#define addr_unmap_inet6_v4mapped plum_addr_unmap_inet6_v4mapped
#endif
#ifndef client_add_mapping
#define client_add_mapping plum_client_add_mapping
#endif
#ifndef client_create
#define client_create plum_client_create
#endif
#ifndef client_destroy
#define client_destroy plum_client_destroy
#endif
#ifndef client_get_mapping
#define client_get_mapping plum_client_get_mapping
#endif
#ifndef client_interrupt
#define client_interrupt plum_client_interrupt
#endif
#ifndef client_remove_mapping
#define client_remove_mapping plum_client_remove_mapping
#endif
#ifndef client_run
#define client_run plum_client_run
#endif
#ifndef client_run_protocol
#define client_run_protocol plum_client_run_protocol
#endif
#ifndef client_start
#define client_start plum_client_start
#endif
#ifndef client_thread_entry
#define client_thread_entry plum_client_thread_entry
#endif
#ifndef current_timestamp
#define current_timestamp plum_current_timestamp
#endif
#ifndef dummytls_cleanup
#define dummytls_cleanup plum_dummytls_cleanup
#endif
#ifndef dummytls_get_cert
#define dummytls_get_cert plum_dummytls_get_cert
#endif
#ifndef dummytls_get_host
#define dummytls_get_host plum_dummytls_get_host
#endif
#ifndef dummytls_init
#define dummytls_init plum_dummytls_init
#endif
#ifndef dummytls_renew_certs
#define dummytls_renew_certs plum_dummytls_renew_certs
#endif
#ifndef dummytls_set_domain
#define dummytls_set_domain plum_dummytls_set_domain
#endif
#ifndef header_extract
#define header_extract plum_header_extract
#endif
#ifndef http_free
#define http_free plum_http_free
#endif
#ifndef http_perform
#define http_perform plum_http_perform
#endif
#ifndef my_find
#define my_find plum_my_find
#endif
#ifndef natpmp_impl_check_epoch_time
#define natpmp_impl_check_epoch_time plum_natpmp_impl_check_epoch_time
#endif
#ifndef natpmp_impl_map
#define natpmp_impl_map plum_natpmp_impl_map
#endif
#ifndef natpmp_impl_probe
#define natpmp_impl_probe plum_natpmp_impl_probe
#endif
#ifndef natpmp_impl_process_mcast_response
#define natpmp_impl_process_mcast_response plum_natpmp_impl_process_mcast_response
#endif
#ifndef net_get_default_gateway
#define net_get_default_gateway plum_net_get_default_gateway
#endif
#ifndef net_get_default_interface
#define net_get_default_interface plum_net_get_default_interface
#endif
#ifndef noprotocol_cleanup
#define noprotocol_cleanup plum_noprotocol_cleanup
#endif
#ifndef noprotocol_discover
#define noprotocol_discover plum_noprotocol_discover
#endif
#ifndef noprotocol_idle
#define noprotocol_idle plum_noprotocol_idle
#endif
#ifndef noprotocol_init
#define noprotocol_init plum_noprotocol_init
#endif
#ifndef noprotocol_interrupt
#define noprotocol_interrupt plum_noprotocol_interrupt
#endif
#ifndef noprotocol_map
#define noprotocol_map plum_noprotocol_map
#endif
#ifndef noprotocol_unmap
#define noprotocol_unmap plum_noprotocol_unmap
#endif
#ifndef pcp_cleanup
#define pcp_cleanup plum_pcp_cleanup
#endif
#ifndef pcp_discover
#define pcp_discover plum_pcp_discover
#endif
#ifndef pcp_idle
#define pcp_idle plum_pcp_idle
#endif
#ifndef pcp_impl_check_epoch_time
#define pcp_impl_check_epoch_time plum_pcp_impl_check_epoch_time
#endif
#ifndef pcp_impl_map
#define pcp_impl_map plum_pcp_impl_map
#endif
#ifndef pcp_impl_probe
#define pcp_impl_probe plum_pcp_impl_probe
#endif
#ifndef pcp_impl_process_mcast_response
#define pcp_impl_process_mcast_response plum_pcp_impl_process_mcast_response
#endif
#ifndef pcp_init
#define pcp_init plum_pcp_init
#endif
#ifndef pcp_interrupt
#define pcp_interrupt plum_pcp_interrupt
#endif
#ifndef pcp_map
#define pcp_map plum_pcp_map
#endif
#ifndef pcp_natpmp_impl_wait_response
#define pcp_natpmp_impl_wait_response plum_pcp_natpmp_impl_wait_response
#endif
#ifndef pcp_unmap
#define pcp_unmap plum_pcp_unmap
#endif
#ifndef string_extract
#define string_extract plum_string_extract
#endif
#ifndef tcp_connect_socket
#define tcp_connect_socket plum_tcp_connect_socket
#endif
#ifndef tcp_recv
#define tcp_recv plum_tcp_recv
#endif
#ifndef tcp_send
#define tcp_send plum_tcp_send
#endif
#ifndef udp_create_socket
#define udp_create_socket plum_udp_create_socket
#endif
#ifndef udp_get_bound_addr
#define udp_get_bound_addr plum_udp_get_bound_addr
#endif
#ifndef udp_get_local_addr
#define udp_get_local_addr plum_udp_get_local_addr
#endif
#ifndef udp_get_port
#define udp_get_port plum_udp_get_port
#endif
#ifndef udp_recvfrom
#define udp_recvfrom plum_udp_recvfrom
#endif
#ifndef udp_sendto
#define udp_sendto plum_udp_sendto
#endif
#ifndef udp_sendto_self
#define udp_sendto_self plum_udp_sendto_self
#endif
#ifndef udp_set_diffserv
#define udp_set_diffserv plum_udp_set_diffserv
#endif
#ifndef upnp_cleanup
#define upnp_cleanup plum_upnp_cleanup
#endif
#ifndef upnp_discover
#define upnp_discover plum_upnp_discover
#endif
#ifndef upnp_idle
#define upnp_idle plum_upnp_idle
#endif
#ifndef upnp_impl_map
#define upnp_impl_map plum_upnp_impl_map
#endif
#ifndef upnp_impl_probe
#define upnp_impl_probe plum_upnp_impl_probe
#endif
#ifndef upnp_impl_query_control_url
#define upnp_impl_query_control_url plum_upnp_impl_query_control_url
#endif
#ifndef upnp_impl_query_external_addr
#define upnp_impl_query_external_addr plum_upnp_impl_query_external_addr
#endif
#ifndef upnp_impl_unmap
#define upnp_impl_unmap plum_upnp_impl_unmap
#endif
#ifndef upnp_impl_wait_response
#define upnp_impl_wait_response plum_upnp_impl_wait_response
#endif
#ifndef upnp_init
#define upnp_init plum_upnp_init
#endif
#ifndef upnp_interrupt
#define upnp_interrupt plum_upnp_interrupt
#endif
#ifndef upnp_map
#define upnp_map plum_upnp_map
#endif
#ifndef upnp_unmap
#define upnp_unmap plum_upnp_unmap
#endif
#ifndef xml_extract
#define xml_extract plum_xml_extract
#endif
#ifndef xml_find_matching_child
#define xml_find_matching_child plum_xml_find_matching_child
#endif

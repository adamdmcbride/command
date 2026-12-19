#pragma once
// (tests) Where the gateway is: an IPv4 address and ports, instead of this computer's
// own gateway; nothing is then sent to any other address, nothing is listened to but
// on the loopback interface. NULL: the real one.
#ifdef __cplusplus
extern "C" {
#endif
void command_rtc_set_gateway(const char *address, unsigned short pcp_port, unsigned short ssdp_port);
#ifdef __cplusplus
}
#endif

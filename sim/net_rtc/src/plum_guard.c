// What libplum 0.6.0 calls instead of its own functions (see CMakeLists.txt), because
// answers come from a local network that nobody vouches for, and because of what
// reading it found:
//  - it takes answers from anybody: here only from the gateway's address;
//  - the place of an UPnP gateway is an URL in an answer, and may be any computer or
//    name: here only the gateway's own address, no names are looked up;
//  - xml_find_matching_child() returns a pointer into memory it has freed, and the
//    xml functions do not look whether an allocation worked: here their own;
//  - an HTTP answer may be 10 MiB: here 256 KiB; redirections leak their connection:
//    here they are not followed and it is closed;
//  - some failed requests leak their answer: freed here with the next request;
//  - PCP lifetimes are written in the computer's own byte order (two hours become
//    seventeen years): here in the network's;
//  - a lifetime of 0 in an answer makes it ask again at once, without end: here not
//    more often than every 200 ms;
//  - names for addresses by somebody's HTTPS service (dummytls.c) are left out.
#include "plum_guard.h"

#include "addr.h"
#include "dummytls.h"
#include "http.h"
#include "net.h"
#include "pcp.h"
#include "socket.h"
#include "tcp.h"
#include "thread.h"
#include "timestamp.h"
#include "udp.h"
#include "upnp.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MOST_HTTP (256 * 1024)
#define LEAST_BETWEEN 200 // msecs, between requests over UDP

// (all of it but this is libplum's one thread; this is set while there is none)
static int test_gateway = 0;
static struct in_addr test_address;
static unsigned short test_pcp = 0;
static unsigned short test_ssdp = 0;

void command_rtc_set_gateway(const char *address, unsigned short pcp_port, unsigned short ssdp_port) {
	test_gateway = address != NULL && inet_pton(AF_INET, address, &test_address) == 1;
	test_pcp = pcp_port;
	test_ssdp = ssdp_port;
}

static void test_record(addr_record_t *record, unsigned short port) {
	struct sockaddr_in *sin = (struct sockaddr_in *)&record->addr;
	memset(record, 0, sizeof(*record));
	sin->sin_family = AF_INET;
	sin->sin_addr = test_address;
	sin->sin_port = htons(port);
	record->len = sizeof(*sin);
}

int command_rtc_default_gateway(int family, addr_record_t *record) {
	if (!test_gateway)
		return net_get_default_gateway(family, record);
	if (family != AF_INET)
		return -1;
	test_record(record, 0);
	return 0;
}

int command_rtc_default_interface(int family, addr_record_t *record) {
	if (!test_gateway)
		return net_get_default_interface(family, record);
	if (family != AF_INET)
		return -1;
	test_record(record, 0);
	return 0;
}

socket_t command_rtc_udp_create_socket(const udp_socket_config_t *config) {
	udp_socket_config_t own = *config;
	if (test_gateway) {
		own.bind_address = "127.0.0.1";
		own.multicast_group = NULL;
		own.port = 0;
	}
	return udp_create_socket(&own);
}

static int is_gateway(const addr_record_t *record) {
	addr_record_t gateway;
	return command_rtc_default_gateway(AF_INET, &gateway) == 0 && addr_record_is_equal(record, &gateway, false);
}

static timestamp_t sent_at = 0;

int command_rtc_udp_sendto(socket_t sock, const char *data, size_t size, const addr_record_t *dst) {
	timediff_t since = current_timestamp() - sent_at;
	if (since >= 0 && since < LEAST_BETWEEN) {
#ifdef _WIN32
		Sleep((DWORD)(LEAST_BETWEEN - since));
#else
		poll(NULL, 0, (int)(LEAST_BETWEEN - since));
#endif
	}
	sent_at = current_timestamp();
	char request[PCP_MAX_PAYLOAD_LENGTH];
	if (size >= sizeof(struct pcp_request_header) && size <= sizeof(request) && data[0] == PCP_VERSION) {
		memcpy(request, data, size);
		struct pcp_request_header *header = (struct pcp_request_header *)request;
		header->lifetime = htonl(header->lifetime);
		data = request;
	}
	addr_record_t to = *dst;
	if (test_gateway)
		test_record(&to, addr_get_port((const struct sockaddr *)&dst->addr) == UPNP_SSDP_PORT ? test_ssdp : test_pcp);
	return udp_sendto(sock, data, size, &to);
}

// Anybody else's is as if nothing had come (the empty datagram to oneself that wakes
// the thread is none of anybody's).
int command_rtc_udp_recvfrom(socket_t sock, char *buffer, size_t size, addr_record_t *src) {
	int len = udp_recvfrom(sock, buffer, size, src);
	if (len > 0 && !is_gateway(src))
		return 0;
	return len;
}

static size_t http_read = 0;
static int http_connections = 0;
static socket_t http_sock;
static char *http_headers = NULL, *http_body = NULL; // of an answer nobody has freed

// Numbers only, and the gateway's; once in a request.
int command_rtc_addr_resolve(const char *hostname, const char *service, addr_record_t *records, size_t count) {
	if (http_connections++ > 0) {
		closesocket(http_sock);
		return -1;
	}
	struct in_addr address;
	char *end = NULL;
	long port = strtol(service, &end, 10);
	if (count < 1 || inet_pton(AF_INET, hostname, &address) != 1 || end == service || *end != '\0' || port < 1 || port > 65535)
		return -1;
	memset(records, 0, sizeof(*records));
	struct sockaddr_in *sin = (struct sockaddr_in *)&records->addr;
	sin->sin_family = AF_INET;
	sin->sin_addr = address;
	sin->sin_port = htons((uint16_t)port);
	records->len = sizeof(*sin);
	return is_gateway(records) ? 1 : -1;
}

int command_rtc_tcp_recv(socket_t sock, char *buffer, size_t size, timestamp_t end_timestamp) {
	http_sock = sock;
	int len = tcp_recv(sock, buffer, size, end_timestamp);
	if (len > 0 && (http_read += (size_t)len) > MOST_HTTP)
		return TCP_ERR_UNKNOWN;
	return len;
}

int command_rtc_http_perform(const http_request_t *request, http_response_t *response, timestamp_t end_timestamp) {
	free(http_headers);
	free(http_body);
	http_read = 0;
	http_connections = 0;
	const int code = http_perform(request, response, end_timestamp);
	http_headers = code >= 0 ? response->headers : NULL;
	http_body = code >= 0 ? response->body : NULL;
	return code;
}

void command_rtc_http_free(http_response_t *response) {
	http_headers = http_body = NULL;
	http_free(response);
}

// ---- names ----

void dummytls_init(void) {}
void dummytls_cleanup(void) {}
int dummytls_set_domain(const char *domain) { (void)domain; return -1; }
int dummytls_get_host(const struct sockaddr *sa, char *buffer, size_t size) { (void)sa; (void)buffer; (void)size; return -1; }
int dummytls_get_cert(plum_dummytls_cert_type_t type, char *buffer, size_t size) { (void)type; (void)buffer; (void)size; return -1; }
int dummytls_renew_certs(void) { return -1; }

// ---- XML ----

static char *stripped(const char *text) {
	char *out = malloc(strlen(text) + 1);
	if (out == NULL)
		return NULL;
	char *at = out;
	int tag = 0, skip = 0;
	for (; *text != '\0'; ++text) {
		if (*text == '<')
			tag = 1;
		else if (*text == ' ' && tag)
			skip = 1;
		else if (*text == '>')
			tag = skip = 0;
		if (!skip)
			*at++ = *text;
	}
	*at = '\0';
	return out;
}

static const char *after_tag(const char *text, const char *open, const char *tag) {
	const size_t opened = strlen(open), length = strlen(tag);
	for (; *text != '\0'; ++text) {
		if (strncmp(text, open, opened) != 0)
			continue;
		size_t i = 0;
		while (i < length && text[opened + i] != '\0' && tolower((unsigned char)text[opened + i]) == tolower((unsigned char)tag[i]))
			++i;
		if (i == length && text[opened + i] == '>')
			return text + opened + length + 1;
	}
	return NULL;
}

// The inside of the first `tag`: [begin, end) without blanks around it; 0 when none.
static int inside(const char *text, const char *tag, const char **begin, const char **end) {
	*begin = after_tag(text, "<", tag);
	if (*begin == NULL)
		return 0;
	const char *after = after_tag(*begin, "</", tag);
	*end = after != NULL ? after - strlen(tag) - 3 : *begin + strlen(*begin);
	while (*begin < *end && isspace((unsigned char)**begin))
		++*begin;
	while (*begin < *end && isspace((unsigned char)*(*end - 1)))
		--*end;
	return 1;
}

int command_rtc_xml_extract(const char *text, const char *tag, char *buffer, size_t size) {
	char *plain = text != NULL ? stripped(text) : NULL;
	const char *begin, *end;
	int length = -1;
	if (plain != NULL && size > 0 && inside(plain, tag, &begin, &end) && (size_t)(end - begin) < size) {
		length = (int)(end - begin);
		memcpy(buffer, begin, (size_t)length);
		buffer[length] = '\0';
	}
	free(plain);
	return length;
}

// What it returns lives until the next call (libplum reads it before that).
const char *command_rtc_xml_find(const char *text, const char *tag, const char *child, const char *value) {
	static char *plain = NULL;
	free(plain);
	plain = text != NULL ? stripped(text) : NULL;
	const char *at = plain;
	while (at != NULL && (at = after_tag(at, "<", tag)) != NULL) {
		const char *end = after_tag(at, "</", tag);
		const char *begin, *after;
		if (inside(at, child, &begin, &after) && (end == NULL || begin < end) && (size_t)(after - begin) == strlen(value) && strncmp(begin, value, (size_t)(after - begin)) == 0)
			return at;
	}
	return NULL;
}

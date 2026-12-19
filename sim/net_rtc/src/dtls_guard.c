// What libdatachannel calls for mbedtls_ssl_handshake (dtlstransport.cpp only, see
// CMakeLists.txt). With Mbed TLS it checks the other side's certificate in a callback
// and asks for one with MBEDTLS_SSL_VERIFY_OPTIONAL: a client that sends no
// certificate at all is never shown to the callback and gets in. Here a handshake is
// only done when the other side showed a certificate and the same check passes for
// its leaf.
#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"

int command_rtc_ssl_handshake(mbedtls_ssl_context *ssl);

int command_rtc_ssl_handshake(mbedtls_ssl_context *ssl) {
	int ret = mbedtls_ssl_handshake(ssl);
	if (ret != 0)
		return ret;
	const mbedtls_x509_crt *shown = mbedtls_ssl_get_peer_cert(ssl);
	const mbedtls_ssl_config *config = ssl->conf;
	uint32_t flags = 0;
	if (shown == NULL || config->f_vrfy == NULL || config->f_vrfy(config->p_vrfy, (mbedtls_x509_crt *)shown, 0, &flags) != 0) {
		mbedtls_ssl_send_alert_message(ssl, MBEDTLS_SSL_ALERT_LEVEL_FATAL, MBEDTLS_SSL_ALERT_MSG_BAD_CERT);
		return MBEDTLS_ERR_SSL_BAD_CERTIFICATE;
	}
	return 0;
}

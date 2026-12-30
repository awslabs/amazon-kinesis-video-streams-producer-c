
#ifndef __KINESIS_VIDEO_CURL_CALL_INCLUDE_I__
#define __KINESIS_VIDEO_CURL_CALL_INCLUDE_I__

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// CA pem file extension
#define CA_CERT_PEM_FILE_EXTENSION ".pem"

// PQC-first TLS key exchange group list used with the AWS-LC backend. Hybrid ML-KEM groups
// first, classical fallback. Single definition so tests and both curl call sites agree.
#if defined(KVS_USE_AWS_LC_FIPS)
// FIPS variant: plain X25519 is left out. It is not an approved key-agreement algorithm
// (NIST SP 800-56A Rev. 3 covers the NIST prime curves only), and AWS-LC-FIPS exposes it
// as a callable but non-approved service, so offering it could land a connection on a
// non-approved key exchange. The classical fallback is P-256, then P-384; TLS 1.3
// requires P-256 of every implementation (RFC 8446 section 9.1), so no endpoint is lost.
#define KVS_TLS_KEY_EXCHANGE_GROUP_LIST "X25519MLKEM768:SecP256r1MLKEM768:P-256:P-384"
#else
#define KVS_TLS_KEY_EXCHANGE_GROUP_LIST "X25519MLKEM768:SecP256r1MLKEM768:X25519:P-256:P-384"
#endif

// The SDK touches curl's TLS objects through the AWS-LC API only in AWS-LC builds, where the
// bundled libcurl is built against the same AWS-LC. The default OpenSSL build leaves curl's
// TLS session alone: the SDK's OpenSSL and the libcurl in use need not be the same library
// (a system libcurl may use LibreSSL, GnuTLS or another OpenSSL), so reading the session
// there is not valid in general. On Windows curl uses Schannel, and <openssl/ssl.h>
// conflicts with macros from wincrypt.h.
#if defined(KVS_USE_AWS_LC) && !defined(_WIN32)
#define KVS_CURL_TLS_USES_OPENSSL_API

// curl reports its TLS library as "AWS-LC/<version>" when it is built against AWS-LC. The
// SSL_CTX and SSL objects curl hands the SDK belong to curl's TLS library, so the AWS-LC API
// may be used on them only when that library is AWS-LC; configure checks the crypto headers,
// not the libcurl in use.
#define KVS_CURL_AWS_LC_SSL_VERSION_PREFIX "AWS-LC/"
#define KVS_CURL_USES_AWS_LC()                                                                                                                       \
    (curl_version_info(CURLVERSION_NOW)->ssl_version != NULL &&                                                                                      \
     0 == STRNCMP(curl_version_info(CURLVERSION_NOW)->ssl_version, KVS_CURL_AWS_LC_SSL_VERSION_PREFIX, STRLEN(KVS_CURL_AWS_LC_SSL_VERSION_PREFIX)))

CURLcode kvsCurlSslCtxCallback(CURL*, PVOID, PVOID);
#endif
SIZE_T tlsInfoHeaderCallback(PCHAR, SIZE_T, SIZE_T, PVOID);
SIZE_T writeCurlResponseCallback(PCHAR, SIZE_T, SIZE_T, PVOID);
STATUS blockingCurlCall(PRequestInfo, PCallInfo);
STATUS createCurlHeaderList(PRequestInfo, struct curl_slist**);

// The two helpers below are internal and are not part of the public API, so they are declared
// here and not in the public header. src/source/Include_i.h repeats the declarations for the
// producer library, which calls them from Response.c. PUBLIC_API is not what makes them callable
// from there. It is kept so that every declaration of the helpers is identical.

/**
 * @brief Logs the negotiated TLS parameters (protocol version, key exchange group, cipher) of the
 * connection backing a curl easy handle. Emitted as evidence for the post-quantum key exchange
 * campaign (expected group: X25519MLKEM768 once both client and server support it).
 *
 * Must be called from within a curl transfer callback (e.g. header callback), since the TLS
 * session pointer is only valid while the transfer is in progress. No-op for plain HTTP or when
 * the crypto backend does not expose the negotiated group.
 *
 * @param[in] PVOID Active curl easy handle (CURL*)
 */
PUBLIC_API VOID logCurlTlsKeyExchange(PVOID);

/**
 * @brief Checks whether a header line delivered to a curl header callback is the status line of
 * the final (non-1xx) response. Header callbacks use it to call logCurlTlsKeyExchange once per
 * transfer: interim responses such as "100 Continue" also start with "HTTP/".
 *
 * @param[in] PCHAR Header line as passed to the curl header callback (not NULL-terminated)
 * @param[in] SIZE_T Length of the header line in bytes
 *
 * @return TRUE for a final (non-1xx) status line, FALSE otherwise
 */
PUBLIC_API BOOL isCurlFinalHttpStatusLine(PCHAR, SIZE_T);

#ifdef __cplusplus
}
#endif
#endif /* __KINESIS_VIDEO_CURL_CALL_INCLUDE_I__ */

/**
 * Helper functionality for CURL
 */
#define LOG_CLASS "CurlCall"
#include "../Include_i.h"

#if defined(KVS_CURL_TLS_USES_OPENSSL_API)
#include <openssl/ssl.h>
#endif
#if defined(KVS_USE_AWS_LC_FIPS)
#include <openssl/crypto.h> // FIPS_mode()
#endif

BOOL isCurlFinalHttpStatusLine(PCHAR pBuffer, SIZE_T dataSize)
{
    SIZE_T i;

    if (pBuffer == NULL || dataSize < 5 || 0 != STRNCMP(pBuffer, "HTTP/", 5)) {
        return FALSE;
    }

    // Skip the protocol version ("HTTP/1.1", "HTTP/2") and the separator to the status code
    for (i = 5; i < dataSize && pBuffer[i] != ' '; i++) {
    }
    for (; i < dataSize && pBuffer[i] == ' '; i++) {
    }

    // 1xx informational responses (e.g. "100 Continue") precede the final response of the same transfer
    return i < dataSize && pBuffer[i] >= '2' && pBuffer[i] <= '9';
}

/**
 * curl header callback used by blockingCurlCall solely to surface TLS negotiation details.
 * The final (non-1xx) HTTP status line ("HTTP/1.1 200 OK") arrives exactly once per transfer,
 * which makes it a convenient one-shot hook while the TLS session pointer is still valid.
 */
SIZE_T tlsInfoHeaderCallback(PCHAR pBuffer, SIZE_T size, SIZE_T numItems, PVOID customData)
{
    SIZE_T dataSize = size * numItems;
    if (customData != NULL && isCurlFinalHttpStatusLine(pBuffer, dataSize)) {
        logCurlTlsKeyExchange((CURL*) customData);
    }
    return dataSize;
}

#if defined(KVS_USE_AWS_LC) && !defined(_WIN32)
/**
 * curl SSL context callback: pin the TLS key exchange groups to a post-quantum-first list.
 *
 * AWS-LC mainline already defaults to a PQC-first group list, but the AWS-LC-FIPS release
 * branches default to classical-only groups, so an explicit list is required there. The list
 * is set explicitly on both variants so behavior does not depend on upstream defaults; the
 * FIPS variant leaves out plain X25519 (see CurlCall.h). Order: hybrid post-quantum first,
 * classical fallback so endpoints without ML-KEM (including all KVS endpoints today) keep
 * working.
 */
CURLcode kvsCurlSslCtxCallback(CURL* pCurl, PVOID pSslCtx, PVOID pUserData)
{
    UNUSED_PARAM(pCurl);
    UNUSED_PARAM(pUserData);
#if defined(KVS_USE_AWS_LC_FIPS)
    // Built for the FIPS module: never complete a TLS connection through a non-FIPS AWS-LC.
    // createCurlApiCallbacks() refuses to initialise on this mismatch; this is the per-connection
    // backstop for callers that bypass the callbacks provider (blockingCurlCall, the probe sample).
    if (FIPS_mode() != 1) {
        DLOGE("Built with USE_AWS_LC_FIPS but the linked AWS-LC is not in FIPS mode; refusing the TLS connection");
        return CURLE_SSL_CONNECT_ERROR;
    }
#endif
    // pSslCtx belongs to curl's TLS library. Use the AWS-LC API on it only when that library is
    // AWS-LC: a libcurl built against another OpenSSL-family library accepts this callback but
    // its objects are not AWS-LC's, and the calls below would crash instead of failing.
    if (!KVS_CURL_USES_AWS_LC()) {
        DLOGE("libcurl uses %s, not AWS-LC. Build libcurl against the same AWS-LC as the SDK", curl_version_info(CURLVERSION_NOW)->ssl_version);
        return CURLE_SSL_CONNECT_ERROR;
    }
    if (pSslCtx == NULL || 1 != SSL_CTX_set1_groups_list((SSL_CTX*) pSslCtx, KVS_TLS_KEY_EXCHANGE_GROUP_LIST)) {
        DLOGE("Failed to set TLS key exchange groups list");
        return CURLE_SSL_CONNECT_ERROR;
    }
    return CURLE_OK;
}
#endif

VOID logCurlTlsKeyExchange(PVOID pCurlHandle)
{
    CURL* pCurl = (CURL*) pCurlHandle;
    struct curl_tlssessioninfo* pTlsInfo = NULL;

    if (pCurl == NULL) {
        return;
    }

    if (CURLE_OK != curl_easy_getinfo(pCurl, CURLINFO_TLS_SSL_PTR, &pTlsInfo) || pTlsInfo == NULL || pTlsInfo->internals == NULL) {
        // Plain HTTP or TLS pointer not available
        return;
    }

#if defined(KVS_CURL_TLS_USES_OPENSSL_API)
    // curl reports AWS-LC under the OpenSSL backend id; the SSL object is AWS-LC's only when
    // libcurl itself was built against AWS-LC (see KVS_CURL_USES_AWS_LC in CurlCall.h).
    if (pTlsInfo->backend == CURLSSLBACKEND_OPENSSL && KVS_CURL_USES_AWS_LC()) {
        SSL* pSsl = (SSL*) pTlsInfo->internals;
        const CHAR* pGroupName = "unknown";
        UINT16 groupId = SSL_get_group_id(pSsl);
        if (groupId != 0) {
            pGroupName = SSL_get_group_name(groupId);
        }

        DLOGI("TLS negotiated: version=%s keyExchange=%s cipher=%s backend=%s", SSL_get_version(pSsl), pGroupName, SSL_get_cipher_name(pSsl),
              OPENSSL_VERSION_TEXT);
    }
#else
    // Other crypto backends: curl's TLS session is not read, nothing is logged per request.
    UNUSED_PARAM(pTlsInfo);
#endif
}

STATUS blockingCurlCall(PRequestInfo pRequestInfo, PCallInfo pCallInfo)
{
    ENTERS();
    STATUS retStatus = STATUS_SUCCESS;
    CURL* curl = NULL;
    CURLcode res;
    PCHAR url;
    UINT32 httpStatusCode;
    struct curl_slist* pHeaderList = NULL;
    CHAR errorBuffer[CURL_ERROR_SIZE];
    errorBuffer[0] = '\0';
    UINT32 length;
    STAT_STRUCT entryStat;
    BOOL secureConnection;

    CHK(pRequestInfo != NULL && pCallInfo != NULL, STATUS_NULL_ARG);

    // CURL global initialization
    CHK(0 == curl_global_init(CURL_GLOBAL_ALL), STATUS_CURL_LIBRARY_INIT_FAILED);
    curl = curl_easy_init();
    CHK(curl != NULL, STATUS_CURL_INIT_FAILED);

    CHK_STATUS(createCurlHeaderList(pRequestInfo, &pHeaderList));

    // set verification for SSL connections
    CHK_STATUS(requestRequiresSecureConnection(pRequestInfo->url, &secureConnection));
    if (secureConnection) {
        // Use the default cert store at /etc/ssl in most common platforms
        if (pRequestInfo->certPath[0] != '\0') {
            CHK(0 == FSTAT(pRequestInfo->certPath, &entryStat), STATUS_DIRECTORY_ENTRY_STAT_ERROR);

            if (S_ISDIR(entryStat.st_mode)) {
                // Assume it's the path as we have a directory
                curl_easy_setopt(curl, CURLOPT_CAPATH, pRequestInfo->certPath);
            } else {
                // We should check for the extension being PEM
                length = (UINT32) STRNLEN(pRequestInfo->certPath, MAX_PATH_LEN);
                CHK(length > ARRAY_SIZE(CA_CERT_PEM_FILE_EXTENSION), STATUS_INVALID_ARG_LEN);
                CHK(0 == STRCMPI(CA_CERT_PEM_FILE_EXTENSION, &pRequestInfo->certPath[length - ARRAY_SIZE(CA_CERT_PEM_FILE_EXTENSION) + 1]),
                    STATUS_INVALID_CA_CERT_PATH);

                curl_easy_setopt(curl, CURLOPT_CAINFO, pRequestInfo->certPath);
            }
        }

        // Enforce the public cert verification - even though this is the default
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
#if defined(KVS_USE_AWS_LC) && !defined(_WIN32)
        // A libcurl whose TLS library has no SSL_CTX callback (GnuTLS, rustls) rejects this
        // option, and would then do TLS without the settings kvsCurlSslCtxCallback() applies
        CHK_ERR(CURLE_OK == curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, (curl_ssl_ctx_callback) kvsCurlSslCtxCallback),
                STATUS_CURL_PERFORM_FAILED,
                "libcurl uses %s, which cannot apply the AWS-LC TLS settings. Build libcurl against the same AWS-LC as the SDK",
                curl_version_info(CURLVERSION_NOW)->ssl_version);
#endif
    }

    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, pHeaderList);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);
    curl_easy_setopt(curl, CURLOPT_URL, pRequestInfo->url);
    // Only configure a client certificate when one is provided. curl >= 8.x rejects an
    // unrecognized CURLOPT_SSLCERTTYPE ("Unknown") with CURLE_BAD_FUNCTION_ARGUMENT,
    // whereas curl 7.74 silently ignored it.
    if (pRequestInfo->sslCertPath[0] != '\0' && pRequestInfo->certType != SSL_CERTIFICATE_TYPE_NOT_SPECIFIED) {
        curl_easy_setopt(curl, CURLOPT_SSLCERTTYPE, getSslCertNameFromType(pRequestInfo->certType));
        curl_easy_setopt(curl, CURLOPT_SSLCERT, pRequestInfo->sslCertPath);
        curl_easy_setopt(curl, CURLOPT_SSLKEY, pRequestInfo->sslPrivateKeyPath);
    }
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, (curl_write_callback) writeCurlResponseCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, pCallInfo);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, (curl_write_callback) tlsInfoHeaderCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, curl);

    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long) (pRequestInfo->connectionTimeout / HUNDREDS_OF_NANOS_IN_A_MILLISECOND));
    if (pRequestInfo->completionTimeout != SERVICE_CALL_INFINITE_TIMEOUT) {
        curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long) (pRequestInfo->completionTimeout / HUNDREDS_OF_NANOS_IN_A_MILLISECOND));
    }

    // Setting up limits for curl timeout
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, (long) (pRequestInfo->lowSpeedTimeLimit / HUNDREDS_OF_NANOS_IN_A_SECOND));
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, (long) pRequestInfo->lowSpeedLimit);

    res = curl_easy_perform(curl);

    if (res != CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url);
        CHK_ERR(FALSE, STATUS_CURL_PERFORM_FAILED, "Curl perform failed for url %s with result %s : %s ", url, curl_easy_strerror(res), errorBuffer);
    }

    // curl writes a long; go through an intermediary to avoid clobbering adjacent stack on LP64
    long responseCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
    httpStatusCode = (UINT32) responseCode;
    CHK_ERR(httpStatusCode == HTTP_STATUS_CODE_OK, STATUS_CURL_PERFORM_FAILED, "Curl call response failed with http status %lu", httpStatusCode);

CleanUp:

    if (pHeaderList != NULL) {
        curl_slist_free_all(pHeaderList);
    }

    if (curl != NULL) {
        curl_easy_cleanup(curl);
    }

    LEAVES();
    return retStatus;
}

SIZE_T writeCurlResponseCallback(PCHAR pBuffer, SIZE_T size, SIZE_T numItems, PVOID customData)
{
    PCallInfo pCallInfo = (PCallInfo) customData;

    // Does not include the NULL terminator
    SIZE_T dataSize = size * numItems;

    if (pCallInfo == NULL) {
        return CURL_READFUNC_ABORT;
    }

    // Alloc and copy if needed
    PCHAR pNewBuffer = pCallInfo->responseData == NULL
        ? (PCHAR) MEMALLOC(pCallInfo->responseDataLen + dataSize + SIZEOF(CHAR))
        : (PCHAR) REALLOC(pCallInfo->responseData, pCallInfo->responseDataLen + dataSize + SIZEOF(CHAR));
    if (pNewBuffer != NULL) {
        // Append the new data
        MEMCPY((PBYTE) pNewBuffer + pCallInfo->responseDataLen, pBuffer, dataSize);

        pCallInfo->responseData = pNewBuffer;
        pCallInfo->responseDataLen += (UINT32) dataSize;
        pCallInfo->responseData[pCallInfo->responseDataLen] = '\0';
    } else {
        return CURL_READFUNC_ABORT;
    }

    return dataSize;
}

STATUS createCurlHeaderList(PRequestInfo pRequestInfo, struct curl_slist** ppHeaderList)
{
    ENTERS();
    STATUS retStatus = STATUS_SUCCESS;
    struct curl_slist* pHeaderList = NULL;
    PSingleListNode pCurNode;
    UINT64 item;
    PCHAR pCurPtr;
    CHAR headerBuffer[MAX_REQUEST_HEADER_STRING_LEN];
    PRequestHeader pRequestHeader;

    CHK(pRequestInfo != NULL && ppHeaderList != NULL, STATUS_NULL_ARG);

    // Add headers using a temporary buffer accounting for the delimiter
    CHK_STATUS(singleListGetHeadNode(pRequestInfo->pRequestHeaders, &pCurNode));

    // Iterate through the headers
    while (pCurNode != NULL) {
        CHK_STATUS(singleListGetNodeData(pCurNode, &item));
        pRequestHeader = (PRequestHeader) item;
        pCurPtr = headerBuffer;
        MEMCPY(pCurPtr, pRequestHeader->pName, pRequestHeader->nameLen * SIZEOF(CHAR));
        pCurPtr += pRequestHeader->nameLen;
        MEMCPY(pCurPtr, REQUEST_HEADER_DELIMITER, REQUEST_HEADER_DELIMITER_SIZE);
        pCurPtr += REQUEST_HEADER_DELIMITER_SIZE;
        MEMCPY(pCurPtr, pRequestHeader->pValue, pRequestHeader->valueLen * SIZEOF(CHAR));
        pCurPtr += pRequestHeader->valueLen;
        *pCurPtr = '\0';

        pHeaderList = curl_slist_append(pHeaderList, headerBuffer);

        // Iterate
        CHK_STATUS(singleListGetNextNode(pCurNode, &pCurNode));
    }

    *ppHeaderList = pHeaderList;

CleanUp:

    LEAVES();
    return retStatus;
}

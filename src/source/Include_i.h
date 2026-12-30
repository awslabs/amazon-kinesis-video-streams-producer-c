/*******************************************
Main internal include file
*******************************************/
#ifndef __KINESIS_VIDEO_PRODUCER_INCLUDE_I__
#define __KINESIS_VIDEO_PRODUCER_INCLUDE_I__

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

////////////////////////////////////////////////////
// Project forward declarations
////////////////////////////////////////////////////
typedef struct __ConnectionStaleStateMachine ConnectionStaleStateMachine;
typedef ConnectionStaleStateMachine* PConnectionStaleStateMachine;
typedef struct __StreamLatencyStateMachine StreamLatencyStateMachine;
typedef StreamLatencyStateMachine* PStreamLatencyStateMachine;

////////////////////////////////////////////////////
// Project include files
////////////////////////////////////////////////////
#include <com/amazonaws/kinesis/video/cproducer/Include.h>
#include <com/amazonaws/kinesis/video/common/Include.h>

#include <curl/curl.h>

#if defined(KVS_USE_AWS_LC)
// Defined in kvsCommonCurl (Common/Curl/CurlCall.c): pins the TLS key exchange groups
// to a post-quantum-first list. Installed on every secure curl handle.
extern CURLcode kvsCurlSslCtxCallback(CURL*, PVOID, PVOID);
#endif

// Defined in kvsCommonCurl (Common/Curl/CurlCall.c) and documented in Common/Curl/CurlCall.h:
// internal helpers that log the negotiated TLS parameters once per transfer.
extern PUBLIC_API VOID logCurlTlsKeyExchange(PVOID);
extern PUBLIC_API BOOL isCurlFinalHttpStatusLine(PCHAR, SIZE_T);

#if !defined __WINDOWS_BUILD__
#include <signal.h>
#endif

/**
 * Continuous retry state machinery states
 */
typedef enum {
    STREAM_CALLBACK_HANDLING_STATE_NORMAL_STATE,
    STREAM_CALLBACK_HANDLING_STATE_RESET_CONNECTION_STATE,
    STREAM_CALLBACK_HANDLING_STATE_RESET_STREAM_STATE,
    STREAM_CALLBACK_HANDLING_STATE_THROTTLE_PIPELINE_STATE,
    STREAM_CALLBACK_HANDLING_STATE_INFINITE_RETRY_STATE
} STREAM_CALLBACK_HANDLING_STATE;

/**
 * Default stream mapping hash table bucket count/length
 */
#define STREAM_MAPPING_HASH_TABLE_BUCKET_LENGTH 2
#define STREAM_MAPPING_HASH_TABLE_BUCKET_COUNT  100

////////////////////////////////////////////////////
// Project internal includes
////////////////////////////////////////////////////
#include "Request.h"
#include "Response.h"
#include "CallbacksProvider.h"
#include "FileAuthCallbacks.h"
#include "CurlApiCallbacks.h"
#include "DeviceInfoProvider.h"
#include "CallbacksProvider.h"
#include "ConnectionStaleStateMachine.h"
#include "StreamLatencyStateMachine.h"
#include "ContinuousRetryStreamCallbacks.h"
#include "StaticAuthCallbacks.h"
#include "StreamInfoProvider.h"
#include "IotAuthCallback.h"
#include "CredentialProviderAuthCallbacks.h"
#include "FileLoggerPlatformCallbackProvider.h"

////////////////////////////////////////////////////
// Project internal defines
////////////////////////////////////////////////////

////////////////////////////////////////////////////
// Project internal functions
////////////////////////////////////////////////////

#ifdef __cplusplus
}
#endif
#endif /* __KINESIS_VIDEO_PRODUCER_INCLUDE_I__ */

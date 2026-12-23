/*
 * hk_mbedtls_config.h - the Mbed TLS features the kit's MQTT client needs, and no others.
 *
 * A TLS 1.2 and 1.3 CLIENT that checks the broker's certificate: ECDHE key exchange (X25519,
 * P-256, P-384), AES-GCM and ChaCha20-Poly1305, certificates signed with RSA or ECDSA (Let's
 * Encrypt uses both), the server's name (SNI), and the dates on certificates. No server side, no
 * file system (the kit reads a CA file itself), no session resumption.
 *
 * The libraries in ../lib were built with this file (tools/Build-MbedTls.ps1), and hk_mqtt.h
 * includes the headers with it. Change it only together with a rebuild of the libraries: a
 * program compiled against other settings than its libraries misbehaves without an error.
 *
 * One thread uses Mbed TLS (the gateway's), so there is no MBEDTLS_THREADING_C.
 */
#ifndef HK_MBEDTLS_CONFIG_H
#define HK_MBEDTLS_CONFIG_H

/* ---- the system */
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_HAVE_TIME                   /* certificates have dates */
#define MBEDTLS_HAVE_TIME_DATE
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_DEPRECATED_REMOVED

/* ---- random numbers: getrandom(), else /dev/urandom (entropy_poll.c) */
#define MBEDTLS_ENTROPY_C
#define MBEDTLS_CTR_DRBG_C
#define MBEDTLS_PSA_CRYPTO_C                /* TLS 1.3 needs PSA; psa_crypto_init() in hk_mqtt.h */

/* ---- ciphers and hashes */
#define MBEDTLS_CIPHER_C
#define MBEDTLS_MD_C
#define MBEDTLS_AES_C
#define MBEDTLS_GCM_C
#define MBEDTLS_CHACHA20_C
#define MBEDTLS_POLY1305_C
#define MBEDTLS_CHACHAPOLY_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA224_C
#define MBEDTLS_SHA384_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_HKDF_C                      /* TLS 1.3 key schedule */

/* ---- public keys */
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_DP_SECP384R1_ENABLED
#define MBEDTLS_ECP_DP_CURVE25519_ENABLED
#define MBEDTLS_ECDH_C
#define MBEDTLS_ECDSA_C
#define MBEDTLS_RSA_C
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_PKCS1_V21                   /* RSA-PSS: TLS 1.3 signatures with an RSA key */
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_OID_C
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_BASE64_C
#define MBEDTLS_PEM_PARSE_C

/* ---- certificates */
#define MBEDTLS_X509_USE_C
#define MBEDTLS_X509_CRT_PARSE_C

/* ---- TLS, client only */
#define MBEDTLS_SSL_TLS_C
#define MBEDTLS_SSL_CLI_C
#define MBEDTLS_SSL_PROTO_TLS1_2
#define MBEDTLS_SSL_PROTO_TLS1_3
#define MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED
#define MBEDTLS_KEY_EXCHANGE_ECDHE_ECDSA_ENABLED
#define MBEDTLS_KEY_EXCHANGE_ECDHE_RSA_ENABLED
#define MBEDTLS_SSL_SERVER_NAME_INDICATION
#define MBEDTLS_SSL_KEEP_PEER_CERTIFICATE   /* TLS 1.3 in this version requires it */
#define MBEDTLS_SSL_EXTENDED_MASTER_SECRET
#define MBEDTLS_SSL_ALL_ALERT_MESSAGES

/* ---- readable error texts for the log (mbedtls_strerror) */
#define MBEDTLS_ERROR_C

#endif

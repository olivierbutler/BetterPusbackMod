#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <openssl/bio.h>
#include <openssl/conf.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/provider.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        ERR_print_errors_fp(stderr); \
        exit(1); \
    } \
} while (0)

static EVP_PKEY *key;
static X509 *certificate;

static void make_certificate(void)
{
    key = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "prime256v1");
    certificate = X509_new();
    CHECK(key && certificate);
    CHECK(X509_set_version(certificate, 2));
    CHECK(ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1));
    CHECK(X509_gmtime_adj(X509_getm_notBefore(certificate), -60));
    CHECK(X509_gmtime_adj(X509_getm_notAfter(certificate), 86400));
    CHECK(X509_set_pubkey(certificate, key));
    X509_NAME *name = X509_get_subject_name(certificate);
    CHECK(X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
          (const unsigned char *)"bpb-offline.test", -1, -1, 0));
    CHECK(X509_set_issuer_name(certificate, name));
    X509_EXTENSION *san = X509V3_EXT_conf_nid(NULL, NULL,
          NID_subject_alt_name, "DNS:bpb-offline.test");
    CHECK(san && X509_add_ext(certificate, san, -1));
    X509_EXTENSION_free(san);
    CHECK(X509_sign(certificate, key, EVP_sha256()) > 0);
}

static int step(SSL *ssl)
{
    if (SSL_is_init_finished(ssl))
        return 1;
    int result = SSL_do_handshake(ssl);
    if (result == 1)
        return 1;
    int error = SSL_get_error(ssl, result);
    return error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE ? 0 : -1;
}

static void handshake(const char *label, int protocol, int expected_version,
                      int trust, const char *hostname, long expected_error)
{
    SSL_CTX *cc = SSL_CTX_new(TLS_client_method());
    SSL_CTX *sc = SSL_CTX_new(TLS_server_method());
    CHECK(cc && sc);
    if (protocol) {
        CHECK(SSL_CTX_set_min_proto_version(cc, protocol));
        CHECK(SSL_CTX_set_max_proto_version(cc, protocol));
        CHECK(SSL_CTX_set_min_proto_version(sc, protocol));
        CHECK(SSL_CTX_set_max_proto_version(sc, protocol));
    }
    CHECK(SSL_CTX_use_certificate(sc, certificate));
    CHECK(SSL_CTX_use_PrivateKey(sc, key));
    CHECK(SSL_CTX_check_private_key(sc));
    SSL_CTX_set_verify(cc, SSL_VERIFY_PEER, NULL);
    if (trust)
        CHECK(X509_STORE_add_cert(SSL_CTX_get_cert_store(cc), certificate));
    SSL *client = SSL_new(cc), *server = SSL_new(sc);
    CHECK(client && server);
    CHECK(SSL_set1_host(client, hostname));
    BIO *cb = NULL, *sb = NULL;
    CHECK(BIO_new_bio_pair(&cb, 0, &sb, 0));
    SSL_set_bio(client, cb, cb);
    SSL_set_bio(server, sb, sb);
    SSL_set_connect_state(client);
    SSL_set_accept_state(server);

    int c = 0, s = 0;
    for (int i = 0; i < 1000 && (c != 1 || s != 1); ++i) {
        c = step(client);
        if (c < 0)
            break;
        s = step(server);
        if (s < 0)
            break;
    }
    long verification = SSL_get_verify_result(client);
    if (expected_error != X509_V_OK) {
        CHECK(c < 0 && verification == expected_error);
        printf("HANDSHAKE %s rejected %ld\n", label, verification);
        ERR_clear_error();
    } else {
        CHECK(c == 1 && s == 1 && verification == X509_V_OK);
        CHECK(SSL_version(client) == expected_version);
        char buffer[5];
        CHECK(SSL_write(client, "ping", 4) == 4);
        CHECK(SSL_read(server, buffer, sizeof(buffer)) == 4);
        CHECK(memcmp(buffer, "ping", 4) == 0);
        printf("HANDSHAKE %s %s %s verified\n", label,
               SSL_get_version(client), SSL_get_cipher_name(client));
    }
    SSL_free(client);
    SSL_free(server);
    SSL_CTX_free(cc);
    SSL_CTX_free(sc);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    int override = strcmp(argv[1], "override") == 0;
    CHECK(override || strcmp(argv[1], "default") == 0);
    const char *env = getenv("OPENSSL_CONF");
    char *config = CONF_get1_default_config_file();
    CHECK(config);
    CHECK(override ? (env && strcmp(env, config) == 0) : env == NULL);
    printf("PATH config %s\n", config);
    printf("PATH openssldir %s\n", OPENSSL_info(OPENSSL_INFO_CONFIG_DIR));
    printf("PATH enginesdir %s\n", OPENSSL_info(OPENSSL_INFO_ENGINES_DIR));
    printf("PATH modulesdir %s\n", OPENSSL_info(OPENSSL_INFO_MODULES_DIR));
    printf("PATH certfile %s\n", X509_get_default_cert_file());
    printf("PATH certdir %s\n", X509_get_default_cert_dir());
    OPENSSL_free(config);

    CHECK(curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK);
    CURL *curl = curl_easy_init();
    CHECK(curl);
    char *cafile = NULL, *capath = NULL;
    CHECK(curl_easy_getinfo(curl, CURLINFO_CAINFO, &cafile) == CURLE_OK);
    CHECK(curl_easy_getinfo(curl, CURLINFO_CAPATH, &capath) == CURLE_OK);
    const curl_version_info_data *version = curl_version_info(CURLVERSION_NOW);
    printf("CURL %s %s CAfile=%s CApath=%s features=%x\n", version->version,
           version->ssl_version, cafile ? cafile : "(none)",
           capath ? capath : "(none)", (unsigned)version->features);
    curl_easy_cleanup(curl);
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    CHECK(ctx && OSSL_PROVIDER_available(NULL, "default"));
    printf("PROFILE %s min=%x max=%x level=%d options=%llx fips=%d\n",
           OpenSSL_version(OPENSSL_VERSION), (unsigned)SSL_CTX_get_min_proto_version(ctx),
           (unsigned)SSL_CTX_get_max_proto_version(ctx), SSL_CTX_get_security_level(ctx),
           (unsigned long long)SSL_CTX_get_options(ctx),
           EVP_default_properties_is_fips_enabled(NULL));
    if (override) {
        CHECK(SSL_CTX_get_min_proto_version(ctx) == TLS1_2_VERSION);
        CHECK(SSL_CTX_get_max_proto_version(ctx) == TLS1_2_VERSION);
    }
    STACK_OF(SSL_CIPHER) *ciphers = SSL_CTX_get_ciphers(ctx);
    CHECK(ciphers && sk_SSL_CIPHER_num(ciphers) > 0);
    for (int i = 0; i < sk_SSL_CIPHER_num(ciphers); ++i)
        printf("CIPHER %s\n", SSL_CIPHER_get_name(sk_SSL_CIPHER_value(ciphers, i)));
    SSL_CTX_free(ctx);

    make_certificate();
    handshake("default", 0, override ? TLS1_2_VERSION : TLS1_3_VERSION,
              1, "bpb-offline.test", X509_V_OK);
    if (!override) {
        handshake("tls12", TLS1_2_VERSION, TLS1_2_VERSION,
                  1, "bpb-offline.test", X509_V_OK);
        handshake("tls13", TLS1_3_VERSION, TLS1_3_VERSION,
                  1, "bpb-offline.test", X509_V_OK);
    }
    handshake("untrusted", 0, 0, 0, "bpb-offline.test",
              X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT);
    handshake("hostname", 0, 0, 1, "mismatch.test", X509_V_ERR_HOSTNAME_MISMATCH);
    X509_free(certificate);
    EVP_PKEY_free(key);
    curl_global_cleanup();
    puts("PASS");
    return 0;
}

#define _POSIX_C_SOURCE 200809L

#include "auth.h"

#include <microhttpd.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <arpa/inet.h>
#include <ctype.h>
#include <pthread.h>
#include <sys/socket.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define AUTH_PASSWORD_ITERATIONS 600000
#define AUTH_PASSWORD_HASH_BYTES 32
#define AUTH_SESSION_SECONDS (8 * 60 * 60)
#define AUTH_COOKIE_NAME "__Host-bms_session"
#define AUTH_CSRF_COOKIE_NAME "__Host-bms_csrf"
#define AUTH_TOKEN_BYTES 32
#define AUTH_HEX_SIZE (AUTH_TOKEN_BYTES * 2 + 1)

static char configured_username[129];
static unsigned char password_salt[16];
static unsigned char password_digest[AUTH_PASSWORD_HASH_BYTES];
static unsigned char session_secret[64];
static size_t session_secret_length;
static bool auth_ready;
static char trusted_proxy_secret[129];
static size_t trusted_proxy_secret_length;

#define AUTH_RATE_BUCKETS 64
#define AUTH_RATE_WINDOW_SECONDS 900
#define AUTH_RATE_MAX_FAILURES 5

#define AUTH_REVOKED_SESSION_CAPACITY 4096
typedef struct {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    time_t expires_at;
    bool occupied;
} RevokedSession;
static RevokedSession revoked_sessions[AUTH_REVOKED_SESSION_CAPACITY];
static pthread_mutex_t revoked_sessions_lock = PTHREAD_MUTEX_INITIALIZER;

static bool session_digest(const char *token, unsigned char digest[SHA256_DIGEST_LENGTH])
{
    unsigned int length = 0;
    return EVP_Digest(token, strlen(token), digest, &length, EVP_sha256(), NULL) == 1
        && length == SHA256_DIGEST_LENGTH;
}

static bool session_is_revoked(const unsigned char digest[SHA256_DIGEST_LENGTH])
{
    bool revoked = false;
    time_t now = time(NULL);
    pthread_mutex_lock(&revoked_sessions_lock);
    for (size_t i = 0; i < AUTH_REVOKED_SESSION_CAPACITY; i++) {
        RevokedSession *entry = &revoked_sessions[i];
        if (entry->occupied && entry->expires_at <= now) OPENSSL_cleanse(entry, sizeof(*entry));
        if (entry->occupied && CRYPTO_memcmp(entry->digest, digest, SHA256_DIGEST_LENGTH) == 0)
            revoked = true;
    }
    pthread_mutex_unlock(&revoked_sessions_lock);
    return revoked;
}


typedef struct {
    char address[INET6_ADDRSTRLEN];
    time_t window_started;
    unsigned int failures;
} LoginRateBucket;

static LoginRateBucket login_buckets[AUTH_RATE_BUCKETS];
static pthread_mutex_t login_rate_lock = PTHREAD_MUTEX_INITIALIZER;

static bool trusted_proxy_client_address(
    struct MHD_Connection *connection,
    char output[INET6_ADDRSTRLEN]
)
{
    const char *provided_secret;
    const char *client_ip;
    size_t provided_length;
    struct in_addr ipv4;
    struct in6_addr ipv6;

    if (trusted_proxy_secret_length == 0) return false;
    provided_secret = MHD_lookup_connection_value(connection, MHD_HEADER_KIND, "X-BMS-Proxy-Token");
    client_ip = MHD_lookup_connection_value(connection, MHD_HEADER_KIND, "X-BMS-Client-IP");
    if (provided_secret == NULL || client_ip == NULL) return false;

    provided_length = strlen(provided_secret);
    if (provided_length != trusted_proxy_secret_length ||
        CRYPTO_memcmp(provided_secret, trusted_proxy_secret, trusted_proxy_secret_length) != 0 ||
        strlen(client_ip) >= INET6_ADDRSTRLEN) {
        return false;
    }

    if (inet_pton(AF_INET, client_ip, &ipv4) == 1)
        return inet_ntop(AF_INET, &ipv4, output, INET6_ADDRSTRLEN) != NULL;
    if (inet_pton(AF_INET6, client_ip, &ipv6) == 1)
        return inet_ntop(AF_INET6, &ipv6, output, INET6_ADDRSTRLEN) != NULL;
    return false;
}

static bool client_address(
    struct MHD_Connection *connection,
    char output[INET6_ADDRSTRLEN]
)
{
    const union MHD_ConnectionInfo *info;
    const struct sockaddr *address;

    if (trusted_proxy_client_address(connection, output)) return true;

    info = MHD_get_connection_info(connection, MHD_CONNECTION_INFO_CLIENT_ADDRESS);
    if (info == NULL || info->client_addr == NULL) return false;
    address = info->client_addr;

    if (address->sa_family == AF_INET) {
        const struct sockaddr_in *ipv4 = (const struct sockaddr_in *)address;
        return inet_ntop(AF_INET, &ipv4->sin_addr, output, INET6_ADDRSTRLEN) != NULL;
    }
    if (address->sa_family == AF_INET6) {
        const struct sockaddr_in6 *ipv6 = (const struct sockaddr_in6 *)address;
        return inet_ntop(AF_INET6, &ipv6->sin6_addr, output, INET6_ADDRSTRLEN) != NULL;
    }
    return false;
}

static LoginRateBucket *rate_bucket_for(const char *address)
{
    size_t slot = 0;

    for (const unsigned char *p = (const unsigned char *)address; *p != 0; p++) {
        slot = (slot * 33U + (size_t)*p) % AUTH_RATE_BUCKETS;
    }

    if (strcmp(login_buckets[slot].address, address) != 0) {
        (void)snprintf(login_buckets[slot].address,
                       sizeof(login_buckets[slot].address), "%s", address);
        login_buckets[slot].window_started = time(NULL);
        login_buckets[slot].failures = 0;
    }

    return &login_buckets[slot];
}

static bool constant_time_equal(
    const unsigned char *left,
    const unsigned char *right,
    size_t length
)
{
    return CRYPTO_memcmp(left, right, length) == 0;
}

static bool to_hex(
    const unsigned char *input,
    size_t input_length,
    char *output,
    size_t output_size
)
{
    static const char digits[] = "0123456789abcdef";

    if (output_size < input_length * 2 + 1) {
        return false;
    }

    for (size_t index = 0; index < input_length; index++) {
        output[index * 2] = digits[input[index] >> 4];
        output[index * 2 + 1] = digits[input[index] & 0x0f];
    }

    output[input_length * 2] = '\0';
    return true;
}

static int hex_value(char value)
{
    if (value >= '0' && value <= '9') {
        return value - '0';
    }

    value = (char)tolower((unsigned char)value);

    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }

    return -1;
}

static bool from_hex(
    const char *input,
    unsigned char *output,
    size_t output_length
)
{
    if (strlen(input) != output_length * 2) {
        return false;
    }

    for (size_t index = 0; index < output_length; index++) {
        int high = hex_value(input[index * 2]);
        int low = hex_value(input[index * 2 + 1]);

        if (high < 0 || low < 0) {
            return false;
        }

        output[index] = (unsigned char)((high << 4) | low);
    }

    return true;
}

static bool read_cookie(
    struct MHD_Connection *connection,
    const char *cookie_name,
    char *output,
    size_t output_size
);

static bool derive_csrf_token(
    const char *session_cookie,
    char *output,
    size_t output_size
)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_length = 0;
    char payload[384];
    int payload_length;
    bool success = false;

    if (session_cookie == NULL || output == NULL || output_size < AUTH_HEX_SIZE
        || session_secret_length == 0) {
        return false;
    }

    payload_length = snprintf(payload, sizeof(payload), "bms-csrf-v1:%s", session_cookie);
    if (payload_length < 0 || (size_t)payload_length >= sizeof(payload)) {
        OPENSSL_cleanse(payload, sizeof(payload));
        return false;
    }

    if (HMAC(EVP_sha256(), session_secret, (int)session_secret_length,
             (const unsigned char *)payload, (size_t)payload_length,
             digest, &digest_length) != NULL
        && digest_length == AUTH_TOKEN_BYTES
        && to_hex(digest, AUTH_TOKEN_BYTES, output, output_size)) {
        success = true;
    }

    OPENSSL_cleanse(payload, sizeof(payload));
    OPENSSL_cleanse(digest, sizeof(digest));
    return success;
}

static bool session_csrf_cookie_matches(
    struct MHD_Connection *connection,
    char *csrf_token,
    size_t csrf_token_size
)
{
    char session_cookie[320];
    char expected[AUTH_HEX_SIZE];
    bool valid = false;

    if (!read_cookie(connection, AUTH_COOKIE_NAME, session_cookie, sizeof(session_cookie))
        || !read_cookie(connection, AUTH_CSRF_COOKIE_NAME, csrf_token, csrf_token_size)
        || !derive_csrf_token(session_cookie, expected, sizeof(expected))) {
        OPENSSL_cleanse(session_cookie, sizeof(session_cookie));
        OPENSSL_cleanse(expected, sizeof(expected));
        return false;
    }

    valid = strlen(csrf_token) == 64
        && CRYPTO_memcmp(csrf_token, expected, 64) == 0;
    OPENSSL_cleanse(session_cookie, sizeof(session_cookie));
    OPENSSL_cleanse(expected, sizeof(expected));
    if (!valid) OPENSSL_cleanse(csrf_token, csrf_token_size);
    return valid;
}

static bool read_cookie(
    struct MHD_Connection *connection,
    const char *cookie_name,
    char *output,
    size_t output_size
)
{
    const char *cookie_value;
    size_t value_length;

    cookie_value = MHD_lookup_connection_value(
        connection,
        MHD_COOKIE_KIND,
        cookie_name
    );

    if (cookie_value == NULL || output_size == 0) {
        return false;
    }

    value_length = strlen(cookie_value);

    if (value_length == 0 || value_length >= output_size
        || strpbrk(cookie_value, ";,") != NULL) {
        return false;
    }

    memcpy(output, cookie_value, value_length + 1);
    return true;
}

static bool session_signature(
    const char *payload,
    unsigned char signature[EVP_MAX_MD_SIZE],
    unsigned int *signature_length
)
{
    return HMAC(
        EVP_sha256(),
        session_secret,
        (int)session_secret_length,
        (const unsigned char *)payload,
        strlen(payload),
        signature,
        signature_length
    ) != NULL;
}

bool auth_init(const char *username, const char *password, const char *secret)
{
    unsigned char boot_nonce[32];
    unsigned int derived_secret_length = 0;

    if (username == NULL || password == NULL || secret == NULL
        || username[0] == '\0' || password[0] == '\0'
        || strlen(username) > 128 || strlen(password) < 12 || strlen(password) > 1024
        || strlen(secret) < 32 || strlen(secret) > sizeof(session_secret)) {
        return false;
    }

    for (const unsigned char *p = (const unsigned char *)username; *p != 0; p++) {
        if (!isalnum(*p) && *p != '_' && *p != '-' && *p != '.') {
            return false;
        }
    }

    if (RAND_bytes(password_salt, (int)sizeof(password_salt)) != 1) {
        return false;
    }

    if (PKCS5_PBKDF2_HMAC(
            password,
            (int)strlen(password),
            password_salt,
            (int)sizeof(password_salt),
            AUTH_PASSWORD_ITERATIONS,
            EVP_sha256(),
            (int)sizeof(password_digest),
            password_digest
        ) != 1) {
        return false;
    }

    if (RAND_bytes(boot_nonce, (int)sizeof(boot_nonce)) != 1
        || HMAC(EVP_sha256(), secret, (int)strlen(secret),
                boot_nonce, sizeof(boot_nonce), session_secret,
                &derived_secret_length) == NULL
        || derived_secret_length != SHA256_DIGEST_LENGTH) {
        OPENSSL_cleanse(boot_nonce, sizeof(boot_nonce));
        OPENSSL_cleanse(session_secret, sizeof(session_secret));
    OPENSSL_cleanse(trusted_proxy_secret, sizeof(trusted_proxy_secret));
    trusted_proxy_secret_length = 0;
        return false;
    }

    OPENSSL_cleanse(boot_nonce, sizeof(boot_nonce));
    memcpy(configured_username, username, strlen(username) + 1);
    session_secret_length = derived_secret_length;
    auth_ready = true;

    return true;
}

bool auth_set_trusted_proxy_secret(const char *secret)
{
    size_t length;
    if (secret == NULL || secret[0] == '\0') {
        OPENSSL_cleanse(trusted_proxy_secret, sizeof(trusted_proxy_secret));
        trusted_proxy_secret_length = 0;
        return true;
    }
    length = strlen(secret);
    if (length < 32 || length > 128) return false;
    OPENSSL_cleanse(trusted_proxy_secret, sizeof(trusted_proxy_secret));
    memcpy(trusted_proxy_secret, secret, length);
    trusted_proxy_secret_length = length;
    return true;
}

bool auth_create_session(
    const char *username,
    char *session_cookie,
    size_t session_cookie_size,
    char *csrf_cookie,
    size_t csrf_cookie_size
)
{
    unsigned char nonce[AUTH_TOKEN_BYTES];
    unsigned char signature[EVP_MAX_MD_SIZE];
    unsigned int signature_length = 0;
    char nonce_hex[AUTH_HEX_SIZE];
    char payload[160];
    char signature_hex[EVP_MAX_MD_SIZE * 2 + 1];
    int payload_length;
    time_t expires_at;

    if (!auth_ready || username == NULL
        || strcmp(username, configured_username) != 0
        || RAND_bytes(nonce, (int)sizeof(nonce)) != 1
        ) {
        return false;
    }

    if (csrf_cookie_size < AUTH_HEX_SIZE
        || session_cookie_size < 256
        || !to_hex(nonce, sizeof(nonce), nonce_hex, sizeof(nonce_hex))
        ) {
        return false;
    }

    expires_at = time(NULL) + AUTH_SESSION_SECONDS;
    payload_length = snprintf(
        payload,
        sizeof(payload),
        "%s.%lld.%s",
        configured_username,
        (long long)expires_at,
        nonce_hex
    );

    if (payload_length < 0 || (size_t)payload_length >= sizeof(payload)
        || !session_signature(payload, signature, &signature_length)
        || !to_hex(
            signature,
            signature_length,
            signature_hex,
            sizeof(signature_hex)
        )) {
        return false;
    }

    if (snprintf(
            session_cookie,
            session_cookie_size,
            "%s.%s",
            payload,
            signature_hex
        ) >= (int)session_cookie_size
        || !derive_csrf_token(session_cookie, csrf_cookie, csrf_cookie_size)) {
        OPENSSL_cleanse(session_cookie, session_cookie_size);
        return false;
    }

    OPENSSL_cleanse(nonce, sizeof(nonce));
    OPENSSL_cleanse(signature, sizeof(signature));
    return true;
}

bool auth_read_session(
    struct MHD_Connection *connection,
    char *username,
    size_t username_size
)
{
    char token[320];
    char payload[160];
    unsigned char expected_signature[EVP_MAX_MD_SIZE];
    unsigned char provided_signature[EVP_MAX_MD_SIZE];
    unsigned char token_digest[SHA256_DIGEST_LENGTH];
    unsigned int expected_length = 0;
    char *signature_separator;
    char *username_separator;
    char *expiry_separator;
    char *end = NULL;
    long long expires_at;
    size_t payload_length;

    if (!auth_ready || !read_cookie(
            connection,
            AUTH_COOKIE_NAME,
            token,
            sizeof(token)
        )) {
        return false;
    }

    if (!session_digest(token, token_digest)) return false;

    signature_separator = strrchr(token, '.');

    if (signature_separator == NULL
        || strlen(signature_separator + 1) != 64
        || !from_hex(signature_separator + 1, provided_signature, 32)) {
        return false;
    }

    *signature_separator = '\0';
    payload_length = strlen(token);

    if (payload_length >= sizeof(payload)) {
        return false;
    }

    memcpy(payload, token, payload_length + 1);
    username_separator = strchr(payload, '.');

    if (username_separator == NULL) {
        return false;
    }

    expiry_separator = strchr(username_separator + 1, '.');

    if (expiry_separator == NULL
        || strlen(expiry_separator + 1) != 64
        || (size_t)(username_separator - payload) >= username_size) {
        return false;
    }

    *username_separator = '\0';
    *expiry_separator = '\0';
    expires_at = strtoll(username_separator + 1, &end, 10);

    if (end == username_separator + 1 || *end != '\0'
        || expires_at <= (long long)time(NULL)
        || expires_at > (long long)time(NULL) + AUTH_SESSION_SECONDS
        || strcmp(payload, configured_username) != 0
        || !session_signature(token, expected_signature, &expected_length)
        || expected_length != 32
        || !constant_time_equal(expected_signature, provided_signature, 32)
        || session_is_revoked(token_digest)) {
        OPENSSL_cleanse(expected_signature, sizeof(expected_signature));
        return false;
    }

    memcpy(username, payload, strlen(payload) + 1);
    OPENSSL_cleanse(expected_signature, sizeof(expected_signature));
    OPENSSL_cleanse(provided_signature, sizeof(provided_signature));
    OPENSSL_cleanse(token_digest, sizeof(token_digest));
    return true;
}


bool auth_revoke_session(struct MHD_Connection *connection)
{
    char username[129];
    char token[320];
    unsigned char digest[SHA256_DIGEST_LENGTH];
    time_t now = time(NULL);
    size_t slot = AUTH_REVOKED_SESSION_CAPACITY;

    if (!auth_read_session(connection, username, sizeof(username))
        || !read_cookie(connection, AUTH_COOKIE_NAME, token, sizeof(token))
        || !session_digest(token, digest)) {
        OPENSSL_cleanse(token, sizeof(token));
        OPENSSL_cleanse(digest, sizeof(digest));
        return false;
    }

    pthread_mutex_lock(&revoked_sessions_lock);
    for (size_t i = 0; i < AUTH_REVOKED_SESSION_CAPACITY; i++) {
        RevokedSession *entry = &revoked_sessions[i];
        if (entry->occupied && entry->expires_at <= now) OPENSSL_cleanse(entry, sizeof(*entry));
        if (!entry->occupied && slot == AUTH_REVOKED_SESSION_CAPACITY) slot = i;
        if (entry->occupied && CRYPTO_memcmp(entry->digest, digest, sizeof(digest)) == 0) {
            slot = i;
            break;
        }
    }
    if (slot < AUTH_REVOKED_SESSION_CAPACITY) {
        memcpy(revoked_sessions[slot].digest, digest, sizeof(digest));
        revoked_sessions[slot].expires_at = now + AUTH_SESSION_SECONDS;
        revoked_sessions[slot].occupied = true;
    }
    pthread_mutex_unlock(&revoked_sessions_lock);

    OPENSSL_cleanse(token, sizeof(token));
    OPENSSL_cleanse(digest, sizeof(digest));
    OPENSSL_cleanse(username, sizeof(username));
    return slot < AUTH_REVOKED_SESSION_CAPACITY;
}

bool auth_verify_credentials(const char *username, const char *password)
{
    unsigned char candidate[AUTH_PASSWORD_HASH_BYTES];
    int result;

    if (!auth_ready || username == NULL || password == NULL
        || strcmp(username, configured_username) != 0
        || strlen(password) > 1024) {
        return false;
    }

    result = PKCS5_PBKDF2_HMAC(
        password,
        (int)strlen(password),
        password_salt,
        (int)sizeof(password_salt),
        AUTH_PASSWORD_ITERATIONS,
        EVP_sha256(),
        (int)sizeof(candidate),
        candidate
    );

    if (result != 1) {
        OPENSSL_cleanse(candidate, sizeof(candidate));
        return false;
    }

    result = constant_time_equal(candidate, password_digest, sizeof(candidate));
    OPENSSL_cleanse(candidate, sizeof(candidate));
    return result != 0;
}

bool auth_login_allowed(struct MHD_Connection *connection)
{
    char address[INET6_ADDRSTRLEN];
    bool allowed;
    time_t now = time(NULL);

    if (!client_address(connection, address)) {
        return false;
    }

    pthread_mutex_lock(&login_rate_lock);
    LoginRateBucket *bucket = rate_bucket_for(address);
    if (now - bucket->window_started >= AUTH_RATE_WINDOW_SECONDS
        || now < bucket->window_started) {
        bucket->window_started = now;
        bucket->failures = 0;
    }
    allowed = bucket->failures < AUTH_RATE_MAX_FAILURES;
    pthread_mutex_unlock(&login_rate_lock);
    return allowed;
}

void auth_login_failed(struct MHD_Connection *connection)
{
    char address[INET6_ADDRSTRLEN];

    if (!client_address(connection, address)) {
        return;
    }

    pthread_mutex_lock(&login_rate_lock);
    LoginRateBucket *bucket = rate_bucket_for(address);
    time_t now = time(NULL);
    if (now - bucket->window_started >= AUTH_RATE_WINDOW_SECONDS
        || now < bucket->window_started) {
        bucket->window_started = now;
        bucket->failures = 0;
    }
    if (bucket->failures < AUTH_RATE_MAX_FAILURES) {
        bucket->failures++;
    }
    pthread_mutex_unlock(&login_rate_lock);
}

void auth_login_succeeded(struct MHD_Connection *connection)
{
    char address[INET6_ADDRSTRLEN];

    if (!client_address(connection, address)) {
        return;
    }

    pthread_mutex_lock(&login_rate_lock);
    LoginRateBucket *bucket = rate_bucket_for(address);
    bucket->failures = 0;
    bucket->window_started = time(NULL);
    pthread_mutex_unlock(&login_rate_lock);
}

bool auth_validate_request(struct MHD_Connection *connection)
{
    char username[129];
    return auth_read_session(connection, username, sizeof(username));
}

bool auth_read_csrf_token(struct MHD_Connection *connection, char *token, size_t token_size)
{
    if (token == NULL || token_size < AUTH_HEX_SIZE
        || !auth_validate_request(connection)
        || !session_csrf_cookie_matches(connection, token, token_size)) {
        if (token != NULL && token_size > 0) OPENSSL_cleanse(token, token_size);
        return false;
    }
    return true;
}

bool auth_validate_csrf(struct MHD_Connection *connection)
{
    char session_token[AUTH_HEX_SIZE];
    const char *header_token;
    bool valid;

    if (!auth_read_csrf_token(connection, session_token, sizeof(session_token))) {
        return false;
    }

    header_token = MHD_lookup_connection_value(
        connection,
        MHD_HEADER_KIND,
        "X-CSRF-Token"
    );
    valid = header_token != NULL && strlen(header_token) == 64
        && CRYPTO_memcmp(session_token, header_token, 64) == 0;
    OPENSSL_cleanse(session_token, sizeof(session_token));
    return valid;
}

void auth_clear_secrets(void)
{
    OPENSSL_cleanse(configured_username, sizeof(configured_username));
    OPENSSL_cleanse(password_salt, sizeof(password_salt));
    OPENSSL_cleanse(password_digest, sizeof(password_digest));
    OPENSSL_cleanse(session_secret, sizeof(session_secret));
    OPENSSL_cleanse(trusted_proxy_secret, sizeof(trusted_proxy_secret));
    trusted_proxy_secret_length = 0;
    OPENSSL_cleanse(login_buckets, sizeof(login_buckets));
    pthread_mutex_lock(&revoked_sessions_lock);
    OPENSSL_cleanse(revoked_sessions, sizeof(revoked_sessions));
    pthread_mutex_unlock(&revoked_sessions_lock);
    session_secret_length = 0;
    auth_ready = false;
}

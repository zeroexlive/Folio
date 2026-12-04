#define _POSIX_C_SOURCE 200809L

#include <curl/curl.h>
#include <errno.h>
#include <json-c/json.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef FOLIO_HAVE_LIBSECRET
#include <libsecret/secret.h>
#endif

#include "assistant.h"
#include "helper_protocol.h"

/* folio-assistant-host: optional on-demand provider process.
 *
 * Folio sends one assistant request over bounded stdio JSON-RPC. This helper
 * is the only Folio component that links libcurl or looks up credentials.
 * It offers no tools, cannot edit files, and never logs provider bodies or
 * secrets. */

static pthread_mutex_t output_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static bool worker_running;
static volatile sig_atomic_t cancel_requested;
static long long active_request_id;
static unsigned long active_generation;

static long long monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void secure_clear(void *data, size_t len)
{
    volatile unsigned char *p = data;
    while (len--)
        *p++ = 0;
}

static int send_json_object(json_object *root)
{
    const char *text;
    char *frame = NULL;
    size_t frame_len = 0;
    int rc = -1;
    if (!root)
        return -1;
    text = json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN);
    if (text && !folio_helper_frame_encode(text, strlen(text), &frame,
                                           &frame_len)) {
        pthread_mutex_lock(&output_lock);
        if (fwrite(frame, 1, frame_len, stdout) == frame_len &&
            fflush(stdout) == 0)
            rc = 0;
        pthread_mutex_unlock(&output_lock);
    }
    free(frame);
    json_object_put(root);
    return rc;
}

static json_object *envelope(long long id, const char *method)
{
    json_object *root = json_object_new_object();
    json_object_object_add(root, "jsonrpc", json_object_new_string("2.0"));
    if (id > 0)
        json_object_object_add(root, "id", json_object_new_int64(id));
    if (method)
        json_object_object_add(root, "method", json_object_new_string(method));
    return root;
}

static void send_result(long long id, json_object *result)
{
    json_object *root = envelope(id, NULL);
    json_object_object_add(root, "result", result);
    send_json_object(root);
}

static void send_error(long long id, long long code, const char *message,
                       bool retryable)
{
    json_object *root = envelope(id, NULL);
    json_object *error = json_object_new_object();
    json_object *data = json_object_new_object();
    json_object_object_add(error, "code", json_object_new_int64(code));
    json_object_object_add(error, "message", json_object_new_string(message));
    json_object_object_add(data, "retryable",
                           json_object_new_boolean(retryable));
    json_object_object_add(error, "data", data);
    json_object_object_add(root, "error", error);
    send_json_object(root);
}

static void send_notification(const char *method, json_object *params)
{
    json_object *root = envelope(0, method);
    json_object_object_add(root, "params", params);
    send_json_object(root);
}

static json_object *event_params(long long request_id, unsigned long generation)
{
    json_object *params = json_object_new_object();
    json_object_object_add(params, "requestId",
                           json_object_new_int64(request_id));
    json_object_object_add(params, "generation",
                           json_object_new_int64((int64_t)generation));
    return params;
}

static void send_delta(long long request_id, unsigned long generation,
                       const char *text, size_t len)
{
    while (len) {
        size_t chunk = len > 16384 ? 16384 : len;
        json_object *params = event_params(request_id, generation);
        json_object_object_add(params, "text",
                               json_object_new_string_len(text, (int)chunk));
        send_notification("assistant/delta", params);
        text += chunk;
        len -= chunk;
    }
}

static void send_done(long long request_id, unsigned long generation,
                      const char *finish_reason, bool has_usage,
                      long long input_tokens, long long output_tokens)
{
    json_object *params = event_params(request_id, generation);
    json_object_object_add(params, "finishReason",
                           json_object_new_string(finish_reason));
    if (has_usage) {
        json_object *usage = json_object_new_object();
        json_object_object_add(usage, "inputTokens",
                               json_object_new_int64(input_tokens));
        json_object_object_add(usage, "outputTokens",
                               json_object_new_int64(output_tokens));
        json_object_object_add(params, "usage", usage);
    }
    send_notification("assistant/done", params);
}

static void send_assistant_error(long long request_id,
                                 unsigned long generation, const char *message)
{
    json_object *params = event_params(request_id, generation);
    json_object_object_add(params, "message", json_object_new_string(message));
    send_notification("assistant/error", params);
}

static char *lookup_credential(const FolioAssistantProfile *profile,
                               char *error, size_t error_cap)
{
    if (profile->credential_type == FOLIO_ASSISTANT_CREDENTIAL_NONE)
        return NULL;
    if (profile->credential_type == FOLIO_ASSISTANT_CREDENTIAL_ENV) {
        const char *value = getenv(profile->credential_name);
        if (!value || !value[0]) {
            snprintf(error, error_cap,
                     "Credential environment variable is not set");
            return NULL;
        }
        return strdup(value);
    }
#ifdef FOLIO_HAVE_LIBSECRET
    {
        static const SecretSchema schema = {
            "org.folio.Assistant",
            SECRET_SCHEMA_NONE,
            {{"application", SECRET_SCHEMA_ATTRIBUTE_STRING},
             {"item", SECRET_SCHEMA_ATTRIBUTE_STRING},
             {NULL, 0}}, 0, NULL, NULL, NULL, NULL, NULL, NULL, NULL};
        GError *gerror = NULL;
        gchar *secret = secret_password_lookup_sync(
            &schema, NULL, &gerror, "application", "folio", "item",
            profile->credential_name, NULL);
        if (gerror) {
            g_error_free(gerror);
            snprintf(error, error_cap, "Secret Service lookup failed");
            return NULL;
        }
        if (!secret || !secret[0]) {
            if (secret)
                secret_password_free(secret);
            snprintf(error, error_cap, "Secret Service item was not found");
            return NULL;
        }
        {
            char *copy = strdup(secret);
            secret_password_free(secret);
            return copy;
        }
    }
#else
    snprintf(error, error_cap,
             "This assistant helper was built without Secret Service support");
    return NULL;
#endif
}

struct transfer {
    long long request_id;
    unsigned long generation;
    long long deadline_ms;
    int output_limit;
    size_t output_bytes;
    long http_status;
    bool output_limit_reached;
    FolioAssistantSseParser sse;
    char *body;
    size_t body_len;
    size_t body_cap;
    bool collect_body;
};

static int delta_callback(void *user, const char *text, size_t len)
{
    struct transfer *transfer = user;
    if (transfer->output_bytes + len > (size_t)transfer->output_limit) {
        transfer->output_limit_reached = true;
        return -1;
    }
    transfer->output_bytes += len;
    send_delta(transfer->request_id, transfer->generation, text, len);
    return 0;
}

static size_t header_callback(char *data, size_t size, size_t count,
                              void *user)
{
    struct transfer *transfer = user;
    size_t len = size * count;
    if (len > 5 && !strncmp(data, "HTTP/", 5)) {
        char *space = memchr(data, ' ', len);
        if (space)
            transfer->http_status = strtol(space + 1, NULL, 10);
    }
    return len;
}

static size_t write_callback(char *data, size_t size, size_t count, void *user)
{
    struct transfer *transfer = user;
    size_t len = size * count;
    if (transfer->http_status >= 400) {
        /* Discard provider error bodies; they may contain sensitive detail. */
        return len;
    }
    if (transfer->collect_body) {
        if (transfer->body_len + len > 256 * 1024)
            return 0;
        if (transfer->body_len + len + 1 > transfer->body_cap) {
            size_t cap = transfer->body_cap ? transfer->body_cap : 4096;
            char *grown;
            while (cap < transfer->body_len + len + 1)
                cap *= 2;
            grown = realloc(transfer->body, cap);
            if (!grown)
                return 0;
            transfer->body = grown;
            transfer->body_cap = cap;
        }
        memcpy(transfer->body + transfer->body_len, data, len);
        transfer->body_len += len;
        transfer->body[transfer->body_len] = 0;
        return len;
    }
    if (folio_assistant_sse_feed(&transfer->sse, data, len, delta_callback,
                                 transfer))
        return 0;
    return len;
}

static int progress_callback(void *user, curl_off_t download_total,
                             curl_off_t downloaded, curl_off_t upload_total,
                             curl_off_t uploaded)
{
    struct transfer *transfer = user;
    (void)download_total;
    (void)downloaded;
    (void)upload_total;
    (void)uploaded;
    return cancel_requested || monotonic_ms() > transfer->deadline_ms ? 1 : 0;
}

static const char *http_error_message(long status, long long *code,
                                      bool *retryable)
{
    *retryable = false;
    if (status == 401 || status == 403) {
        *code = -32001;
        return "Provider authentication failed";
    }
    if (status == 404) {
        *code = -32002;
        return "Provider endpoint or model was not found";
    }
    if (status == 429) {
        *code = -32002;
        *retryable = true;
        return "Provider rate limit reached";
    }
    if (status >= 500) {
        *code = -32002;
        *retryable = true;
        return "Provider service failed";
    }
    *code = -32002;
    return "Provider request failed";
}

static CURL *make_curl(const FolioAssistantProfile *profile, const char *url,
                       const char *credential, struct curl_slist **headers,
                       struct transfer *transfer, char *auth_header,
                       size_t auth_cap)
{
    CURL *curl = curl_easy_init();
    long connect_timeout = profile->timeout_ms < 10000
                               ? profile->timeout_ms
                               : 10000;
    if (!curl)
        return NULL;
    *headers = curl_slist_append(*headers, "Accept: text/event-stream");
    *headers = curl_slist_append(*headers, "Content-Type: application/json");
    *headers = curl_slist_append(*headers, "User-Agent: FolioAssistant/1");
    if (credential) {
        snprintf(auth_header, auth_cap, "Authorization: Bearer %s",
                 credential);
        *headers = curl_slist_append(*headers, auth_header);
    }
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, *headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, transfer);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_callback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, transfer);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_callback);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, transfer);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 0L);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, connect_timeout);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)profile->timeout_ms);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    return curl;
}

struct job {
    long long id;
    bool test_only;
    FolioAssistantProfile profile;
    FolioAssistantRequest request;
};

static void finish_job(struct job *job)
{
    pthread_mutex_lock(&state_lock);
    worker_running = false;
    active_request_id = 0;
    active_generation = 0;
    pthread_mutex_unlock(&state_lock);
    folio_assistant_request_free(&job->request);
    free(job);
}

static void run_test(struct job *job)
{
    char endpoint[768];
    char error[256] = "";
    char *credential = NULL;
    char auth_header[4096] = "";
    struct curl_slist *headers = NULL;
    struct transfer transfer;
    CURL *curl;
    CURLcode rc;
    long status = 0;

    memset(&transfer, 0, sizeof transfer);
    transfer.collect_body = true;
    transfer.deadline_ms = monotonic_ms() + job->profile.timeout_ms;
    if (folio_assistant_endpoint(&job->profile, true, endpoint,
                                 sizeof endpoint)) {
        send_error(job->id, -32602, "Assistant profile is invalid", false);
        return;
    }
    if (job->profile.credential_type != FOLIO_ASSISTANT_CREDENTIAL_NONE) {
        credential = lookup_credential(&job->profile, error, sizeof error);
        if (!credential) {
            send_error(job->id, -32005, error, false);
            return;
        }
    }
    curl = make_curl(&job->profile, endpoint, credential, &headers, &transfer,
                     auth_header, sizeof auth_header);
    if (!curl) {
        send_error(job->id, -32002, "Could not initialize provider client",
                   true);
        goto done;
    }
    curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (rc != CURLE_OK) {
        send_error(job->id, -32002,
                   cancel_requested ? "Provider test cancelled"
                                    : "Could not reach provider",
                   true);
    } else if (status >= 400) {
        long long code;
        bool retryable;
        const char *message = http_error_message(status, &code, &retryable);
        send_error(job->id, code, message, retryable);
    } else {
        bool verified = false;
        json_object *root = transfer.body ? json_tokener_parse(transfer.body)
                                          : NULL;
        json_object *data = NULL;
        if (root && json_object_object_get_ex(root, "data", &data) &&
            json_object_is_type(data, json_type_array)) {
            size_t i;
            for (i = 0; i < json_object_array_length(data); i++) {
                json_object *item = json_object_array_get_idx(data, i);
                json_object *id = NULL;
                if (item && json_object_object_get_ex(item, "id", &id) &&
                    json_object_is_type(id, json_type_string) &&
                    !strcmp(json_object_get_string(id), job->profile.model))
                    verified = true;
            }
        }
        json_object_put(root);
        {
            json_object *result = json_object_new_object();
            json_object_object_add(result, "ok", json_object_new_boolean(1));
            json_object_object_add(result, "modelVerified",
                                   json_object_new_boolean(verified));
            send_result(job->id, result);
        }
    }
    curl_easy_cleanup(curl);
done:
    curl_slist_free_all(headers);
    secure_clear(auth_header, sizeof auth_header);
    if (credential) {
        secure_clear(credential, strlen(credential));
        free(credential);
    }
    free(transfer.body);
}

static void run_start(struct job *job)
{
    char endpoint[768];
    char error[256] = "";
    char *credential = NULL;
    char *payload = NULL;
    char auth_header[4096] = "";
    struct curl_slist *headers = NULL;
    struct transfer transfer;
    CURL *curl = NULL;
    CURLcode rc;
    long status = 0;
    const char *failure = NULL;
    long long failure_code = -32002;
    bool retryable = false;

    memset(&transfer, 0, sizeof transfer);
    folio_assistant_sse_init(&transfer.sse);
    transfer.request_id = job->id;
    transfer.generation = job->request.generation;
    transfer.output_limit = job->profile.output_bytes;
    transfer.deadline_ms = monotonic_ms() + job->profile.timeout_ms;

    if (folio_assistant_endpoint(&job->profile, false, endpoint,
                                 sizeof endpoint)) {
        failure = "Assistant profile is invalid";
        failure_code = -32602;
        goto finish;
    }
    if (job->profile.credential_type != FOLIO_ASSISTANT_CREDENTIAL_NONE) {
        credential = lookup_credential(&job->profile, error, sizeof error);
        if (!credential) {
            failure = error;
            failure_code = -32005;
            goto finish;
        }
    }
    payload = folio_assistant_build_provider_payload(&job->request);
    if (!payload) {
        failure = "Could not build provider request";
        goto finish;
    }
    curl = make_curl(&job->profile, endpoint, credential, &headers, &transfer,
                     auth_header, sizeof auth_header);
    if (!curl) {
        failure = "Could not initialize provider client";
        retryable = true;
        goto finish;
    }
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)strlen(payload));
    rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (cancel_requested) {
        send_done(job->id, job->request.generation, "cancelled",
                  transfer.sse.has_usage, transfer.sse.input_tokens,
                  transfer.sse.output_tokens);
        {
            json_object *result = json_object_new_object();
            json_object_object_add(result, "finishReason",
                                   json_object_new_string("cancelled"));
            send_result(job->id, result);
        }
        goto cleanup;
    }
    if (transfer.output_limit_reached) {
        failure = "Assistant output limit reached";
        failure_code = -32004;
        goto finish;
    }
    if (status >= 400) {
        failure = http_error_message(status, &failure_code, &retryable);
        goto finish;
    }
    if (rc != CURLE_OK) {
        if (transfer.sse.error[0]) {
            failure = transfer.sse.error;
            failure_code = -32003;
        } else if (rc == CURLE_OPERATION_TIMEDOUT ||
                   monotonic_ms() > transfer.deadline_ms) {
            failure = "Provider request timed out";
            retryable = true;
        } else {
            failure = "Could not reach provider";
            retryable = true;
        }
        goto finish;
    }
    if (folio_assistant_sse_finish(&transfer.sse, delta_callback, &transfer)) {
        failure = transfer.sse.error[0] ? transfer.sse.error
                                        : "Provider returned a malformed stream";
        failure_code = transfer.output_limit_reached ? -32004 : -32003;
        goto finish;
    }
    send_done(job->id, job->request.generation,
              transfer.sse.finish_reason[0] ? transfer.sse.finish_reason
                                            : "stop",
              transfer.sse.has_usage, transfer.sse.input_tokens,
              transfer.sse.output_tokens);
    {
        json_object *result = json_object_new_object();
        json_object_object_add(
            result, "finishReason",
            json_object_new_string(transfer.sse.finish_reason[0]
                                       ? transfer.sse.finish_reason
                                       : "stop"));
        send_result(job->id, result);
    }
    goto cleanup;

finish:
    send_assistant_error(job->id, job->request.generation,
                         failure ? failure : "Assistant request failed");
    send_done(job->id, job->request.generation, "error",
              transfer.sse.has_usage, transfer.sse.input_tokens,
              transfer.sse.output_tokens);
    send_error(job->id, failure_code,
               failure ? failure : "Assistant request failed", retryable);
cleanup:
    if (curl)
        curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    secure_clear(auth_header, sizeof auth_header);
    if (credential) {
        secure_clear(credential, strlen(credential));
        free(credential);
    }
    if (payload) {
        secure_clear(payload, strlen(payload));
        free(payload);
    }
    folio_assistant_sse_free(&transfer.sse);
}

static void *worker_main(void *user)
{
    struct job *job = user;
    if (job->test_only)
        run_test(job);
    else
        run_start(job);
    finish_job(job);
    return NULL;
}

static int start_job(struct job *job)
{
    pthread_mutex_lock(&state_lock);
    if (worker_running) {
        pthread_mutex_unlock(&state_lock);
        return -1;
    }
    worker_running = true;
    cancel_requested = 0;
    active_request_id = job->id;
    active_generation = job->test_only ? 0 : job->request.generation;
    pthread_mutex_unlock(&state_lock);
    if (pthread_create(&worker, NULL, worker_main, job)) {
        pthread_mutex_lock(&state_lock);
        worker_running = false;
        pthread_mutex_unlock(&state_lock);
        return -1;
    }
    return 0;
}

static void join_worker(void)
{
    bool running;
    pthread_mutex_lock(&state_lock);
    running = worker_running;
    pthread_mutex_unlock(&state_lock);
    if (running) {
        cancel_requested = 1;
        pthread_join(worker, NULL);
    }
}

static void handle_initialize(long long id, const char *json, size_t len)
{
    json_object *root = json_tokener_parse(json);
    json_object *params = NULL;
    json_object *version = NULL;
    (void)len;
    if (root)
        json_object_object_get_ex(root, "params", &params);
    if (params)
        json_object_object_get_ex(params, "protocolVersion", &version);
    if (!version || json_object_get_int(version) !=
                        FOLIO_ASSISTANT_PROTOCOL_VERSION) {
        send_error(id, -32602, "Unsupported assistant protocol version",
                   false);
        json_object_put(root);
        return;
    }
    json_object_put(root);
    {
        json_object *result = json_object_new_object();
        json_object *capabilities = json_object_new_object();
        json_object *credentials = json_object_new_array();
        json_object_object_add(
            result, "protocolVersion",
            json_object_new_int(FOLIO_ASSISTANT_PROTOCOL_VERSION));
        json_object_object_add(capabilities, "assistant",
                               json_object_new_boolean(1));
        json_object_object_add(capabilities, "streaming",
                               json_object_new_boolean(1));
        json_object_object_add(capabilities, "readOnly",
                               json_object_new_boolean(1));
        json_object_object_add(capabilities, "editProposals",
                               json_object_new_boolean(1));
        json_object_array_add(credentials, json_object_new_string("none"));
        json_object_array_add(credentials, json_object_new_string("env"));
#ifdef FOLIO_HAVE_LIBSECRET
        json_object_array_add(credentials,
                              json_object_new_string("secret-service"));
#endif
        json_object_object_add(capabilities, "credentialRefs", credentials);
        json_object_object_add(result, "capabilities", capabilities);
        send_result(id, result);
    }
}

static void handle_frame(const char *json, size_t len)
{
    FolioHelperEnvelope envelope;
    char error[256] = "";
    if (folio_helper_validate_envelope(json, len, &envelope)) {
        send_error(0, -32600, "Malformed helper request", false);
        return;
    }
    if (envelope.kind == FOLIO_HELPER_REQUEST &&
        !strcmp(envelope.method, "initialize")) {
        handle_initialize(envelope.id, json, len);
    } else if (envelope.kind == FOLIO_HELPER_REQUEST &&
               !strcmp(envelope.method, "assistant/test")) {
        struct job *job = calloc(1, sizeof *job);
        if (!job) {
            send_error(envelope.id, -32000, "Assistant helper is out of memory",
                       true);
            return;
        }
        job->id = envelope.id;
        job->test_only = true;
        if (folio_assistant_parse_test(json, len, &job->profile, error,
                                       sizeof error)) {
            send_error(envelope.id, -32602,
                       error[0] ? error : "Assistant profile is invalid",
                       false);
            free(job);
        } else if (start_job(job)) {
            send_error(envelope.id, -32000, "Assistant request already active",
                       true);
            free(job);
        }
    } else if (envelope.kind == FOLIO_HELPER_REQUEST &&
               !strcmp(envelope.method, "assistant/start")) {
        struct job *job = calloc(1, sizeof *job);
        if (!job) {
            send_error(envelope.id, -32000, "Assistant helper is out of memory",
                       true);
            return;
        }
        job->id = envelope.id;
        if (folio_assistant_parse_start(json, len, &job->request, error,
                                        sizeof error)) {
            send_error(envelope.id, -32602,
                       error[0] ? error : "Assistant request is invalid",
                       false);
            free(job);
            return;
        }
        job->profile = job->request.profile;
        if (start_job(job)) {
            send_error(envelope.id, -32000, "Assistant request already active",
                       true);
            folio_assistant_request_free(&job->request);
            free(job);
        }
    } else if (envelope.kind == FOLIO_HELPER_NOTIFICATION &&
               !strcmp(envelope.method, "assistant/cancel")) {
        json_object *root = json_tokener_parse(json);
        json_object *params = NULL;
        json_object *request_id = NULL;
        json_object *generation = NULL;
        if (root)
            json_object_object_get_ex(root, "params", &params);
        if (params) {
            json_object_object_get_ex(params, "requestId", &request_id);
            json_object_object_get_ex(params, "generation", &generation);
        }
        pthread_mutex_lock(&state_lock);
        if (worker_running && request_id && generation &&
            json_object_get_int64(request_id) == active_request_id &&
            (unsigned long)json_object_get_int64(generation) ==
                active_generation)
            cancel_requested = 1;
        pthread_mutex_unlock(&state_lock);
        json_object_put(root);
    } else if (envelope.kind == FOLIO_HELPER_NOTIFICATION &&
               !strcmp(envelope.method, "shutdown")) {
        join_worker();
        exit(0);
    } else if (envelope.kind == FOLIO_HELPER_REQUEST) {
        send_error(envelope.id, -32601, "Method not implemented", false);
    }
}

int main(void)
{
    FolioHelperParser parser;
    char buffer[8192];
    ssize_t n;
    struct rlimit limit;

    signal(SIGPIPE, SIG_IGN);
    umask(0077);
    limit.rlim_cur = 0;
    limit.rlim_max = 0;
    setrlimit(RLIMIT_CORE, &limit);
    limit.rlim_cur = 256;
    limit.rlim_max = 256;
    setrlimit(RLIMIT_NOFILE, &limit);
    if (curl_global_init(CURL_GLOBAL_DEFAULT))
        return 1;
    folio_helper_parser_init(&parser);
    while ((n = read(STDIN_FILENO, buffer, sizeof buffer)) > 0) {
        if (folio_helper_parser_feed(&parser, buffer, (size_t)n)) {
            send_error(0, -32600, "Malformed or oversized helper request",
                       false);
            break;
        }
        for (;;) {
            char *frame = NULL;
            size_t frame_len = 0;
            int next = folio_helper_parser_next(&parser, &frame, &frame_len);
            if (next == 0)
                break;
            if (next < 0) {
                send_error(0, -32600, "Malformed helper request", false);
                folio_helper_parser_free(&parser);
                join_worker();
                curl_global_cleanup();
                return 1;
            }
            handle_frame(frame, frame_len);
            secure_clear(frame, frame_len);
            free(frame);
        }
    }
    folio_helper_parser_free(&parser);
    join_worker();
    curl_global_cleanup();
    return 0;
}

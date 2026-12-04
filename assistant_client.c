#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "assistant_client.h"

#include <errno.h>
#include <fcntl.h>
#include <json-c/json.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long long monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void folio_assistant_client_init(FolioAssistantClient *client)
{
    if (!client)
        return;
    memset(client, 0, sizeof *client);
    client->pid = 0;
    client->to_helper = -1;
    client->from_helper = -1;
    folio_helper_parser_init(&client->parser);
    client->state = FOLIO_ASSISTANT_CLIENT_IDLE;
}

bool folio_assistant_client_active(const FolioAssistantClient *client)
{
    return client && (client->state == FOLIO_ASSISTANT_CLIENT_RUNNING ||
                      client->state == FOLIO_ASSISTANT_CLIENT_CANCELLING);
}

static void client_error(FolioAssistantClient *client, const char *message)
{
    client->state = FOLIO_ASSISTANT_CLIENT_ERROR;
    client->incomplete = client->response_len > 0;
    snprintf(client->error, sizeof client->error, "%s", message);
    snprintf(client->status, sizeof client->status, "%s", message);
}

static int write_all(int fd, const char *data, size_t len)
{
    while (len) {
        ssize_t written = write(fd, data, len);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += written;
        len -= (size_t)written;
    }
    return 0;
}

static int send_json(FolioAssistantClient *client, const char *json)
{
    char *frame = NULL;
    size_t frame_len = 0;
    int rc;
    if (!json || folio_helper_frame_encode(json, strlen(json), &frame,
                                           &frame_len))
        return -1;
    rc = write_all(client->to_helper, frame, frame_len);
    free(frame);
    return rc;
}

static int spawn_helper(FolioAssistantClient *client, const char *helper_path)
{
    int to_pipe[2];
    int from_pipe[2];
    pid_t pid;
    if (!helper_path || access(helper_path, X_OK))
        return -1;
    if (pipe(to_pipe) || pipe(from_pipe))
        return -1;
    pid = fork();
    if (pid < 0) {
        close(to_pipe[0]); close(to_pipe[1]);
        close(from_pipe[0]); close(from_pipe[1]);
        return -1;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        dup2(to_pipe[0], STDIN_FILENO);
        dup2(from_pipe[1], STDOUT_FILENO);
        if (devnull >= 0)
            dup2(devnull, STDERR_FILENO);
        close(to_pipe[0]); close(to_pipe[1]);
        close(from_pipe[0]); close(from_pipe[1]);
        if (devnull > STDERR_FILENO)
            close(devnull);
        execl(helper_path, helper_path, (char *)NULL);
        _exit(127);
    }
    close(to_pipe[0]);
    close(from_pipe[1]);
    client->pid = pid;
    client->to_helper = to_pipe[1];
    client->from_helper = from_pipe[0];
    fcntl(client->from_helper, F_SETFL,
          fcntl(client->from_helper, F_GETFL, 0) | O_NONBLOCK);
    fcntl(client->to_helper, F_SETFD, FD_CLOEXEC);
    fcntl(client->from_helper, F_SETFD, FD_CLOEXEC);
    return 0;
}

static int start_common(FolioAssistantClient *client, const char *helper_path,
                        bool test_only, unsigned long generation,
                        FolioAssistantMode mode,
                        const FolioAssistantProfile *profile,
                        const char *prompt,
                        const FolioAssistantAttachment *attachments,
                        size_t attachment_count)
{
    char *initialize;
    char *request;
    if (!client || folio_assistant_client_active(client) ||
        folio_assistant_profile_validate(profile, client->error,
                                         sizeof client->error))
        return -1;
    folio_assistant_client_close(client);
    free(client->response);
    folio_assistant_client_init(client);
    client->test_only = test_only;
    client->mode = mode;
    client->generation = generation;
    client->request_id = 2;
    client->output_limit = profile->output_bytes;
    client->response_cap = (size_t)profile->output_bytes + 1;
    client->response = calloc(1, client->response_cap);
    if (!client->response || spawn_helper(client, helper_path)) {
        client_error(client, "Assistant helper is not installed or could not start");
        folio_assistant_client_close(client);
        client->state = FOLIO_ASSISTANT_CLIENT_ERROR;
        return -1;
    }
    initialize = folio_assistant_build_initialize(1);
    request = test_only
                  ? folio_assistant_build_test(2, profile)
                  : folio_assistant_build_start(2, generation, mode, profile,
                                                prompt, attachments,
                                                attachment_count);
    if (!initialize || !request || send_json(client, initialize) ||
        send_json(client, request)) {
        free(initialize);
        free(request);
        client_error(client, "Could not send assistant request");
        folio_assistant_client_close(client);
        client->state = FOLIO_ASSISTANT_CLIENT_ERROR;
        return -1;
    }
    free(initialize);
    free(request);
    client->state = FOLIO_ASSISTANT_CLIENT_RUNNING;
    client->deadline_ms = monotonic_ms() + profile->timeout_ms + 5000;
    snprintf(client->status, sizeof client->status, "%s",
             test_only ? "Testing provider profile" : "Waiting for assistant");
    return 0;
}

int folio_assistant_client_start_test(FolioAssistantClient *client,
                                      const char *helper_path,
                                      const FolioAssistantProfile *profile)
{
    return start_common(client, helper_path, true, 1,
                        FOLIO_ASSISTANT_MODE_READ_ONLY, profile, NULL, NULL, 0);
}

int folio_assistant_client_start(FolioAssistantClient *client,
                                 const char *helper_path,
                                 unsigned long generation,
                                 FolioAssistantMode mode,
                                 const FolioAssistantProfile *profile,
                                 const char *prompt,
                                 const FolioAssistantAttachment *attachments,
                                 size_t attachment_count)
{
    return start_common(client, helper_path, false, generation, mode, profile,
                        prompt, attachments, attachment_count);
}

static json_object *member(json_object *object, const char *key)
{
    json_object *value = NULL;
    return object && json_object_object_get_ex(object, key, &value) ? value
                                                                     : NULL;
}

static int append_delta(FolioAssistantClient *client, const char *text,
                        size_t len)
{
    if (client->response_len + len > (size_t)client->output_limit)
        return -1;
    memcpy(client->response + client->response_len, text, len);
    client->response_len += len;
    client->response[client->response_len] = 0;
    return 0;
}

static int handle_frame(FolioAssistantClient *client, const char *json,
                        size_t len)
{
    FolioHelperEnvelope envelope;
    json_object *root;
    json_object *params;
    json_object *result;
    if (folio_helper_validate_envelope(json, len, &envelope)) {
        client_error(client, "Assistant helper returned malformed IPC");
        return -1;
    }
    root = json_tokener_parse(json);
    if (!root) {
        client_error(client, "Assistant helper returned malformed IPC");
        return -1;
    }
    params = member(root, "params");
    result = member(root, "result");
    if (envelope.kind == FOLIO_HELPER_NOTIFICATION && params) {
        json_object *request_id = member(params, "requestId");
        json_object *generation = member(params, "generation");
        if (!request_id || !generation ||
            json_object_get_int64(request_id) != client->request_id ||
            (unsigned long)json_object_get_int64(generation) !=
                client->generation) {
            json_object_put(root);
            return 0; /* stale event */
        }
        if (!strcmp(envelope.method, "assistant/delta")) {
            json_object *text = member(params, "text");
            if (!text || !json_object_is_type(text, json_type_string) ||
                append_delta(client, json_object_get_string(text),
                             (size_t)json_object_get_string_len(text))) {
                client_error(client, "Assistant output limit reached");
                json_object_put(root);
                return -1;
            }
            snprintf(client->status, sizeof client->status, "Streaming");
        } else if (!strcmp(envelope.method, "assistant/done")) {
            json_object *finish = member(params, "finishReason");
            json_object *usage = member(params, "usage");
            const char *reason = finish ? json_object_get_string(finish) : NULL;
            snprintf(client->finish_reason, sizeof client->finish_reason, "%s",
                     reason ? reason : "stop");
            client->incomplete = strcmp(client->finish_reason, "stop") != 0;
            if (usage && json_object_is_type(usage, json_type_object)) {
                json_object *input = member(usage, "inputTokens");
                json_object *output = member(usage, "outputTokens");
                if (input && output) {
                    client->has_usage = true;
                    client->input_tokens = json_object_get_int64(input);
                    client->output_tokens = json_object_get_int64(output);
                }
            }
            client->state = FOLIO_ASSISTANT_CLIENT_DONE;
            snprintf(client->status, sizeof client->status, "%s",
                     !strcmp(client->finish_reason, "cancelled")
                         ? "Cancelled (partial response)"
                         : !strcmp(client->finish_reason, "length")
                               ? "Stopped at output limit"
                               : "Complete");
        } else if (!strcmp(envelope.method, "assistant/error")) {
            json_object *message = member(params, "message");
            const char *text = message ? json_object_get_string(message) : NULL;
            client_error(client, text && text[0] ? text
                                                 : "Assistant request failed");
            json_object_put(root);
            return -1;
        }
    } else if (envelope.kind == FOLIO_HELPER_RESULT) {
        if (envelope.id == 1 && result) {
            json_object *version = member(result, "protocolVersion");
            if (!version || json_object_get_int(version) !=
                                FOLIO_ASSISTANT_PROTOCOL_VERSION) {
                client_error(client, "Assistant helper protocol is unsupported");
                json_object_put(root);
                return -1;
            }
        } else if (envelope.id == client->request_id && client->test_only &&
                   result) {
            json_object *verified = member(result, "modelVerified");
            client->model_verified =
                verified && json_object_get_boolean(verified);
            client->state = FOLIO_ASSISTANT_CLIENT_DONE;
            snprintf(client->status, sizeof client->status, "%s",
                     client->model_verified
                         ? "Provider reachable; model verified"
                         : "Provider reachable; model not verified");
        }
    } else if (envelope.kind == FOLIO_HELPER_ERROR) {
        json_object *error = member(root, "error");
        json_object *message = error ? member(error, "message") : NULL;
        const char *text = message ? json_object_get_string(message) : NULL;
        client_error(client, text && text[0] ? text
                                             : "Assistant request failed");
        json_object_put(root);
        return -1;
    }
    json_object_put(root);
    return 1;
}

int folio_assistant_client_poll(FolioAssistantClient *client)
{
    char buffer[8192];
    ssize_t n;
    int changed = 0;
    if (!client || !folio_assistant_client_active(client))
        return 0;
    if (monotonic_ms() > client->deadline_ms) {
        client_error(client, "Assistant request timed out");
        folio_assistant_client_close(client);
        client->state = FOLIO_ASSISTANT_CLIENT_ERROR;
        return -1;
    }
    if (client->state == FOLIO_ASSISTANT_CLIENT_CANCELLING &&
        monotonic_ms() > client->cancel_deadline_ms) {
        snprintf(client->finish_reason, sizeof client->finish_reason,
                 "cancelled");
        client->incomplete = true;
        client->state = FOLIO_ASSISTANT_CLIENT_DONE;
        snprintf(client->status, sizeof client->status,
                 "Cancelled (partial response)");
        folio_assistant_client_close(client);
        client->state = FOLIO_ASSISTANT_CLIENT_DONE;
        return 1;
    }
    for (;;) {
        n = read(client->from_helper, buffer, sizeof buffer);
        if (n > 0) {
            if (folio_helper_parser_feed(&client->parser, buffer, (size_t)n)) {
                client_error(client, "Assistant helper returned oversized IPC");
                return -1;
            }
            for (;;) {
                char *frame = NULL;
                size_t frame_len = 0;
                int next = folio_helper_parser_next(&client->parser, &frame,
                                                    &frame_len);
                int handled;
                if (next == 0)
                    break;
                if (next < 0) {
                    client_error(client,
                                 "Assistant helper returned malformed IPC");
                    return -1;
                }
                handled = handle_frame(client, frame, frame_len);
                free(frame);
                if (handled < 0)
                    return -1;
                if (handled > 0)
                    changed = 1;
                if (!folio_assistant_client_active(client))
                    return changed;
            }
            continue;
        }
        if (n == 0) {
            if (folio_assistant_client_active(client)) {
                client_error(client, "Assistant helper exited unexpectedly");
                return -1;
            }
            return changed;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return changed;
        if (errno == EINTR)
            continue;
        client_error(client, "Could not read from assistant helper");
        return -1;
    }
}

int folio_assistant_client_cancel(FolioAssistantClient *client)
{
    char *json;
    int rc;
    if (!client || client->state != FOLIO_ASSISTANT_CLIENT_RUNNING)
        return -1;
    json = folio_assistant_build_cancel(client->request_id, client->generation);
    rc = send_json(client, json);
    free(json);
    if (rc) {
        folio_assistant_client_close(client);
        client->state = FOLIO_ASSISTANT_CLIENT_DONE;
        snprintf(client->finish_reason, sizeof client->finish_reason,
                 "cancelled");
        client->incomplete = true;
        snprintf(client->status, sizeof client->status,
                 "Cancelled (partial response)");
        return 0;
    }
    client->state = FOLIO_ASSISTANT_CLIENT_CANCELLING;
    client->cancel_deadline_ms = monotonic_ms() + 2000;
    snprintf(client->status, sizeof client->status, "Cancelling");
    return 0;
}

void folio_assistant_client_close(FolioAssistantClient *client)
{
    if (!client)
        return;
    if (client->to_helper >= 0)
        close(client->to_helper);
    if (client->from_helper >= 0)
        close(client->from_helper);
    client->to_helper = -1;
    client->from_helper = -1;
    if (client->pid > 0) {
        int status;
        int waited = 0;
        while (waited < 20) {
            pid_t rc = waitpid(client->pid, &status, WNOHANG);
            if (rc == client->pid || rc < 0)
                break;
            usleep(5000);
            waited++;
        }
        if (waited == 20) {
            kill(client->pid, SIGTERM);
            usleep(20000);
            if (waitpid(client->pid, &status, WNOHANG) == 0) {
                kill(client->pid, SIGKILL);
                waitpid(client->pid, &status, 0);
            }
        }
        client->pid = 0;
    }
    folio_helper_parser_free(&client->parser);
    /* Response/status intentionally survive close for display. The next
     * start_common() reinitializes the client and releases the response. */
    if (client->state == FOLIO_ASSISTANT_CLIENT_RUNNING ||
        client->state == FOLIO_ASSISTANT_CLIENT_CANCELLING)
        client->state = FOLIO_ASSISTANT_CLIENT_IDLE;
}

#ifndef TEAM_VOIP_H
#define TEAM_VOIP_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *identity_uri;
    const char *bind_ip;
    const char *public_ip;
    unsigned sip_port;
    unsigned rtp_port;
    int null_audio;
    const char *log_file;
    const char *send_wav;
    const char *record_wav;
} voip_config;

typedef struct {
    const char *state;
    int call_id;
    int code;
    const char *detail;
} voip_event;

typedef void (*voip_callback)(const voip_event *event, void *user);

/* One endpoint per process. All API calls, including poll/shutdown, must run
 * on the initializing thread. Callback strings are borrowed for the callback
 * duration; copy them and queue GUI commands, never reenter this API. */
int voip_init(const voip_config *config, voip_callback callback, void *user);
int voip_poll(unsigned timeout_ms);
int voip_dial(const char *destination_uri);
int voip_answer(void);
int voip_hangup(void);
void voip_shutdown(void);

#ifdef __cplusplus
}
#endif
#endif

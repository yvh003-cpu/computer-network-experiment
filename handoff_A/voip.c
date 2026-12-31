#include "voip.h"
#include <pjsua-lib/pjsua.h>
#include <string.h>

static pjsua_acc_id account = PJSUA_INVALID_ID;
static pjsua_call_id current = PJSUA_INVALID_ID;
static pjsua_player_id player = PJSUA_INVALID_ID;
static pjsua_recorder_id recorder = PJSUA_INVALID_ID;
static voip_callback notify;
static void *context;
static int created, ready;

static void emit(const char *state, int id, int code, const char *detail)
{
    voip_event event = {state, id, code, detail};
    if (notify) notify(&event, context);
}

static int checked(pj_status_t status, const char *operation)
{
    if (status != PJ_SUCCESS) {
        char error[PJ_ERR_MSG_SIZE], message[PJ_ERR_MSG_SIZE + 80];
        pj_strerror(status, error, sizeof(error));
        pj_ansi_snprintf(message, sizeof(message), "%s: %s", operation, error);
        emit("error", current, status, message);
    }
    return status;
}

static void call_state(pjsua_call_id id, pjsip_event *event)
{
    pjsua_call_info info;
    char detail[256];
    const char *state = "calling";
    PJ_UNUSED_ARG(event);
    if (pjsua_call_get_info(id, &info) != PJ_SUCCESS) return;
    pj_ansi_snprintf(detail, sizeof(detail), "%.*s", (int)info.last_status_text.slen,
                     info.last_status_text.ptr);
    switch (info.state) {
    case PJSIP_INV_STATE_INCOMING: state = "incoming"; break;
    case PJSIP_INV_STATE_EARLY: state = "ringing"; break;
    case PJSIP_INV_STATE_CONNECTING: state = "connecting"; break;
    case PJSIP_INV_STATE_CONFIRMED: state = "connected"; break;
    case PJSIP_INV_STATE_DISCONNECTED:
        state = info.last_status >= 300 ? "failed" : "ended";
        if (current == id) current = PJSUA_INVALID_ID;
        break;
    default: break;
    }
    emit(state, id, info.last_status, detail);
}

static void incoming(pjsua_acc_id acc, pjsua_call_id id, pjsip_rx_data *data)
{
    pjsua_call_info info;
    char remote[512];
    PJ_UNUSED_ARG(acc); PJ_UNUSED_ARG(data);
    if (current != PJSUA_INVALID_ID) {
        checked(pjsua_call_answer(id, 486, NULL, NULL), "reject busy");
        return;
    }
    current = id;
    if (pjsua_call_get_info(id, &info) != PJ_SUCCESS) return;
    pj_ansi_snprintf(remote, sizeof(remote), "%.*s", (int)info.remote_info.slen,
                     info.remote_info.ptr);
    emit("incoming", id, 0, remote);
    checked(pjsua_call_answer(id, 180, NULL, NULL), "ring");
}

static void media_state(pjsua_call_id id)
{
    pjsua_call_info info;
    if (pjsua_call_get_info(id, &info) != PJ_SUCCESS) return;
    if (info.media_status == PJSUA_CALL_MEDIA_ERROR) {
        emit("error", id, PJ_EUNKNOWN, "media negotiation failed");
        return;
    }
    if (info.media_status != PJSUA_CALL_MEDIA_ACTIVE) return;
    if (player != PJSUA_INVALID_ID)
        checked(pjsua_conf_connect(pjsua_player_get_conf_port(player), info.conf_slot), "WAV to call");
    else
        checked(pjsua_conf_connect(0, info.conf_slot), "microphone to call");
    checked(pjsua_conf_connect(info.conf_slot, 0), "call to speaker");
    if (recorder != PJSUA_INVALID_ID)
        checked(pjsua_conf_connect(info.conf_slot, pjsua_recorder_get_conf_port(recorder)), "call to WAV");
    emit("media_active", id, 0, "audio bridge connected");
}

void voip_shutdown(void)
{
    if (!created) return;
    ready = 0;
    pjsua_call_hangup_all();
    pjsua_destroy();
    created = 0;
    account = current = player = recorder = PJSUA_INVALID_ID;
    emit("stopped", -1, 0, "endpoint destroyed; recording finalized");
    notify = NULL;
    context = NULL;
}

int voip_init(const voip_config *cfg, voip_callback cb, void *user)
{
    pjsua_config ua;
    pjsua_logging_config log;
    pjsua_media_config media;
    pjsua_transport_config transport;
    pjsua_acc_config ac;
    pjsua_transport_id tid;
    pj_status_t status;
    if (created) return checked(PJ_EINVALIDOP, "already initialized");
    notify = cb; context = user;
    if (!cfg || !cfg->identity_uri || cfg->sip_port == 0 || cfg->sip_port > 65535 ||
        cfg->rtp_port < 1024 || cfg->rtp_port > 65530)
        return checked(PJ_EINVAL, "invalid configuration");
    status = pjsua_create();
    if (checked(status, "create")) return status;
    created = 1;
#define TRY(expr) do { status = checked((expr), #expr); if (status) goto fail; } while (0)
    pjsua_config_default(&ua);
    ua.thread_cnt = 0;
    ua.max_calls = 2;
    ua.cb.on_incoming_call = incoming;
    ua.cb.on_call_state = call_state;
    ua.cb.on_call_media_state = media_state;
    pjsua_logging_config_default(&log);
    log.level = 5; log.console_level = 3;
    if (cfg->log_file) log.log_filename = pj_str((char *)cfg->log_file);
    pjsua_media_config_default(&media);
    media.clock_rate = 8000;
    media.snd_clock_rate = 8000;
    media.no_vad = PJ_TRUE;
    media.ec_tail_len = 0;
    TRY(pjsua_init(&ua, &log, &media));
    pjsua_transport_config_default(&transport);
    transport.port = cfg->sip_port;
    if (cfg->bind_ip) transport.bound_addr = pj_str((char *)cfg->bind_ip);
    if (cfg->public_ip) transport.public_addr = pj_str((char *)cfg->public_ip);
    TRY(pjsua_transport_create(PJSIP_TRANSPORT_UDP, &transport, &tid));
    pjsua_acc_config_default(&ac);
    ac.id = pj_str((char *)cfg->identity_uri);
    ac.transport_id = tid;
    ac.register_on_acc_add = PJ_FALSE;
    ac.allow_contact_rewrite = PJ_FALSE;
    ac.rtp_cfg.port = cfg->rtp_port;
    ac.rtp_cfg.port_range = 2;
    if (cfg->bind_ip) ac.rtp_cfg.bound_addr = pj_str((char *)cfg->bind_ip);
    if (cfg->public_ip) ac.rtp_cfg.public_addr = pj_str((char *)cfg->public_ip);
    TRY(pjsua_acc_add(&ac, PJ_TRUE, &account));
    TRY(pjsua_start());
    if (cfg->null_audio) TRY(pjsua_set_null_snd_dev());
    if (cfg->send_wav && *cfg->send_wav) {
        pj_str_t path = pj_str((char *)cfg->send_wav);
        TRY(pjsua_player_create(&path, 0, &player));
    }
    if (cfg->record_wav && *cfg->record_wav) {
        pj_str_t path = pj_str((char *)cfg->record_wav);
        TRY(pjsua_recorder_create(&path, 0, NULL, -1, 0, &recorder));
    }
    ready = 1;
    emit("ready", -1, 0, cfg->identity_uri);
    return PJ_SUCCESS;
fail:
    voip_shutdown();
    return status;
#undef TRY
}

int voip_poll(unsigned timeout_ms)
{
    if (!ready) return -checked(PJ_EINVALIDOP, "poll before init");
    if (timeout_ms > 1000) return -checked(PJ_EINVAL, "poll timeout exceeds 1000 ms");
    return pjsua_handle_events(timeout_ms);
}

int voip_dial(const char *uri)
{
    pjsua_call_setting settings;
    pj_str_t dest;
    if (!ready || current != PJSUA_INVALID_ID) return checked(PJ_EINVALIDOP, "dial while unavailable");
    if (!uri || pjsua_verify_sip_url(uri) != PJ_SUCCESS) return checked(PJ_EINVAL, "invalid SIP URI");
    dest = pj_str((char *)uri);
    pjsua_call_setting_default(&settings);
    settings.aud_cnt = 1; settings.vid_cnt = 0;
    return checked(pjsua_call_make_call(account, &dest, &settings, NULL, NULL, &current), "dial");
}

int voip_answer(void)
{
    pjsua_call_info info;
    if (!ready || current == PJSUA_INVALID_ID) return checked(PJ_EINVALIDOP, "no incoming call");
    if (pjsua_call_get_info(current, &info) != PJ_SUCCESS ||
        info.role != PJSIP_ROLE_UAS ||
        (info.state != PJSIP_INV_STATE_INCOMING && info.state != PJSIP_INV_STATE_EARLY))
        return checked(PJ_EINVALIDOP, "call is not awaiting answer");
    return checked(pjsua_call_answer(current, 200, NULL, NULL), "answer");
}

int voip_hangup(void)
{
    if (!ready || current == PJSUA_INVALID_ID) return checked(PJ_EINVALIDOP, "no active call");
    return checked(pjsua_call_hangup(current, 0, NULL, NULL), "hangup");
}

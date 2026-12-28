// See aka_dlna_av.h. Plain C, tested on the host.
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "aka_dlna_av.h"

#define ARG_MAX 64
#define URL_SHORT "http://"
#define ERR_CONNECTION 706
#define NOT_THERE "NOT_IMPLEMENTED"
#define COUNTER_UNKNOWN "2147483647"

#define PROTOCOL_INFO                                                                   \
    "http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,http-get:*:audio/mpeg:*,"        \
    "http-get:*:audio/mp4:*,http-get:*:audio/x-m4a:*,http-get:*:audio/aac:*,"           \
    "http-get:*:audio/L16;rate=44100;channels=2:*,"                                     \
    "http-get:*:audio/L16;rate=48000;channels=2:*,http-get:*:audio/L16:*,"              \
    "http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:audio/ogg:*"

#define SOAP_HEAD                                                        \
    "<?xml version=\"1.0\"?>\n"                                          \
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" " \
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
#define SOAP_TAIL "</s:Body></s:Envelope>"
#define EVENT_HEAD "<e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\">"
#define EVENT_TAIL "</e:propertyset>"

typedef struct {
    aka_dlna_av_t *av;
    aka_xml_span_t body;
    int player_volume;
    uint32_t now_ms;
    char *reply; // AKA_DLNA_REPLY_MAX
    bool full;
    aka_dlna_todo_t *todo;
} call_t;

typedef int (*action_fn)(call_t *call); // 0, or a UPnP error

static const char *state_name(aka_dlna_state_t state)
{
    static const char *const NAMES[] = {[AKA_DLNA_NO_MEDIA] = "NO_MEDIA_PRESENT",
                                        [AKA_DLNA_STOPPED] = "STOPPED",
                                        [AKA_DLNA_TRANSITIONING] = "TRANSITIONING",
                                        [AKA_DLNA_PLAYING] = "PLAYING",
                                        [AKA_DLNA_PAUSED] = "PAUSED_PLAYBACK"};
    return NAMES[state];
}

static const char *actions_in(aka_dlna_state_t state)
{
    static const char *const ACTIONS[] = {[AKA_DLNA_NO_MEDIA] = "",
                                          [AKA_DLNA_STOPPED] = "Play",
                                          [AKA_DLNA_TRANSITIONING] = "Stop",
                                          [AKA_DLNA_PLAYING] = "Pause,Stop,Seek",
                                          [AKA_DLNA_PAUSED] = "Play,Stop,Seek"};
    return ACTIONS[state];
}

static void set_state(aka_dlna_av_t *av, aka_dlna_state_t state)
{
    if (av->state != state) {
        av->state = state;
        av->news |= 1u << AKA_DLNA_AVT;
    }
}

static void time_text(uint32_t ms, char *out, size_t size)
{
    const uint32_t s = ms / 1000u;
    snprintf(out, size, "%" PRIu32 ":%02u:%02u", s / 3600u, (unsigned)(s / 60u % 60u),
             (unsigned)(s % 60u));
}

// ---------------- the reply ----------------

static void raw(call_t *call, const char *text)
{
    call->full = call->full || !aka_xml_append(call->reply, AKA_DLNA_REPLY_MAX, text);
}

// One argument of the reply.
static void add(call_t *call, const char *name, const char *value)
{
    raw(call, "<");
    raw(call, name);
    raw(call, ">");
    call->full = call->full || !aka_xml_append_escaped(call->reply, AKA_DLNA_REPLY_MAX, value);
    raw(call, "</");
    raw(call, name);
    raw(call, ">");
}

static void add_number(call_t *call, const char *name, long value)
{
    char text[16];
    snprintf(text, sizeof(text), "%ld", value);
    add(call, name, text);
}

static void add_time(call_t *call, const char *name, uint32_t ms)
{
    char text[16];
    time_text(ms, text, sizeof(text));
    add(call, name, text);
}

int aka_dlna_av_fault(int code, char *reply, size_t size)
{
    static const struct {
        int code;
        const char *text;
    } TEXTS[] = {
        {AKA_DLNA_ERR_ACTION, "Invalid Action"},
        {AKA_DLNA_ERR_ARGS, "Invalid Args"},
        {AKA_DLNA_ERR_FAILED, "Action Failed"},
        {AKA_DLNA_ERR_TRANSITION, "Transition not available"},
        {AKA_DLNA_ERR_NO_CONTENT, "No contents"},
        {ERR_CONNECTION, "Invalid connection reference"},
        {AKA_DLNA_ERR_SEEK_MODE, "Seek mode not supported"},
        {AKA_DLNA_ERR_SEEK_TARGET, "Illegal seek target"},
        {AKA_DLNA_ERR_MIME, "Illegal MIME-Type"},
        {AKA_DLNA_ERR_NOT_FOUND, "Resource not found"},
        {AKA_DLNA_ERR_SPEED, "Play speed not supported"},
        {AKA_DLNA_ERR_INSTANCE, "Invalid InstanceID"},
    };
    const char *text = "Action Failed";
    for (size_t i = 0; i < sizeof(TEXTS) / sizeof(TEXTS[0]); i++) {
        text = TEXTS[i].code == code ? TEXTS[i].text : text;
    }
    snprintf(reply, size,
             SOAP_HEAD "<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError"
                       "</faultstring><detail><UPnPError "
                       "xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>%d</errorCode>"
                       "<errorDescription>%s</errorDescription></UPnPError></detail>"
                       "</s:Fault>" SOAP_TAIL,
             code, text);
    return 500;
}

// ---------------- arguments ----------------

// The argument `name` as text. false: it is not there, or longer than `size`.
static bool argument(const call_t *call, const char *name, char *out, size_t size)
{
    aka_xml_span_t inner;
    return aka_xml_find(call->body, name, &inner, NULL) && aka_xml_text(inner, out, size);
}

static bool number_argument(const call_t *call, const char *name, long max, long *out)
{
    char text[ARG_MAX];
    if (!argument(call, name, text, sizeof(text)) || text[0] == '\0') {
        return false;
    }
    long value = 0;
    for (const char *at = text; *at != '\0'; at++) {
        if (*at < '0' || *at > '9' || value > max) {
            return false;
        }
        value = value * 10 + (*at - '0');
    }
    *out = value;
    return value <= max;
}

// ---------------- AVTransport ----------------

// Lets go of what plays, if anything does.
static void halt(call_t *call)
{
    aka_dlna_av_t *av = call->av;
    if (av->state == AKA_DLNA_PLAYING || av->state == AKA_DLNA_PAUSED
        || av->state == AKA_DLNA_TRANSITIONING) {
        av->play_id++;
        call->todo->act = AKA_DLNA_DO_STOP;
    }
    av->position_ms = 0;
}

static void forget_media(aka_dlna_av_t *av)
{
    av->uri[0] = '\0';
    av->metadata[0] = '\0';
    aka_dlna_av_metadata(av, "");
    av->duration_ms = 0;
    set_state(av, AKA_DLNA_NO_MEDIA);
}

// http or https, without a user name, and without anything that a request line
// could not carry.
static bool address(const char *uri)
{
    if (strncasecmp(uri, URL_SHORT, 7) != 0 && strncasecmp(uri, "https://", 8) != 0) {
        return false;
    }
    for (const unsigned char *at = (const unsigned char *)uri; *at != '\0'; at++) {
        if (*at <= ' ' || *at == 0x7f) {
            return false;
        }
    }
    const char *authority = strstr(uri, "://") + 3;
    return memchr(authority, '@', strcspn(authority, "/?#")) == NULL;
}

static int set_uri(call_t *call)
{
    aka_dlna_av_t *av = call->av;
    aka_xml_span_t inner;
    if (!aka_xml_find(call->body, "CurrentURI", &inner, NULL)) {
        return AKA_DLNA_ERR_ARGS;
    }
    const bool fits = aka_xml_text(inner, av->address, sizeof(av->address));
    if (!fits || (av->address[0] != '\0' && !address(av->address))) {
        return AKA_DLNA_ERR_NOT_FOUND;
    }
    halt(call);
    memcpy(av->uri, av->address, sizeof(av->uri));
    av->failed = false;
    av->news |= 1u << AKA_DLNA_AVT;
    if (av->uri[0] == '\0') {
        forget_media(av);
        return 0;
    }
    av->work[0] = '\0';
    if (aka_xml_find(call->body, "CurrentURIMetaData", &inner, NULL)) {
        (void)aka_xml_text(inner, av->work, sizeof(av->work));
    }
    aka_dlna_av_metadata(av, av->work);
    // Half a document is no use to the one who asks for it back.
    const size_t len = strlen(av->work);
    memcpy(av->metadata, len < sizeof(av->metadata) ? av->work : "",
           len < sizeof(av->metadata) ? len + 1 : 1);
    if (!aka_dlna_mime_playable(av->mime)) {
        forget_media(av);
        return AKA_DLNA_ERR_MIME;
    }
    av->duration_ms = av->meta_duration_ms;
    set_state(av, AKA_DLNA_STOPPED);
    return 0;
}

static int play(call_t *call)
{
    aka_dlna_av_t *av = call->av;
    char speed[ARG_MAX];
    if (argument(call, "Speed", speed, sizeof(speed)) && strcmp(speed, "1") != 0) {
        return AKA_DLNA_ERR_SPEED;
    }
    switch (av->state) {
    case AKA_DLNA_NO_MEDIA: return AKA_DLNA_ERR_NO_CONTENT;
    case AKA_DLNA_PAUSED:
        call->todo->act = AKA_DLNA_DO_RESUME;
        set_state(av, AKA_DLNA_PLAYING);
        return 0;
    case AKA_DLNA_STOPPED:
        av->play_id++;
        av->failed = false;
        av->position_ms = 0;
        av->duration_ms = av->meta_duration_ms;
        av->volume = aka_dlna_volume_guard(av->volume, call->now_ms);
        set_state(av, AKA_DLNA_TRANSITIONING);
        *call->todo = (aka_dlna_todo_t){.act = AKA_DLNA_DO_OPEN, .later = true};
        return 0;
    default: return 0; // it plays, or is about to
    }
}

static int pause_play(call_t *call)
{
    if (call->av->state == AKA_DLNA_PAUSED) {
        return 0;
    }
    if (call->av->state != AKA_DLNA_PLAYING) {
        return AKA_DLNA_ERR_TRANSITION;
    }
    call->todo->act = AKA_DLNA_DO_PAUSE;
    set_state(call->av, AKA_DLNA_PAUSED);
    return 0;
}

static int stop(call_t *call)
{
    halt(call);
    if (call->av->state != AKA_DLNA_NO_MEDIA) {
        set_state(call->av, AKA_DLNA_STOPPED);
    }
    return 0;
}

static int seek(call_t *call)
{
    aka_dlna_av_t *av = call->av;
    char unit[ARG_MAX];
    char target[ARG_MAX];
    if (!argument(call, "Unit", unit, sizeof(unit))
        || !argument(call, "Target", target, sizeof(target))) {
        return AKA_DLNA_ERR_ARGS;
    }
    if (strcmp(unit, "REL_TIME") != 0 && strcmp(unit, "ABS_TIME") != 0) {
        return AKA_DLNA_ERR_SEEK_MODE;
    }
    if (av->state != AKA_DLNA_PLAYING && av->state != AKA_DLNA_PAUSED) {
        return AKA_DLNA_ERR_TRANSITION;
    }
    uint32_t ms = 0;
    if (!aka_dlna_time_parse(target, &ms) || (av->duration_ms > 0 && ms > av->duration_ms)) {
        return AKA_DLNA_ERR_SEEK_TARGET;
    }
    av->seek_ms = ms;
    *call->todo = (aka_dlna_todo_t){.act = AKA_DLNA_DO_SEEK, .later = true};
    return 0;
}

static int transport_info(call_t *call)
{
    add(call, "CurrentTransportState", state_name(call->av->state));
    add(call, "CurrentTransportStatus", call->av->failed ? "ERROR_OCCURRED" : "OK");
    add(call, "CurrentSpeed", "1");
    return 0;
}

static int position_info(call_t *call)
{
    const aka_dlna_av_t *av = call->av;
    const bool media = av->state != AKA_DLNA_NO_MEDIA;
    add_number(call, "Track", media ? 1 : 0);
    add_time(call, "TrackDuration", av->duration_ms);
    add(call, "TrackMetaData", av->metadata);
    add(call, "TrackURI", av->uri);
    add_time(call, "RelTime", av->position_ms);
    add_time(call, "AbsTime", av->position_ms);
    add(call, "RelCount", COUNTER_UNKNOWN);
    add(call, "AbsCount", COUNTER_UNKNOWN);
    return 0;
}

static int media_info(call_t *call)
{
    const aka_dlna_av_t *av = call->av;
    const bool media = av->state != AKA_DLNA_NO_MEDIA;
    add_number(call, "NrTracks", media ? 1 : 0);
    add_time(call, "MediaDuration", av->duration_ms);
    add(call, "CurrentURI", av->uri);
    add(call, "CurrentURIMetaData", av->metadata);
    add(call, "NextURI", NOT_THERE);
    add(call, "NextURIMetaData", NOT_THERE);
    add(call, "PlayMedium", media ? "NETWORK" : "NONE");
    add(call, "RecordMedium", NOT_THERE);
    add(call, "WriteStatus", NOT_THERE);
    return 0;
}

static int transport_settings(call_t *call)
{
    add(call, "PlayMode", "NORMAL");
    add(call, "RecQualityMode", NOT_THERE);
    return 0;
}

static int device_capabilities(call_t *call)
{
    add(call, "PlayMedia", "NETWORK");
    add(call, "RecMedia", NOT_THERE);
    add(call, "RecQualityModes", NOT_THERE);
    return 0;
}

static int transport_actions(call_t *call)
{
    add(call, "Actions", actions_in(call->av->state));
    return 0;
}

// ---------------- RenderingControl ----------------

// Only the one channel that there is.
static bool master(const call_t *call)
{
    char channel[ARG_MAX];
    return !argument(call, "Channel", channel, sizeof(channel)) || strcmp(channel, "Master") == 0;
}

static int get_volume(call_t *call)
{
    if (!master(call)) {
        return AKA_DLNA_ERR_ARGS;
    }
    add_number(call, "CurrentVolume",
               aka_dlna_volume_report(call->av->volume, call->player_volume));
    return 0;
}

static int set_volume(call_t *call)
{
    long percent = 0;
    if (!master(call) || !number_argument(call, "DesiredVolume", 100, &percent)) {
        return AKA_DLNA_ERR_ARGS;
    }
    call->av->volume = aka_dlna_volume_request(call->av->volume, (int)percent, call->player_volume,
                                               call->now_ms);
    aka_dlna_av_volume_news(call->av);
    return 0;
}

static int get_mute(call_t *call)
{
    if (!master(call)) {
        return AKA_DLNA_ERR_ARGS;
    }
    add(call, "CurrentMute",
        aka_dlna_volume_muted(call->av->volume, call->player_volume) ? "1" : "0");
    return 0;
}

static int set_mute(call_t *call)
{
    char text[ARG_MAX];
    if (!master(call) || !argument(call, "DesiredMute", text, sizeof(text))) {
        return AKA_DLNA_ERR_ARGS;
    }
    const bool on = strcmp(text, "1") == 0 || strcasecmp(text, "true") == 0
                    || strcasecmp(text, "yes") == 0;
    const bool off = strcmp(text, "0") == 0 || strcasecmp(text, "false") == 0
                     || strcasecmp(text, "no") == 0;
    if (!on && !off) {
        return AKA_DLNA_ERR_ARGS;
    }
    call->av->volume = aka_dlna_volume_mute(call->av->volume, on, call->player_volume,
                                            call->now_ms);
    aka_dlna_av_volume_news(call->av);
    return 0;
}

// ---------------- ConnectionManager ----------------

static int protocol_info(call_t *call)
{
    add(call, "Source", "");
    add(call, "Sink", PROTOCOL_INFO);
    return 0;
}

static int connection_ids(call_t *call)
{
    add(call, "ConnectionIDs", "0");
    return 0;
}

static int connection_info(call_t *call)
{
    long id = 0;
    if (!number_argument(call, "ConnectionID", 0, &id)) {
        return ERR_CONNECTION;
    }
    add(call, "RcsID", "0");
    add(call, "AVTransportID", "0");
    add(call, "ProtocolInfo", "");
    add(call, "PeerConnectionManager", "");
    add(call, "PeerConnectionID", "-1");
    add(call, "Direction", "Input");
    add(call, "Status", "OK");
    return 0;
}

// ---------------- dispatch ----------------

static const struct {
    aka_dlna_service_t service;
    const char *name;
    action_fn fn;
} ACTIONS[] = {
    {AKA_DLNA_AVT, "SetAVTransportURI", set_uri},
    {AKA_DLNA_AVT, "Play", play},
    {AKA_DLNA_AVT, "Pause", pause_play},
    {AKA_DLNA_AVT, "Stop", stop},
    {AKA_DLNA_AVT, "Seek", seek},
    {AKA_DLNA_AVT, "GetTransportInfo", transport_info},
    {AKA_DLNA_AVT, "GetPositionInfo", position_info},
    {AKA_DLNA_AVT, "GetMediaInfo", media_info},
    {AKA_DLNA_AVT, "GetTransportSettings", transport_settings},
    {AKA_DLNA_AVT, "GetDeviceCapabilities", device_capabilities},
    {AKA_DLNA_AVT, "GetCurrentTransportActions", transport_actions},
    {AKA_DLNA_RC, "GetVolume", get_volume},
    {AKA_DLNA_RC, "SetVolume", set_volume},
    {AKA_DLNA_RC, "GetMute", get_mute},
    {AKA_DLNA_RC, "SetMute", set_mute},
    {AKA_DLNA_CM, "GetProtocolInfo", protocol_info},
    {AKA_DLNA_CM, "GetCurrentConnectionIDs", connection_ids},
    {AKA_DLNA_CM, "GetCurrentConnectionInfo", connection_info},
};

// The action of `"urn:...:service:AVTransport:1#Play"` if it is of `service`.
static int find_action(aka_dlna_service_t service, const char *soap_action)
{
    const char *at = soap_action[0] == '"' ? soap_action + 1 : soap_action;
    const char *type = aka_dlna_service_type(service);
    const size_t n = strlen(type);
    if (strncmp(at, type, n) != 0 || at[n] != '#') {
        return -1;
    }
    const char *name = at + n + 1;
    const size_t len = strcspn(name, "\"");
    for (size_t i = 0; i < sizeof(ACTIONS) / sizeof(ACTIONS[0]); i++) {
        if (ACTIONS[i].service == service && strlen(ACTIONS[i].name) == len
            && memcmp(ACTIONS[i].name, name, len) == 0) {
            return (int)i;
        }
    }
    return -1;
}

void aka_dlna_av_init(aka_dlna_av_t *av, int player_volume)
{
    memset(av, 0, sizeof(*av));
    av->volume = aka_dlna_volume_start(player_volume);
}

int aka_dlna_av_action(aka_dlna_av_t *av, aka_dlna_service_t service, const char *soap_action,
                       aka_xml_span_t body, int player_volume, uint32_t now_ms, char *reply,
                       aka_dlna_todo_t *todo)
{
    *todo = (aka_dlna_todo_t){0};
    call_t call = {.av = av,
                   .body = body,
                   .player_volume = player_volume,
                   .now_ms = now_ms,
                   .reply = reply,
                   .todo = todo};
    const int action = find_action(service, soap_action);
    if (action < 0) {
        return aka_dlna_av_fault(AKA_DLNA_ERR_ACTION, reply, AKA_DLNA_REPLY_MAX);
    }
    if (body.at == NULL || !aka_xml_safe(body.at, body.len)) {
        return aka_dlna_av_fault(AKA_DLNA_ERR_ARGS, reply, AKA_DLNA_REPLY_MAX);
    }
    long instance = 0;
    if (service != AKA_DLNA_CM && !number_argument(&call, "InstanceID", 0, &instance)) {
        return aka_dlna_av_fault(AKA_DLNA_ERR_INSTANCE, reply, AKA_DLNA_REPLY_MAX);
    }
    reply[0] = '\0';
    raw(&call, SOAP_HEAD "<u:");
    raw(&call, ACTIONS[action].name);
    raw(&call, "Response xmlns:u=\"");
    raw(&call, aka_dlna_service_type(service));
    raw(&call, "\">");
    const int code = ACTIONS[action].fn(&call);
    raw(&call, "</u:");
    raw(&call, ACTIONS[action].name);
    raw(&call, "Response>" SOAP_TAIL);
    if (code != 0 || call.full) {
        todo->later = false; // a stop that goes with it is still carried out
        return aka_dlna_av_fault(code != 0 ? code : AKA_DLNA_ERR_FAILED, reply, AKA_DLNA_REPLY_MAX);
    }
    return 200;
}

// ---------------- what the player task says ----------------

bool aka_dlna_av_opened(aka_dlna_av_t *av, unsigned play_id, int code, uint32_t duration_ms)
{
    if (play_id != av->play_id || av->state != AKA_DLNA_TRANSITIONING) {
        return false;
    }
    av->failed = code != 0;
    if (duration_ms > 0) {
        av->duration_ms = duration_ms;
    }
    set_state(av, code == 0 ? AKA_DLNA_PLAYING : AKA_DLNA_STOPPED);
    return true;
}

void aka_dlna_av_closed(aka_dlna_av_t *av, unsigned play_id)
{
    if (play_id == av->play_id && (av->state == AKA_DLNA_PLAYING || av->state == AKA_DLNA_PAUSED)) {
        av->position_ms = 0;
        set_state(av, AKA_DLNA_STOPPED);
    }
}

void aka_dlna_av_paused(aka_dlna_av_t *av, bool paused)
{
    if (av->state == AKA_DLNA_PLAYING && paused) {
        set_state(av, AKA_DLNA_PAUSED);
    } else if (av->state == AKA_DLNA_PAUSED && !paused) {
        set_state(av, AKA_DLNA_PLAYING);
    }
}

void aka_dlna_av_position(aka_dlna_av_t *av, uint32_t position_ms, uint32_t duration_ms)
{
    av->position_ms = position_ms;
    if (duration_ms > 0 && duration_ms != av->duration_ms) {
        av->duration_ms = duration_ms;
        av->news |= 1u << AKA_DLNA_AVT;
    }
}

void aka_dlna_av_volume_news(aka_dlna_av_t *av)
{
    av->news |= 1u << AKA_DLNA_RC;
}

// ---------------- events ----------------

typedef struct {
    char *out;
    size_t size;
    bool full;
} text_t;

static void put(text_t *text, const char *part)
{
    text->full = text->full || !aka_xml_append(text->out, text->size, part);
}

static void put_escaped(text_t *text, const char *part)
{
    text->full = text->full || !aka_xml_append_escaped(text->out, text->size, part);
}

static void val(text_t *text, const char *name, const char *attributes, const char *value)
{
    put(text, "<");
    put(text, name);
    put(text, attributes);
    put(text, " val=\"");
    put_escaped(text, value);
    put(text, "\"/>");
}

static void property(text_t *text, const char *name, const char *value)
{
    put(text, "<e:property><");
    put(text, name);
    put(text, ">");
    put_escaped(text, value);
    put(text, "</");
    put(text, name);
    put(text, "></e:property>");
}

// The LastChange document of AVTransport or RenderingControl, into av->work.
static bool last_change(aka_dlna_av_t *av, aka_dlna_service_t service, int player_volume)
{
    text_t event = {.out = av->work, .size = sizeof(av->work)};
    av->work[0] = '\0';
    put(&event, "<Event xmlns=\"urn:schemas-upnp-org:metadata-1-0/");
    put(&event, service == AKA_DLNA_AVT ? "AVT/" : "RCS/");
    put(&event, "\"><InstanceID val=\"0\">");
    if (service == AKA_DLNA_AVT) {
        char duration[16];
        time_text(av->duration_ms, duration, sizeof(duration));
        val(&event, "TransportState", "", state_name(av->state));
        val(&event, "TransportStatus", "", av->failed ? "ERROR_OCCURRED" : "OK");
        val(&event, "CurrentTransportActions", "", actions_in(av->state));
        val(&event, "AVTransportURI", "", av->uri);
        val(&event, "CurrentTrackURI", "", av->uri);
        val(&event, "CurrentTrackDuration", "", duration);
    } else {
        char volume[8];
        snprintf(volume, sizeof(volume), "%d", aka_dlna_volume_report(av->volume, player_volume));
        val(&event, "Volume", " channel=\"Master\"", volume);
        val(&event, "Mute", " channel=\"Master\"",
            aka_dlna_volume_muted(av->volume, player_volume) ? "1" : "0");
    }
    put(&event, "</InstanceID></Event>");
    return !event.full;
}

size_t aka_dlna_av_event(aka_dlna_av_t *av, aka_dlna_service_t service, int player_volume,
                         char *out, size_t size)
{
    text_t text = {.out = out, .size = size};
    if (size == 0 || (service != AKA_DLNA_CM && !last_change(av, service, player_volume))) {
        return 0;
    }
    out[0] = '\0';
    put(&text, EVENT_HEAD);
    if (service == AKA_DLNA_CM) {
        property(&text, "SourceProtocolInfo", "");
        property(&text, "SinkProtocolInfo", PROTOCOL_INFO);
        property(&text, "CurrentConnectionIDs", "0");
    } else {
        property(&text, "LastChange", av->work);
    }
    put(&text, EVENT_TAIL);
    return text.full ? 0 : strlen(out);
}

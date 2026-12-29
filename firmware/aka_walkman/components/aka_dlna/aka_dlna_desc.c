// See aka_dlna_desc.h. Plain C, tested on the host.
#include <stdio.h>
#include <string.h>

#include "aka_dlna_desc.h"
#include "aka_dlna_xml.h"

#define NAME_ESCAPED_MAX 400

#define SCPD_HEAD                                            \
    "<?xml version=\"1.0\"?>\n"                              \
    "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\">"      \
    "<specVersion><major>1</major><minor>0</minor></specVersion>"
#define ACTION(name, args) "<action><name>" name "</name><argumentList>" args "</argumentList></action>"
#define ARG(name, direction, var)                                                  \
    "<argument><name>" name "</name><direction>" direction "</direction>"          \
    "<relatedStateVariable>" var "</relatedStateVariable></argument>"
#define IN(name, var) ARG(name, "in", var)
#define OUT(name, var) ARG(name, "out", var)
#define VAR(name, type) \
    "<stateVariable sendEvents=\"no\"><name>" name "</name><dataType>" type "</dataType></stateVariable>"
#define EVENTED(name, type) \
    "<stateVariable sendEvents=\"yes\"><name>" name "</name><dataType>" type "</dataType></stateVariable>"

#define INSTANCE IN("InstanceID", "A_ARG_TYPE_InstanceID")

static const char AVT[] = SCPD_HEAD "<actionList>" ACTION(
    "SetAVTransportURI",
    INSTANCE IN("CurrentURI", "AVTransportURI")
        IN("CurrentURIMetaData",
           "AVTransportURIMetaData")) ACTION("Play", INSTANCE IN("Speed", "TransportPlaySpeed"))
    ACTION("Pause", INSTANCE) ACTION("Stop", INSTANCE) ACTION(
        "Seek",
        INSTANCE IN("Unit", "A_ARG_TYPE_SeekMode") IN(
            "Target",
            "A_ARG_TYPE_SeekTarget")) ACTION("GetTransportInfo",
                                             INSTANCE OUT("CurrentTransportState", "TransportState")
                                                 OUT("CurrentTransportStatus", "TransportStatus")
                                                     OUT("CurrentSpeed", "TransportPlaySpeed"))
        ACTION(
            "GetPositionInfo",
            INSTANCE OUT("Track",
                         "CurrentTrack") OUT("TrackDuration", "CurrentTrackDuration")
                OUT("TrackMetaData", "CurrentTrackMetaData") OUT("TrackURI", "CurrentTrackURI")
                    OUT("RelTime",
                        "RelativeTimePosition") OUT("AbsTime", "AbsoluteTimePosition")
                        OUT("RelCount",
                            "RelativeCounterPosition") OUT("AbsCount", "AbsoluteCounterPosition"))
            ACTION(
                "GetMediaInfo",
                INSTANCE OUT("NrTracks",
                             "NumberOfTracks") OUT("MediaDuration", "CurrentMediaDuration")
                    OUT("CurrentURI",
                        "AVTransportURI") OUT("CurrentURIMetaData",
                                              "AVTransportURIMetaData") OUT("NextURI",
                                                                            "NextAVTransportURI")
                        OUT("NextURIMetaData", "NextAVTransportURIMetaData") OUT(
                            "PlayMedium",
                            "PlaybackStorageMedium") OUT("RecordMedium", "RecordStorageMedium")
                            OUT("WriteStatus", "RecordMediumWriteStatus"))
                ACTION("GetTransportSettings", INSTANCE OUT("PlayMode", "CurrentPlayMode") OUT(
                                                   "RecQualityMode", "CurrentRecordQualityMode"))
                    ACTION(
                        "GetDeviceCapabilities", INSTANCE OUT("PlayMedia",
                                                              "PossiblePlaybackStorageMedia")
                                                     OUT("RecMedia", "PossibleRecordStorageMedia")
                                                         OUT("RecQualityModes",
                                                             "PossibleRecordQualityModes"))
                        ACTION(
                            "GetCurrentTransportActions",
                            INSTANCE OUT(
                                "Actions",
                                "CurrentTransportActions")) "</actionList><serviceStateTable>" EVENTED("LastChange",
                                                                                                       "string")
                            VAR("TransportState", "string") VAR("TransportStatus", "string") VAR(
                                "TransportPlaySpeed",
                                "string") VAR("AVTransportURI",
                                              "string") VAR("AVTransportURIMetaData", "string")
                                VAR("NextAVTransportURI", "string") VAR(
                                    "NextAVTransportURIMetaData",
                                    "string") VAR("CurrentTrack",
                                                  "ui4") VAR("NumberOfTracks", "ui4")
                                    VAR("CurrentTrackDuration", "string") VAR(
                                        "CurrentMediaDuration",
                                        "string") VAR("CurrentTrackMetaData",
                                                      "string") VAR("CurrentTrackURI", "string")
                                        VAR("RelativeTimePosition", "string") VAR(
                                            "AbsoluteTimePosition",
                                            "string") VAR("RelativeCounterPosition",
                                                          "i4") VAR("AbsoluteCounterPosition", "i4")
                                            VAR("CurrentPlayMode", "string") VAR(
                                                "CurrentRecordQualityMode",
                                                "string") VAR("PlaybackStorageMedium", "string")
                                                VAR("RecordStorageMedium", "string") VAR(
                                                    "RecordMediumWriteStatus",
                                                    "string") VAR("PossiblePlaybackStorageMedia",
                                                                  "string")
                                                    VAR("PossibleRecordStorageMedia", "string") VAR(
                                                        "PossibleRecordQualityModes",
                                                        "string") VAR("CurrentTransportActions",
                                                                      "string")
                                                        VAR("A_ARG_TYPE_InstanceID", "ui4") VAR(
                                                            "A_ARG_TYPE_SeekMode", "string")
                                                            VAR("A_ARG_TYPE_SeekTarget",
                                                                "string") "</serviceStateTable></scpd>";

#define CHANNEL IN("Channel", "A_ARG_TYPE_Channel")

static const char RC[] = SCPD_HEAD "<actionList>" ACTION(
    "GetVolume",
    INSTANCE CHANNEL OUT("CurrentVolume",
                         "Volume")) ACTION("SetVolume",
                                           INSTANCE CHANNEL IN(
                                               "DesiredVolume",
                                               "Volume")) ACTION("GetMute",
                                                                 INSTANCE CHANNEL OUT("CurrentMute",
                                                                                      "Mute"))
    ACTION("SetMute", INSTANCE CHANNEL IN("DesiredMute", "Mute")) "</actionList><serviceStateTable>" EVENTED(
        "LastChange",
        "string") "<stateVariable sendEvents=\"no\"><name>Volume</name><dataType>ui2</dataType>"
                  "<allowedValueRange><minimum>0</minimum><maximum>100</maximum><step>1</step>"
                  "</allowedValueRange></stateVariable>" VAR("Mute", "boolean")
                      VAR("A_ARG_TYPE_InstanceID", "ui4")
                          VAR("A_ARG_TYPE_Channel", "string") "</serviceStateTable></scpd>";

static const char CM[] = SCPD_HEAD "<actionList>" ACTION(
    "GetProtocolInfo", OUT("Source", "SourceProtocolInfo") OUT("Sink", "SinkProtocolInfo"))
    ACTION("GetCurrentConnectionIDs", OUT("ConnectionIDs", "CurrentConnectionIDs")) ACTION(
        "GetCurrentConnectionInfo",
        IN("ConnectionID", "A_ARG_TYPE_ConnectionID") OUT("RcsID", "A_ARG_TYPE_RcsID") OUT(
            "AVTransportID", "A_ARG_TYPE_AVTransportID") OUT("ProtocolInfo",
                                                             "A_ARG_TYPE_ProtocolInfo")
            OUT("PeerConnectionManager",
                "A_ARG_TYPE_ConnectionManager") OUT("PeerConnectionID", "A_ARG_TYPE_ConnectionID")
                OUT("Direction", "A_ARG_TYPE_Direction") OUT(
                    "Status",
                    "A_ARG_TYPE_ConnectionStatus")) "</actionList><serviceStateTable>" EVENTED("SourceProtocolInfo",
                                                                                               "string")
        EVENTED("SinkProtocolInfo", "string") EVENTED("CurrentConnectionIDs", "string")
            VAR("A_ARG_TYPE_ConnectionStatus", "string")
                VAR("A_ARG_TYPE_ConnectionManager", "string") VAR("A_ARG_TYPE_Direction", "string")
                    VAR("A_ARG_TYPE_ConnectionID", "i4") VAR("A_ARG_TYPE_AVTransportID", "i4")
                        VAR("A_ARG_TYPE_RcsID", "i4")
                            VAR("A_ARG_TYPE_ProtocolInfo", "string") "</serviceStateTable></scpd>";

static const struct {
    const char *name;
    const char *type;
    const char *scpd_path;
    const char *control;
    const char *event;
    const char *scpd;
} SERVICES[AKA_DLNA_SERVICES] = {
    [AKA_DLNA_AVT] = {"AVTransport", "urn:schemas-upnp-org:service:AVTransport:1", "/dlna/avt.xml",
                      "/dlna/ctl/avt", "/dlna/evt/avt", AVT},
    [AKA_DLNA_RC] = {"RenderingControl", "urn:schemas-upnp-org:service:RenderingControl:1",
                     "/dlna/rc.xml", "/dlna/ctl/rc", "/dlna/evt/rc", RC},
    [AKA_DLNA_CM] = {"ConnectionManager", "urn:schemas-upnp-org:service:ConnectionManager:1",
                     "/dlna/cm.xml", "/dlna/ctl/cm", "/dlna/evt/cm", CM},
};

const char *aka_dlna_service_type(aka_dlna_service_t service)
{
    return SERVICES[service].type;
}

const char *aka_dlna_scpd_path(aka_dlna_service_t service)
{
    return SERVICES[service].scpd_path;
}

const char *aka_dlna_control_path(aka_dlna_service_t service)
{
    return SERVICES[service].control;
}

const char *aka_dlna_event_path(aka_dlna_service_t service)
{
    return SERVICES[service].event;
}

const char *aka_dlna_scpd(aka_dlna_service_t service)
{
    return SERVICES[service].scpd;
}

size_t aka_dlna_device_xml(char *out, size_t size, const char *name, const char *udn)
{
    char escaped[NAME_ESCAPED_MAX] = "";
    if (size == 0 || !aka_xml_append_escaped(escaped, sizeof(escaped), name)) {
        return 0;
    }
    int len = snprintf(out, size,
                       "<?xml version=\"1.0\"?>\n"
                       "<root xmlns=\"urn:schemas-upnp-org:device-1-0\">"
                       "<specVersion><major>1</major><minor>0</minor></specVersion><device>"
                       "<deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>"
                       "<friendlyName>%s</friendlyName><manufacturer>aka_walkman</manufacturer>"
                       "<modelName>aka_walkman</modelName><UDN>%s</UDN>"
                       "<dlna:X_DLNADOC xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">DMR-1.50"
                       "</dlna:X_DLNADOC><serviceList>",
                       escaped, udn);
    for (int i = 0; i < AKA_DLNA_SERVICES && len > 0 && (size_t)len < size; i++) {
        len += snprintf(out + len, size - (size_t)len,
                        "<service><serviceType>%s</serviceType>"
                        "<serviceId>urn:upnp-org:serviceId:%s</serviceId><SCPDURL>%s</SCPDURL>"
                        "<controlURL>%s</controlURL><eventSubURL>%s</eventSubURL></service>",
                        SERVICES[i].type, SERVICES[i].name, SERVICES[i].scpd_path,
                        SERVICES[i].control, SERVICES[i].event);
    }
    if (len > 0 && (size_t)len < size) {
        len += snprintf(out + len, size - (size_t)len, "</serviceList></device></root>");
    }
    return len > 0 && (size_t)len < size ? (size_t)len : 0;
}

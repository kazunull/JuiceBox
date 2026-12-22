/* Test7. Change only in an isolated working copy. */
#ifndef JB_BIND_ANY
#define JB_BIND_ANY 1
#endif
#ifndef JB_JOIN_IFACE
#define JB_JOIN_IFACE 1
#endif
/* 0 relative, 1 absolute local, 2 remote control, 3 remote control + SCPD, 4 remote LOCATION */
#ifndef JB_STAGE
#define JB_STAGE 0
#endif
#ifndef JB_BASE
#define JB_BASE ""
#endif
/* Only for stage 1: the PS4's local HTTP address will be used. */
#if JB_STAGE < 0 || JB_STAGE > 4
#error Unknown JB_STAGE
#endif
#define JB_SERVER "Orbis/1.0 UPnP/1.0 JuiceBox/7.0"
#define JB_CD "urn:schemas-upnp-org:service:ContentDirectory:1"
#define JB_CM "urn:schemas-upnp-org:service:ConnectionManager:1"
#define JB_UUID "uuid:"
#define JB_MP3 "http-get:*:audio/mpeg:*"
#define JB_WAV "http-get:*:audio/wav:*"
#define JB_MAX_REQ 8192
#define JB_MAX_REPLY 40960
#define JB_GROUP "239.255.255.250:1900"

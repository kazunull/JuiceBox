/* Deliberately limited reader for flat UPnP action arguments. Never expands entities. */
static const char *tag(const char *p, const char *name, int closing) {
    size_t n = strlen(name);
    while ((p = strchr(p, '<'))) {
        p++;
        if ((*p == '/') != closing)
            continue;
        if (closing)
            p++;
        size_t k = strcspn(p, " \t\r\n/>:<");
        if (p[k] == ':')
            p += k + 1;
        if (!strncmp(p, name, n) && p[n] && strchr(" />\r\n\t", p[n]))
            return p;
    }
    return NULL;
}
static int arg(const char *p, const char *name, char *out, size_t cap) {
    const char *a = tag(p, name, 0);
    if (!a)
        return 0;
    const char *v = strchr(a, '>');
    if (!v || v[-1] == '/')
        return 0;
    v++;
    const char *e = strchr(v, '<');
    if (!e || e[1] != '/')
        return 0;
    const char *close = tag(e, name, 1);
    if (!close || !strchr(e, '>') || close > strchr(e, '>') || tag(e, name, 0))
        return 0;
    while (v < e && strchr(" \t\r\n", *v))
        v++;
    while (e > v && strchr(" \t\r\n", e[-1]))
        e--;
    if ((size_t)(e - v) >= cap)
        return 0;
    memcpy(out, v, e - v);
    out[e - v] = 0;
    return 1;
}
static int list_song(unsigned conn, const Song *s, const char *xml, char *fields, size_t cap) {
    char id[64], flag[48], start[24], count[24];
    unsigned first, limit;
    if (!arg(xml, "ObjectID", id, sizeof(id)) || !arg(xml, "BrowseFlag", flag, sizeof(flag)) ||
        !arg(xml, "StartingIndex", start, sizeof(start)) || !number(start, 0xffffffffU, &first) ||
        !arg(xml, "RequestedCount", count, sizeof(count)) || !number(count, 0xffffffffU, &limit))
        return 402;
    int meta = !strcmp(flag, "BrowseMetadata"), root = !strcmp(id, "0"), has = !!*s->url;
    if (!meta && strcmp(flag, "BrowseDirectChildren"))
        return 402;
    if (!root && (strcmp(id, "now") || !has))
        return 701;
    if (!root && !meta)
        return 710;
    (void)conn;
    unsigned total = meta ? 1 : has, shown = meta || (has && !first);
    JB_DETAIL("browse", "id=%u root=%d meta=%d first=%u limit=%u total=%u shown=%u version=%u", conn,
              root, meta, first, limit, total, shown, s->version);
    char node[16000] = "", didl[17000], escaped[30000];
    if (meta && root) {
        if (!FMT(node,
                 "<container id=\"0\" parentID=\"-1\" restricted=\"1\" "
                 "childCount=\"%d\"><dc:title>JuiceBox</"
                 "dc:title><upnp:class>object.container.storageFolder</upnp:class></container>",
                 has))
            return 501;
    } else if (shown) {
        char t[1600], a[800], u[12300];
        if (!escape_xml(*s->title ? s->title : "JuiceBox", t, sizeof(t)) ||
            !escape_xml(s->artist, a, sizeof(a)) || !escape_xml(s->url, u, sizeof(u)))
            return 501;
        size_t len = strlen(s->url);
        const char *proto = len >= 4 && !strcasecmp(s->url + len - 4, ".wav") ? JB_WAV : JB_MP3;
        if (!FMT(node,
                 "<item id=\"now\" parentID=\"0\" "
                 "restricted=\"1\"><dc:title>%s</dc:title><upnp:class>object.item.audioItem.musicTrack</"
                 "upnp:class><upnp:artist>%s</upnp:artist><res protocolInfo=\"%s\">%s</res></item>",
                 t, a, proto, u))
            return 501;
    }
    if (!FMT(didl,
             "<DIDL-Lite xmlns=\"urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/\" "
             "xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
             "xmlns:upnp=\"urn:schemas-upnp-org:metadata-1-0/upnp/\">%s</DIDL-Lite>",
             node) ||
        !escape_xml(didl, escaped, sizeof(escaped)))
        return 501;
    return fmt(fields, cap,
               "<Result>%s</Result><NumberReturned>%u</NumberReturned><TotalMatches>%u</"
               "TotalMatches><UpdateID>%u</UpdateID>",
               escaped, shown, total, s->version)
               ? 0
               : 501;
}
static void handle(Client *c, const Song *s) {
    char method[16], path[200], version[16], extra;
    char *end = strstr(c->request, "\r\n");
    if (!end) {
        reply(c, 400, "", 0, 0);
        return;
    }
    *end = 0;
    int parts = sscanf(c->request, "%15s %199s %15s %c", method, path, version, &extra);
    *end = '\r';
    if (parts != 3 || (strcmp(version, "HTTP/1.1") && strcmp(version, "HTTP/1.0"))) {
        reply(c, 400, "", 0, 0);
        return;
    }
    int head = !strcmp(method, "HEAD");
    JB_DETAIL("request", "id=%u method=%d route=%d http11=%d", c->id,
              head                             ? 2
              : !strcmp(method, "GET")         ? 1
              : !strcmp(method, "POST")        ? 3
              : !strcmp(method, "SUBSCRIBE")   ? 4
              : !strcmp(method, "UNSUBSCRIBE") ? 5
                                               : 0,
              !strcmp(path, "/description.xml") ? 1
              : !strcmp(path, "/cd_scpd.xml")   ? 2
              : !strcmp(path, "/cm_scpd.xml")   ? 3
              : !strcmp(path, "/cd_control")    ? 4
              : !strcmp(path, "/cm_control")    ? 5
                                                : 0,
              !strcmp(version, "HTTP/1.1"));
    if (head || !strcmp(method, "GET")) {
        const char *body = !strcmp(path, "/description.xml") ? description_xml
                           : !strcmp(path, "/cd_scpd.xml")   ? CD_SCPD
                           : !strcmp(path, "/cm_scpd.xml")   ? CM_SCPD
                                                             : NULL;
        reply(c, body ? 200 : 404, body ? body : "", head, 0);
        return;
    }
    if (!strcmp(method, "SUBSCRIBE") || !strcmp(method, "UNSUBSCRIBE")) {
        reply(c, 412, "", 0, 0);
        return;
    }
    int cd = !strcmp(path, "/cd_control");
    if (strcmp(method, "POST") || (!cd && strcmp(path, "/cm_control"))) {
        reply(c, 404, "", 0, 0);
        return;
    }
    char line[180], fields[32000] = "", body[34500];
    const char *service = cd ? JB_CD : JB_CM;
    if (header(c->request, "SOAPAction", line, sizeof(line)) != 1) {
        reply(c, 400, "", 0, 0);
        return;
    }
    char *key = line;
    if (*key == '"') {
        size_t n = strlen(key);
        if (n < 3 || key[n - 1] != '"') {
            reply(c, 400, "", 0, 0);
            return;
        }
        key[n - 1] = 0;
        key++;
    }
    char *hash = strchr(key, '#');
    if (!hash) {
        fault(c, 401, "Invalid Action");
        return;
    }
    *hash++ = 0;
    const char *xml = strstr(c->request, "\r\n\r\n") + 4;
    const char *b = tag(xml, "Body", 0);
    const char *begin = b ? strchr(b, '>') : NULL;
    if (strcmp(key, service) || !*hash ||
        strspn(hash, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789") != strlen(hash) ||
        !begin || !strstr(xml, "http://schemas.xmlsoap.org/soap/envelope/") || strstr(xml, "<!") ||
        !strstr(xml, service) || !tag(xml, "Body", 1)) {
        fault(c, 401, "Invalid Action");
        return;
    }
    begin++;
    begin += strspn(begin, " \n\t\r");
    const char *action = tag(begin, hash, 0), *gt = strchr(begin, '>');
    if (*begin != '<' || !action || !gt || action >= gt || (!tag(gt, hash, 1) && gt[-1] != '/')) {
        fault(c, 401, "Invalid Action");
        return;
    }
    int err = 0;
    if (cd && !strcmp(hash, "Browse"))
        err = list_song(c->id, s, gt, fields, sizeof(fields));
    else if (cd && !strcmp(hash, "GetSystemUpdateID"))
        FMT(fields, "<Id>%u</Id>", s->version);
    else if (cd && !strcmp(hash, "GetSearchCapabilities"))
        FMT(fields, "<SearchCaps></SearchCaps>");
    else if (cd && !strcmp(hash, "GetSortCapabilities"))
        FMT(fields, "<SortCaps></SortCaps>");
    else if (!cd && !strcmp(hash, "GetProtocolInfo"))
        FMT(fields, "<Source>" JB_MP3 "," JB_WAV "</Source><Sink></Sink>");
    else if (!cd && !strcmp(hash, "GetCurrentConnectionIDs"))
        FMT(fields, "<ConnectionIDs>0</ConnectionIDs>");
    else if (!cd && !strcmp(hash, "GetCurrentConnectionInfo")) {
        char id[24];
        if (!arg(gt, "ConnectionID", id, sizeof(id)))
            err = 402;
        else if (strcmp(id, "0"))
            err = 706;
        else
            FMT(fields,
                "<RcsID>-1</RcsID><AVTransportID>-1</AVTransportID><ProtocolInfo>" JB_MP3
                "</ProtocolInfo><PeerConnectionManager></PeerConnectionManager><PeerConnectionID>-1</"
                "PeerConnectionID><Direction>Output</Direction><Status>OK</Status>");
    } else {
        fault(c, 401, "Invalid Action");
        return;
    }
    JB_DETAIL("soap", "id=%u action=%d result=%d", c->id,
              !strcmp(hash, "Browse")                    ? 1
              : !strcmp(hash, "GetSystemUpdateID")       ? 2
              : !strcmp(hash, "GetSearchCapabilities")   ? 3
              : !strcmp(hash, "GetSortCapabilities")     ? 4
              : !strcmp(hash, "GetProtocolInfo")         ? 5
              : !strcmp(hash, "GetCurrentConnectionIDs") ? 6
                                                         : 7,
              err);
    if (err) {
        fault(c, err,
              err == 701   ? "No Such Object"
              : err == 710 ? "No Such Container"
              : err == 706 ? "No Such Connection"
              : err == 402 ? "Invalid Args"
                           : "Action Failed");
        return;
    }
    if (!FMT(body, ENV "<u:%sResponse xmlns:u=\"%s\">%s</u:%sResponse>" END_ENV, hash, service, fields,
             hash)) {
        fault(c, 501, "Action Failed");
        return;
    }
    reply(c, 200, body, 0, 1);
}

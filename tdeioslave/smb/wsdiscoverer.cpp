/////////////////////////////////////////////////////////////////////////////
//
// Project:     SMB tdeioslave for TDE
//
// File:        wsdiscoverer.cpp
//
// Abstract:    WS-Discovery support for SMB host browsing
//
// Author(s):   Sebastião Guerra
//
//---------------------------------------------------------------------------
//
// Copyright (c) 2026  Sebastião Guerra
//
// This program is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by the
// Free Software Foundation; either version 2.1 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU Lesser General Public License for more details.
//
//     You should have received a copy of the GNU General Public License
//     along with this program; see the file COPYING.  If not, please obtain
//     a copy from http://www.gnu.org/copyleft/gpl.html
//
/////////////////////////////////////////////////////////////////////////////

/*
 * The protocol messages and response parsing are implemented independently
 * against the published WS-Discovery / WS-Addressing / Publication Services
 * formats. No KDE, KDSoap, or wsdd implementation code is used.
 */

#include <config.h>

#include "wsdiscoverer.h"

#include <tqmap.h>
#include <tqregexp.h>
#include <tqsocketnotifier.h>
#include <tqstringlist.h>
#include <tqtimer.h>
#include <tquuid.h>
#include <tqxml.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

namespace
{

const char SOAP_NS[] = "http://www.w3.org/2003/05/soap-envelope";
const char WSA_NS[] = "http://schemas.xmlsoap.org/ws/2004/08/addressing";
const char WSD_NS[] = "http://schemas.xmlsoap.org/ws/2005/04/discovery";
const char WSDP_NS[] = "http://schemas.xmlsoap.org/ws/2006/02/devprof";
const char TRANSFER_NS[] = "http://schemas.xmlsoap.org/ws/2004/09/transfer";
const char MEX_NS[] = "http://schemas.xmlsoap.org/ws/2004/09/mex";
const char PUB_NS[] = "http://schemas.microsoft.com/windows/pub/2005/07";
const char DISCOVERY_TO[] = "urn:schemas-xmlsoap-org:ws:2005:04:discovery";
const char ANONYMOUS[] = "http://schemas.xmlsoap.org/ws/2004/08/addressing/role/anonymous";
const unsigned int MAX_DATAGRAMS = 64;
const unsigned int MAX_ENDPOINTS = 16;
const unsigned int MAX_MATCHES = 32;
const int PROBE_TIMEOUT_MS = 3000;
const int RESOLVE_TIMEOUT_MS = 500;
const int HARD_TIMEOUT_MS = 5200;
const unsigned int MAX_UDP_MESSAGE = 65507;
const int MAX_XML_FIELD = 2048;
const int MAX_HTTP_BODY = 256 * 1024;

struct Match
{
    TQString endpoint;
    TQString xaddrs;
    TQStringList expandedTypes;
};

struct ParsedMessage
{
    ParsedMessage() : validEnvelope(false), soapFault(false), isProbeMatches(false), isResolveMatches(false),
        isGetResponse(false), computerType(false) {}
    bool validEnvelope;
    bool soapFault;
    bool isProbeMatches;
    bool isResolveMatches;
    bool isGetResponse;
    bool computerType;
    TQString action;
    TQString relatesTo;
    TQStringList computerValues;
    TQValueList<Match> matches;
};

static bool isNameType(const TQStringList& types, const char *uri, const char *name)
{
    return types.contains(TQString::fromLatin1("{") + TQString::fromLatin1(uri) + "}" +
                          TQString::fromLatin1(name));
}

static TQStringList expandQNames(const TQString& value, const TQMap<TQString, TQString>& namespaces)
{
    TQStringList result;
    const TQStringList words = TQStringList::split(TQRegExp("\\s+"), value.stripWhiteSpace(), false);
    for (TQStringList::ConstIterator it = words.begin(); it != words.end(); ++it) {
        const int colon = (*it).find(':');
        if (colon <= 0 || colon == (int)(*it).length() - 1)
            continue;
        const TQString prefix = (*it).left(colon);
        const TQString uri = namespaces[prefix];
        if (!uri.isEmpty())
            result.append(TQString::fromLatin1("{") + uri + "}" + (*it).mid(colon + 1));
    }
    return result;
}

class MessageHandler : public TQXmlDefaultHandler
{
public:
    enum Mode { Discovery, Metadata };

    explicit MessageHandler(Mode mode)
        : m_mode(mode),
          m_inBody(false), m_inProbeMatch(false), m_inResolveMatch(false), m_inEndpointReference(false),
          m_hostRelationshipDepth(0), m_hostDepth(0), m_capture(None), m_captureDepth(0), m_elements(0),
          m_failed(false)
    {
    }

    ParsedMessage result;

    bool startPrefixMapping(const TQString& prefix, const TQString& uri)
    {
        m_prefixPrevious[prefix].append(m_namespaces[prefix]);
        m_namespaces[prefix] = uri;
        return true;
    }

    bool endPrefixMapping(const TQString& prefix)
    {
        TQStringList& previous = m_prefixPrevious[prefix];
        if (!previous.isEmpty()) {
            const TQString oldValue = previous.last();
            previous.remove(previous.fromLast());
            if (oldValue.isEmpty())
                m_namespaces.remove(prefix);
            else
                m_namespaces[prefix] = oldValue;
        }
        return true;
    }

    bool startDTD(const TQString&, const TQString&, const TQString&) { return false; }
    bool resolveEntity(const TQString&, const TQString&, TQXmlInputSource *&source)
    {
        source = 0;
        return false;
    }

    bool startElement(const TQString& uri, const TQString& local, const TQString&,
                      const TQXmlAttributes& attributes)
    {
        if (++m_elements > 2048 || m_stack.count() >= 32) {
            m_failed = true;
            return false;
        }
        Element element;
        element.uri = uri;
        element.local = local;
        m_stack.append(element);

        if (m_stack.count() == 1) {
            if (uri != SOAP_NS || local != "Envelope") {
                m_failed = true;
                return false;
            }
            result.validEnvelope = true;
        }

        if (uri == SOAP_NS && local == "Fault")
            result.soapFault = true;

        const Element *parent = m_stack.count() > 1 ? &m_stack[m_stack.count() - 2] : 0;
        if (uri == SOAP_NS && local == "Body")
            m_inBody = true;
        if (m_inBody && parent && parent->uri == SOAP_NS && parent->local == "Body") {
            if (m_mode == Discovery && uri == WSD_NS && local == "ProbeMatches")
                result.isProbeMatches = true;
            if (m_mode == Discovery && uri == WSD_NS && local == "ResolveMatches")
                result.isResolveMatches = true;
            if (m_mode == Metadata &&
                ((uri == TRANSFER_NS && local == "GetResponse") || (uri == MEX_NS && local == "Metadata")))
                result.isGetResponse = true;
        }

        if (parent && parent->uri == SOAP_NS && parent->local == "Header" && uri == WSA_NS) {
            if (local == "Action") beginCapture(Action);
            else if (local == "RelatesTo") beginCapture(RelatesTo);
        }

        if (m_mode == Discovery && result.isProbeMatches && uri == WSD_NS && local == "ProbeMatch") {
            if (result.matches.count() >= MAX_MATCHES) {
                m_failed = true;
                return false;
            }
            result.matches.append(Match());
            m_inProbeMatch = true;
        }
        if (m_mode == Discovery && result.isResolveMatches && uri == WSD_NS && local == "ResolveMatch") {
            if (result.matches.count() >= MAX_MATCHES) {
                m_failed = true;
                return false;
            }
            result.matches.append(Match());
            m_inResolveMatch = true;
        }

        if (m_mode == Discovery && (m_inProbeMatch || m_inResolveMatch)) {
            if (uri == WSA_NS && local == "EndpointReference")
                m_inEndpointReference = true;
            else if (uri == WSA_NS && local == "Address" && m_inEndpointReference)
                beginCapture(EndpointAddress);
            else if (uri == WSD_NS && local == "Types")
                beginCapture(Types);
            else if (uri == WSD_NS && local == "XAddrs")
                beginCapture(XAddrs);
        }

        if (m_mode == Metadata && uri == WSDP_NS && local == "Relationship" &&
            attributes.value("Type") == TQString::fromLatin1(WSDP_NS) + "/host")
            m_hostRelationshipDepth = m_stack.count();
        if (m_mode == Metadata && m_hostRelationshipDepth && uri == WSDP_NS && local == "Host")
            m_hostDepth = m_stack.count();
        if (m_mode == Metadata && m_hostDepth && uri == WSDP_NS && local == "Types")
            beginCapture(HostTypes);
        if (m_mode == Metadata && m_hostDepth && uri == PUB_NS && local == "Computer")
            beginCapture(ComputerValue);
        return true;
    }

    bool endElement(const TQString& uri, const TQString& local, const TQString&)
    {
        if (m_capture != None && m_stack.count() == m_captureDepth)
            finishCapture();

        if (m_mode == Discovery && uri == WSA_NS && local == "EndpointReference")
            m_inEndpointReference = false;
        if (m_mode == Discovery && uri == WSD_NS && local == "ProbeMatch")
            m_inProbeMatch = false;
        if (m_mode == Discovery && uri == WSD_NS && local == "ResolveMatch")
            m_inResolveMatch = false;
        if (m_mode == Metadata && uri == WSDP_NS && local == "Host" && m_stack.count() == m_hostDepth)
            m_hostDepth = 0;
        if (m_mode == Metadata && uri == WSDP_NS && local == "Relationship" &&
            m_stack.count() == m_hostRelationshipDepth) {
            m_hostRelationshipDepth = 0;
            m_hostDepth = 0;
        }
        if (uri == SOAP_NS && local == "Body")
            m_inBody = false;
        m_stack.remove(m_stack.fromLast());
        return true;
    }

    bool characters(const TQString& text)
    {
        if (m_capture == None || m_stack.count() != m_captureDepth)
            return true;
        if (m_text.length() + text.length() > MAX_XML_FIELD) {
            m_failed = true;
            return false;
        }
        m_text += text;
        return true;
    }

    bool ignorableWhitespace(const TQString& text) { return characters(text); }
    bool fatalError(const TQXmlParseException&) { m_failed = true; return false; }
    bool error(const TQXmlParseException&) { m_failed = true; return false; }
    bool warning(const TQXmlParseException&) { return true; }
    bool failed() const { return m_failed; }

private:
    struct Element { TQString uri; TQString local; };
    enum Capture { None, Action, RelatesTo, EndpointAddress, Types, XAddrs, HostTypes, ComputerValue };

    void beginCapture(Capture capture)
    {
        if (m_capture != None)
            return;
        m_capture = capture;
        m_captureDepth = m_stack.count();
        m_text = TQString();
        m_captureNamespaces = m_namespaces;
    }

    void finishCapture()
    {
        const TQString value = m_text.stripWhiteSpace();
        if (m_capture == Action) result.action = value;
        else if (m_capture == RelatesTo) result.relatesTo = value;
        else if (m_capture == HostTypes) {
            if (expandQNames(value, m_captureNamespaces).contains(
                    TQString::fromLatin1("{") + TQString::fromLatin1(PUB_NS) + "}Computer"))
                result.computerType = true;
        } else if (m_capture == ComputerValue) {
            if (!value.isEmpty()) result.computerValues.append(value);
        } else if (m_mode == Discovery && !result.matches.isEmpty()) {
            Match& match = result.matches.last();
            if (m_capture == EndpointAddress) match.endpoint = value;
            else if (m_capture == Types) {
                match.expandedTypes = expandQNames(value, m_captureNamespaces);
            } else if (m_capture == XAddrs) match.xaddrs = value;
        }
        m_capture = None;
        m_text = TQString();
    }

    Mode m_mode;
    TQValueList<Element> m_stack;
    TQMap<TQString, TQString> m_namespaces;
    TQMap<TQString, TQStringList> m_prefixPrevious;
    TQMap<TQString, TQString> m_captureNamespaces;
    bool m_inBody;
    bool m_inProbeMatch;
    bool m_inResolveMatch;
    bool m_inEndpointReference;
    int m_hostRelationshipDepth;
    int m_hostDepth;
    Capture m_capture;
    int m_captureDepth;
    TQString m_text;
    unsigned int m_elements;
    bool m_failed;
};

static bool parseMessage(const TQByteArray& data, MessageHandler::Mode mode,
                         const TQString& action, const TQString& relates,
                         ParsedMessage& result)
{
    if (data.isEmpty() || (mode == MessageHandler::Discovery && data.size() > MAX_UDP_MESSAGE) ||
        (mode == MessageHandler::Metadata && data.size() > MAX_HTTP_BODY))
        return false;
    TQXmlInputSource source;
    source.setData(data);
    TQXmlSimpleReader reader;
    MessageHandler handler(mode);
    reader.setContentHandler(&handler);
    reader.setErrorHandler(&handler);
    reader.setEntityResolver(&handler);
    reader.setLexicalHandler(&handler);
    reader.setFeature("http://xml.org/sax/features/namespaces", true);
    if (!reader.parse(source) || handler.failed())
        return false;
    result = handler.result;
    if (!result.validEnvelope || result.soapFault || result.action != action ||
        (!relates.isEmpty() && result.relatesTo != relates))
        return false;
    if (mode == MessageHandler::Discovery)
        return result.isProbeMatches || result.isResolveMatches;
    return result.isGetResponse && result.action == TQString::fromLatin1(TRANSFER_NS) + "/GetResponse";
}

static TQByteArray utf8Bytes(const TQString& value)
{
    TQByteArray bytes = value.utf8();
    if (!bytes.isEmpty() && bytes[bytes.size() - 1] == '\0')
        bytes.truncate(bytes.size() - 1);
    return bytes;
}

static TQString uuidString()
{
    TQString value = TQUuid::createUuid().toString();
    if (value.startsWith("{") && value.endsWith("}"))
        value = value.mid(1, value.length() - 2);
    return TQString::fromLatin1("urn:uuid:") + value;
}

static TQString xmlEscape(const TQString& value)
{
    TQString escaped(value);
    escaped.replace("&", "&amp;");
    escaped.replace("<", "&lt;");
    escaped.replace(">", "&gt;");
    escaped.replace("\"", "&quot;");
    escaped.replace("'", "&apos;");
    return escaped;
}

static TQString soapEnvelope(const TQString& action, const TQString& messageId,
                            const TQString& body, const TQString& to)
{
    return TQString::fromLatin1("<s:Envelope xmlns:s=\"") + SOAP_NS + "\" xmlns:a=\"" + WSA_NS +
        "\" xmlns:d=\"" + WSD_NS + "\" xmlns:wsdp=\"" + WSDP_NS + "\" xmlns:pub=\"" + PUB_NS +
        "\" xmlns:t=\"" + TRANSFER_NS + "\"><s:Header><a:To>" + xmlEscape(to) +
        "</a:To><a:Action>" + action + "</a:Action><a:MessageID>" + messageId +
        "</a:MessageID><a:ReplyTo><a:Address>" + ANONYMOUS +
        "</a:Address></a:ReplyTo></s:Header><s:Body>" + body + "</s:Body></s:Envelope>";
}

static int64_t nowMilliseconds()
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int initialProbeRetryDelay(const TQString& messageId)
{
    unsigned int hash = 5381;
    for (unsigned int i = 0; i < messageId.length(); ++i)
        hash = (hash * 33) ^ messageId[i].unicode();
    return 50 + (hash % 201);
}

static bool waitFor(int fd, short events, int64_t deadline)
{
    while (true) {
        const int64_t remaining = deadline - nowMilliseconds();
        if (remaining <= 0)
            return false;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        const int ret = poll(&pfd, 1, (int)remaining);
        if (ret > 0)
            return (pfd.revents & (events | POLLERR | POLLHUP)) != 0;
        if (ret == 0)
            return false;
        if (errno != EINTR)
            return false;
    }
}

struct HttpTarget
{
    TQString address;
    unsigned short port;
    TQString path;
};

static bool parseXAddr(const TQString& xaddr, const TQString& source, HttpTarget& target)
{
    if (xaddr.length() > 2048 || !xaddr.startsWith("http://") ||
        xaddr.contains('@') || xaddr.contains('#') || xaddr.contains('?') ||
        xaddr.contains('\r') || xaddr.contains('\n'))
        return false;
    const TQString rest = xaddr.mid(7);
    const int slash = rest.find('/');
    if (slash <= 0)
        return false;
    const TQString authority = rest.left(slash);
    const int colon = authority.find(':');
    if (colon <= 0 || colon != authority.findRev(':') || colon == (int)authority.length() - 1)
        return false;
    const TQString address = authority.left(colon);
    if (address != source)
        return false;
    struct in_addr parsedAddress;
    if (inet_pton(AF_INET, address.latin1(), &parsedAddress) != 1)
        return false;
    bool portOk = false;
    const uint port = authority.mid(colon + 1).toUInt(&portOk);
    if (!portOk || port == 0 || port > 65535)
        return false;
    const TQString path = rest.mid(slash);
    if (path.length() > 1024 || path.isEmpty())
        return false;
    for (unsigned int i = 0; i < path.length(); ++i) {
        const ushort c = path[i].unicode();
        const bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool digit = c >= '0' && c <= '9';
        if (!(alpha || digit || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == '%'))
            return false;
        if (c == '%') {
            if (i + 2 >= path.length())
                return false;
            const ushort hi = path[i + 1].unicode();
            const ushort lo = path[i + 2].unicode();
            const bool validHi = (hi >= '0' && hi <= '9') || (hi >= 'a' && hi <= 'f') ||
                                 (hi >= 'A' && hi <= 'F');
            const bool validLo = (lo >= '0' && lo <= '9') || (lo >= 'a' && lo <= 'f') ||
                                 (lo >= 'A' && lo <= 'F');
            if (!validHi || !validLo)
                return false;
        }
    }
    target.address = address;
    target.port = (unsigned short)port;
    target.path = path;
    return true;
}

static bool parseHttpResponse(const TQByteArray& response, bool peerClosed, TQByteArray& body)
{
    int headerEnd = -1;
    for (unsigned int i = 0; i + 3 < response.size(); ++i) {
        if (response[i] == '\r' && response[i + 1] == '\n' &&
            response[i + 2] == '\r' && response[i + 3] == '\n') {
            headerEnd = i;
            break;
        }
    }
    if (headerEnd <= 0 || headerEnd > 8192)
        return false;
    const TQString headers = TQString::fromLatin1(response.data(), headerEnd);
    const TQStringList lines = TQStringList::split("\r\n", headers, true);
    if (lines.isEmpty() ||
        (!lines[0].startsWith("HTTP/1.0 ") && !lines[0].startsWith("HTTP/1.1 ")))
        return false;
    if (lines[0].length() < 13 || lines[0].mid(9, 3) != "200" || lines[0][12] != ' ')
        return false;
    int contentLength = -1;
    bool firstLine = true;
    for (TQStringList::ConstIterator it = lines.begin(); it != lines.end(); ++it) {
        if (firstLine) { firstLine = false; continue; }
        const int colon = (*it).find(':');
        if (colon <= 0)
            return false;
        const TQString name = (*it).left(colon).lower();
        const TQString value = (*it).mid(colon + 1).stripWhiteSpace();
        if (name == "location")
            return false;
        if (name == "transfer-encoding")
            return false;
        if (name == "content-length") {
            if (contentLength >= 0)
                return false;
            bool ok = false;
            const uint length = value.toUInt(&ok);
            if (!ok || length > MAX_HTTP_BODY)
                return false;
            contentLength = (int)length;
        }
    }
    const int available = response.size() - headerEnd - 4;
    if (contentLength >= 0) {
        if (available < contentLength || available != contentLength)
            return false;
    } else {
        if (!peerClosed || available > MAX_HTTP_BODY)
            return false;
        contentLength = available;
    }
    body.resize(contentLength);
    if (contentLength)
        memcpy(body.data(), response.data() + headerEnd + 4, contentLength);
    return true;
}

static bool httpGetMetadata(const HttpTarget& target, const TQString& endpoint,
                            int timeoutMs, ParsedMessage& metadata)
{
    const int64_t deadline = nowMilliseconds() + timeoutMs;
    struct sockaddr_in peer;
    memset(&peer, 0, sizeof(peer));
    peer.sin_family = AF_INET;
    peer.sin_port = htons(target.port);
    if (inet_pton(AF_INET, target.address.latin1(), &peer.sin_addr) != 1)
        return false;

    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    const int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return false;
    }
#ifdef SO_NOSIGPIPE
    int noSigPipe = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, sizeof(noSigPipe));
#endif
    bool ok = false;
    if (connect(fd, (struct sockaddr *)&peer, sizeof(peer)) < 0) {
        if ((errno != EINPROGRESS && errno != EINTR) || !waitFor(fd, POLLOUT, deadline)) {
            close(fd);
            return false;
        }
        int error = 0;
        socklen_t errorLength = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &errorLength) < 0 || error != 0) {
            close(fd);
            return false;
        }
    }

    const TQString getId = uuidString();
    const TQString requestBody = soapEnvelope(TQString::fromLatin1(TRANSFER_NS) + "/Get",
                                             getId, TQString(), endpoint);
    const TQByteArray bodyBytes = utf8Bytes(requestBody);
    TQString request = TQString::fromLatin1("POST ") + target.path + " HTTP/1.0\r\nHost: " +
        target.address + ":" + TQString::number(target.port) +
        "\r\nContent-Type: application/soap+xml; charset=utf-8\r\nConnection: close\r\nContent-Length: " +
        TQString::number(bodyBytes.size()) + "\r\n\r\n";
    TQByteArray requestBytes = utf8Bytes(request);
    const uint requestHeaderSize = requestBytes.size();
    requestBytes.resize(requestHeaderSize + bodyBytes.size());
    if (bodyBytes.size())
        memcpy(requestBytes.data() + requestHeaderSize, bodyBytes.data(), bodyBytes.size());
    int sent = 0;
    while (sent < (int)requestBytes.size()) {
        if (!waitFor(fd, POLLOUT, deadline))
            break;
#ifdef MSG_NOSIGNAL
        const ssize_t count = send(fd, requestBytes.data() + sent, requestBytes.size() - sent, MSG_NOSIGNAL);
#else
        const ssize_t count = send(fd, requestBytes.data() + sent, requestBytes.size() - sent, 0);
#endif
        if (count > 0) sent += count;
        else if (count < 0 && errno == EINTR) continue;
        else if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        else break;
    }
    if (sent == (int)requestBytes.size()) {
        TQByteArray response;
        char buffer[4096];
        bool peerClosed = false;
        while (nowMilliseconds() < deadline && response.size() <= MAX_HTTP_BODY + 8192) {
            if (!waitFor(fd, POLLIN, deadline))
                break;
            const ssize_t count = recv(fd, buffer, sizeof(buffer), 0);
            if (count > 0) {
                const uint oldSize = response.size();
                response.resize(oldSize + count);
                memcpy(response.data() + oldSize, buffer, count);
            }
            else if (count == 0) { peerClosed = true; break; }
            else if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
            else break;
        }
        TQByteArray xml;
        if (parseHttpResponse(response, peerClosed, xml) &&
            parseMessage(xml, MessageHandler::Metadata,
                         TQString::fromLatin1(TRANSFER_NS) + "/GetResponse", getId, metadata) &&
            metadata.computerType)
            ok = true;
    }
    close(fd);
    return ok;
}

static bool canConnectSmb(const TQString& address, int timeoutMs)
{
    struct sockaddr_in peer;
    memset(&peer, 0, sizeof(peer));
    peer.sin_family = AF_INET;
    peer.sin_port = htons(445);
    if (inet_pton(AF_INET, address.latin1(), &peer.sin_addr) != 1)
        return false;
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    const int flags = fcntl(fd, F_GETFL, 0);
    bool connected = false;
    if (flags >= 0 && fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0) {
        if (connect(fd, (struct sockaddr *)&peer, sizeof(peer)) == 0)
            connected = true;
        else if ((errno == EINPROGRESS || errno == EINTR) &&
                 waitFor(fd, POLLOUT, nowMilliseconds() + timeoutMs)) {
            int error = 0;
            socklen_t length = sizeof(error);
            connected = getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0;
        }
    }
    close(fd);
    return connected;
}

static bool validEndpoint(const TQString& endpoint)
{
    if (!endpoint.startsWith("urn:uuid:") || endpoint.length() != 45)
        return false;
    const TQString uuid = endpoint.mid(9).lower();
    for (unsigned int i = 0; i < uuid.length(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (uuid[i] != '-') return false;
        } else if (!((uuid[i] >= '0' && uuid[i] <= '9') || (uuid[i] >= 'a' && uuid[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}

static TQString displayComputerName(const TQStringList& values)
{
    if (values.isEmpty()) return TQString();
    TQString name = values[0].section('/', 0, 0).section('\\', 0, 0).stripWhiteSpace();
    if (name.length() > 15 || name.isEmpty()) return TQString();
    for (unsigned int i = 0; i < name.length(); ++i) {
        const ushort c = name[i].unicode();
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_'))
            return TQString();
    }
    return name;
}

} // namespace

struct WSDDiscoverer::PendingEndpoint
{
    TQString endpoint;
    TQString sourceAddress;
    TQString xaddrs;
    TQString resolveId;
    bool resolveSent;
};

WSDDiscoverer::WSDDiscoverer(TQObject *parent)
    : TQObject(parent), m_socket(-1), m_notifier(0), m_finished(false), m_probeComplete(false),
      m_probeRetries(0), m_probeRetryDelay(0), m_datagrams(0),
      m_endpoints(new TQValueList<PendingEndpoint>)
{
    m_probeTimer = new TQTimer(this);
    m_probeRetryTimer = new TQTimer(this);
    m_resolveTimer = new TQTimer(this);
    m_hardTimer = new TQTimer(this);
    connect(m_probeTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(probeTimeout()));
    connect(m_probeRetryTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(probeRetry()));
    connect(m_resolveTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(resolveTimeout()));
    connect(m_hardTimer, TQ_SIGNAL(timeout()), this, TQ_SLOT(hardTimeout()));
}

WSDDiscoverer::~WSDDiscoverer()
{
    stop();
    delete m_endpoints;
}

bool WSDDiscoverer::start()
{
    if (m_socket >= 0 || m_finished)
        return false;

    int routeSocket = socket(AF_INET, SOCK_DGRAM, 0);
    if (routeSocket < 0) return false;
    struct sockaddr_in multicast;
    memset(&multicast, 0, sizeof(multicast));
    multicast.sin_family = AF_INET;
    multicast.sin_port = htons(3702);
    inet_pton(AF_INET, "239.255.255.250", &multicast.sin_addr);
    if (::connect(routeSocket, (struct sockaddr *)&multicast, sizeof(multicast)) < 0) {
        close(routeSocket);
        return false;
    }
    struct sockaddr_in local;
    socklen_t localLength = sizeof(local);
    if (getsockname(routeSocket, (struct sockaddr *)&local, &localLength) < 0 || local.sin_addr.s_addr == INADDR_ANY) {
        close(routeSocket);
        return false;
    }
    close(routeSocket);

    m_socket = socket(AF_INET, SOCK_DGRAM, 0);
    if (m_socket < 0) return false;
    const int socketFlags = fcntl(m_socket, F_GETFL, 0);
    if (socketFlags < 0 || fcntl(m_socket, F_SETFL, socketFlags | O_NONBLOCK) < 0) {
        stop();
        return false;
    }
    int ttl = 1;
    if (setsockopt(m_socket, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) < 0 ||
        setsockopt(m_socket, IPPROTO_IP, IP_MULTICAST_IF, &local.sin_addr, sizeof(local.sin_addr)) < 0) {
        stop();
        return false;
    }
    struct sockaddr_in bindAddress;
    memset(&bindAddress, 0, sizeof(bindAddress));
    bindAddress.sin_family = AF_INET;
    bindAddress.sin_addr = local.sin_addr;
    bindAddress.sin_port = 0;
    if (bind(m_socket, (struct sockaddr *)&bindAddress, sizeof(bindAddress)) < 0) {
        stop();
        return false;
    }
    m_notifier = new TQSocketNotifier(m_socket, TQSocketNotifier::Read, this);
    connect(m_notifier, TQ_SIGNAL(activated(int)), this, TQ_SLOT(socketActivated(int)));
    m_hardTimer->start(HARD_TIMEOUT_MS, true);
    m_probeTimer->start(PROBE_TIMEOUT_MS, true);
    m_probeId = uuidString();
    m_probeRetries = 2;
    m_probeRetryDelay = initialProbeRetryDelay(m_probeId);
    sendProbe();
    m_probeRetryTimer->start(m_probeRetryDelay, true);
    return true;
}

void WSDDiscoverer::stop()
{
    m_probeTimer->stop();
    m_probeRetryTimer->stop();
    m_resolveTimer->stop();
    m_hardTimer->stop();
    if (m_notifier) {
        delete m_notifier;
        m_notifier = 0;
    }
    if (m_socket >= 0) {
        close(m_socket);
        m_socket = -1;
    }
}

void WSDDiscoverer::sendProbe()
{
    const TQString body = "<d:Probe><d:Types>wsdp:Device</d:Types></d:Probe>";
    const TQByteArray message = utf8Bytes(soapEnvelope(TQString::fromLatin1(WSD_NS) + "/Probe", m_probeId, body,
                                             TQString::fromLatin1(DISCOVERY_TO)));
    struct sockaddr_in group;
    memset(&group, 0, sizeof(group));
    group.sin_family = AF_INET;
    group.sin_port = htons(3702);
    inet_pton(AF_INET, "239.255.255.250", &group.sin_addr);
    sendto(m_socket, message.data(), message.size(), 0, (struct sockaddr *)&group, sizeof(group));
}

void WSDDiscoverer::probeRetry()
{
    if (m_finished || m_probeComplete || !m_probeRetries)
        return;
    sendProbe();
    --m_probeRetries;
    if (m_probeRetries) {
        m_probeRetryDelay *= 2;
        if (m_probeRetryDelay > 500)
            m_probeRetryDelay = 500;
        m_probeRetryTimer->start(m_probeRetryDelay, true);
    }
}

void WSDDiscoverer::socketActivated(int socketFd)
{
    if (socketFd != m_socket || m_finished)
        return;
    while (m_datagrams < MAX_DATAGRAMS) {
        char buffer[65536];
        struct sockaddr_in source;
        socklen_t sourceLength = sizeof(source);
        const ssize_t length = recvfrom(m_socket, buffer, sizeof(buffer), 0,
                                        (struct sockaddr *)&source, &sourceLength);
        if (length < 0) {
            if (errno == EINTR) continue;
            break;
        }
        ++m_datagrams;
        if (length == 0 || length >= (ssize_t)sizeof(buffer))
            continue;
        TQByteArray data;
        data.resize(length);
        memcpy(data.data(), buffer, length);
        if (!m_probeComplete)
            addProbeMatches(data, source.sin_addr);
        else
            acceptResolveMatches(data, source.sin_addr);
    }
    if (m_datagrams >= MAX_DATAGRAMS && m_notifier)
        m_notifier->setEnabled(false);
}

void WSDDiscoverer::addProbeMatches(const TQByteArray& data, struct in_addr source)
{
    ParsedMessage parsed;
    if (!parseMessage(data, MessageHandler::Discovery,
                      TQString::fromLatin1(WSD_NS) + "/ProbeMatches", m_probeId, parsed) ||
        !parsed.isProbeMatches)
        return;
    char addressBuffer[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &source, addressBuffer, sizeof(addressBuffer)))
        return;
    const unsigned long hostAddress = ntohl(source.s_addr);
    if (hostAddress == INADDR_ANY || hostAddress == INADDR_BROADCAST || IN_MULTICAST(hostAddress))
        return;
    const TQString sourceAddress = TQString::fromLatin1(addressBuffer);
    for (TQValueList<Match>::ConstIterator match = parsed.matches.begin(); match != parsed.matches.end(); ++match) {
        if (!isNameType((*match).expandedTypes, WSDP_NS, "Device") || !validEndpoint((*match).endpoint))
            continue;
        TQValueList<PendingEndpoint>::Iterator existing = m_endpoints->begin();
        while (existing != m_endpoints->end() && (*existing).endpoint != (*match).endpoint) ++existing;
        if (existing != m_endpoints->end()) {
            if ((*existing).sourceAddress == sourceAddress && (*existing).xaddrs.isEmpty() && !(*match).xaddrs.isEmpty())
                (*existing).xaddrs = (*match).xaddrs;
            continue;
        }
        if (m_endpoints->count() >= MAX_ENDPOINTS)
            return;
        PendingEndpoint endpoint;
        endpoint.endpoint = (*match).endpoint;
        endpoint.sourceAddress = sourceAddress;
        endpoint.xaddrs = (*match).xaddrs;
        endpoint.resolveSent = false;
        m_endpoints->append(endpoint);
    }
}

void WSDDiscoverer::acceptResolveMatches(const TQByteArray& data, struct in_addr source)
{
    ParsedMessage parsed;
    if (!parseMessage(data, MessageHandler::Discovery,
                      TQString::fromLatin1(WSD_NS) + "/ResolveMatches", TQString(), parsed) ||
        !parsed.isResolveMatches)
        return;
    char addressBuffer[INET_ADDRSTRLEN];
    if (!inet_ntop(AF_INET, &source, addressBuffer, sizeof(addressBuffer)))
        return;
    const TQString sourceAddress = TQString::fromLatin1(addressBuffer);
    for (TQValueList<PendingEndpoint>::Iterator endpoint = m_endpoints->begin(); endpoint != m_endpoints->end(); ++endpoint) {
        if (!(*endpoint).resolveSent || (*endpoint).resolveId != parsed.relatesTo ||
            (*endpoint).sourceAddress != sourceAddress)
            continue;
        for (TQValueList<Match>::ConstIterator match = parsed.matches.begin(); match != parsed.matches.end(); ++match) {
            if ((*match).endpoint == (*endpoint).endpoint && !(*match).xaddrs.isEmpty()) {
                (*endpoint).xaddrs = (*match).xaddrs;
                break;
            }
        }
        break;
    }
}

void WSDDiscoverer::probeTimeout()
{
    if (m_finished) return;
    m_probeComplete = true;
    m_probeRetryTimer->stop();
    sendResolveRequests();
}

void WSDDiscoverer::sendResolveRequests()
{
    bool pending = false;
    for (TQValueList<PendingEndpoint>::Iterator it = m_endpoints->begin(); it != m_endpoints->end(); ++it) {
        bool hasUsableAddress = false;
        const TQStringList addresses = TQStringList::split(TQRegExp("\\s+"), (*it).xaddrs.stripWhiteSpace(), false);
        HttpTarget target;
        for (TQStringList::ConstIterator address = addresses.begin(); address != addresses.end(); ++address)
            if (parseXAddr(*address, (*it).sourceAddress, target)) hasUsableAddress = true;
        if (hasUsableAddress) continue;
        (*it).resolveId = uuidString();
        (*it).resolveSent = true;
        const TQString body = "<d:Resolve><a:EndpointReference><a:Address>" +
            xmlEscape((*it).endpoint) + "</a:Address></a:EndpointReference></d:Resolve>";
        const TQByteArray message = utf8Bytes(soapEnvelope(TQString::fromLatin1(WSD_NS) + "/Resolve",
            (*it).resolveId, body, TQString::fromLatin1(DISCOVERY_TO)));
        struct sockaddr_in group;
        memset(&group, 0, sizeof(group));
        group.sin_family = AF_INET;
        group.sin_port = htons(3702);
        inet_pton(AF_INET, "239.255.255.250", &group.sin_addr);
        sendto(m_socket, message.data(), message.size(), 0, (struct sockaddr *)&group, sizeof(group));
        pending = true;
    }
    if (pending)
        m_resolveTimer->start(RESOLVE_TIMEOUT_MS, true);
    else
        processCandidates();
}

void WSDDiscoverer::resolveTimeout()
{
    processCandidates();
}

void WSDDiscoverer::hardTimeout()
{
    finish();
}

void WSDDiscoverer::processCandidates()
{
    if (m_finished) return;
    m_probeTimer->stop();
    m_resolveTimer->stop();
    const int64_t deadline = nowMilliseconds() + 1500;
    for (TQValueList<PendingEndpoint>::ConstIterator it = m_endpoints->begin();
         it != m_endpoints->end() && nowMilliseconds() < deadline; ++it) {
        TQStringList xaddrs = TQStringList::split(TQRegExp("\\s+"), (*it).xaddrs.stripWhiteSpace(), false);
        HttpTarget target;
        bool valid = false;
        for (TQStringList::ConstIterator address = xaddrs.begin(); address != xaddrs.end(); ++address) {
            if (parseXAddr(*address, (*it).sourceAddress, target)) {
                valid = true;
                break;
            }
        }
        if (!valid) continue;
        const int remaining = (int)(deadline - nowMilliseconds());
        if (remaining <= 0) break;
        ParsedMessage metadata;
        if (!httpGetMetadata(target, (*it).endpoint, remaining < 500 ? remaining : 500, metadata))
            continue;
        const int tcpRemaining = (int)(deadline - nowMilliseconds());
        if (tcpRemaining <= 0 || !canConnectSmb((*it).sourceAddress, tcpRemaining < 200 ? tcpRemaining : 200))
            continue;
        bool duplicate = false;
        for (TQValueList<WSDCandidate>::ConstIterator existing = m_candidates.begin(); existing != m_candidates.end(); ++existing)
            if ((*existing).address == (*it).sourceAddress) duplicate = true;
        if (duplicate) continue;
        WSDCandidate candidate;
        candidate.address = (*it).sourceAddress;
        candidate.displayName = displayComputerName(metadata.computerValues);
        candidate.endpoint = (*it).endpoint;
        m_candidates.append(candidate);
    }
    finish();
}

void WSDDiscoverer::finish()
{
    if (m_finished) return;
    m_finished = true;
    stop();
    emit finished();
}

#include "wsdiscoverer.moc"
